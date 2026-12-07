/**
 * @file llsurfacepatch.cpp
 * @brief LLSurfacePatch class implementation
 *
 * $LicenseInfo:firstyear=2001&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "llsurfacepatch.h"
#include "llpatchvertexarray.h"
#include "llviewerobjectlist.h"
#include "llvosurfacepatch.h"
#include "llsurface.h"
#include "pipeline.h"
#include "llagent.h"
#include "llsky.h"
#include "llviewercamera.h"
#include "llregionhandle.h" // <FS:CR> Aurora Sim

// For getting composition values
#include "llviewerregion.h"
#include "llvlcomposition.h"
#include "lldrawpool.h"
#include "noise.h"

extern bool gShiftFrame;
extern U64MicrosecondsImplicit gFrameTime;
extern LLPipeline gPipeline;

LLSurfacePatch::LLSurfacePatch()
:   mHasReceivedData(false),
    mSTexUpdate(false),
    mDirty(false),
    mDirtyZStats(true),
    mHeightsGenerated(false),
    mDataZ(NULL),
    mDataNorm(NULL),
    mDataStride(0),
    mPatchX(0),
    mPatchY(0),
    mVObjp(NULL),
    mOriginRegion(0.f, 0.f, 0.f),
    mCenterRegion(0.f, 0.f, 0.f),
    mMinZ(0.f),
    mMaxZ(0.f),
    mMeanZ(0.f),
    mRadius(0.f),
    mMinComposition(0.f),
    mMaxComposition(0.f),
    mMeanComposition(0.f),
    // This flag is used to communicate between adjacent surfaces and is
    // set to non-zero values by higher classes.
    mConnectedEdge(NO_EDGE),
    mLastUpdateTime(0),
    mSurfacep(NULL)
{
    S32 i;
    for (i = 0; i < 8; i++)
    {
        setNeighborPatch(i, NULL);
    }
    for (i = 0; i < 9; i++)
    {
        mNormalsInvalid[i] = true;
    }
}


LLSurfacePatch::~LLSurfacePatch()
{
    mVObjp = NULL;
}


void LLSurfacePatch::dirty()
{
    // These are outside of the loop in case we're still waiting for a dirty from the
    // texture being updated...
    if (mVObjp)
    {
        mVObjp->dirtyGeom();
    }
    // <FS:Wolf/> A patch with no viewer object is now the NORMAL state for terrain the camera
    // has not reached yet — objects are built on demand by ensureVObj(). It used to be a real
    // fault worth a warning, and while it was one this logged 42,890 lines in thirty seconds of
    // one login. There is nothing to do here: ensureVObj re-dirties the patch when it builds
    // the object, so the geometry this call would have marked is rebuilt then.

    mDirtyZStats = true;
    mHeightsGenerated = false;

    if (!mDirty)
    {
        mDirty = true;
        mSurfacep->dirtySurfacePatch(this);
    }
}


// <FS:Wolf> A patch's viewer object is created when the patch is first needed, not up front.
//
// This used to build an LLVOSurfacePatch and its LLDrawable for EVERY patch as the region was
// constructed. That is 1080 + 304 bytes each: nothing for a standard region's 256 patches, but
// 2,560,000 patches on a 25600 m varregion, so about 4 GB allocated synchronously before the
// avatar had even rezzed — and a UUID generated and an object-list and octree insert for each.
//
// Nothing forced that to be eager: every use of mVObjp in this file was already null-guarded,
// and updateVisibility simply returned early without one. So the object is now made by
// ensureVObj(), which updateVisibility calls for the patches the bounded scan actually reaches,
// and the cost becomes proportional to where the user goes rather than to the region's area.
void LLSurfacePatch::setSurface(LLSurface *surfacep)
{
    mSurfacep = surfacep;
    llassert(mSurfacep->mType == 'l');
}

// <WolfViewer 2026-09-23> See the note in llsurfacepatch.h. Heights start at 0 and normals at
// (0,0,1) so newly allocated patches never expose zero normals to terrain shaders before updateNormals().
void LLSurfacePatch::initData(const S32 patch_x, const S32 patch_y)
{
    mPatchX = patch_x;
    mPatchY = patch_y;
    mDataStride = mSurfacep->getGridsPerPatchEdge() + 1;
    const size_t points = (size_t)mDataStride * mDataStride;
    mZStore.reset(new F32[points]());
    mNormStore.reset(new LLVector3[points]);
    std::fill_n(mNormStore.get(), points, LLVector3::z_axis);
    mDataZ = mZStore.get();
    mDataNorm = mNormStore.get();
}

bool LLSurfacePatch::neighborReady(const U32 direction) const
{
    if (const LLSurfacePatch* neighbor = getNeighborPatch(direction))
    {
        return neighbor->getHasReceivedData();
    }
    return !mSurfacep->expectsPatchAt(mPatchX + gDirAxes[direction][0], mPatchY + gDirAxes[direction][1]);
}
// </WolfViewer>

bool LLSurfacePatch::ensureVObj()
{
    if (mVObjp.notNull())
    {
        return true;
    }
    if (!mSurfacep || !mSurfacep->getRegion())
    {
        return false;
    }

    // <FS:Wolf> A patch the sim has sent nothing for has nothing to draw.
    //
    // updateVisibility reaches every patch inside the draw distance, so on a 25,600 m region
    // that built an object for a quarter of a million patches that held no terrain at all —
    // measured at 439,521 objects against 14,797 patches with data, about thirty empty objects
    // for every real one. At roughly 1.4 KB each (LLVOSurfacePatch plus its LLDrawable) that is
    // hundreds of megabytes, and worse, every one of them sat in the dirty list being walked
    // by LLSurface::idleUpdate on every single frame.
    //
    // Waiting for data costs nothing: the patch is re-examined by updateVisibility on the very
    // next frame, so it gets its object as soon as terrain for it arrives. The visible change
    // is that ground the sim has not sent yet now draws as nothing rather than as a flat plane
    // at zero, which is the more honest of the two.
    if (!mHasReceivedData)
    {
        return false;
    }
    // </FS:Wolf>

    // <WolfViewer 2026-09-26> The patch joins its BLOCK's object (llvosurfacepatch.h
    // WOLF_BLOCK_PATCHES), made by the surface on first use, instead of getting one of its own.
    LLVOSurfacePatch* blockp = mSurfacep->getBlockObject(mPatchX / LLVOSurfacePatch::WOLF_BLOCK_PATCHES,
                                                         mPatchY / LLVOSurfacePatch::WOLF_BLOCK_PATCHES, true);
    if (!blockp)
    {
        return false;
    }
    mVObjp = blockp;
    blockp->addPatch(this);
    // </WolfViewer>

    // This patch may already be holding terrain data that updateTexture declined to build while
    // there was nothing to build it into, and updateNormals will have skipped it for the same
    // reason. Invalidate the normals and put it back on the dirty list so both are done now.
    for (S32 n = 0; n < 9; n++)
    {
        mNormalsInvalid[n] = true;
    }
    mSTexUpdate = true;
    dirty();

    return true;
}
// </FS:Wolf>

void LLSurfacePatch::disconnectNeighbor(LLSurface *surfacep)
{
    U32 i;
    for (i = 0; i < 8; i++)
    {
        // <FS:Beq> cleanup disconnect logic a bit to see if it helps reduce OpenSim crashes.
        // if (getNeighborPatch(i))
        // {
        //  if (getNeighborPatch(i)->mSurfacep == surfacep)
        //  {
        if (auto patch = getNeighborPatch(i))
        {
            if (patch->mSurfacep == surfacep)
            {
                // Clean up connected edges
                switch(i)
                {
                    case EAST:
                        mConnectedEdge &= ~EAST_EDGE;
                        break;
                    case NORTH:
                        mConnectedEdge &= ~NORTH_EDGE;
                        break;
                    case WEST:
                        mConnectedEdge &= ~WEST_EDGE;
                        break;
                    case SOUTH:
                        mConnectedEdge &= ~SOUTH_EDGE;
                        break;
                }
        // </FS:Beq>
                setNeighborPatch(i, NULL);
                mNormalsInvalid[i] = true;
            }
        }
    }

    // <FS:Beq> cleanup disconnect logic a bit to see if it helps reduce OpenSim crashes.
    // // Clean up connected edges
    // if (getNeighborPatch(EAST))
    // {
    //  if (getNeighborPatch(EAST)->mSurfacep == surfacep)
    //  {
    //      mConnectedEdge &= ~EAST_EDGE;
    //  }
    // }
    // if (getNeighborPatch(NORTH))
    // {
    //  if (getNeighborPatch(NORTH)->mSurfacep == surfacep)
    //  {
    //      mConnectedEdge &= ~NORTH_EDGE;
    //  }
    // }
    // if (getNeighborPatch(WEST))
    // {
    //  if (getNeighborPatch(WEST)->mSurfacep == surfacep)
    //  {
    //      mConnectedEdge &= ~WEST_EDGE;
    //  }
    // }
    // if (getNeighborPatch(SOUTH))
    // {
    //  if (getNeighborPatch(SOUTH)->mSurfacep == surfacep)
    //  {
    //      mConnectedEdge &= ~SOUTH_EDGE;
    //  }
    // }
    // </FS:Beq>
}

LLVector3 LLSurfacePatch::getPointAgent(const U32 x, const U32 y) const
{
    U32 point_offset = x + y*mDataStride;   // <WolfViewer 2026-09-23/> patch-local block
    LLVector3 pos;
    pos = getOriginAgent();
    pos.mV[VX] += x * mSurfacep->getMetersPerGrid();
    pos.mV[VY] += y * mSurfacep->getMetersPerGrid();
    pos.mV[VZ] = *(mDataZ + point_offset);
    return pos;
}

LLVector2 LLSurfacePatch::getTexCoords(const U32 x, const U32 y) const
{
    U32 surface_stride = mSurfacep->getGridsPerEdge();
    U32 point_offset = x + y*mDataStride;   // <WolfViewer 2026-09-23/> patch-local block
    LLVector3 pos, rel_pos;
    pos = getOriginAgent();
    pos.mV[VX] += x * mSurfacep->getMetersPerGrid();
    pos.mV[VY] += y * mSurfacep->getMetersPerGrid();
    pos.mV[VZ] = *(mDataZ + point_offset);
    rel_pos = pos - mSurfacep->getOriginAgent();
    rel_pos *= 1.f/surface_stride;
    return LLVector2(rel_pos.mV[VX], rel_pos.mV[VY]);
}


// <WolfViewer 2026-09-05> Terrain look: ambient occlusion from the heightmap.
//
// A grid point that lies below the average height of the ring around it sits in a crease,
// gully or valley floor and is darkened; a ridge or open slope stays at 1. Two ring radii
// (metres): 2 m catches creases and cut banks, 6 m catches valleys. The weights are darkness
// per metre "buried" and the sum is capped so a deep pit never goes black. Written into the
// terrain vertex colour (LLVOSurfacePatch::updateMainGeometry and friends) and read by
// terrainF.glsl as vary_ao. The SAME constants live in WolfStorm's
// terrain_texture_worker.js (aoAt) so both viewers shade the same ground the same way.
F32 LLSurfacePatch::ambientOcclusion(const U32 x, const U32 y) const
{
    if (!mSurfacep)
    {
        return 1.f;
    }
    const S32 grids = mSurfacep->getGridsPerEdge();
    const F32 mpg = mSurfacep->getMetersPerGrid();
    if (grids < 2 || mpg <= 0.f)
    {
        return 1.f;
    }
    // Surface grid index of this patch point — the same origin arithmetic eval() uses for
    // getCompositionXY(), with the metres-per-grid division made explicit.
    const S32 gx = llfloor(mOriginRegion.mV[0] / mpg) + (S32)x;
    const S32 gy = llfloor(mOriginRegion.mV[1] / mpg) + (S32)y;
    const F32 h = mSurfacep->getZ(llclamp(gx, 0, grids - 1), llclamp(gy, 0, grids - 1));

    static const F32 RING[8][2] = { { 1.f, 0.f }, { 0.7071f, 0.7071f }, { 0.f, 1.f }, { -0.7071f, 0.7071f },
                                    { -1.f, 0.f }, { -0.7071f, -0.7071f }, { 0.f, -1.f }, { 0.7071f, -0.7071f } };
    static const F32 RADIUS_M[2] = { 2.f, 6.f };
    static const F32 WEIGHT[2] = { 0.18f, 0.06f };   // gentler after Paul's snowy-mountain comparison
    static const F32 MAX_DARK = 0.32f;

    F32 dark = 0.f;
    for (S32 ri = 0; ri < 2; ++ri)
    {
        const F32 r = RADIUS_M[ri] / mpg;
        F32 sum = 0.f;
        for (S32 k = 0; k < 8; ++k)
        {
            const S32 sx = llclamp(ll_round((F32)gx + RING[k][0] * r), 0, grids - 1);
            const S32 sy = llclamp(ll_round((F32)gy + RING[k][1] * r), 0, grids - 1);
            sum += mSurfacep->getZ(sx, sy);
        }
        const F32 buried = sum * 0.125f - h;
        if (buried > 0.f)
        {
            dark += buried * WEIGHT[ri];
        }
    }
    return 1.f - llmin(dark, MAX_DARK);
}
// </WolfViewer>

void LLSurfacePatch::eval(const U32 x, const U32 y, const U32 stride, LLVector3 *vertex, LLVector3 *normal,
                          LLVector2* tex0, LLVector2 *tex1) const
{
    if (!mSurfacep || !mSurfacep->getRegion() || !mSurfacep->getGridsPerEdge() || !mVObjp)
    {
        return; // failsafe
    }
    llassert_always(vertex && normal && tex1);

    U32 surface_stride = mSurfacep->getGridsPerEdge();
    U32 point_offset = x + y*mDataStride;   // <WolfViewer 2026-09-23/> patch-local block

    *normal = getNormal(x, y);

    LLVector3 pos_agent = getOriginAgent();
    pos_agent.mV[VX] += x * mSurfacep->getMetersPerGrid();
    pos_agent.mV[VY] += y * mSurfacep->getMetersPerGrid();
    pos_agent.mV[VZ]  = *(mDataZ + point_offset);
    // <WolfViewer 2026-09-20> PATCH-LOCAL vertex (was region-local: pos_agent minus the region
    // origin agent). Drawn with LLVOSurfacePatch::wolfRenderMatrix() = T(patch origin agent),
    // and the terrain shaders add terrain_patch_origin (getOriginRegion) back for texturing.
    // Region-local coordinates on a 51,200 m region are a 4 mm float32 grid and the region's
    // ~20 km draw translation jitters with every camera rotation — the same defect the static
    // prims had (llspatialpartition.h mWolfOriginRegion).
    // <WolfViewer 2026-09-26> ...now BLOCK-local (getBlockOriginRegion): the patch's offset in its
    // 256 m block plus the grid step, so a whole block draws under one matrix.
    vertex->set(mOriginRegion.mV[VX] - mBlockOriginRegion.mV[VX] + x * mSurfacep->getMetersPerGrid(),
                mOriginRegion.mV[VY] - mBlockOriginRegion.mV[VY] + y * mSurfacep->getMetersPerGrid(),
                pos_agent.mV[VZ]);

    // tex0 is used for ownership overlay
    LLVector3 rel_pos = pos_agent - mSurfacep->getOriginAgent();
    LLVector3 tex_pos = rel_pos * (1.f / (surface_stride * mSurfacep->getMetersPerGrid()));
    tex0->mV[0] = tex_pos.mV[0];
    tex0->mV[1] = tex_pos.mV[1];

    // [WOLF SKY LEVELS 2026-11-05] a sky level's texture bands come from its own height above its base, not from the ground
    // under it (LLVLComposition::wolfSkyValueAt)
    if (mSurfacep->isWolfSkyLevel())
        tex1->mV[0] = mSurfacep->getRegion()->getComposition()->wolfSkyValueAt(mOriginRegion.mV[0] + (F32)x * mSurfacep->getMetersPerGrid(),
            mOriginRegion.mV[1] + (F32)y * mSurfacep->getMetersPerGrid(), pos_agent.mV[VZ] - mSurfacep->getWolfSkyBase());
    else
    tex1->mV[0] = mSurfacep->getRegion()->getCompositionXY(llfloor(mOriginRegion.mV[0])+x, llfloor(mOriginRegion.mV[1])+y);

    const F32 xyScale = 4.9215f*7.f; //0.93284f;
    const F32 xyScaleInv = (1.f / xyScale)*(0.2222222222f);

    F32 vec[3] = {
                    (F32)fmod((F32)(mOriginGlobal.mdV[0] + x)*xyScaleInv, 256.f),
                    (F32)fmod((F32)(mOriginGlobal.mdV[1] + y)*xyScaleInv, 256.f),
                    0.f
                };
    F32 rand_val = llclamp(noise2(vec)* 0.75f + 0.5f, 0.f, 1.f);
    tex1->mV[1] = rand_val;


}


template<>
void LLSurfacePatch::calcNormal</*PBR=*/false>(const U32 x, const U32 y, const U32 stride)
{
    U32 patch_width = mSurfacep->mPVArray.mPatchWidth;
    // <WolfViewer 2026-09-23/> row stride of each patch's own block (was the surface's)
    U32 surface_stride = mDataStride;

    const F32 mpg = mSurfacep->getMetersPerGrid() * stride;

// <FS:CR> Aurora Sim
    //S32 poffsets[2][2][2];
    S32 poffsets[2][2][3];
// </FS:CR> Aurora Sim
    poffsets[0][0][0] = x - stride;
    poffsets[0][0][1] = y - stride;
// <FS:CR> Aurora Sim
    poffsets[0][0][2] = surface_stride;
// </FS:CR> Aurora Sim

    poffsets[0][1][0] = x - stride;
    poffsets[0][1][1] = y + stride;
// <FS:CR> Aurora Sim
    poffsets[0][1][2] = surface_stride;
// </FS:CR> Aurora Sim

    poffsets[1][0][0] = x + stride;
    poffsets[1][0][1] = y - stride;
// <FS:CR> Aurora Sim
    poffsets[1][0][2] = surface_stride;
// </FS:CR> Aurora Sim

    poffsets[1][1][0] = x + stride;
    poffsets[1][1][1] = y + stride;
// <FS:CR> Aurora Sim
    poffsets[1][1][2] = surface_stride;
// </FS:CR> Aurora Sim

    const LLSurfacePatch *ppatches[2][2];

    // LLVector3 p1, p2, p3, p4;

    ppatches[0][0] = this;
    ppatches[0][1] = this;
    ppatches[1][0] = this;
    ppatches[1][1] = this;

    U32 i, j;
    for (i = 0; i < 2; i++)
    {
        for (j = 0; j < 2; j++)
        {
            if (poffsets[i][j][0] < 0)
            {
                if (!ppatches[i][j]->getNeighborPatch(WEST))
                {
                    poffsets[i][j][0] = 0;
                }
                else
                {
// <FS:CR> Aurora Sim
                    ppatches[i][j] = ppatches[i][j]->getNeighborPatch(WEST);
                    poffsets[i][j][0] += patch_width;
                    poffsets[i][j][2] = ppatches[i][j]->mDataStride;   // <WolfViewer 2026-09-23/>
// </FS:CR> Aurora Sim
                }
            }
            if (poffsets[i][j][1] < 0)
            {
                if (!ppatches[i][j]->getNeighborPatch(SOUTH))
                {
                    poffsets[i][j][1] = 0;
                }
                else
                {
// <FS:CR> Aurora Sim
                    ppatches[i][j] = ppatches[i][j]->getNeighborPatch(SOUTH);
                    poffsets[i][j][1] += patch_width;
                    poffsets[i][j][2] = ppatches[i][j]->mDataStride;   // <WolfViewer 2026-09-23/>
// </FS>CR> Aurora Sim
                }
            }
            if (poffsets[i][j][0] >= (S32)patch_width)
            {
                if (!ppatches[i][j]->getNeighborPatch(EAST))
                {
                    poffsets[i][j][0] = patch_width - 1;
                }
                else
                {
// <FS:CR> Aurora Sim
                    ppatches[i][j] = ppatches[i][j]->getNeighborPatch(EAST);
                    poffsets[i][j][0] -= patch_width;
                    poffsets[i][j][2] = ppatches[i][j]->mDataStride;   // <WolfViewer 2026-09-23/>
// </FS:CR> Aurora Sim
                }
            }
            if (poffsets[i][j][1] >= (S32)patch_width)
            {
                if (!ppatches[i][j]->getNeighborPatch(NORTH))
                {
                    poffsets[i][j][1] = patch_width - 1;
                }
                else
                {
// <FS:CR> Aurora Sim
                    ppatches[i][j] = ppatches[i][j]->getNeighborPatch(NORTH);
                    poffsets[i][j][1] -= patch_width;
                    poffsets[i][j][2] = ppatches[i][j]->mDataStride;   // <WolfViewer 2026-09-23/>
// </FS:CR> Aurora Sim
                }
            }
        }
    }

    LLVector3 p00(-mpg,-mpg,
                  *(ppatches[0][0]->mDataZ
                  + poffsets[0][0][0]
// <FS:CR> Aurora Sim
                  //+ poffsets[0][0][1]*surface_stride));
                  + poffsets[0][0][1]*poffsets[0][0][2]));
// </FS:CR> Aurora Sim
    LLVector3 p01(-mpg,+mpg,
                  *(ppatches[0][1]->mDataZ
                  + poffsets[0][1][0]
// <FS:CR> Aurora Sim
                  //+ poffsets[0][1][1]*surface_stride));
                  + poffsets[0][1][1]*poffsets[0][1][2]));
// </FS:CR> Aurora Sim
    LLVector3 p10(+mpg,-mpg,
                  *(ppatches[1][0]->mDataZ
                  + poffsets[1][0][0]
// <FS:CR> Aurora Sim
                  //+ poffsets[1][0][1]*surface_stride));
                  + poffsets[1][0][1]*poffsets[1][0][2]));
// </FS:CR> Aurora Sim
    LLVector3 p11(+mpg,+mpg,
                  *(ppatches[1][1]->mDataZ
                  + poffsets[1][1][0]
// <FS:CR> Aurora Sim
                  //+ poffsets[1][1][1]*surface_stride));
                  + poffsets[1][1][1]*poffsets[1][1][2]));
// </FS:CR> Aurora Sim

    LLVector3 c1 = p11 - p00;
    LLVector3 c2 = p01 - p10;

    LLVector3 normal = c1;
    normal %= c2;
    normal.normVec();

    llassert(mDataNorm);
    *(mDataNorm + surface_stride * y + x) = normal;
}

