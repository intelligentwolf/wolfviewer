/**
 * @file llvosurfacepatch.cpp
 * @brief Viewer-object derived "surface patch", which is a piece of terrain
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

#include "llvosurfacepatch.h"

#include "llagent.h"            // <WolfViewer 2026-09-26/> gAgent.getPosAgentFromGlobal (wolfRenderMatrix)
#include <algorithm>            // <WolfViewer 2026-09-26/> std::stable_sort (block order in getGeometry)
#include "lldrawpoolterrain.h"

#include "lldrawable.h"
#include "llface.h"
#include "llprimitive.h"
#include "llsky.h"
#include "llsurfacepatch.h"
#include "llsurface.h"
#include "llviewerobjectlist.h"
#include "llviewerregion.h"
#include "llvlcomposition.h"
#include "llvolume.h"
#include "llvovolume.h"
#include "pipeline.h"
#include "llspatialpartition.h"

F32 LLVOSurfacePatch::sLODFactor = 1.f;

// <WolfViewer 2026-09-26> A block object must lie inside ONE draw block: wolfRenderMatrix takes the
// draw-block origin of any member for the whole buffer. With the sim's 16-grid patches
// (llworld.cpp WORLD_PATCH_SIZE) on the 1 m grid, the object block (WOLF_BLOCK_PATCHES patches)
// has to divide the draw block evenly; both are anchored at the region origin. addPatch checks the
// run-time sizes as well.
static_assert(((S32)LLSurfacePatch::WOLF_TERRAIN_BLOCK_M % (LLVOSurfacePatch::WOLF_BLOCK_PATCHES * 16)) == 0,
              "a terrain block object must fit inside one 256 m draw block");
// ...and its worst case (every patch at stride 1: 256 + 2 x 33 = 322 vertices) must fit U16 indices.
static_assert(LLVOSurfacePatch::WOLF_BLOCK_PATCHES * LLVOSurfacePatch::WOLF_BLOCK_PATCHES * 322 <= 65535,
              "a terrain block object must fit U16 indices");

LLVOSurfacePatch::LLVOSurfacePatch(const LLUUID &id, const LLPCode pcode, LLViewerRegion *regionp)
    :   LLStaticViewerObject(id, LL_VO_SURFACE_PATCH, regionp),
        mDirtiedPatch(false),
        mPool(NULL),
        mBaseComp(0),
        mPatchp(NULL),
        mDirtyTexture(false),
        mDirtyTerrain(false),
        mLastNorthStride(0),
        mLastEastStride(0),
        mLastStride(0),
        mLastLength(0),
        mSurfacep(NULL),   // <WolfViewer 2026-09-26/> block members (setBlock)
        mBlockI(0),
        mBlockJ(0)
{
    // Terrain must draw during selection passes so it can block objects behind it.
    mbCanSelect = true;
    setScale(LLVector3(16.f, 16.f, 16.f)); // Hack for setting scale for bounding boxes/visibility.
}


LLVOSurfacePatch::~LLVOSurfacePatch()
{
    mPatchp = NULL;
}


void LLVOSurfacePatch::markDead()
{
    // <WolfViewer 2026-09-26> every member patch loses its object, and the surface forgets the block
    for (LLSurfacePatch* patchp : mPatches)
    {
        patchp->clearVObj();
    }
    mPatches.clear();
    mPatchLOD.clear();
    mPatchp = NULL;
    if (mSurfacep)
    {
        mSurfacep->forgetBlockObject(mBlockI, mBlockJ, this);
        mSurfacep = NULL;
    }
    // </WolfViewer>
    LLViewerObject::markDead();
}


bool LLVOSurfacePatch::isActive() const
{
    return false;
}


void LLVOSurfacePatch::setPixelAreaAndAngle(LLAgent &agent)
{
    mAppAngle = 50;
    mPixelArea = 500*500;
}


void LLVOSurfacePatch::updateTextures()
{
}


LLFacePool *LLVOSurfacePatch::getPool()
{
    mPool = (LLDrawPoolTerrain*) gPipeline.getPool(LLDrawPool::POOL_TERRAIN, mSurfacep->getSTexture());   // <WolfViewer 2026-09-26/> the block's surface

    return mPool;
}


LLDrawable *LLVOSurfacePatch::createDrawable(LLPipeline *pipeline)
{
    pipeline->allocDrawable(this);

    mDrawable->setRenderType(LLPipeline::RENDER_TYPE_TERRAIN);

    // <WolfViewer 2026-09-26> A block object is created before its first patch joins (setBlock,
    // then addPatch), so the base composition is worked out in updateGeometry as before, from
    // the patches it then has; nothing reads it in between.
    mBaseComp = 0;

    LLFacePool *poolp = getPool();

    mDrawable->addFace(poolp, NULL);

    return mDrawable;
}


void LLVOSurfacePatch::updateGL()
{
    // <WolfViewer 2026-09-26> Every member patch waiting on its texture update: each one marked
    // this block for a GL rebuild (LLSurfacePatch::updateTexture) and stays on the surface's
    // dirty list until its own mSTexUpdate clears.
    LL_PROFILE_ZONE_SCOPED;
    for (LLSurfacePatch* patchp : mPatches)
    {
        if (patchp->mSTexUpdate && patchp->isHeightsGenerated())
        {
            patchp->updateGL();
        }
    }
}

bool LLVOSurfacePatch::updateGeometry(LLDrawable *drawable)
{
    LL_PROFILE_ZONE_SCOPED;

    dirtySpatialGroup();

    // <WolfViewer 2026-09-26> Per member patch, exactly what this did for its one patch: the
    // base composition (from the first member, as it was from the patch) and the strides.
    mPatchLOD.clear();
    if (mPatches.empty())
    {
        mPatchp = NULL;
        mLastStride = 0;
        return true;
    }
    mPatchp = mPatches.front();
    // </WolfViewer>

    S32 min_comp, max_comp, range;
    min_comp = lltrunc(mPatchp->getMinComposition());
    max_comp = lltrunc(ceil(mPatchp->getMaxComposition()));
    range = (max_comp - min_comp);
    range++;
    S32 new_base_comp = lltrunc(mPatchp->getMinComposition());
    if (range > 3)
    {
        if ((mPatchp->getMinComposition() - min_comp) > (max_comp - mPatchp->getMaxComposition()))
        {
            // The top side runs over more
            new_base_comp++;
        }
        range = 3;
    }

    // Pick the two closest detail textures for this patch...
    // Then create the draw pool for it.
    // Actually, should get the average composition instead of the center.
    mBaseComp = new_base_comp;

    //////////////////////////
    //
    // Figure out the strides
    //
    //

    mPatchLOD.reserve(mPatches.size());   // <WolfViewer 2026-09-26/>
    for (LLSurfacePatch* patchp : mPatches)   // <WolfViewer 2026-09-26/> each member
    {
        U32 patch_width, render_stride, north_stride, east_stride, length;
        render_stride = patchp->getRenderStride();
        if (!render_stride)
        {
            // <WolfViewer 2026-09-26> Defensive only: setOriginGlobal starts every patch at a
            // stride of one patch edge, so this does not happen today; a 0 would divide by zero
            // below. Stride 0 is skipped by updateFaceSize/getTerrainGeometry.
            mPatchLOD.push_back({ patchp, 0, 0, 0 });
            continue;
        }
        patch_width = patchp->getSurface()->getGridsPerPatchEdge();

        length = patch_width / render_stride;

        if (patchp->getNeighborPatch(NORTH))
        {
            north_stride = patchp->getNeighborPatch(NORTH)->getRenderStride();
        }
        else
        {
            north_stride = render_stride;
        }

        if (patchp->getNeighborPatch(EAST))
        {
            east_stride = patchp->getNeighborPatch(EAST)->getRenderStride();
        }
        else
        {
            east_stride = render_stride;
        }

        mLastLength = length;
        mPatchLOD.push_back({ patchp, (S32)render_stride, (S32)north_stride, (S32)east_stride });   // <WolfViewer 2026-09-26/>
    }

    return true;
}

// <WolfViewer 2026-09-26> point the per-patch geometry code (mPatchp, mLast*Stride) at one member
void LLVOSurfacePatch::wolfSelectPatch(const WolfPatchLOD& lod)
{
    mPatchp = lod.mPatch;
    mLastStride = lod.mStride;
    mLastNorthStride = lod.mNorthStride;
    mLastEastStride = lod.mEastStride;
}

void LLVOSurfacePatch::updateFaceSize(S32 idx)
{
    LL_PROFILE_ZONE_SCOPED;
    if (idx != 0)
    {
        LL_WARNS() << "Terrain partition requested invalid face!!!" << LL_ENDL;
        return;
    }

    LLFace* facep = mDrawable->getFace(idx);
    if (facep)
    {
        S32 num_vertices = 0;
        S32 num_indices = 0;

        for (const WolfPatchLOD& lod : mPatchLOD)   // <WolfViewer 2026-09-26/> every member patch
        {
            wolfSelectPatch(lod);
            if (mLastStride)
            {
                getGeomSizesMain(mLastStride, num_vertices, num_indices);
                getGeomSizesNorth(mLastStride, mLastNorthStride, num_vertices, num_indices);
                getGeomSizesEast(mLastStride, mLastEastStride, num_vertices, num_indices);
            }
        }
        mPatchp = getPatch();   // <WolfViewer 2026-09-26/>

        facep->setSize(num_vertices, num_indices);
    }
}

bool LLVOSurfacePatch::updateLOD()
{
    return true;
}

void LLVOSurfacePatch::getTerrainGeometry(LLStrider<LLVector3> &verticesp,
                                              LLStrider<LLVector3> &normalsp,
                                              LLStrider<LLVector2> &texCoords0p,
                                              LLStrider<LLVector2> &texCoords1p,
                                              LLStrider<LLColor4U> &colorsp,
                                              LLStrider<U16> &indicesp)
{
    LLFace* facep = mDrawable->getFace(0);
    if (!facep)
    {
        return;
    }

    U32 index_offset = facep->getGeomIndex();

    // <WolfViewer 2026-09-26> every member patch in turn, with the strides updateFaceSize sized
    for (const WolfPatchLOD& lod : mPatchLOD)
    {
        wolfSelectPatch(lod);
        if (!mLastStride)
        {
            continue;
        }
        // </WolfViewer>
        updateMainGeometry(facep,
                        verticesp,
                        normalsp,
                        texCoords0p,
                        texCoords1p,
                        colorsp,
                        indicesp,
                        index_offset);
        updateNorthGeometry(facep,
                            verticesp,
                            normalsp,
                            texCoords0p,
                            texCoords1p,
                            colorsp,
                            indicesp,
                            index_offset);
        updateEastGeometry(facep,
                            verticesp,
                            normalsp,
                            texCoords0p,
                            texCoords1p,
                            colorsp,
                            indicesp,
                            index_offset);
    }   // <WolfViewer 2026-09-26/>
    // <WolfViewer 2026-09-26> The per-patch functions each set the face centre to their own
    // patch; the face is the whole block.
    mPatchp = getPatch();
    facep->mCenterAgent = getPositionAgent();
}

void LLVOSurfacePatch::updateMainGeometry(LLFace *facep,
                                        LLStrider<LLVector3> &verticesp,
                                        LLStrider<LLVector3> &normalsp,
                                        LLStrider<LLVector2> &texCoords0p,
                                        LLStrider<LLVector2> &texCoords1p,
                                        LLStrider<LLColor4U> &colorsp,
                                        LLStrider<U16> &indicesp,
                                        U32 &index_offset)
{
    S32 i, j, x, y;

    U32 patch_size, render_stride;
    S32 num_vertices, num_indices;
    U32 index;

    llassert(mLastStride > 0);

    render_stride = mLastStride;
    patch_size = mPatchp->getSurface()->getGridsPerPatchEdge();
    S32 vert_size = patch_size / render_stride;

    ///////////////////////////
    //
    // Render the main patch
    //
    //

    num_vertices = 0;
    num_indices = 0;
    // First, figure out how many vertices we need...
    getGeomSizesMain(render_stride, num_vertices, num_indices);

    if (num_vertices > 0)
    {
        facep->mCenterAgent = mPatchp->getPointAgent(8, 8);

        // Generate patch points first
        for (j = 0; j < vert_size; j++)
        {
            for (i = 0; i < vert_size; i++)
            {
                x = i * render_stride;
                y = j * render_stride;
                mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
                verticesp++;
                normalsp++;
                texCoords0p++;
                texCoords1p++;
            }
        }

        for (j = 0; j < (vert_size - 1); j++)
        {
            if (j % 2)
            {
                for (i = (vert_size - 1); i > 0; i--)
                {
                    index = (i - 1)+ j*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = i + (j+1)*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = (i - 1) + (j+1)*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = (i - 1) + j*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = i + j*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = i + (j+1)*vert_size;
                    *(indicesp++) = index_offset + index;
                }
            }
            else
            {
                for (i = 0; i < (vert_size - 1); i++)
                {
                    index = i + j*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = (i + 1) + (j+1)*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = i + (j+1)*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = i + j*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = (i + 1) + j*vert_size;
                    *(indicesp++) = index_offset + index;

                    index = (i + 1) + (j + 1)*vert_size;
                    *(indicesp++) = index_offset + index;
                }
            }
        }
    }
    index_offset += num_vertices;
}


void LLVOSurfacePatch::updateNorthGeometry(LLFace *facep,
                                        LLStrider<LLVector3> &verticesp,
                                        LLStrider<LLVector3> &normalsp,
                                        LLStrider<LLVector2> &texCoords0p,
                                        LLStrider<LLVector2> &texCoords1p,
                                        LLStrider<LLColor4U> &colorsp,
                                        LLStrider<U16> &indicesp,
                                        U32 &index_offset)
{
    S32 i, x, y;

    S32 num_vertices;

    U32 render_stride = mLastStride;
    S32 patch_size = mPatchp->getSurface()->getGridsPerPatchEdge();
    S32 length = patch_size / render_stride;
    S32 half_length = length / 2;
    U32 north_stride = mLastNorthStride;

    ///////////////////////////
    //
    // Render the north strip
    //
    //

    // Stride lengths are the same
    if (north_stride == render_stride)
    {
        num_vertices = 2 * length + 1;

        facep->mCenterAgent = (mPatchp->getPointAgent(8, 15) + mPatchp->getPointAgent(8, 16))*0.5f;

        // Main patch
        for (i = 0; i < length; i++)
        {
            x = i * render_stride;
            y = 16 - render_stride;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }

        // North patch
        for (i = 0; i <= length; i++)
        {
            x = i * render_stride;
            y = 16;
            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }


        for (i = 0; i < length; i++)
        {
            // Generate indices
            *(indicesp++) = index_offset + i;
            *(indicesp++) = index_offset + length + i + 1;
            *(indicesp++) = index_offset + length + i;

            if (i != length - 1)
            {
                *(indicesp++) = index_offset + i;
                *(indicesp++) = index_offset + i + 1;
                *(indicesp++) = index_offset + length + i + 1;
            }
        }
    }
    else if (north_stride > render_stride)
    {
        // North stride is longer (has less vertices)
        num_vertices = length + length/2 + 1;

        facep->mCenterAgent = (mPatchp->getPointAgent(7, 15) + mPatchp->getPointAgent(8, 16))*0.5f;

        // Iterate through this patch's points
        for (i = 0; i < length; i++)
        {
            x = i * render_stride;
            y = 16 - render_stride;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }

        // Iterate through the north patch's points
        for (i = 0; i <= length; i+=2)
        {
            x = i * render_stride;
            y = 16;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }


        for (i = 0; i < length; i++)
        {
            if (!(i % 2))
            {
                *(indicesp++) = index_offset + i;
                *(indicesp++) = index_offset + i + 1;
                *(indicesp++) = index_offset + length + (i/2);

                *(indicesp++) = index_offset + i + 1;
                *(indicesp++) = index_offset + length + (i/2) + 1;
                *(indicesp++) = index_offset + length + (i/2);
            }
            else if (i < (length - 1))
            {
                *(indicesp++) = index_offset + i;
                *(indicesp++) = index_offset + i + 1;
                *(indicesp++) = index_offset + length + (i/2) + 1;
            }
        }
    }
    else
    {
        // North stride is shorter (more vertices)
        length = patch_size / north_stride;
        half_length = length / 2;
        num_vertices = length + half_length + 1;

        facep->mCenterAgent = (mPatchp->getPointAgent(15, 7) + mPatchp->getPointAgent(16, 8))*0.5f;

        // Iterate through this patch's points
        for (i = 0; i < length; i+=2)
        {
            x = i * north_stride;
            y = 16 - render_stride;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }

        // Iterate through the north patch's points
        for (i = 0; i <= length; i++)
        {
            x = i * north_stride;
            y = 16;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }

        for (i = 0; i < length; i++)
        {
            if (!(i%2))
            {
                *(indicesp++) = index_offset + half_length + i;
                *(indicesp++) = index_offset + i/2;
                *(indicesp++) = index_offset + half_length + i + 1;
            }
            else if (i < (length - 2))
            {
                *(indicesp++) = index_offset + half_length + i;
                *(indicesp++) = index_offset + i/2;
                *(indicesp++) = index_offset + i/2 + 1;

                *(indicesp++) = index_offset + half_length + i;
                *(indicesp++) = index_offset + i/2 + 1;
                *(indicesp++) = index_offset + half_length + i + 1;
            }
            else
            {
                *(indicesp++) = index_offset + half_length + i;
                *(indicesp++) = index_offset + i/2;
                *(indicesp++) = index_offset + half_length + i + 1;
            }
        }
    }
    index_offset += num_vertices;
}

void LLVOSurfacePatch::updateEastGeometry(LLFace *facep,
                                          LLStrider<LLVector3> &verticesp,
                                          LLStrider<LLVector3> &normalsp,
                                          LLStrider<LLVector2> &texCoords0p,
                                          LLStrider<LLVector2> &texCoords1p,
                                          LLStrider<LLColor4U> &colorsp,
                                          LLStrider<U16> &indicesp,
                                          U32 &index_offset)
{
    S32 i, x, y;

    S32 num_vertices;

    U32 render_stride = mLastStride;
    S32 patch_size = mPatchp->getSurface()->getGridsPerPatchEdge();
    S32 length = patch_size / render_stride;
    S32 half_length = length / 2;

    U32 east_stride = mLastEastStride;

    // Stride lengths are the same
    if (east_stride == render_stride)
    {
        num_vertices = 2 * length + 1;

        facep->mCenterAgent = (mPatchp->getPointAgent(8, 15) + mPatchp->getPointAgent(8, 16))*0.5f;

        // Main patch
        for (i = 0; i < length; i++)
        {
            x = 16 - render_stride;
            y = i * render_stride;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }

        // East patch
        for (i = 0; i <= length; i++)
        {
            x = 16;
            y = i * render_stride;
            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }


        for (i = 0; i < length; i++)
        {
            // Generate indices
            *(indicesp++) = index_offset + i;
            *(indicesp++) = index_offset + length + i;
            *(indicesp++) = index_offset + length + i + 1;

            if (i != length - 1)
            {
                *(indicesp++) = index_offset + i;
                *(indicesp++) = index_offset + length + i + 1;
                *(indicesp++) = index_offset + i + 1;
            }
        }
    }
    else if (east_stride > render_stride)
    {
        // East stride is longer (has less vertices)
        num_vertices = length + half_length + 1;

        facep->mCenterAgent = (mPatchp->getPointAgent(7, 15) + mPatchp->getPointAgent(8, 16))*0.5f;

        // Iterate through this patch's points
        for (i = 0; i < length; i++)
        {
            x = 16 - render_stride;
            y = i * render_stride;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }
        // Iterate through the east patch's points
        for (i = 0; i <= length; i+=2)
        {
            x = 16;
            y = i * render_stride;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }

        for (i = 0; i < length; i++)
        {
            if (!(i % 2))
            {
                *(indicesp++) = index_offset + i;
                *(indicesp++) = index_offset + length + (i/2);
                *(indicesp++) = index_offset + i + 1;

                *(indicesp++) = index_offset + i + 1;
                *(indicesp++) = index_offset + length + (i/2);
                *(indicesp++) = index_offset + length + (i/2) + 1;
            }
            else if (i < (length - 1))
            {
                *(indicesp++) = index_offset + i;
                *(indicesp++) = index_offset + length + (i/2) + 1;
                *(indicesp++) = index_offset + i + 1;
            }
        }
    }
    else
    {
        // East stride is shorter (more vertices)
        length = patch_size / east_stride;
        half_length = length / 2;
        num_vertices = length + length/2 + 1;

        facep->mCenterAgent = (mPatchp->getPointAgent(15, 7) + mPatchp->getPointAgent(16, 8))*0.5f;

        // Iterate through this patch's points
        for (i = 0; i < length; i+=2)
        {
            x = 16 - render_stride;
            y = i * east_stride;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }
        // Iterate through the east patch's points
        for (i = 0; i <= length; i++)
        {
            x = 16;
            y = i * east_stride;

            mPatchp->eval(x, y, render_stride, verticesp.get(), normalsp.get(), texCoords0p.get(), texCoords1p.get());
                { const U8 ao = (U8)llclamp(ll_round(mPatchp->ambientOcclusion(x, y) * 255.f), 0, 255); *colorsp = LLColor4U(ao, ao, ao, 255); colorsp++; }   // <WolfViewer> heightmap AO
            verticesp++;
            normalsp++;
            texCoords0p++;
            texCoords1p++;
        }

        for (i = 0; i < length; i++)
        {
            if (!(i%2))
            {
                *(indicesp++) = index_offset + half_length + i;
                *(indicesp++) = index_offset + half_length + i + 1;
                *(indicesp++) = index_offset + i/2;
            }
            else if (i < (length - 2))
            {
                *(indicesp++) = index_offset + half_length + i;
                *(indicesp++) = index_offset + i/2 + 1;
                *(indicesp++) = index_offset + i/2;

                *(indicesp++) = index_offset + half_length + i;
                *(indicesp++) = index_offset + half_length + i + 1;
                *(indicesp++) = index_offset + i/2 + 1;
            }
            else
            {
                *(indicesp++) = index_offset + half_length + i;
                *(indicesp++) = index_offset + half_length + i + 1;
                *(indicesp++) = index_offset + i/2;
            }
        }
    }
    index_offset += num_vertices;
}

// <WolfViewer 2026-09-20> see llvosurfacepatch.h
const LLMatrix4* LLVOSurfacePatch::wolfRenderMatrix()
{
    // <WolfViewer 2026-09-26> T(block origin agent): the vertices are block-local (LLSurfacePatch::eval).
    // Any member will do: every patch of a block object lies in the same 256 m draw block.
    const LLSurfacePatch* patchp = getPatch();
    mWolfRenderMatrix.setTranslation(patchp ? gAgent.getPosAgentFromGlobal(patchp->getBlockOriginGlobal()) : LLVector3::zero);
    return &mWolfRenderMatrix;
}

// <WolfViewer 2026-09-26> see WOLF_BLOCK_PATCHES in llvosurfacepatch.h
void LLVOSurfacePatch::setBlock(LLSurface* surfacep, S32 block_i, S32 block_j)
{
    mSurfacep = surfacep;
    mBlockI = block_i;
    mBlockJ = block_j;
    dirtyPatch();   // position and size of the block, before the pipeline places the object
}

void LLVOSurfacePatch::addPatch(LLSurfacePatch* patchp)
{
    if (!patchp || std::find(mPatches.begin(), mPatches.end(), patchp) != mPatches.end())
    {
        return;
    }
    if (!mPatches.empty() && mPatches.front()->getBlockOriginRegion() != patchp->getBlockOriginRegion())
    {
        // Only possible if the grid or patch size ever changed (see the static_assert above): the
        // one matrix would misplace this patch, so say so rather than draw it in the wrong place.
        LL_WARNS_ONCE("Terrain") << "terrain patch " << patchp->getPatchX() << "," << patchp->getPatchY()
                                 << " is not in the draw block of its block object; not drawn" << LL_ENDL;
        return;
    }
    mPatches.push_back(patchp);
    // Row, then column: the order the patches are laid out in the block's buffer.
    std::sort(mPatches.begin(), mPatches.end(), [](const LLSurfacePatch* a, const LLSurfacePatch* b)
    {
        return a->getPatchY() != b->getPatchY() ? a->getPatchY() < b->getPatchY() : a->getPatchX() < b->getPatchX();
    });
    dirtyPatch();
}

size_t LLVOSurfacePatch::removePatch(LLSurfacePatch* patchp)
{
    mPatches.erase(std::remove(mPatches.begin(), mPatches.end(), patchp), mPatches.end());
    // Out of the stride snapshot too, so a rebuild before the next updateGeometry cannot draw it.
    mPatchLOD.erase(std::remove_if(mPatchLOD.begin(), mPatchLOD.end(),
                                   [patchp](const WolfPatchLOD& lod) { return lod.mPatch == patchp; }),
                    mPatchLOD.end());
    if (mPatchp == patchp)
    {
        mPatchp = getPatch();
    }
    if (!mPatches.empty())
    {
        dirtyPatch();
    }
    return mPatches.size();
}

void LLVOSurfacePatch::detachSurface()
{
    for (LLSurfacePatch* patchp : mPatches)
    {
        patchp->clearVObj();
    }
    mPatches.clear();
    mPatchLOD.clear();
    mPatchp = NULL;
    mSurfacep = NULL;
}

void LLVOSurfacePatch::dirtyPatch()
{
    mDirtiedPatch = true;
    dirtyGeom();
    mDirtyTerrain = true;
    if (!mSurfacep)
    {
        return;
    }
    // The block's square in the region, and the height range of the patches it holds (a patch
    // placed itself at its centre with its own min..max z the same way).
    const F32 patch_m = mSurfacep->getGridsPerPatchEdge() * mSurfacep->getMetersPerGrid();
    const F32 block_m = patch_m * (F32)WOLF_BLOCK_PATCHES;
    F32 min_z = 0.f, max_z = 0.f;
    bool first = true;
    for (const LLSurfacePatch* patchp : mPatches)
    {
        min_z = first ? patchp->getMinZ() : llmin(min_z, patchp->getMinZ());
        max_z = first ? patchp->getMaxZ() : llmax(max_z, patchp->getMaxZ());
        first = false;
    }
    setPositionRegion(LLVector3(((F32)mBlockI + 0.5f) * block_m, ((F32)mBlockJ + 0.5f) * block_m, 0.5f * (min_z + max_z)));
    setScale(LLVector3(block_m, block_m, max_z - min_z));
}
// </WolfViewer>

void LLVOSurfacePatch::dirtyGeom()
{
    if (mDrawable)
    {
        gPipeline.markRebuild(mDrawable, LLDrawable::REBUILD_ALL);
        LLFace* facep = mDrawable->getFace(0);
        if (facep)
        {
            facep->setVertexBuffer(NULL);
        }
        mDrawable->movePartition();
    }
}

void LLVOSurfacePatch::getGeomSizesMain(const S32 stride, S32 &num_vertices, S32 &num_indices)
{
    S32 patch_size = mPatchp->getSurface()->getGridsPerPatchEdge();

    // First, figure out how many vertices we need...
    S32 vert_size = patch_size / stride;
    if (vert_size >= 2)
    {
        num_vertices += vert_size * vert_size;
        num_indices += 6 * (vert_size - 1)*(vert_size - 1);
    }
}

void LLVOSurfacePatch::getGeomSizesNorth(const S32 stride, const S32 north_stride,
                                         S32 &num_vertices, S32 &num_indices)
{
    S32 patch_size = mPatchp->getSurface()->getGridsPerPatchEdge();
    S32 length = patch_size / stride;
    // Stride lengths are the same
    if (north_stride == stride)
    {
        num_vertices += 2 * length + 1;
        num_indices += length * 6 - 3;
    }
    else if (north_stride > stride)
    {
        // North stride is longer (has less vertices)
        num_vertices += length + (length/2) + 1;
        num_indices += (length/2)*9 - 3;
    }
    else
    {
        // North stride is shorter (more vertices)
        length = patch_size / north_stride;
        num_vertices += length + (length/2) + 1;
        num_indices += 9*(length/2) - 3;
    }
}

void LLVOSurfacePatch::getGeomSizesEast(const S32 stride, const S32 east_stride,
                                        S32 &num_vertices, S32 &num_indices)
{
    S32 patch_size = mPatchp->getSurface()->getGridsPerPatchEdge();
    S32 length = patch_size / stride;
    // Stride lengths are the same
    if (east_stride == stride)
    {
        num_vertices += 2 * length + 1;
        num_indices += length * 6 - 3;
    }
    else if (east_stride > stride)
    {
        // East stride is longer (has less vertices)
        num_vertices += length + (length/2) + 1;
        num_indices += (length/2)*9 - 3;
    }
    else
    {
        // East stride is shorter (more vertices)
        length = patch_size / east_stride;
        num_vertices += length + (length/2) + 1;
        num_indices += 9*(length/2) - 3;
    }
}

bool LLVOSurfacePatch::lineSegmentIntersect(const LLVector4a& start, const LLVector4a& end, S32 face, bool pick_transparent, bool pick_rigged, bool pick_unselectable, S32 *face_hitp,
                                      LLVector4a* intersection,LLVector2* tex_coord, LLVector4a* normal, LLVector4a* tangent)

{

    if (!lineSegmentBoundingBox(start, end))
    {
        return false;
    }

    LLVector4a da;
    da.setSub(end, start);
    LLVector3 delta(da.getF32ptr());

    LLVector3 pdelta = delta;
    pdelta.mV[2] = 0;

    F32 plength = pdelta.length();

    F32 tdelta = 1.f/plength;

    LLVector3 v_start(start.getF32ptr());

    // [WOLF SKY LEVELS 2026-11-05] this object's own surface: the ground, or a sky level (wolfterrainlevels.h) - a pick on a
    // sky level must measure that level's heights and normals, not the ground's under it
    auto wolfSurface = [this]() -> const LLSurface& { return mSurfacep ? *mSurfacep : mRegionp->getLand(); };
    auto wolfHeight = [&](const LLVector3& p) -> F32 { return mSurfacep ? mSurfacep->resolveHeightRegion(p) : mRegionp->getLandHeightRegion(p); };

    LLVector3 origin = v_start - mRegionp->getOriginAgent();

    if (wolfHeight(origin) > origin.mV[2])
    {
        //origin is under ground, treat as no intersection
        return false;
    }

    //step one meter at a time until intersection point found

    //VECTORIZE THIS
    const LLVector4a* exta = mDrawable->getSpatialExtents();

    LLVector3 ext[2];
    ext[0].set(exta[0].getF32ptr());
    ext[1].set(exta[1].getF32ptr());

    F32 rad = (delta*tdelta).magVecSquared();

    F32 t = 0.f;
    while ( t <= 1.f)
    {
        LLVector3 sample = origin + delta*t;

        if (AABBSphereIntersectR2(ext[0], ext[1], sample+mRegionp->getOriginAgent(), rad))
        {
            F32 height = wolfHeight(sample);
            if (height > sample.mV[2])
            { //ray went below ground, positive intersection
                //quick and dirty binary search to get impact point
                tdelta = -tdelta*0.5f;
                F32 err_dist = 0.001f;
                F32 dist = fabsf(sample.mV[2] - height);

                while (dist > err_dist && tdelta*tdelta > 0.0f)
                {
                    t += tdelta;
                    sample = origin+delta*t;
                    height = wolfHeight(sample);
                    if ((tdelta < 0 && height < sample.mV[2]) ||
                        (height > sample.mV[2] && tdelta > 0))
                    { //jumped over intersection point, go back
                        tdelta = -tdelta;
                    }
                    tdelta *= 0.5f;
                    dist = fabsf(sample.mV[2] - height);
                }

                if (intersection)
                {
                    F32 height = wolfHeight(sample);
                    if (fabsf(sample.mV[2]-height) < delta.length()*tdelta)
                    {
                        sample.mV[2] = wolfHeight(sample);
                    }
                    intersection->load3((sample + mRegionp->getOriginAgent()).mV);
                }

                if (normal)
                {
                    normal->load3((wolfSurface().resolveNormalGlobal(mRegionp->getPosGlobalFromRegion(sample))).mV);
                }

                return true;
            }
        }

        t += tdelta;
        if (t > 1 && t < 1.f+tdelta*0.99f)
        { //make sure end point is checked (saves vertical lines coming up negative)
            t = 1.f;
        }
    }


    return false;
}

void LLVOSurfacePatch::updateSpatialExtents(LLVector4a& newMin, LLVector4a &newMax)
{
    LLVector3 posAgent = getPositionAgent();
    LLVector3 scale = getScale();
    //make z-axis scale at least 1 to avoid shadow artifacts on totally flat land
    scale.mV[VZ] = llmax(scale.mV[VZ], 1.f);
    newMin.load3( (posAgent-scale*0.5f).mV); // Changing to 2.f makes the culling a -little- better, but still wrong
    newMax.load3( (posAgent+scale*0.5f).mV);
    LLVector4a pos;
    pos.setAdd(newMin,newMax);
    pos.mul(0.5f);
    mDrawable->setPositionGroup(pos);
}

U32 LLVOSurfacePatch::getPartitionType() const
{
    return LLViewerRegion::PARTITION_TERRAIN;
}

LLTerrainPartition::LLTerrainPartition(LLViewerRegion* regionp)
: LLSpatialPartition(LLDrawPoolTerrain::VERTEX_DATA_MASK, false, regionp)
{
    mOcclusionEnabled = false;
    mInfiniteFarClip = true;
    mDrawableType = LLPipeline::RENDER_TYPE_TERRAIN;
    mPartitionType = LLViewerRegion::PARTITION_TERRAIN;
}

// Do not add vertices; honor strict vertex count specified by strider_vertex_count
void gen_terrain_tangents(U32                    strider_vertex_count,
                          U32                    strider_index_count,
                          LLStrider<LLVector3>  &verticesp,
                          LLStrider<LLVector3>  &normalsp,
                          LLStrider<LLVector4a> &tangentsp,
                          LLStrider<U16>        &indicesp,
                          F32 region_width)
{
    LL_PROFILE_ZONE_SCOPED;

    LLVector4a            *vertices = new LLVector4a[strider_vertex_count];
    LLVector4a            *normals  = new LLVector4a[strider_vertex_count];
    LLVector4a            *tangents = new LLVector4a[strider_vertex_count];
    std::vector<LLVector2> texcoords(strider_vertex_count);
    std::vector<U16>       indices(strider_index_count);

    for (U32 v = 0; v < strider_vertex_count; ++v)
    {
        F32 *vert    = verticesp[v].mV;
        vertices[v]  = LLVector4a(vert[0], vert[1], vert[2], 1.f);
        F32 *n       = normalsp[v].mV;
        normals[v]   = LLVector4a(n[0], n[1], n[2], 1.f);
        tangents[v]  = tangentsp[v];

        // Calculate texcoords on-the-fly using the terrain positions
        texcoords[v].mV[VX] = verticesp[v].mV[VX] / region_width;
        texcoords[v].mV[VY] = verticesp[v].mV[VY] / region_width;
    }
    for (U32 i = 0; i < strider_index_count; ++i)
    {
        indices[i] = indicesp[i];
    }

    LLCalculateTangentArray(strider_vertex_count, vertices, normals, texcoords.data(), strider_index_count / 3, indices.data(), tangents);

    for (U32 v = 0; v < strider_vertex_count; ++v)
    {
        tangentsp[v] = tangents[v];
    }

    delete[] vertices;
    delete[] normals;
    delete[] tangents;
}

// <WolfViewer 2026-09-26> Each terrain block object gets a vertex buffer of its own instead of
// sharing its spatial group's. A group's buffer is the sum of every face in it, with U16 indices
// and nothing bounding the sum but the octree's node capacity (gOctreeMaxCapacity, which a node
// can exceed): 128 patch objects could never pass 65,535 vertices, 128 block objects could. A
// block object is at most 64 x 322 = 20,608. And only a block whose buffer is gone is rebuilt -
// dirtyGeom and LLPipeline::resetVertexBuffers clear the face's buffer - not every block in the
// group, as the shared buffer forced.
void LLTerrainPartition::rebuildGeom(LLSpatialGroup* group)
{
    if (group->isDead() || !group->hasState(LLSpatialGroup::GEOM_DIRTY))
    {
        return;
    }

    if (group->changeLOD())
    {
        group->mLastUpdateDistance = group->mDistance;
        group->mLastUpdateViewAngle = group->mViewAngle;
    }

    LL_PROFILE_ZONE_SCOPED_CATEGORY_SPATIAL;

    group->clearDrawMap();
    group->mVertexBuffer = NULL;   // unused: the faces carry their own
    group->mBufferMap.clear();

    getGeometry(group);

    group->mLastUpdateTime = gFrameTimeSeconds;
    group->clearState(LLSpatialGroup::GEOM_DIRTY);
}

void LLTerrainPartition::getGeometry(LLSpatialGroup* group)
{
    LL_PROFILE_ZONE_SCOPED;

    for (LLSpatialGroup::element_iter drawable_iter = group->getDataBegin(); drawable_iter != group->getDataEnd(); ++drawable_iter)
    {
        LLDrawable* drawablep = (LLDrawable*)(*drawable_iter)->getDrawable();
        if (!drawablep || drawablep->isDead() || drawablep->getNumFaces() < 1)
        {
            continue;
        }
        LLFace* facep = drawablep->getFace(0);
        if (!facep || facep->getVertexBuffer())
        {
            continue;   // built, and not dirtied since
        }
        LLVOSurfacePatch* objectp = (LLVOSurfacePatch*)facep->getViewerObject();
        if (!objectp)
        {
            continue;
        }

        drawablep->updateFaceSize(0);
        const U32 vertex_count = facep->getGeomCount();
        const U32 index_count = facep->getIndicesCount();
        if (vertex_count == 0 || index_count == 0)
        {
            continue;
        }
        if (vertex_count > 65535)
        {
            // U16 indices would wrap (static_assert above rules it out for today's sizes)
            LL_WARNS_ONCE("Terrain") << "terrain block needs " << vertex_count << " vertices, over the U16 limit; not drawn" << LL_ENDL;
            continue;
        }

        LLPointer<LLVertexBuffer> buffer = new LLVertexBuffer(mVertexDataMask);
        if (!buffer->allocateBuffer(vertex_count, index_count))
        {
            LL_WARNS() << "Failed to allocate Vertex Buffer for a terrain block: "
                       << vertex_count << " vertices and " << index_count << " indices" << LL_ENDL;
            continue;
        }
        facep->setIndicesIndex(0);
        facep->setGeomIndex(0);
        facep->setVertexBuffer(buffer);
        group->mBuilt = 1.f;   // as the base rebuildGeom: only when geometry was built

        //get vertex buffer striders
        LLStrider<LLVector3> vertices_start;
        LLStrider<LLVector3> normals_start;
        LLStrider<LLVector4a> tangents_start;
        LLStrider<LLVector2> texcoords0_start; // ownership overlay
        LLStrider<LLVector2> texcoords2_start;
        LLStrider<LLColor4U> colors_start;   // <WolfViewer> heightmap AO
        LLStrider<U16> indices_start;

        llassert_always(buffer->getVertexStrider(vertices_start));
        llassert_always(buffer->getNormalStrider(normals_start));
        llassert_always(buffer->getTangentStrider(tangents_start));
        llassert_always(buffer->getTexCoord0Strider(texcoords0_start));
        llassert_always(buffer->getTexCoord1Strider(texcoords2_start));
        llassert_always(buffer->getColorStrider(colors_start));   // <WolfViewer>
        llassert_always(buffer->getIndexStrider(indices_start));

        {
            LLStrider<LLVector3> vertices = vertices_start;
            LLStrider<LLVector3> normals = normals_start;
            LLStrider<LLVector2> texcoords0 = texcoords0_start;
            LLStrider<LLVector2> texcoords2 = texcoords2_start;
            LLStrider<LLColor4U> colors = colors_start;   // <WolfViewer>
            LLStrider<U16> indices = indices_start;

            objectp->getTerrainGeometry(vertices, normals, texcoords0, texcoords2, colors, indices);
        }

        const bool has_tangents = tangents_start.get() != nullptr;
        if (has_tangents) // <FS:Beq/> FIRE-34672 OPENSIM bugsplat crash (vertex_count > 0 above)
        {
            LLStrider<LLVector3> vertices = vertices_start;
            LLStrider<LLVector3> normals = normals_start;
            LLStrider<LLVector4a> tangents = tangents_start;
            LLStrider<U16> indices = indices_start;

            const F32 region_width = objectp->getRegion() ? objectp->getRegion()->getWidth() : 256.f;
            gen_terrain_tangents(vertex_count, index_count, vertices, normals, tangents, indices, region_width);
        }
    }
}
// </WolfViewer>
