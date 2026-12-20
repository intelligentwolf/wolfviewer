/**
 * @file lldrawpoolterrain.cpp
 * @brief LLDrawPoolTerrain class implementation
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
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

#include "lldrawpoolterrain.h"
#include "wolffloatertunnels.h"   // <WolfViewer 2026-10-21/> WolfTunnels::bindTerrain

#include <algorithm>   // <WolfViewer 2026-09-26/> std::is_sorted / std::stable_sort (block order)

#include "llfasttimer.h"

#include "llagent.h"
#include "llviewercontrol.h"
#include "lldrawable.h"
#include "llface.h"
#include "llsky.h"
#include "llsurface.h"
#include "llsurfacepatch.h"
#include "llviewerregion.h"
#include "llvlcomposition.h"
#include "llviewerparcelmgr.h"      // for gRenderParcelOwnership
#include "llviewerparceloverlay.h"
#include "llvosurfacepatch.h"
#include "llviewercamera.h"
#include "llviewertexturelist.h" // To get alpha gradients
#include "llworld.h"
#include "pipeline.h"
#include "llviewershadermgr.h"
#include "llrender.h"
#include "vk/wolfvkstate.h"
#include "llenvironment.h"
#include "llsettingsvo.h"

const F32 DETAIL_SCALE = 1.f/16.f;
int DebugDetailMap = 0;

S32 LLDrawPoolTerrain::sPBRDetailMode = 0;
F32 LLDrawPoolTerrain::sDetailScale = DETAIL_SCALE;
F32 LLDrawPoolTerrain::sPBRDetailScale = DETAIL_SCALE;
static LLGLSLShader* sShader = NULL;

// <WolfViewer 2026-09-06> Sunlight caustics on the sea bed from the spectral ocean
// (wolfoceanfft.cpp): the chop cascade's slope texture, the sun, the water fog and level.
// Source: wolfstorm/js/world/terrain/terrain_manager.js _pushCausticUniforms().
#include "llenvironment.h"
#include "wolfoceanfft.h"
#include "wolfterrainpaint.h"   // [TERRAIN PAINT 2026-09-10]
#include "wolfterrainlayers.h"  // [WOLF TERRAIN TEXTURES 2026-10-16]
#include "wolfgrid.h"           // [WOLF GRID GATE 2026-10-17/] caustics on Wolf only
#include "wolfweather.h"   // <WolfViewer 2026-09-18/> snow cover on the terrain
#include "wolfsnowtracks.h"
extern bool gCubeSnapshot;   // Source: lldrawpoolwater.cpp:56 — the same extern the water pool uses
static void wolf_bind_caustics(LLGLSLShader* shader, LLViewerRegion* regionp)
{
    static LLCachedControl<bool> caustics_on(gSavedSettings, "WolfViewerWaterCaustics", true);
    static LLStaticHashedString s_on("wolf_caustic_on");
    static LLStaticHashedString s_sun("wolf_caustic_sun");
    static LLStaticHashedString s_strength("wolf_caustic_strength");
    static LLStaticHashedString s_fog("wolf_caustic_fog");
    static LLStaticHashedString s_tile("wolf_caustic_tile");
    static LLStaticHashedString s_level("wolf_water_level");
    static LLStaticHashedString s_origin("wolf_caustic_origin");
    WolfOceanFFT& fft = WolfOceanFFT::instance();
    LLRenderTarget* t0 = fft.finalTarget(0);
    LLRenderTarget* t1 = fft.finalTarget(1);
    LLEnvironment& env = LLEnvironment::instance();
    LLSettingsWater::ptr_t pwater = env.getCurrentWater();
    F32 strength = 0.f;
    LLVector3 light = env.getLightDirection();
    light.normalize();
    // [WOLF GRID GATE 2026-10-17] the caustics come from the Wolf sea's FFT cascades (lldrawpoolwater.cpp): Wolf only
    // [WOLF VISITOR SEES 2026-10-18/] the region underfoot decides (WolfGrid::showsWolfRegion): visitors on a Wolf region too
    // [BASIC WOLF SEA 2026-10-19/] the cascades now run on every OpenSim grid (wolfgrid.h showsBasicWolfSea), so their caustics do too
    if (caustics_on && t0 && t1 && pwater && env.getIsSunUp() && !gCubeSnapshot && WolfGrid::showsBasicWolfSea())
    {
        // Sunlight only; the same dawn ramp the water uses.
        strength = llclamp((light.mV[VZ] - 0.02f) / 0.23f, 0.f, 1.f) * 0.9f;
    }
    if (strength <= 0.f)
    {
        shader->uniform1f(s_on, 0.f);
        return;
    }
    shader->bindTexture(LLShaderMgr::WOLF_CAUSTIC_TEX0, t0, false, LLTexUnit::TFO_TRILINEAR, 1);
    shader->bindTexture(LLShaderMgr::WOLF_CAUSTIC_TEX1, t1, false, LLTexUnit::TFO_TRILINEAR, 1);
    const LLVector3 origin = regionp->getOriginAgent();
    shader->uniform1f(s_on, 1.f);
    shader->uniform3f(s_sun, light.mV[VX], light.mV[VY], llmax(light.mV[VZ], 0.05f));
    shader->uniform1f(s_strength, strength);
    shader->uniform1f(s_fog, llmax(0.05f, pwater->getWaterFogDensity()));
    shader->uniform2f(s_tile, fft.getTile(0), fft.getTile(1));
    shader->uniform1f(s_level, regionp->getWaterHeight());
    shader->uniform2f(s_origin, origin.mV[VX], origin.mV[VY]);
}
// </WolfViewer>
static LLTrace::BlockTimerStatHandle FTM_SHADOW_TERRAIN("Terrain Shadow");


LLDrawPoolTerrain::LLDrawPoolTerrain(LLViewerTexture *texturep) :
    LLFacePool(POOL_TERRAIN),
    mTexturep(texturep)
{
    // Hack!

    // <FS:PP> Attempt to speed up things a little
    // sDetailScale = 1.f/gSavedSettings.getF32("RenderTerrainScale");
    // sPBRDetailScale = 1.f/gSavedSettings.getF32("RenderTerrainPBRScale");
    // sPBRDetailMode = gSavedSettings.getS32("RenderTerrainPBRDetail");
    static LLCachedControl<F32> RenderTerrainScale(gSavedSettings, "RenderTerrainScale");
    static LLCachedControl<F32> RenderTerrainPBRScale(gSavedSettings, "RenderTerrainPBRScale");
    static LLCachedControl<S32> RenderTerrainPBRDetail(gSavedSettings, "RenderTerrainPBRDetail");
    sDetailScale = 1.f/RenderTerrainScale;
    sPBRDetailScale = 1.f/RenderTerrainPBRScale;
    // <WolfViewer 2026-09-12> must match the level the shader was compiled at
    sPBRDetailMode = clamp_terrain_detail_to_texture_units(RenderTerrainPBRDetail());
    // </FS:PP>
    mAlphaRampImagep = LLViewerTextureManager::getFetchedTexture(IMG_ALPHA_GRAD);


    //gGL.getTexUnit(0)->bind(mAlphaRampImagep.get());
    mAlphaRampImagep->setAddressMode(LLTexUnit::TAM_CLAMP);

    m2DAlphaRampImagep = LLViewerTextureManager::getFetchedTexture(IMG_ALPHA_GRAD_2D);

    //gGL.getTexUnit(0)->bind(m2DAlphaRampImagep.get());
    m2DAlphaRampImagep->setAddressMode(LLTexUnit::TAM_CLAMP);

    mTexturep->setBoostLevel(LLGLTexture::BOOST_TERRAIN);

    //gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
}

LLDrawPoolTerrain::~LLDrawPoolTerrain()
{
    llassert( gPipeline.findPool( getType(), getTexture() ) == NULL );
}

U32 LLDrawPoolTerrain::getVertexDataMask()
{
    if (LLPipeline::sShadowRender)
    {
        return LLVertexBuffer::MAP_VERTEX;
    }
    else if (LLGLSLShader::sCurBoundShaderPtr)
    {
        return VERTEX_DATA_MASK & ~(LLVertexBuffer::MAP_TEXCOORD2 | LLVertexBuffer::MAP_TEXCOORD3);
    }
    else
    {
        return VERTEX_DATA_MASK;
    }
}

void LLDrawPoolTerrain::prerender()
{
    static LLCachedControl<S32> render_terrain_pbr_detail(gSavedSettings, "RenderTerrainPBRDetail");
    // <WolfViewer 2026-09-12> must match the level the shader was compiled at
    sPBRDetailMode = clamp_terrain_detail_to_texture_units(render_terrain_pbr_detail);
    WolfSnowTracks::instance().update(gFrameIntervalSeconds);
}

void LLDrawPoolTerrain::boostTerrainDetailTextures()
{
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
    compp->boost();
}

void LLDrawPoolTerrain::beginDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_TERRAIN);
    LLFacePool::beginRenderPass(pass);
}

void LLDrawPoolTerrain::endDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_TERRAIN);
    LLFacePool::endRenderPass(pass);
    sShader->unbind();
}

void LLDrawPoolTerrain::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_TERRAIN);
    if (mDrawFace.empty())
    {
        return;
    }

    boostTerrainDetailTextures();

    {
        // <WolfViewer 2026-09-20> Pick the prim. A road, a floor or a slab laid exactly on the
        // ground z-fights the terrain and flickers as the camera moves (Paul, Galway on Wolf
        // Nation: "flickering can also be when ... the prim is too close to the terrain ... we
        // should just pick one"). The terrain is the background: pushed one depth unit deeper
        // (slope-scaled) it always loses a tie, and nothing else changes. The parcel-owner
        // overlay below already uses the opposite offset to sit ON the terrain. WolfStorm
        // terrain_manager.js polygonOffset same.
        // Terrain is the background behind coplanar prim roads/slabs: a tiny constant + minimal
        // slope bias (~5mm + 2 ULP) resolves coplanar z-fighting while staying well inside the
        // shadow receiver normal offset (50mm). Using factor 1.0 pushed grazing terrain depth
        // 0.3–1.5m behind the unbiased terrain shadow map, causing whole 4m/8m quads to self-shadow.
        LLGLEnable polyOffset(GL_POLYGON_OFFSET_FILL);
        WolfVkState::polygonOffset(0.02f, 2.0f);
        renderFullShader();
        WolfVkState::polygonOffset(0.f, 0.f);
    }

    // Special-case for land ownership feedback
    // <FS:Ansariel> Use faster LLCachedControls for frequently visited locations
    //if (gSavedSettings.getBOOL("ShowParcelOwners"))
    static LLCachedControl<bool> showParcelOwners(gSavedSettings, "ShowParcelOwners");
    if (showParcelOwners)
    // </FS:Ansariel>
    {
        hilightParcelOwners();
    }

}

void LLDrawPoolTerrain::beginShadowPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_SHADOW_TERRAIN);
    LLFacePool::beginRenderPass(pass);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gDeferredShadowProgram.bind();

    LLEnvironment& environment = LLEnvironment::instance();
    gDeferredShadowProgram.uniform1i(LLShaderMgr::SUN_UP_FACTOR, environment.getIsSunUp() ? 1 : 0);
}

void LLDrawPoolTerrain::endShadowPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_SHADOW_TERRAIN);
    LLFacePool::endRenderPass(pass);
    gDeferredShadowProgram.unbind();
}

void LLDrawPoolTerrain::renderShadow(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_SHADOW_TERRAIN);
    if (mDrawFace.empty())
    {
        return;
    }
    //LLGLEnable offset(GL_POLYGON_OFFSET);
    //glCullFace(GL_FRONT);
    drawLoop();
    //glCullFace(GL_BACK);
}


// <WolfViewer 2026-09-20> One translation per PATCH instead of per region: the vertices are
// patch-local (LLSurfacePatch::eval) and the matrix is T(patch origin agent), so nothing large
// reaches the float32 modelview on a 51,200 m region. The bound terrain shader also gets the
// patch origin in the region frame (terrain_patch_origin) to rebuild region coordinates for
// texturing, paint and caustics; a shader without that uniform (shadow pass) ignores it.
//
// <WolfViewer 2026-09-26> ...per 256 m BLOCK now (LLSurfacePatch::getBlockOriginRegion). Per
// patch, every visible patch reloaded the modelview, re-synced the matrices and set the uniform
// in every pass, and on Ireland (460,800 m, 4,096 m draw distance) the patches the sim streams
// in kept arriving: 947 -> 5,210 visible in 90 s, 98 -> 44 fps standing still over open sea,
// with the matrix work the largest share of the main thread (perf). The faces are kept sorted
// by block and the matrix and uniform change only when the block does — up to 256 patches per
// switch. The draw calls themselves are one per patch, as stock.
namespace
{
    struct WolfBlockState
    {
        const LLSurface* mSurface = nullptr;
        LLVector3        mBlock;
        bool             mValid = false;
    };

    LLSurfacePatch* wolfFacePatch(LLFace* facep)
    {
        LLDrawable* drawablep = facep ? facep->getDrawable() : nullptr;
        LLViewerObject* objectp = drawablep ? drawablep->getVObj().get() : nullptr;
        return objectp ? ((LLVOSurfacePatch*)objectp)->getPatch() : nullptr;
    }

    // Surface, then draw-block row, then column: the faces of one 256 m draw block follow each
    // other, so they share the matrix. Keys are computed once per face per sort, not per compare.
    struct WolfFaceKey
    {
        const LLSurface* mSurface;
        F32              mBlockY, mBlockX;
        LLFace*          mFace;
        bool operator<(const WolfFaceKey& o) const
        {
            if (mSurface != o.mSurface) return mSurface < o.mSurface;
            if (mBlockY != o.mBlockY) return mBlockY < o.mBlockY;
            return mBlockX < o.mBlockX;
        }
    };

    // Reorders the pool's own face list in place (every terrain pass draws through here). Nothing
    // else depends on its order, and once sorted it stays sorted until faces come or go.
    void wolfSortFacesByBlock(std::vector<LLFace*>& faces)
    {
        static std::vector<WolfFaceKey> keys;   // main thread only (draw pools)
        keys.clear();
        keys.reserve(faces.size());
        for (LLFace* facep : faces)
        {
            const LLSurfacePatch* patchp = wolfFacePatch(facep);
            const LLVector3 block = patchp ? patchp->getBlockOriginRegion() : LLVector3::zero;
            keys.push_back({ patchp ? patchp->getSurface() : nullptr, block.mV[VY], block.mV[VX], facep });
        }
        if (std::is_sorted(keys.begin(), keys.end()))
        {
            return;
        }
        std::stable_sort(keys.begin(), keys.end());
        for (size_t n = 0; n < keys.size(); ++n)
        {
            faces[n] = keys[n].mFace;
        }
    }

    void wolfApplyBlockMatrix(LLFace* facep, WolfBlockState& state)
    {
        LLViewerObject* objectp = facep->getDrawable()->getVObj();
        LLVOSurfacePatch* vop = (LLVOSurfacePatch*)objectp;
        const LLSurfacePatch* patchp = vop->getPatch();
        if (patchp && state.mValid && state.mSurface == patchp->getSurface() && state.mBlock == patchp->getBlockOriginRegion())
        {
            return;   // same block: the matrix and uniform already set are this patch's
        }
        gGLLastMatrix = NULL;   // applyModelMatrix caches by POINTER; this matrix is rewritten in place
        LLRenderPass::applyModelMatrix(vop->wolfRenderMatrix());
        LLGLSLShader* shader = LLGLSLShader::sCurBoundShaderPtr;
        if (shader && patchp)
        {
            const LLVector3& o = patchp->getBlockOriginRegion();
            shader->uniform3f(LLShaderMgr::WOLF_TERRAIN_PATCH_ORIGIN, o.mV[VX], o.mV[VY], o.mV[VZ]);
        }
        state.mValid = patchp != nullptr;
        if (patchp)
        {
            state.mSurface = patchp->getSurface();
            state.mBlock = patchp->getBlockOriginRegion();
        }
    }

    // <WolfViewer 2026-09-26> Draw the faces in draw-block order, one call each: a face is a
    // whole terrain block object (llvosurfacepatch.h WOLF_BLOCK_PATCHES) with its own buffer
    // (LLTerrainPartition::getGeometry), and the matrix changes only between draw blocks.
    void wolfDrawFaces(std::vector<LLFace*>& faces)
    {
        wolfSortFacesByBlock(faces);
        WolfBlockState block;   // fresh per pass: the shader may differ
        for (LLFace* facep : faces)
        {
            if (!facep->getVertexBuffer())
            {
                continue;   // not built yet (LLTerrainPartition::getGeometry)
            }
            llassert(gGL.getMatrixMode() == LLRender::MM_MODELVIEW);
            wolfApplyBlockMatrix(facep, block);   // <WolfViewer> was the region's mRenderMatrix
            facep->renderIndexed();
        }
    }
}

void LLDrawPoolTerrain::drawLoop()
{
    if (!mDrawFace.empty())
    {
        wolfDrawFaces(mDrawFace);   // <WolfViewer 2026-09-26/> per block, merged runs (see wolfDrawFaces)
    }
}

void LLDrawPoolTerrain::renderFullShader()
{
    const bool use_local_materials = gLocalTerrainMaterials.makeMaterialsReady(true, false);
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
    // <WolfViewer 2026-10-16> A region with Wolf terrain textures (wolfterrainlayers.cpp) draws through
    // the texture shader, whose wolfLayerGround() takes the ground from its eight layers, whatever
    // the region's own terrain type. The local-materials debug override still wins.
    const bool wolf_layers = !use_local_materials && WolfTerrainLayers::instance().activeFor(regionp);
    const bool use_textures = wolf_layers || (!use_local_materials && (compp->getMaterialType() == LLTerrainMaterials::Type::TEXTURE));

    if (use_textures)
    {
        // Use textures
        sShader = &gDeferredTerrainProgram;
        sShader->bind();
        renderFullShaderTextures();
    }
    else
    {
        // Use materials
        U32 paint_type = use_local_materials ? gLocalTerrainMaterials.getPaintType() : compp->getPaintType();
        paint_type = llclamp(paint_type, 0, TERRAIN_PAINT_TYPE_COUNT);
        sShader = &gDeferredPBRTerrainProgram[paint_type];
        sShader->bind();
        renderFullShaderPBR(use_local_materials);
    }
}

void LLDrawPoolTerrain::renderFullShaderTextures()
{
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();

// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
    LLViewerTexture *detail_texture0p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[0] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture1p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[1] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture2p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[2] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture3p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[3] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
// [/SL:KB]
//  LLViewerTexture *detail_texture0p = compp->mDetailTextures[0];
//  LLViewerTexture *detail_texture1p = compp->mDetailTextures[1];
//  LLViewerTexture *detail_texture2p = compp->mDetailTextures[2];
//  LLViewerTexture *detail_texture3p = compp->mDetailTextures[3];

    LLVector3d region_origin_global = gAgent.getRegion()->getOriginGlobal();
    F32 offset_x = (F32)fmod(region_origin_global.mdV[VX], 1.0/(F64)sDetailScale)*sDetailScale;
    F32 offset_y = (F32)fmod(region_origin_global.mdV[VY], 1.0/(F64)sDetailScale)*sDetailScale;

    LLVector4 tp0, tp1;

    tp0.setVec(sDetailScale, 0.0f, 0.0f, offset_x);
    tp1.setVec(0.0f, sDetailScale, 0.0f, offset_y);

    //
    // detail texture 0
    //
    S32 detail0 = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0);
    gGL.getTexUnit(detail0)->bind(detail_texture0p);
    gGL.getTexUnit(detail0)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    gGL.getTexUnit(detail0)->activate();

    LLGLSLShader* shader = LLGLSLShader::sCurBoundShaderPtr;
    llassert(shader);

    shader->uniform4fv(LLShaderMgr::OBJECT_PLANE_S, 1, tp0.mV);
    shader->uniform4fv(LLShaderMgr::OBJECT_PLANE_T, 1, tp1.mV);

    // <WolfViewer 2026-09-05> Terrain look uniforms for terrainF.glsl: master switch, snow line
    // (region metres, 0 = off) and the region origin mod 1024 m so the boundary/tint noise runs
    // continuously across region borders without feeding a huge global coordinate to the hash.
    {
        static LLCachedControl<bool> wolf_terrain_look(gSavedSettings, "WolfTerrainLook", true);
        static LLCachedControl<F32> wolf_terrain_snow_line(gSavedSettings, "WolfTerrainSnowLine", 0.f);
        static LLStaticHashedString s_wolf_look("wolf_terrain_look");
        static LLStaticHashedString s_wolf_snow("wolf_terrain_snow_line");
        static LLStaticHashedString s_wolf_noise_offset("wolf_noise_offset");
        shader->uniform1f(s_wolf_look, wolf_terrain_look ? 1.f : 0.f);
        shader->uniform1f(s_wolf_snow, llmax(0.f, (F32)wolf_terrain_snow_line));
        shader->uniform2f(s_wolf_noise_offset,
                          (F32)fmod(region_origin_global.mdV[VX], 1024.0),
                          (F32)fmod(region_origin_global.mdV[VY], 1024.0));
        // The estate's own height -> layer mapping, so the shader can build the composition
        // per pixel and bend it by slope and hollows (LLVLComposition::generateHeights does
        // it per composition texel from height alone — see terrainF.glsl). Corner order is
        // the one generateHeights hands to bilinear(): SW, SE, NW, NE.
        static LLStaticHashedString s_wolf_comp_start("wolf_comp_start");
        static LLStaticHashedString s_wolf_comp_range("wolf_comp_range");
        static LLStaticHashedString s_wolf_region_width("wolf_region_width");
        shader->uniform4f(s_wolf_comp_start,
                          compp->getStartHeight(LLVLComposition::SOUTHWEST),
                          compp->getStartHeight(LLVLComposition::SOUTHEAST),
                          compp->getStartHeight(LLVLComposition::NORTHWEST),
                          compp->getStartHeight(LLVLComposition::NORTHEAST));
        shader->uniform4f(s_wolf_comp_range,
                          compp->getHeightRange(LLVLComposition::SOUTHWEST),
                          compp->getHeightRange(LLVLComposition::SOUTHEAST),
                          compp->getHeightRange(LLVLComposition::NORTHWEST),
                          compp->getHeightRange(LLVLComposition::NORTHEAST));
        shader->uniform1f(s_wolf_region_width, regionp->getWidth());
    }
    wolf_bind_caustics(shader, regionp);   // <WolfViewer 2026-09-06>
    WolfTunnels::bindTerrain(shader, regionp);   // <WolfViewer 2026-10-21/> no ground drawn inside tunnel boxes
    WolfTerrainPaint::instance().bind(shader, regionp);
    WolfTerrainLayers::instance().bind(shader, regionp);   // <WolfViewer 2026-10-16/> the eight Wolf layers, or wolf_layers_on = 0
    WolfWeather::instance().bindSnowCover(shader, regionp);   // <WolfViewer 2026-09-18/> snow on the ground   // [TERRAIN PAINT 2026-09-10] painted roads/tracks
    WolfSnowTracks::instance().bind(shader, regionp);
    // </WolfViewer>

    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();

    //
    // detail texture 1
    //
    S32 detail1 = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL1);
    gGL.getTexUnit(detail1)->bind(detail_texture1p);
    gGL.getTexUnit(detail1)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    gGL.getTexUnit(detail1)->activate();

    // detail texture 2
    //
    S32 detail2 = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL2);
    gGL.getTexUnit(detail2)->bind(detail_texture2p);
    gGL.getTexUnit(detail2)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    gGL.getTexUnit(detail2)->activate();


    // detail texture 3
    //
    S32 detail3 = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL3);
    gGL.getTexUnit(detail3)->bind(detail_texture3p);
    gGL.getTexUnit(detail3)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    gGL.getTexUnit(detail3)->activate();

    //
    // Alpha Ramp
    //
    S32 alpha_ramp = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_ALPHARAMP);
    gGL.getTexUnit(alpha_ramp)->bind(m2DAlphaRampImagep);
    gGL.getTexUnit(alpha_ramp)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);

    // GL_BLEND disabled by default
    drawLoop();

    WolfTerrainPaint::instance().unbind(sShader);
    WolfTerrainLayers::instance().unbind(sShader);   // <WolfViewer 2026-10-16/>
    WolfWeather::instance().unbindSnowCover(sShader);   // <WolfViewer 2026-09-18/>   // [TERRAIN PAINT 2026-09-10]
    WolfSnowTracks::instance().unbind(sShader);
    // Disable multitexture
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_ALPHARAMP);
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0);
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL1);
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL2);
    sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL3);

    gGL.getTexUnit(alpha_ramp)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(alpha_ramp)->disable();
    gGL.getTexUnit(alpha_ramp)->activate();

    gGL.getTexUnit(detail3)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail3)->disable();
    gGL.getTexUnit(detail3)->activate();

    gGL.getTexUnit(detail2)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail2)->disable();
    gGL.getTexUnit(detail2)->activate();

    gGL.getTexUnit(detail1)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail1)->disable();
    gGL.getTexUnit(detail1)->activate();

    //----------------------------------------------------------------------------
    // Restore Texture Unit 0 defaults

    gGL.getTexUnit(detail0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail0)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(detail0)->activate();
}

// *TODO: Investigate use of bindFast for PBR terrain textures
void LLDrawPoolTerrain::renderFullShaderPBR(bool use_local_materials)
{
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
    LLPointer<LLFetchedGLTFMaterial> (*fetched_materials)[LLVLComposition::ASSET_COUNT] = &compp->mDetailRenderMaterials;

    constexpr U32 terrain_material_count = LLVLComposition::ASSET_COUNT;
#ifdef SHOW_ASSERT
    constexpr U32 shader_material_count = 1 + LLViewerShaderMgr::TERRAIN_DETAIL3_BASE_COLOR - LLViewerShaderMgr::TERRAIN_DETAIL0_BASE_COLOR;
    llassert(shader_material_count == terrain_material_count);
#endif

    if (use_local_materials)
    {
        // Override region terrain with the global local override terrain
        fetched_materials = &gLocalTerrainMaterials.mDetailRenderMaterials;
    }
    const LLGLTFMaterial* materials[terrain_material_count];
    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        materials[i] = (*fetched_materials)[i].get();
        if (!materials[i]) { materials[i] = &LLGLTFMaterial::sDefault; }
    }

    U32 paint_type = use_local_materials ? gLocalTerrainMaterials.getPaintType() : compp->getPaintType();
    paint_type = llclamp(paint_type, 0, TERRAIN_PAINT_TYPE_COUNT);

    S32 detail_basecolor[terrain_material_count];
    S32 detail_normal[terrain_material_count];
    S32 detail_metalrough[terrain_material_count];
    S32 detail_emissive[terrain_material_count];

    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        LLViewerTexture* detail_basecolor_texturep = nullptr;
        LLViewerTexture* detail_normal_texturep = nullptr;
        LLViewerTexture* detail_metalrough_texturep = nullptr;
        LLViewerTexture* detail_emissive_texturep = nullptr;

        const LLFetchedGLTFMaterial* fetched_material = (*fetched_materials)[i].get();
        if (fetched_material)
        {
            detail_basecolor_texturep = fetched_material->mBaseColorTexture;
            detail_normal_texturep = fetched_material->mNormalTexture;
            detail_metalrough_texturep = fetched_material->mMetallicRoughnessTexture;
            detail_emissive_texturep = fetched_material->mEmissiveTexture;
        }

        detail_basecolor[i] = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_BASE_COLOR + i);
        if (detail_basecolor_texturep)
        {
            gGL.getTexUnit(detail_basecolor[i])->bind(detail_basecolor_texturep);
        }
        else
        {
            gGL.getTexUnit(detail_basecolor[i])->bind(LLViewerFetchedTexture::sWhiteImagep);
        }
        gGL.getTexUnit(detail_basecolor[i])->setTextureAddressMode(LLTexUnit::TAM_WRAP);
        gGL.getTexUnit(detail_basecolor[i])->activate();

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_NORMAL)
        {
            detail_normal[i] = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_NORMAL + i);
            if (detail_normal_texturep)
            {
                gGL.getTexUnit(detail_normal[i])->bind(detail_normal_texturep);
            }
            else
            {
                gGL.getTexUnit(detail_normal[i])->bind(LLViewerFetchedTexture::sFlatNormalImagep);
            }
            gGL.getTexUnit(detail_normal[i])->setTextureAddressMode(LLTexUnit::TAM_WRAP);
            gGL.getTexUnit(detail_normal[i])->activate();
        }

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
        {
            detail_metalrough[i] = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_METALLIC_ROUGHNESS + i);
            if (detail_metalrough_texturep)
            {
                gGL.getTexUnit(detail_metalrough[i])->bind(detail_metalrough_texturep);
            }
            else
            {
                gGL.getTexUnit(detail_metalrough[i])->bind(LLViewerFetchedTexture::sWhiteImagep);
            }
            gGL.getTexUnit(detail_metalrough[i])->setTextureAddressMode(LLTexUnit::TAM_WRAP);
            gGL.getTexUnit(detail_metalrough[i])->activate();
        }

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_EMISSIVE)
        {
            detail_emissive[i] = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_EMISSIVE + i);
            if (detail_emissive_texturep)
            {
                gGL.getTexUnit(detail_emissive[i])->bind(detail_emissive_texturep);
            }
            else
            {
                gGL.getTexUnit(detail_emissive[i])->bind(LLViewerFetchedTexture::sWhiteImagep);
            }
            gGL.getTexUnit(detail_emissive[i])->setTextureAddressMode(LLTexUnit::TAM_WRAP);
            gGL.getTexUnit(detail_emissive[i])->activate();
        }
    }

    LLGLSLShader* shader = LLGLSLShader::sCurBoundShaderPtr;
    llassert(shader);

    // Like for PBR materials, PBR terrain texture transforms are defined by
    // the KHR_texture_transform spec, but with the following notable
    // differences:
    //   1) The PBR UV origin is defined as the Southwest corner of the region,
    //      with positive U facing East and positive V facing South.
    //   2) There is an additional scaling factor RenderTerrainPBRScale. If
    //      we've done our math right, RenderTerrainPBRScale should not affect the
    //      overall behavior of KHR_texture_transform
    //   3) There is only one texture transform per material, whereas
    //      KHR_texture_transform supports one texture transform per texture info.
    //      i.e. this isn't fully compliant with KHR_texture_transform, but is
    //      compliant when all texture infos used by a material have the same
    //      texture transform.
    LLGLTFMaterial::TextureTransform::PackTight transforms_packed[terrain_material_count];
    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        const LLFetchedGLTFMaterial* fetched_material = (*fetched_materials)[i].get();
        LLGLTFMaterial::TextureTransform transform;
        if (fetched_material)
        {
            transform = fetched_material->mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR];
#ifdef SHOW_ASSERT
            // Assert condition where the contents of the texture transforms
            // differ per texture info - we currently don't support this case.
            for (U32 ti = 1; ti < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++ti)
            {
                llassert(fetched_material->mTextureTransform[0] == fetched_material->mTextureTransform[ti]);
            }
#endif
        }
        // *NOTE: Notice here we are combining the scale from
        // RenderTerrainPBRScale into the KHR_texture_transform. This only
        // works if the scale is uniform and no other transforms are
        // applied to the terrain UVs.
        transform.mScale.mV[VX] *= sPBRDetailScale;
        transform.mScale.mV[VY] *= sPBRDetailScale;

        transform.getPackedTight(transforms_packed[i]);
    }
    const U32 transform_param_count = LLGLTFMaterial::TextureTransform::PACK_TIGHT_SIZE * terrain_material_count;
    constexpr U32 vec4_size = 4;
    const U32 transform_vec4_count = (transform_param_count + (vec4_size - 1)) / vec4_size;
    llassert(transform_vec4_count == 5); // If false, need to update shader
    shader->uniform4fv(LLShaderMgr::TERRAIN_TEXTURE_TRANSFORMS, transform_vec4_count, (F32*)transforms_packed);

    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();

    //
    // Alpha Ramp or paint map
    //
    S32 alpha_ramp = -1;
    S32 paint_map = -1;
    if (paint_type == TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE)
    {
        alpha_ramp = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_ALPHARAMP);
        gGL.getTexUnit(alpha_ramp)->bind(m2DAlphaRampImagep);
        gGL.getTexUnit(alpha_ramp)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }
    else if (paint_type == TERRAIN_PAINT_TYPE_PBR_PAINTMAP)
    {
        paint_map = sShader->enableTexture(LLViewerShaderMgr::TERRAIN_PAINTMAP);
        LLViewerTexture* tex_paint_map = use_local_materials ? gLocalTerrainMaterials.getPaintMap() : compp->getPaintMap();
        // If no paintmap is available, fall back to rendering just material slot 1 (by binding the appropriate image)
        if (!tex_paint_map) { tex_paint_map = LLViewerTexture::sBlackImagep.get(); }
        // This is a paint map for four materials, but we save a channel by
        // storing the paintmap as the "difference" between slot 1 and the
        // other 3 slots.
        llassert(tex_paint_map->getComponents() == 3);
        gGL.getTexUnit(paint_map)->bind(tex_paint_map);
        gGL.getTexUnit(paint_map)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);

        shader->uniform1f(LLShaderMgr::REGION_SCALE, regionp->getWidth());
        wolf_bind_caustics(shader, regionp);   // <WolfViewer 2026-09-06>
    }
    // [TERRAIN PAINT 2026-09-10] For BOTH paint types: bind() also resets wolf_paint_on when
    // this region has nothing, so a value left by the previous region cannot leak.
    WolfTunnels::bindTerrain(shader, regionp);   // <WolfViewer 2026-10-21/> no ground drawn inside tunnel boxes
    WolfTerrainPaint::instance().bind(shader, regionp);
    {
        static LLCachedControl<bool> wolf_terrain_look(gSavedSettings, "WolfTerrainLook", true);
        static LLStaticHashedString s_wolf_look("wolf_terrain_look");
        shader->uniform1f(s_wolf_look, wolf_terrain_look ? 1.f : 0.f);
    }
    WolfWeather::instance().bindSnowCover(shader, regionp);   // <WolfViewer 2026-09-18/> snow on the ground
    WolfSnowTracks::instance().bind(shader, regionp);

    //
    // GLTF uniforms
    //

    LLColor4 base_color_factors[terrain_material_count];
    F32 metallic_factors[terrain_material_count];
    F32 roughness_factors[terrain_material_count];
    LLColor3 emissive_colors[terrain_material_count];
    F32 minimum_alphas[terrain_material_count];
    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        const LLGLTFMaterial* material = materials[i];

        base_color_factors[i] = material->mBaseColor;
        metallic_factors[i] = material->mMetallicFactor;
        roughness_factors[i] = material->mRoughnessFactor;
        emissive_colors[i] = material->mEmissiveColor;
        // glTF 2.0 Specification 3.9.4. Alpha Coverage
        // mAlphaCutoff is only valid for LLGLTFMaterial::ALPHA_MODE_MASK
        // Use 0 here due to GLTF terrain blending (LLGLTFMaterial::bind uses
        // -1 for easier debugging)
        F32 min_alpha = -0.0f;
        if (material->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
        {
            // dividing the alpha cutoff by transparency here allows the shader to compare against
            // the alpha value of the texture without needing the transparency value
            min_alpha = material->mAlphaCutoff/material->mBaseColor.mV[3];
        }
        minimum_alphas[i] = min_alpha;
    }
    shader->uniform4fv(LLShaderMgr::TERRAIN_BASE_COLOR_FACTORS, terrain_material_count, (F32*)base_color_factors);
    if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
    {
        shader->uniform4f(LLShaderMgr::TERRAIN_METALLIC_FACTORS, metallic_factors[0], metallic_factors[1], metallic_factors[2], metallic_factors[3]);
        shader->uniform4f(LLShaderMgr::TERRAIN_ROUGHNESS_FACTORS, roughness_factors[0], roughness_factors[1], roughness_factors[2], roughness_factors[3]);
    }
    if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_EMISSIVE)
    {
        shader->uniform3fv(LLShaderMgr::TERRAIN_EMISSIVE_COLORS, terrain_material_count, (F32*)emissive_colors);
    }
    shader->uniform4f(LLShaderMgr::TERRAIN_MINIMUM_ALPHAS, minimum_alphas[0], minimum_alphas[1], minimum_alphas[2], minimum_alphas[3]);

    // GL_BLEND disabled by default
    drawLoop();

    WolfTerrainPaint::instance().unbind(sShader);
    WolfWeather::instance().unbindSnowCover(sShader);   // <WolfViewer 2026-09-18/>   // [TERRAIN PAINT 2026-09-10]
    WolfSnowTracks::instance().unbind(sShader);

    // Disable multitexture

    if (paint_type == TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE)
    {
        sShader->disableTexture(LLViewerShaderMgr::TERRAIN_ALPHARAMP);

        gGL.getTexUnit(alpha_ramp)->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(alpha_ramp)->disable();
        gGL.getTexUnit(alpha_ramp)->activate();
    }
    else if (paint_type == TERRAIN_PAINT_TYPE_PBR_PAINTMAP)
    {
        sShader->disableTexture(LLViewerShaderMgr::TERRAIN_PAINTMAP);

        gGL.getTexUnit(paint_map)->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(paint_map)->disable();
        gGL.getTexUnit(paint_map)->activate();
    }

    for (U32 i = 0; i < terrain_material_count; ++i)
    {
        sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_BASE_COLOR + i);
        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_NORMAL)
        {
            sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_NORMAL + i);
        }
        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
        {
            sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_METALLIC_ROUGHNESS + i);
        }
        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_EMISSIVE)
        {
            sShader->disableTexture(LLViewerShaderMgr::TERRAIN_DETAIL0_EMISSIVE + i);
        }

        gGL.getTexUnit(detail_basecolor[i])->unbind(LLTexUnit::TT_TEXTURE);
        gGL.getTexUnit(detail_basecolor[i])->disable();
        gGL.getTexUnit(detail_basecolor[i])->activate();

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_NORMAL)
        {
            gGL.getTexUnit(detail_normal[i])->unbind(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(detail_normal[i])->disable();
            gGL.getTexUnit(detail_normal[i])->activate();
        }

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
        {
            gGL.getTexUnit(detail_metalrough[i])->unbind(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(detail_metalrough[i])->disable();
            gGL.getTexUnit(detail_metalrough[i])->activate();
        }

        if (sPBRDetailMode >= TERRAIN_PBR_DETAIL_EMISSIVE)
        {
            gGL.getTexUnit(detail_emissive[i])->unbind(LLTexUnit::TT_TEXTURE);
            gGL.getTexUnit(detail_emissive[i])->disable();
            gGL.getTexUnit(detail_emissive[i])->activate();
        }
    }
}

void LLDrawPoolTerrain::hilightParcelOwners()
{
    { //use fullbright shader for highlighting
        LLGLSLShader* old_shader = sShader;
        sShader->unbind();
        sShader = &gDeferredHighlightProgram;
        sShader->bind();
        gGL.diffuseColor4f(1, 1, 1, 1);
        LLGLEnable polyOffset(GL_POLYGON_OFFSET_FILL);
        WolfVkState::polygonOffset(-1.0f, -1.0f);
        renderOwnership();
        WolfVkState::polygonOffset(0.f, 0.f);
        sShader = old_shader;
        sShader->bind();
    }

}

void LLDrawPoolTerrain::renderFull4TU()
{
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
    LLViewerTexture *detail_texture0p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[0] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture1p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[1] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture2p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[2] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture3p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[3] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
// [/SL:KB]
//  LLViewerTexture *detail_texture0p = compp->mDetailTextures[0];
//  LLViewerTexture *detail_texture1p = compp->mDetailTextures[1];
//  LLViewerTexture *detail_texture2p = compp->mDetailTextures[2];
//  LLViewerTexture *detail_texture3p = compp->mDetailTextures[3];

    LLVector3d region_origin_global = gAgent.getRegion()->getOriginGlobal();
    F32 offset_x = (F32)fmod(region_origin_global.mdV[VX], 1.0/(F64)sDetailScale)*sDetailScale;
    F32 offset_y = (F32)fmod(region_origin_global.mdV[VY], 1.0/(F64)sDetailScale)*sDetailScale;

    LLVector4 tp0, tp1;

    tp0.setVec(sDetailScale, 0.0f, 0.0f, offset_x);
    tp1.setVec(0.0f, sDetailScale, 0.0f, offset_y);

    gGL.blendFunc(LLRender::BF_ONE_MINUS_SOURCE_ALPHA, LLRender::BF_SOURCE_ALPHA);

    //----------------------------------------------------------------------------
    // Pass 1/1

    //
    // Stage 0: detail texture 0
    //
    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->bind(detail_texture0p);

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);

    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    //
    // Stage 1: Generate alpha ramp for detail0/detail1 transition
    //

    gGL.getTexUnit(1)->bind(m2DAlphaRampImagep.get());
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    //
    // Stage 2: Interpolate detail1 with existing based on ramp
    //
    gGL.getTexUnit(2)->bind(detail_texture1p);
    gGL.getTexUnit(2)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(2)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    //
    // Stage 3: Modulate with primary (vertex) color for lighting
    //
    gGL.getTexUnit(3)->bind(detail_texture1p);
    gGL.getTexUnit(3)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(3)->activate();

    gGL.getTexUnit(0)->activate();

    // GL_BLEND disabled by default
    drawLoop();

    //----------------------------------------------------------------------------
    // Second pass

    // Stage 0: Write detail3 into base
    //
    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->bind(detail_texture3p);

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    //
    // Stage 1: Generate alpha ramp for detail2/detail3 transition
    //
    gGL.getTexUnit(1)->bind(m2DAlphaRampImagep);
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    // Set the texture matrix
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.translatef(-2.f, 0.f, 0.f);

    //
    // Stage 2: Interpolate detail2 with existing based on ramp
    //
    gGL.getTexUnit(2)->bind(detail_texture2p);
    gGL.getTexUnit(2)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(2)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    //
    // Stage 3: Generate alpha ramp for detail1/detail2 transition
    //
    gGL.getTexUnit(3)->bind(m2DAlphaRampImagep);
    gGL.getTexUnit(3)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(3)->activate();

    // Set the texture matrix
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.translatef(-1.f, 0.f, 0.f);
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    gGL.getTexUnit(0)->activate();
    {
        LLGLEnable blend(GL_BLEND);
        drawLoop();
    }

    LLVertexBuffer::unbind();
    // Disable multitexture
    gGL.getTexUnit(3)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(3)->disable();
    gGL.getTexUnit(3)->activate();

    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    gGL.getTexUnit(2)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(2)->disable();
    gGL.getTexUnit(2)->activate();

    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->disable();
    gGL.getTexUnit(1)->activate();

    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    // Restore blend state
    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    //----------------------------------------------------------------------------
    // Restore Texture Unit 0 defaults

    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);


    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
}

void LLDrawPoolTerrain::renderFull2TU()
{
    // Hack! Get the region that this draw pool is rendering from!
    LLViewerRegion *regionp = mDrawFace[0]->getDrawable()->getVObj()->getRegion();
    LLVLComposition *compp = regionp->getComposition();
// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
    LLViewerTexture *detail_texture0p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[0] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture1p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[1] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture2p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[2] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
    LLViewerTexture *detail_texture3p = (LLPipeline::sRenderTextures) ? compp->mDetailTextures[3] : LLViewerFetchedTexture::sDefaultDiffuseImagep;
// [/SL:KB]
//  LLViewerTexture *detail_texture0p = compp->mDetailTextures[0];
//  LLViewerTexture *detail_texture1p = compp->mDetailTextures[1];
//  LLViewerTexture *detail_texture2p = compp->mDetailTextures[2];
//  LLViewerTexture *detail_texture3p = compp->mDetailTextures[3];

    LLVector3d region_origin_global = gAgent.getRegion()->getOriginGlobal();
    F32 offset_x = (F32)fmod(region_origin_global.mdV[VX], 1.0/(F64)sDetailScale)*sDetailScale;
    F32 offset_y = (F32)fmod(region_origin_global.mdV[VY], 1.0/(F64)sDetailScale)*sDetailScale;

    LLVector4 tp0, tp1;

    tp0.setVec(sDetailScale, 0.0f, 0.0f, offset_x);
    tp1.setVec(0.0f, sDetailScale, 0.0f, offset_y);

    gGL.blendFunc(LLRender::BF_ONE_MINUS_SOURCE_ALPHA, LLRender::BF_SOURCE_ALPHA);

    //----------------------------------------------------------------------------
    // Pass 1/4

    //
    // Stage 0: Render detail 0 into base
    //
    gGL.getTexUnit(0)->bind(detail_texture0p);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);

    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    drawLoop();

    //----------------------------------------------------------------------------
    // Pass 2/4

    //
    // Stage 0: Generate alpha ramp for detail0/detail1 transition
    //
    gGL.getTexUnit(0)->bind(m2DAlphaRampImagep);

    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);

    //
    // Stage 1: Write detail1
    //
    gGL.getTexUnit(1)->bind(detail_texture1p);
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    gGL.getTexUnit(0)->activate();
    {
        LLGLEnable blend(GL_BLEND);
        drawLoop();
    }
    //----------------------------------------------------------------------------
    // Pass 3/4

    //
    // Stage 0: Generate alpha ramp for detail1/detail2 transition
    //
    gGL.getTexUnit(0)->bind(m2DAlphaRampImagep);

    // Set the texture matrix
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.translatef(-1.f, 0.f, 0.f);
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    //
    // Stage 1: Write detail2
    //
    gGL.getTexUnit(1)->bind(detail_texture2p);
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    {
        LLGLEnable blend(GL_BLEND);
        drawLoop();
    }

    //----------------------------------------------------------------------------
    // Pass 4/4

    //
    // Stage 0: Generate alpha ramp for detail2/detail3 transition
    //
    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->bind(m2DAlphaRampImagep);
    // Set the texture matrix
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.translatef(-2.f, 0.f, 0.f);
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    // Stage 1: Write detail3
    gGL.getTexUnit(1)->bind(detail_texture3p);
    gGL.getTexUnit(1)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->activate();

    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, tp0.mV);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, tp1.mV);

    gGL.getTexUnit(0)->activate();
    {
        LLGLEnable blend(GL_BLEND);
        drawLoop();
    }

    // Restore blend state
    gGL.setSceneBlendType(LLRender::BT_ALPHA);

    // Disable multitexture

    gGL.getTexUnit(1)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(1)->disable();
    gGL.getTexUnit(1)->activate();

    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    //----------------------------------------------------------------------------
    // Restore Texture Unit 0 defaults

    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
}


void LLDrawPoolTerrain::renderSimple()
{
    LLVector4 tp0, tp1;

    //----------------------------------------------------------------------------
    // Pass 1/1

    // Stage 0: Base terrain texture pass
    mTexturep->addTextureStats(1024.f*1024.f);

    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->enable(LLTexUnit::TT_TEXTURE);
    gGL.getTexUnit(0)->bind(mTexturep);

    // <WolfViewer> texgen now runs on region_pos in the shader (terrain_patch_origin), so no
    // origin offset: the planes are plain x/256, y/256.
    F32 tscale = 1.f/256.f;
    tp0.setVec(tscale, 0.f, 0.0f, 0.f);
    tp1.setVec(0.f, tscale, 0.0f, 0.f);

    sShader->uniform4fv(LLShaderMgr::OBJECT_PLANE_S, 1, tp0.mV);
    sShader->uniform4fv(LLShaderMgr::OBJECT_PLANE_T, 1, tp1.mV);

    drawLoop();

    //----------------------------------------------------------------------------
    // Restore Texture Unit 0 defaults

    gGL.getTexUnit(0)->activate();
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
}

//============================================================================

void LLDrawPoolTerrain::renderOwnership()
{
    LLGLSPipelineAlpha gls_pipeline_alpha;

    llassert(!mDrawFace.empty());

    // Each terrain pool is associated with a single region.
    // We need to peek back into the viewer's data to find out
    // which ownership overlay texture to use.
    LLFace                  *facep              = mDrawFace[0];
    LLDrawable              *drawablep          = facep->getDrawable();
    const LLViewerObject    *objectp                = drawablep->getVObj();
    const LLVOSurfacePatch  *vo_surface_patchp  = (LLVOSurfacePatch *)objectp;
    LLSurfacePatch          *surface_patchp     = vo_surface_patchp->getPatch();
    LLSurface               *surfacep           = surface_patchp->getSurface();
    LLViewerRegion          *regionp            = surfacep->getRegion();
    LLViewerParcelOverlay   *overlayp           = regionp->getParcelOverlay();
    LLViewerTexture         *texturep           = overlayp->getTexture();

    gGL.getTexUnit(0)->bind(texturep);

    // *NOTE: Because the region is 256 meters wide, but has 257 pixels, the
    // texture coordinates for pixel 256x256 is not 1,1. This makes the
    // ownership map not line up with the selection. We address this with
    // a texture matrix multiply.
    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.pushMatrix();

    const F32 TEXTURE_FUDGE = 257.f / 256.f;
    gGL.scalef( TEXTURE_FUDGE, TEXTURE_FUDGE, 1.f );
    wolfDrawFaces(mDrawFace);   // <WolfViewer 2026-09-26/> per-block matrix, merged runs (this loop relied on drawLoop's)

    gGL.matrixMode(LLRender::MM_TEXTURE);
    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
}


void LLDrawPoolTerrain::dirtyTextures(const std::set<LLViewerFetchedTexture*>& textures)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLViewerFetchedTexture* tex = LLViewerTextureManager::staticCastToFetchedTexture(mTexturep) ;
    if (tex && textures.find(tex) != textures.end())
    {
        for (std::vector<LLFace*>::iterator iter = mReferences.begin();
             iter != mReferences.end(); iter++)
        {
            LLFace *facep = *iter;
            gPipeline.markTextured(facep->getDrawable());
        }
    }
}

LLViewerTexture *LLDrawPoolTerrain::getTexture()
{
    return mTexturep;
}

LLViewerTexture *LLDrawPoolTerrain::getDebugTexture()
{
    return mTexturep;
}


LLColor3 LLDrawPoolTerrain::getDebugColor() const
{
    return LLColor3(0.f, 0.f, 1.f);
}