template<>
void LLSurfacePatch::calcNormal</*PBR=*/true>(const U32 x, const U32 y, const U32 stride)
{
    llassert(mDataNorm);
    constexpr U32 index = 0;

    const U32 surface_stride = mDataStride;   // <WolfViewer 2026-09-23/>
    LLVector3& normal_out = *(mDataNorm + surface_stride * y + x);
    calcNormalFlat(normal_out, x, y, index);
}

// Calculate the flat normal of a triangle whose least coordinate is specified by the given x,y values.
// If index = 0, calculate the normal of the first triangle, otherwise calculate the normal of the second.
void LLSurfacePatch::calcNormalFlat(LLVector3& normal_out, const U32 x, const U32 y, const U32 index)
{
    llassert(index == 0 || index == 1);

    U32 patch_width = mSurfacep->mPVArray.mPatchWidth;

    // Vertex stride is always 1 because we want the flat surface of the current triangle face
    constexpr U32 stride = 1;

    const F32 mpg = mSurfacep->getMetersPerGrid() * stride;

    S32 poffsets[2][2][2];
    poffsets[0][0][0] = x;
    poffsets[0][0][1] = y;

    poffsets[0][1][0] = x;
    poffsets[0][1][1] = y + stride;

    poffsets[1][0][0] = x + stride;
    poffsets[1][0][1] = y;

    poffsets[1][1][0] = x + stride;
    poffsets[1][1][1] = y + stride;

    const LLSurfacePatch *ppatches[2][2];

    // LLVector3 p1, p2, p3, p4;

    ppatches[0][0] = this;
    ppatches[0][1] = this;
    ppatches[1][0] = this;
    ppatches[1][1] = this;

    U32 i, j;
    for (i = 0; i < 2; i++)
    {
        for (j = 0; j < 2; j++)
        {
            if (poffsets[i][j][0] < 0)
            {
                if (!ppatches[i][j]->getNeighborPatch(WEST))
                {
                    poffsets[i][j][0] = 0;
                }
                else
                {
                    poffsets[i][j][0] += patch_width;
                    ppatches[i][j] = ppatches[i][j]->getNeighborPatch(WEST);
                }
            }
            if (poffsets[i][j][1] < 0)
            {
                if (!ppatches[i][j]->getNeighborPatch(SOUTH))
                {
                    poffsets[i][j][1] = 0;
                }
                else
                {
                    poffsets[i][j][1] += patch_width;
                    ppatches[i][j] = ppatches[i][j]->getNeighborPatch(SOUTH);
                }
            }
            if (poffsets[i][j][0] >= (S32)patch_width)
            {
                if (!ppatches[i][j]->getNeighborPatch(EAST))
                {
                    poffsets[i][j][0] = patch_width - 1;
                }
                else
                {
                    poffsets[i][j][0] -= patch_width;
                    ppatches[i][j] = ppatches[i][j]->getNeighborPatch(EAST);
                }
            }
            if (poffsets[i][j][1] >= (S32)patch_width)
            {
                if (!ppatches[i][j]->getNeighborPatch(NORTH))
                {
                    poffsets[i][j][1] = patch_width - 1;
                }
                else
                {
                    poffsets[i][j][1] -= patch_width;
                    ppatches[i][j] = ppatches[i][j]->getNeighborPatch(NORTH);
                }
            }
        }
    }

    LLVector3 p00(-mpg,-mpg,
                  *(ppatches[0][0]->mDataZ
                  + poffsets[0][0][0]
                  + poffsets[0][0][1]*ppatches[0][0]->mDataStride));
    LLVector3 p01(-mpg,+mpg,
                  *(ppatches[0][1]->mDataZ
                  + poffsets[0][1][0]
                  + poffsets[0][1][1]*ppatches[0][1]->mDataStride));
    LLVector3 p10(+mpg,-mpg,
                  *(ppatches[1][0]->mDataZ
                  + poffsets[1][0][0]
                  + poffsets[1][0][1]*ppatches[1][0]->mDataStride));
    LLVector3 p11(+mpg,+mpg,
                  *(ppatches[1][1]->mDataZ
                  + poffsets[1][1][0]
                  + poffsets[1][1][1]*ppatches[1][1]->mDataStride));

    // Triangle index / coordinate convention
    // for a single surface patch
    //
    // p01          p11
    //
    // ^   ._____.
    // |   |\    |
    // |   | \ 1 |
    // |   |  \  |
    //     | 0 \ |
    // y   |____\|
    //
    // p00  x --->  p10
    //
    // (z up / out of the screen due to right-handed coordinate system)

    LLVector3 normal;
    if (index == 0)
    {
        LLVector3 c1 = p10 - p00;
        LLVector3 c2 = p01 - p00;

        normal = c1;
        normal %= c2;
        normal.normVec();
    }
    else // index == 1
    {
        LLVector3 c1 = p11 - p01;
        LLVector3 c2 = p11 - p10;

        normal = c1;
        normal %= c2;
        normal.normVec();
    }

    llassert(&normal_out);
    normal_out = normal;
}

const LLVector3 &LLSurfacePatch::getNormal(const U32 x, const U32 y) const
{
    llassert(mDataNorm);
    return *(mDataNorm + mDataStride * y + x);   // <WolfViewer 2026-09-23/> patch-local block
}


void LLSurfacePatch::updateCameraDistanceRegion(const LLVector3 &pos_region)
{
    if (LLPipeline::sDynamicLOD)
    {
        if (!gShiftFrame)
        {
            LLVector3 dv = pos_region;
            dv -= mCenterRegion;
            mVisInfo.mDistance = llmax(0.f, (F32)(dv.magVec() - mRadius))/
                llmax(LLVOSurfacePatch::sLODFactor, 0.1f);
        }
    }
    else
    {
        mVisInfo.mDistance = 0.f;
    }
}

F32 LLSurfacePatch::getDistance() const
{
    return mVisInfo.mDistance;
}


// Called when a patch has changed its height field
// data.
void LLSurfacePatch::updateVerticalStats()
{
    if (!mDirtyZStats)
    {
        return;
    }

    U32 grids_per_patch_edge = mSurfacep->getGridsPerPatchEdge();
    U32 grids_per_edge = mDataStride;   // <WolfViewer 2026-09-23/> row stride of the patch block
    F32 meters_per_grid = mSurfacep->getMetersPerGrid();

    U32 i, j, k;
    F32 z, total;

    llassert(mDataZ);
    z = *(mDataZ);

    mMinZ = z;
    mMaxZ = z;

    k = 0;
    total = 0.0f;

    // Iterate to +1 because we need to do the edges correctly.
    for (j=0; j<(grids_per_patch_edge+1); j++)
    {
        for (i=0; i<(grids_per_patch_edge+1); i++)
        {
            z = *(mDataZ + i + j*grids_per_edge);

            if (z < mMinZ)
            {
                mMinZ = z;
            }
            if (z > mMaxZ)
            {
                mMaxZ = z;
            }
            total += z;
            k++;
        }
    }
    mMeanZ = total / (F32) k;
    mCenterRegion.mV[VZ] = 0.5f * (mMinZ + mMaxZ);

    LLVector3 diam_vec(meters_per_grid*grids_per_patch_edge,
                        meters_per_grid*grids_per_patch_edge,
                        mMaxZ - mMinZ);
    mRadius = diam_vec.magVec() * 0.5f;

    mSurfacep->mMaxZ = llmax(mMaxZ, mSurfacep->mMaxZ);
    mSurfacep->mMinZ = llmin(mMinZ, mSurfacep->mMinZ);
    mSurfacep->mHasZData = true;
    mSurfacep->getRegion()->calculateCenterGlobal();

    if (mVObjp)
    {
        mVObjp->dirtyPatch();
    }
    mDirtyZStats = false;
}


template<bool PBR>
void LLSurfacePatch::updateNormals()
{
    if (mSurfacep->mType == 'w')
    {
        return;
    }

    // <FS:Wolf> A patch with no viewer object is not drawn, and normals are read by nothing but
    // the renderer — LLSurfacePatch::eval() (:329), which already returns early without an
    // object. LLSurface::resolveNormalGlobal differentiates the heights instead and never looks
    // at them.
    //
    // Computing them anyway is what quietly undid the whole point of reserving the surface
    // lazily. This writes about 289 normals per patch, and over a 25,600 m region's 2.56 M
    // patches that touches every page of BOTH the height and the normal array: 10.5 GB made
    // resident for geometry that does not exist. Measured on Dire Wolf at 18.5 GB with 20 GB of
    // swap in use, which is why nothing near the avatar ever got built — the viewer was
    // thrashing, not stuck.
    //
    // ensureVObj() invalidates the normals again when it builds the object, so a patch gets
    // them the moment it can actually be drawn.
    if (mVObjp.isNull())
    {
        mSurfacep->mDiagNormalsSkipped++;
        return;
    }
    // </FS:Wolf>
    U32 grids_per_patch_edge = mSurfacep->getGridsPerPatchEdge();
    // <WolfViewer 2026-09-23/> row stride of the patch's own block; every pointer step below
    // walks this patch's (or a neighbour's) block, never a region-sized array now.
    U32 grids_per_edge = mDataStride;

    bool dirty_patch = false;

    U32 i, j;
    // update the east edge
    if (mNormalsInvalid[EAST] || mNormalsInvalid[NORTHEAST] || mNormalsInvalid[SOUTHEAST])
    {
        for (j = 0; j <= grids_per_patch_edge; j++)
        {
            calcNormal<PBR>(grids_per_patch_edge, j, 2);
            calcNormal<PBR>(grids_per_patch_edge - 1, j, 2);
            calcNormal<PBR>(grids_per_patch_edge - 2, j, 2);
        }

        dirty_patch = true;
    }

    // update the north edge
    if (mNormalsInvalid[NORTHEAST] || mNormalsInvalid[NORTH] || mNormalsInvalid[NORTHWEST])
    {
// <FS:CR> Aurora Sim
        /*
        if(!getNeighborPatch(EAST) && getNeighborPatch(NORTHEAST))
        {
            if(getNeighborPatch(NORTHEAST)->getHasReceivedData())
            {
                *(getNeighborPatch(NORTHEAST)->mDataZ) = 100.0f;
            }
        }
        */
// </FS:CR> Aurora Sim

        for (i = 0; i <= grids_per_patch_edge; i++)
        {
            calcNormal<PBR>(i, grids_per_patch_edge, 2);
            calcNormal<PBR>(i, grids_per_patch_edge - 1, 2);
            calcNormal<PBR>(i, grids_per_patch_edge - 2, 2);
        }

        dirty_patch = true;
    }

    // update the west edge
    if (mNormalsInvalid[NORTHWEST] || mNormalsInvalid[WEST] || mNormalsInvalid[SOUTHWEST])
    {
// <FS:CR> Aurora Sim
        if(!getNeighborPatch(NORTH) && getNeighborPatch(NORTHWEST))
        {
            if(getNeighborPatch(NORTHWEST)->getHasReceivedData())
            {
                *(mDataZ + grids_per_patch_edge*grids_per_edge) = *(getNeighborPatch(NORTHWEST)->mDataZ + grids_per_patch_edge);
            }
        }
// </FS:CR> Aurora Sim

        for (j = 0; j < grids_per_patch_edge; j++)
        {
            calcNormal<PBR>(0, j, 2);
            calcNormal<PBR>(1, j, 2);
        }
        dirty_patch = true;
    }

    // update the south edge
    if (mNormalsInvalid[SOUTHWEST] || mNormalsInvalid[SOUTH] || mNormalsInvalid[SOUTHEAST])
    {
// <FS:CR> Aurora Sim
        if(!getNeighborPatch(EAST) && getNeighborPatch(SOUTHEAST))
        {
            if(getNeighborPatch(SOUTHEAST)->getHasReceivedData())
            {
                *(mDataZ + grids_per_patch_edge) =
                *(getNeighborPatch(SOUTHEAST)->mDataZ + grids_per_patch_edge * getNeighborPatch(SOUTHEAST)->mDataStride);
            }
        }
// </FS:CR> Aurora Sim

        for (i = 0; i < grids_per_patch_edge; i++)
        {
            calcNormal<PBR>(i, 0, 2);
            calcNormal<PBR>(i, 1, 2);
        }
        dirty_patch = true;
    }

    // Invalidating the northeast corner is different, because depending on what the adjacent neighbors are,
    // we'll want to do different things.
    if (mNormalsInvalid[NORTHEAST])
    {
        if (!getNeighborPatch(NORTHEAST))
        {
            if (!getNeighborPatch(NORTH))
            {
                if (!getNeighborPatch(EAST))
                {
                    // No north or east neighbors.  Pull from the diagonal in your own patch.
                    *(mDataZ + grids_per_patch_edge + grids_per_patch_edge*grids_per_edge) =
                        *(mDataZ + grids_per_patch_edge - 1 + (grids_per_patch_edge - 1)*grids_per_edge);
                }
                else
                {
                    if (getNeighborPatch(EAST)->getHasReceivedData())
                    {
                        // East, but not north.  Pull from your east neighbor's northwest point.
                        *(mDataZ + grids_per_patch_edge + grids_per_patch_edge*grids_per_edge) =
// <FS:CR> Aurora Sim
                            //*(getNeighborPatch(EAST)->mDataZ + (grids_per_patch_edge - 1)*grids_per_edge);
                            *(getNeighborPatch(EAST)->mDataZ + (getNeighborPatch(EAST)->getSurface()->getGridsPerPatchEdge() - 1)*getNeighborPatch(EAST)->mDataStride);
// </FS:CR> Aurora Sim
                    }
                    else
                    {
                        *(mDataZ + grids_per_patch_edge + grids_per_patch_edge*grids_per_edge) =
                            *(mDataZ + grids_per_patch_edge - 1 + (grids_per_patch_edge - 1)*grids_per_edge);
                    }
                }
            }
            else
            {
                // We have a north.
                if (getNeighborPatch(EAST))
                {
                    // North and east neighbors, but not northeast.
                    // Pull from diagonal in your own patch.
                    *(mDataZ + grids_per_patch_edge + grids_per_patch_edge*grids_per_edge) =
                        *(mDataZ + grids_per_patch_edge - 1 + (grids_per_patch_edge - 1)*grids_per_edge);
                }
                else
                {
                    if (getNeighborPatch(NORTH)->getHasReceivedData())
                    {
                        // North, but not east.  Pull from your north neighbor's southeast corner.
                        *(mDataZ + grids_per_patch_edge + grids_per_patch_edge*grids_per_edge) =
// <FS:CR> Aurora Sim
                            //*(getNeighborPatch(NORTH)->mDataZ + (grids_per_patch_edge - 1));
                            *(getNeighborPatch(NORTH)->mDataZ + (getNeighborPatch(NORTH)->getSurface()->getGridsPerPatchEdge() - 1));
// </FS:CR> Aurora Sim
                    }
                    else
                    {
                        *(mDataZ + grids_per_patch_edge + grids_per_patch_edge*grids_per_edge) =
                            *(mDataZ + grids_per_patch_edge - 1 + (grids_per_patch_edge - 1)*grids_per_edge);
                    }
                }
            }
        }
        else if (getNeighborPatch(NORTHEAST)->mSurfacep != mSurfacep)
        {
            if (
                (!getNeighborPatch(NORTH) || (getNeighborPatch(NORTH)->mSurfacep != mSurfacep))
                &&
                (!getNeighborPatch(EAST) || (getNeighborPatch(EAST)->mSurfacep != mSurfacep)))
            {
                // <WolfViewer 2026-09-23> The corner point (this patch's (gpp, gpp)) is the
                // northeast surface's grid point at the same world position. Aurora read it at
                // NE->mDataZ + (grids_per_edge + neighbor_offset - own_offset - 1) * NE stride,
                // an offset into the northeast SURFACE's region-sized array (right when the two
                // regions' corners meet, rows off when they do not). Patches keep their own
                // blocks now, so the point is looked up in that surface by position instead.
                const LLSurface* ne_surface = getNeighborPatch(NORTHEAST)->mSurfacep;
                const F64 mpg = mSurfacep->getMetersPerGrid();
                const F64 gx = mSurfacep->getOriginGlobal().mdV[VX] + (mPatchX + 1) * (F64)grids_per_patch_edge * mpg;
                const F64 gy = mSurfacep->getOriginGlobal().mdV[VY] + (mPatchY + 1) * (F64)grids_per_patch_edge * mpg;
                const F64 ne_mpg = ne_surface->getMetersPerGrid();
                const S32 ni = (S32)floor((gx - ne_surface->getOriginGlobal().mdV[VX]) / ne_mpg + 0.5);
                const S32 nj = (S32)floor((gy - ne_surface->getOriginGlobal().mdV[VY]) / ne_mpg + 0.5);
                *(mDataZ + grids_per_patch_edge + grids_per_patch_edge*grids_per_edge) = ne_surface->getZ(ni, nj);
                // </WolfViewer>
            }
        }
        else
        {
            // We've got a northeast patch in the same surface.
            // The z and normals will be handled by that patch.
            // <WolfViewer 2026-09-23/> The z is now copied into this patch's own corner by
            // updateNortheastCorner (from updateEastEdge / updateNorthEdge).
        }
        calcNormal<PBR>(grids_per_patch_edge, grids_per_patch_edge, 2);
        calcNormal<PBR>(grids_per_patch_edge, grids_per_patch_edge - 1, 2);
        calcNormal<PBR>(grids_per_patch_edge - 1, grids_per_patch_edge, 2);
        calcNormal<PBR>(grids_per_patch_edge - 1, grids_per_patch_edge - 1, 2);
        dirty_patch = true;
    }

    // update the middle normals
    if (mNormalsInvalid[MIDDLE])
    {
        for (j=2; j < grids_per_patch_edge - 2; j++)
        {
            for (i=2; i < grids_per_patch_edge - 2; i++)
            {
                calcNormal<PBR>(i, j, 2);
            }
        }
        dirty_patch = true;
    }

    if (dirty_patch)
    {
        mSurfacep->dirtySurfacePatch(this);
        if (mVObjp.notNull())
        {
            mVObjp->dirtyGeom();
        }
    }

    for (i = 0; i < 9; i++)
    {
        mNormalsInvalid[i] = false;
    }
}

template void LLSurfacePatch::updateNormals</*PBR=*/false>();
template void LLSurfacePatch::updateNormals</*PBR=*/true>();

void LLSurfacePatch::updateEastEdge()
{
    // <WolfViewer 2026-09-23> Each patch owns a (gpp + 1)^2 block now, so its east buffer
    // column is a COPY of the east neighbour's first column even inside one surface. When the
    // surface was one array that column simply was the neighbour's memory and a same-surface
    // neighbour returned early here; only a neighbour in another surface (mConnectedEdge) was
    // copied. Every neighbour is copied now, from its own block and stride.
    U32 grids_per_patch_edge = mSurfacep->getGridsPerPatchEdge();
    U32 grids_per_edge = mDataStride;
    U32 grids_per_edge_east = grids_per_edge;

    U32 j, k, h;
    F32 *west_surface, *east_surface;

    LLSurfacePatch* east = getNeighborPatch(EAST);
    if (!east)
    {
        west_surface = mDataZ + grids_per_patch_edge;
        east_surface = mDataZ + grids_per_patch_edge - 1;
    }
    else
    {
        west_surface = mDataZ + grids_per_patch_edge;
        east_surface = east->mDataZ;
        grids_per_edge_east = east->mDataStride;
    }

    // If patchp is on the east edge of its surface, then we update the east
    // side buffer
    for (j=0; j < grids_per_patch_edge; j++)
    {
        k = j * grids_per_edge;
        h = j * grids_per_edge_east;
        *(west_surface + k) = *(east_surface + h);  // update buffer Z
    }
    updateNortheastCorner();
    // </WolfViewer>
}


void LLSurfacePatch::updateNorthEdge()
{
    // <WolfViewer 2026-09-23> As updateEastEdge: the north buffer row is copied from any north
    // neighbour, which a same-surface neighbour used to share by memory.
    U32 grids_per_patch_edge = mSurfacep->getGridsPerPatchEdge();
    U32 grids_per_edge = mDataStride;

    U32 i;
    F32 *south_surface, *north_surface;

    LLSurfacePatch* north = getNeighborPatch(NORTH);
    if (!north)
    {
        south_surface = mDataZ + grids_per_patch_edge*grids_per_edge;
        north_surface = mDataZ + (grids_per_patch_edge - 1) * grids_per_edge;
    }
    else
    {
        south_surface = mDataZ + grids_per_patch_edge*grids_per_edge;
        north_surface = north->mDataZ;
    }

    // Update patchp's north edge ...
    for (i = 0; i<grids_per_patch_edge; i++)
    {
        *(south_surface + i) = *(north_surface + i);    // update buffer Z
    }
    updateNortheastCorner();
    // </WolfViewer>
}

// <WolfViewer 2026-09-23> The (gpp, gpp) corner of a patch whose northeast neighbour is in the
// same surface is that neighbour's (0, 0) - shared memory once, a copy now. A northeast
// neighbour in another surface is left to updateNormals, which has always filled that case.
void LLSurfacePatch::updateNortheastCorner()
{
    LLSurfacePatch* ne = getNeighborPatch(NORTHEAST);
    if (ne && ne->mSurfacep == mSurfacep)
    {
        const U32 gpp = mSurfacep->getGridsPerPatchEdge();
        *(mDataZ + gpp + gpp * mDataStride) = *(ne->mDataZ);
    }
}
// </WolfViewer>

bool LLSurfacePatch::updateTexture()
{
    if (mSTexUpdate)        //  Update texture as needed
    {
        // <FS:Wolf/> No viewer object means this patch is out of range and has nothing to build
        // into. Report "done" so it LEAVES the dirty list — returning false here would pin it
        // there for ever, and LLSurface::idleUpdate walks that whole set every frame running
        // updateNormals and updateVerticalStats unconditionally. ensureVObj re-dirties the patch
        // when it finally comes into view, so nothing is lost.
        if (mVObjp.isNull())
        {
            getSurface()->mDiagTexNoVObj++;   // <FS:Wolf/>
            return true;
        }
        F32 meters_per_grid = getSurface()->getMetersPerGrid();
        F32 grids_per_patch_edge = (F32)getSurface()->getGridsPerPatchEdge();

        // <WolfViewer 2026-09-23/> neighborReady: a neighbour that has not been made yet but would
        // be (inside this region or a connected one) is waited for, as an empty one always was.
        if (neighborReady(EAST) && neighborReady(WEST) && neighborReady(SOUTH) && neighborReady(NORTH))
        {
            LLViewerRegion *regionp = getSurface()->getRegion();
            LLVector3d origin_region = getOriginGlobal() - getSurface()->getOriginGlobal();

            // Have to figure out a better way to deal with these edge conditions...
            LLVLComposition* comp = regionp->getComposition();
            if (!mHeightsGenerated)
            {
                F32 patch_size = meters_per_grid*(grids_per_patch_edge+1);
                if (comp->generateHeights((F32)origin_region[VX], (F32)origin_region[VY],
                                          patch_size, patch_size))
                {
                    mHeightsGenerated = true;
                }
                else
                {
                    getSurface()->mDiagTexWaitHeights++;   // <FS:Wolf/>
                    return false;
                }
            }

            if (comp->generateComposition())
            {
                if (mVObjp)
                {
                    mVObjp->dirtyGeom();
                    gPipeline.markGLRebuild(mVObjp);
                    getSurface()->mDiagTexBuilt++;   // <FS:Wolf/>
                    return !mSTexUpdate;
                }
            }
            else
            {
                getSurface()->mDiagTexWaitComposition++;   // <FS:Wolf/>
            }
        }
        else
        {
            getSurface()->mDiagTexWaitNeighbors++;   // <FS:Wolf/>
        }
        return false;
    }
    else
    {
        return true;
    }
}

void LLSurfacePatch::updateGL()
{
    LL_PROFILE_ZONE_SCOPED;
    F32 meters_per_grid = getSurface()->getMetersPerGrid();
    F32 grids_per_patch_edge = (F32)getSurface()->getGridsPerPatchEdge();

    LLViewerRegion *regionp = getSurface()->getRegion();
    // LLVector3d origin_region = getOriginGlobal() - getSurface()->getOriginGlobal(); // <FS:Beq/> set but not used

    LLVLComposition* comp = regionp->getComposition();

    updateCompositionStats();
    F32 tex_patch_size = meters_per_grid*grids_per_patch_edge;

    mSTexUpdate = false;
}

void LLSurfacePatch::dirtyZ()
{
    mSTexUpdate = true;

    // Invalidate all normals in this patch
    U32 i;
    for (i = 0; i < 9; i++)
    {
        mNormalsInvalid[i] = true;
    }

    // Invalidate normals in this and neighboring patches
    for (i = 0; i < 8; i++)
    {
        if (getNeighborPatch(i))
        {
            getNeighborPatch(i)->mNormalsInvalid[gDirOpposite[i]] = true;
            getNeighborPatch(i)->dirty();
            if (i < 4)
            {
                getNeighborPatch(i)->mNormalsInvalid[gDirAdjacent[gDirOpposite[i]][0]] = true;
                getNeighborPatch(i)->mNormalsInvalid[gDirAdjacent[gDirOpposite[i]][1]] = true;
            }
        }
    }

    dirty();
    mLastUpdateTime = gFrameTime;
    // <WolfViewer 2026-09-23/> see LLSurface::getTerrainRevision
    //++mSurfacep->mTerrainRevision;
    mSurfacep->mTerrainRevision = LLSurface::nextTerrainRevision();   // [W107 PIPELINE 2026-11-14/] one counter for all surfaces (llsurface.h)
}


const U64 &LLSurfacePatch::getLastUpdateTime() const
{
    return mLastUpdateTime;
}

F32 LLSurfacePatch::getMaxZ() const
{
    return mMaxZ;
}

F32 LLSurfacePatch::getMinZ() const
{
    return mMinZ;
}

void LLSurfacePatch::setOriginGlobal(const LLVector3d &origin_global)
{
    mOriginGlobal = origin_global;

    LLVector3 origin_region;
    origin_region.setVec(mOriginGlobal - mSurfacep->getOriginGlobal());

    mOriginRegion = origin_region;
    // <WolfViewer 2026-09-26> the 256 m draw block (llsurfacepatch.h getBlockOriginRegion)
    mBlockOriginRegion.set(floorf(origin_region.mV[VX] / WOLF_TERRAIN_BLOCK_M) * WOLF_TERRAIN_BLOCK_M,
                           floorf(origin_region.mV[VY] / WOLF_TERRAIN_BLOCK_M) * WOLF_TERRAIN_BLOCK_M,
                           origin_region.mV[VZ]);
    mCenterRegion.mV[VX] = origin_region.mV[VX] + 0.5f*mSurfacep->getGridsPerPatchEdge()*mSurfacep->getMetersPerGrid();
    mCenterRegion.mV[VY] = origin_region.mV[VY] + 0.5f*mSurfacep->getGridsPerPatchEdge()*mSurfacep->getMetersPerGrid();

    mVisInfo.mbIsVisible = false;
    mVisInfo.mDistance = 512.0f;
    mVisInfo.mRenderLevel = 0;
    mVisInfo.mRenderStride = mSurfacep->getGridsPerPatchEdge();

}

void LLSurfacePatch::connectNeighbor(LLSurfacePatch *neighbor_patchp, const U32 direction)
{
    llassert(neighbor_patchp);
    mNormalsInvalid[direction] = true;
    neighbor_patchp->mNormalsInvalid[gDirOpposite[direction]] = true;

    setNeighborPatch(direction, neighbor_patchp);
    neighbor_patchp->setNeighborPatch(gDirOpposite[direction], this);

    if (EAST == direction)
    {
        mConnectedEdge |= EAST_EDGE;
        neighbor_patchp->mConnectedEdge |= WEST_EDGE;
    }
    else if (NORTH == direction)
    {
        mConnectedEdge |= NORTH_EDGE;
        neighbor_patchp->mConnectedEdge |= SOUTH_EDGE;
    }
    else if (WEST == direction)
    {
        mConnectedEdge |= WEST_EDGE;
        neighbor_patchp->mConnectedEdge |= EAST_EDGE;
    }
    else if (SOUTH == direction)
    {
        mConnectedEdge |= SOUTH_EDGE;
        neighbor_patchp->mConnectedEdge |= NORTH_EDGE;
    }
}

void LLSurfacePatch::updateVisibility()
{
    // <FS:Wolf/> This is the moment a patch is genuinely needed, so build its object here.
    if (!ensureVObj())
    {
        return;
    }

    const F32 DEFAULT_DELTA_ANGLE   = (0.15f);
    U32 old_render_stride, max_render_stride;
    U32 new_render_level;
    F32 stride_per_distance = DEFAULT_DELTA_ANGLE / mSurfacep->getMetersPerGrid();
    U32 grids_per_patch_edge = mSurfacep->getGridsPerPatchEdge();

    LLVector4a center;
    center.load3( (mCenterRegion + mSurfacep->getOriginAgent()).mV);
    LLVector4a radius;
    radius.splat(mRadius);

    // sphere in frustum on global coordinates
    if (LLViewerCamera::getInstance()->AABBInFrustumNoFarClip(center, radius))
    {
        // We now need to calculate the render stride based on patchp's distance
        // from LLCamera render_stride is governed by a relation something like this...
        //
        //                       delta_angle * patch.distance
        // render_stride <=  ----------------------------------------
        //                           mMetersPerGrid
        //
        // where 'delta_angle' is the desired solid angle of the average polgon on a patch.
        //
        // Any render_stride smaller than the RHS would be 'satisfactory'.  Smaller
        // strides give more resolution, but efficiency suggests that we use the largest
        // of the render_strides that obey the relation.  Flexibility is achieved by
        // modulating 'delta_angle' until we have an acceptable number of triangles.

        old_render_stride = mVisInfo.mRenderStride;

        // Calculate the render_stride using information in agent
        max_render_stride = lltrunc(mVisInfo.mDistance * stride_per_distance);
        max_render_stride = llmin(max_render_stride , 2*grids_per_patch_edge);

        // We only use render_strides that are powers of two, so we use look-up tables to figure out
        // the render_level and corresponding render_stride
        new_render_level = mVisInfo.mRenderLevel = mSurfacep->getRenderLevel(max_render_stride);
        mVisInfo.mRenderStride = mSurfacep->getRenderStride(new_render_level);

        if ((mVisInfo.mRenderStride != old_render_stride))
            // The reason we check !mbIsVisible is because non-visible patches normals
            // are not updated when their data is changed.  When this changes we can get
            // rid of mbIsVisible altogether.
        {
            if (mVObjp)
            {
                mVObjp->dirtyGeom();
                // <FS:Ansariel> FIRE-19720: Crash when teleporting on Littlefield grid - LLVOSurfacePatch::dirtyGeom()
                //if (getNeighborPatch(WEST))
                //{
                //  getNeighborPatch(WEST)->mVObjp->dirtyGeom();
                //}
                //if (getNeighborPatch(SOUTH))
                //{
                //  getNeighborPatch(SOUTH)->mVObjp->dirtyGeom();
                //}
                LLSurfacePatch* neighbor = getNeighborPatch(WEST);
                if (neighbor && neighbor->mVObjp.notNull())
                {
                    neighbor->mVObjp->dirtyGeom();
                }
                neighbor = getNeighborPatch(SOUTH);
                if (neighbor && neighbor->mVObjp.notNull())
                {
                    neighbor->mVObjp->dirtyGeom();
                }
                // </FS:Ansariel>
            }
        }
        mVisInfo.mbIsVisible = true;
    }
    else
    {
        mVisInfo.mbIsVisible = false;
    }
}


const LLVector3d &LLSurfacePatch::getOriginGlobal() const
{
    return mOriginGlobal;
}

// <WolfViewer 2026-09-26> see llsurfacepatch.h getBlockOriginRegion
LLVector3d LLSurfacePatch::getBlockOriginGlobal() const
{
    return mSurfacep->getOriginGlobal() + LLVector3d(mBlockOriginRegion);
}

LLVector3 LLSurfacePatch::getOriginAgent() const
{
    return gAgent.getPosAgentFromGlobal(mOriginGlobal);
}

bool LLSurfacePatch::getVisible() const
{
    return mVisInfo.mbIsVisible;
}

U32 LLSurfacePatch::getRenderStride() const
{
    return mVisInfo.mRenderStride;
}

S32 LLSurfacePatch::getRenderLevel() const
{
    return mVisInfo.mRenderLevel;
}

void LLSurfacePatch::setHasReceivedData()
{
    mHasReceivedData = true;
}

bool LLSurfacePatch::getHasReceivedData() const
{
    return mHasReceivedData;
}

const LLVector3 &LLSurfacePatch::getCenterRegion() const
{
    return mCenterRegion;
}


void LLSurfacePatch::updateCompositionStats()
{
    LLViewerLayer *vlp = mSurfacep->getRegion()->getComposition();

    F32 x, y, width, height, mpg, min, mean, max;

    LLVector3 origin = getOriginAgent() - mSurfacep->getOriginAgent();
    mpg = mSurfacep->getMetersPerGrid();
    x = origin.mV[VX];
    y = origin.mV[VY];
    width = mpg*(mSurfacep->getGridsPerPatchEdge()+1);
    height = mpg*(mSurfacep->getGridsPerPatchEdge()+1);

    mean = 0.f;
    min = vlp->getValueScaled(x, y);
    max= min;
    U32 count = 0;
    F32 i, j;
    for (j = 0; j < height; j += mpg)
    {
        for (i = 0; i < width; i += mpg)
        {
            F32 comp = vlp->getValueScaled(x + i, y + j);
            mean += comp;
            min = llmin(min, comp);
            max = llmax(max, comp);
            count++;
        }
    }
    mean /= count;

    mMinComposition = min;
    mMeanComposition = mean;
    mMaxComposition = max;
}

F32 LLSurfacePatch::getMeanComposition() const
{
    return mMeanComposition;
}

F32 LLSurfacePatch::getMinComposition() const
{
    return mMinComposition;
}

F32 LLSurfacePatch::getMaxComposition() const
{
    return mMaxComposition;
}

void LLSurfacePatch::setNeighborPatch(const U32 direction, LLSurfacePatch *neighborp)
{
    mNeighborPatches[direction] = neighborp;
    mNormalsInvalid[direction] = true;
    if (direction < 4)
    {
        mNormalsInvalid[gDirAdjacent[direction][0]] = true;
        mNormalsInvalid[gDirAdjacent[direction][1]] = true;
    }
}

LLSurfacePatch *LLSurfacePatch::getNeighborPatch(const U32 direction) const
{
    return mNeighborPatches[direction];
}

// <WolfViewer 2026-09-23> See LLSurface::updatePatchVisibilities. killObject marks the object
// dead, and LLVOSurfacePatch::markDead calls clearVObj() on this patch.
void LLSurfacePatch::releaseVObj()
{
    // <WolfViewer 2026-09-26> Leave the block object; the last patch out kills it.
    LLPointer<LLVOSurfacePatch> blockp = mVObjp;
    mVObjp = NULL;
    if (blockp.notNull() && !blockp->isDead() && blockp->removePatch(this) == 0)
    {
        gObjectList.killObject(blockp);
    }
}
// </WolfViewer>

void LLSurfacePatch::clearVObj()
{
    mVObjp = NULL;
}
