/**
 * @file lldrawpoolwater.cpp
 * @brief LLDrawPoolWater class implementation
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
#include "llfeaturemanager.h"
#include "lldrawpoolwater.h"

#include "llviewercontrol.h"
#include "lldir.h"
#include "llerror.h"
#include "m3math.h"
#include "llrender.h"

#include "llagent.h"        // for gAgent for getRegion for getWaterHeight
#include "llcubemap.h"
#include "lldrawable.h"
#include "llface.h"
#include "llsky.h"
#include "llviewertexturelist.h"
#include "llviewerregion.h"
#include "lldate.h"           // [HURRICANE 2026-10-30/] the storm's wall clock
#include "wolfregionweather.h"   // [HURRICANE 2026-10-30/] the region's storm (wolfhurricane.h)
#include "llvowater.h"
#include "llvosurfacepatch.h"   // <WolfViewer> sLODFactor
#include "llsurface.h"
#include "llworld.h"
#include "pipeline.h"
#include "llviewershadermgr.h"
#include "wolfstarfold.h"   // [STARFOLD 2026-11-24/] the planet surface above the line
#include "llenvironment.h"
#include "llsettingssky.h"
#include "llsettingswater.h"
// <WolfViewer 2026-09-06>
#include "llappviewer.h"        // gFrameIntervalSeconds
#include "llheroprobemanager.h"
#include "llsurface.h"
#include "wolfoceanfft.h"
#include "wolfwakefield.h"
#include "wolfwaterfield.h"
#include "wolfsunterrain.h"  // [T871 SUN BEHIND TERRAIN 2026-11-15/]
#include "wolfwavezones.h"   // [SURF 2026-09-07]
#include "wolfsurfcurl.h"    // [SURF 2026-09-07 phase 2]
#include "wolfgrid.h"        // <WolfViewer 2026-09-22/> Wolf Territories only
#include "wolfaltitudesky.h"  // <WolfViewer 2026-10-07/> the sky's ocean to the horizon
#include <limits>
#include <map>   // [WolfViewer round 15] the per-region field fade
#include "llframetimer.h"
#include "llstartup.h"   // [SMOOTH SEA 2026-10-28/] wolfSeaArrival: the login snap
// </WolfViewer>

bool LLDrawPoolWater::sSkipScreenCopy = false;
bool LLDrawPoolWater::sNeedsReflectionUpdate = true;
bool LLDrawPoolWater::sNeedsDistortionUpdate = true;
F32 LLDrawPoolWater::sWaterFogEnd = 0.f;

extern bool gCubeSnapshot;

LLDrawPoolWater::LLDrawPoolWater() : LLFacePool(POOL_WATER)
{
    // <FS:Zi> Render speedup for water parameters
    gSavedSettings.getControl("RenderWaterMipNormal")->getCommitSignal()->connect(boost::bind(&LLDrawPoolWater::onRenderWaterMipNormalChanged, this));
    onRenderWaterMipNormalChanged();
    // </FS:Zi>
}

LLDrawPoolWater::~LLDrawPoolWater()
{
}

void LLDrawPoolWater::setTransparentTextures(const LLUUID& transparentTextureId, const LLUUID& nextTransparentTextureId)
{
    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();
    mWaterImagep[0] = LLViewerTextureManager::getFetchedTexture(!transparentTextureId.isNull() ? transparentTextureId : pwater->GetDefaultTransparentTextureAssetId());
    mWaterImagep[1] = LLViewerTextureManager::getFetchedTexture(!nextTransparentTextureId.isNull() ? nextTransparentTextureId : (!transparentTextureId.isNull() ? transparentTextureId : pwater->GetDefaultTransparentTextureAssetId()));
    mWaterImagep[0]->addTextureStats(1024.f*1024.f);
    mWaterImagep[1]->addTextureStats(1024.f*1024.f);
}

void LLDrawPoolWater::setOpaqueTexture(const LLUUID& opaqueTextureId)
{
    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();
    mOpaqueWaterImagep = LLViewerTextureManager::getFetchedTexture(opaqueTextureId);
    mOpaqueWaterImagep->addTextureStats(1024.f*1024.f);
}

void LLDrawPoolWater::setNormalMaps(const LLUUID& normalMapId, const LLUUID& nextNormalMapId)
{
    LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();
    mWaterNormp[0] = LLViewerTextureManager::getFetchedTexture(!normalMapId.isNull() ? normalMapId : pwater->GetDefaultWaterNormalAssetId());
    mWaterNormp[1] = LLViewerTextureManager::getFetchedTexture(!nextNormalMapId.isNull() ? nextNormalMapId : (!normalMapId.isNull() ? normalMapId : pwater->GetDefaultWaterNormalAssetId()));
    mWaterNormp[0]->addTextureStats(1024.f*1024.f);
    mWaterNormp[1]->addTextureStats(1024.f*1024.f);
}

void LLDrawPoolWater::prerender()
{
    mShaderLevel = LLCubeMap::sUseCubeMaps ? LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_WATER) : 0;
}

S32 LLDrawPoolWater::getNumPostDeferredPasses()
{
    LLViewerCamera* cam = LLViewerCamera::getInstance();
    if (cam->getOrigin().mV[2] >= 1024.f)
    {
        return 0;
    }
    if (mDrawFace.empty() && !cam->cameraUnderWater())
    {
        if (!gCubeSnapshot && !gPipeline.mHeroProbeManager.isMirrorPass())
        {
            LLEnvironment& environment = LLEnvironment::instance();
            if (LLSettingsWater::ptr_t pwater = environment.getCurrentWater())
            {
                wolfUpdateSea(pwater);
                wolfUpdateBasicWater(cam->getOrigin().mV[VZ] - environment.getWaterHeight());
                if (mBasicWater)
                {
                    mSeaState.mAmplitude = 0.f;
                }
            }
        }
        return 0;
    }
    return 1;
}

void LLDrawPoolWater::beginPostDeferredPass(S32 pass)
{
    LL_PROFILE_GPU_ZONE("water beginPostDeferredPass")
    gGL.setColorMask(true, true);

    if (LLPipeline::sRenderTransparentWater)
    {
        // copy framebuffer contents so far to a texture to be used for
        // reflections and refractions
        LLGLDepthTest depth(GL_TRUE, GL_TRUE, GL_ALWAYS);

        LLRenderTarget& src = gPipeline.mRT->screen;
        LLRenderTarget& depth_src = gPipeline.mRT->deferredScreen;
        LLRenderTarget& dst = gPipeline.mWaterDis;

        dst.bindTarget();
        gCopyDepthProgram.bind();

        S32 diff_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DIFFUSE_MAP);
        S32 depth_map = gCopyDepthProgram.getTextureChannel(LLShaderMgr::DEFERRED_DEPTH);

        gGL.getTexUnit(diff_map)->bind(&src);
        gGL.getTexUnit(depth_map)->bind(&depth_src, true);

        gPipeline.mScreenTriangleVB->setBuffer();
        gPipeline.mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);

        dst.flush();
    }
}

void LLDrawPoolWater::renderPostDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLGLDisable blend(GL_BLEND);

    gGL.setColorMask(true, true);

    LLColor3 light_diffuse(0, 0, 0);

    LLEnvironment& environment = LLEnvironment::instance();
    LLSettingsWater::ptr_t pwater = environment.getCurrentWater();
    LLSettingsSky::ptr_t   psky   = environment.getCurrentSky();
    // <FS:Beq> FIRE-34590 - Bugsplat Crash typically in startup state, due to null water.
    if (!pwater || !psky)
    {
        LL_WARNS() << "LLDrawPoolWater::renderPostDeferred: water or sky settings not available" << LL_ENDL;
        return;
    }
    // </FS:Beq>
    LLVector3              light_dir       = environment.getLightDirection();
    bool                   sun_up          = environment.getIsSunUp();
    bool                   moon_up         = environment.getIsMoonUp();
    // <FS:Zi> Render speedup for water parameters
    //bool                   has_normal_mips = gSavedSettings.getBOOL("RenderWaterMipNormal");
    bool                   has_normal_mips = mRenderWaterMipNormal;
    bool                   underwater      = LLViewerCamera::getInstance()->cameraUnderWater();
    // LLColor4               fog_color       = LLColor4(pwater->getWaterFogColor(), 0.f); // <FS:Beq/> set but unused
    // LLColor3               fog_color_linear = linearColor3(fog_color); // <FS:Beq/> set but unused

    if (sun_up)
    {
        light_diffuse += psky->getSunlightColor();
    }
    // moonlight is several orders of magnitude less bright than sunlight,
    // so only use this color when the moon alone is showing
    else if (moon_up)
    {
        light_diffuse += psky->getMoonlightColor();
    }

    // Apply magic numbers translating light direction into intensities
    light_dir.normalize();
    F32 ground_proj_sq = light_dir.mV[0] * light_dir.mV[0] + light_dir.mV[1] * light_dir.mV[1];
    if (0.f < light_diffuse.normalize())  // Normalizing a color? Puzzling...
    {
        light_diffuse *= (1.5f + (6.f * ground_proj_sq));
    }

    LLTexUnit::eTextureFilterOptions filter_mode = has_normal_mips ? LLTexUnit::TFO_ANISOTROPIC : LLTexUnit::TFO_POINT;

    LLColor4      specular(sun_up ? psky->getSunlightColor() : psky->getMoonlightColor());
    F32           phase_time = (F32) LLFrameTimer::getElapsedSeconds() * 0.5f;
    LLGLSLShader *shader     = nullptr;

    // <WolfViewer 2026-09-06> THE SEA STATE — from the region's EEP water (wolfseastate.h:
    // wave1_direction's speed and normal_scale's strength, relative to the Firestorm
    // defaults) unless the user pinned a manual height. Then the two off-screen systems
    // that feed this frame's water, run BEFORE the water shader binds because they bind
    // shaders and targets of their own: the spectral cascades (wolfoceanfft.cpp) and the
    // wake field (wolfwakefield.cpp). Never inside a cube snapshot or the mirror pass —
    // those re-enter this function within one frame and would advance the sea twice.
    // Source: wolfstorm/js/world/terrain/terrain_manager.js applySeaState() / update().
    {
        static LLCachedControl<bool> fft_on(gSavedSettings, "WolfViewerWaterFFT", true);
        static LLCachedControl<bool> wake_on(gSavedSettings, "WolfViewerWaterWake", true);
        static LLCachedControl<F32> wave_speed_setting(gSavedSettings, "WolfViewerWaterWaveSpeed", 1.f);
        // [SMOOTH SEA 2026-10-28] ...EASED from the last weather to the new one, with the phases accumulated
        // (wolfUpdateSea; Paul: "when the weather updates the water suddenly goes really fast").
        wolfUpdateSea(pwater);
        // <WolfViewer 2026-10-07> basic water from up high: no swell, and none of its cost.
        if (!gCubeSnapshot && !gPipeline.mHeroProbeManager.isMirrorPass())
        {
            wolfUpdateBasicWater(LLViewerCamera::getInstance()->getOrigin().mV[VZ] - environment.getWaterHeight());
        }
        if (mBasicWater)
        {
            mSeaState.mAmplitude = 0.f;   // the boat rocker (getSeaState) rides the same flat sea
        }
        // </WolfViewer>
        // <WolfViewer 2026-10-01/> not gated on Transparent Water: opaque water swells too (llvowater.cpp)
        // [WOLF GRID GATE 2026-10-17] the FFT cascades and the wake are the Wolf sea too (see no_swell below): their
        // normals, foam and wash were still drawn on every grid, since the shader gates them on fftReady / wakeReady, not
        // on waveAmplitude. Off Wolf they are neither updated nor bound.
        // [WOLF VISITOR SEES 2026-10-18] "Wolf" here is the region underfoot (WolfGrid::showsWolfRegion): a hypergrid visitor on
        // a Wolf region gets the Wolf sea too (Frank Hurt, w70: a flat Firestorm sea on a Wolf region); still none off Wolf.
        // [BASIC WOLF SEA 2026-10-19] ...and on every other OpenSim grid, the basic wind-driven sea (wolfgrid.h showsBasicWolfSea):
        // the cascades and the wake are computed here from mSeaState (the region's EEP water or the manual height), nothing
        // from a Wolf service. Frank Hurt's report; Paul 2026-10-19. Never on Second Life.
        if (!gCubeSnapshot && !gPipeline.mHeroProbeManager.isMirrorPass() && !mBasicWater && WolfGrid::showsBasicWolfSea())
        {
            static LLCachedControl<bool> sea_from_region_fft(gSavedSettings, "WolfViewerWaterSeaStateFromRegion", true);
            static LLCachedControl<F32> manual_height_fft(gSavedSettings, "WolfViewerWaterWaveHeight", 0.22f);
            const F32 pass_amp = sea_from_region_fft ? mSeaState.mAmplitude : llclamp((F32)manual_height_fft, 0.f, 5.f);
            const LLVector3 cam_pos = LLViewerCamera::getInstance()->getOrigin();
            const bool water_full = LLViewerShaderMgr::wolfWaterFull();
            bool any_agent_own_plane = false;
            F32 min_swell_xy_d2 = std::numeric_limits<F32>::max();
            for (LLFace* const& face : mDrawFace)
            {
                if (!face)
                {
                    continue;
                }
                LLVOWater* w = static_cast<LLVOWater*>(face->getViewerObject());
                if (!w)
                {
                    continue;
                }
                if (LLViewerRegion* rgn = w->getRegion())
                {
                    if (rgn == gAgent.getRegion() && !w->getIsEdgePatch() && w->getBoundedWaterDepth() <= 0.f
                        && !w->hasConformingMesh() && w->getWaterfall() <= 0.f && rgn->getLand().getWaterObj() == w)
                    {
                        any_agent_own_plane = true;
                    }
                }
                const bool face_no_swell = w->getWaterfall() > 0.f || w->getStreamFlow() > 0.f || w->getStillWater()
                                        || !water_full || mBasicWater;
                if (!face_no_swell && pass_amp > 0.0005f)
                {
                    if (face->mExtents[0].equals3(face->mExtents[1]))
                    {
                        min_swell_xy_d2 = 0.f;
                    }
                    else
                    {
                        const F32* e0 = face->mExtents[0].getF32ptr();
                        const F32* e1 = face->mExtents[1].getF32ptr();
                        const F32 dx = llmax(0.f, llmax(e0[0] - cam_pos.mV[VX], cam_pos.mV[VX] - e1[0]));
                        const F32 dy = llmax(0.f, llmax(e0[1] - cam_pos.mV[VY], cam_pos.mV[VY] - e1[1]));
                        min_swell_xy_d2 = llmin(min_swell_xy_d2, dx * dx + dy * dy);
                    }
                }
            }
            if (fft_on)
            {
                U32 fft_mask = 0u;
                if (min_swell_xy_d2 <= 1020.f * 1020.f)
                {
                    fft_mask |= 0x1u;
                }
                if (min_swell_xy_d2 <= 165.f * 165.f)
                {
                    fft_mask |= 0x2u;
                }
                WolfOceanFFT::instance().setSeaState(mSeaState);
                WolfOceanFFT::instance().update(phase_time * (F32)wave_speed_setting, fft_mask);
            }
            if (wake_on && (any_agent_own_plane || !WolfWakeField::instance().isReady()))
            {
                WolfWakeField::instance().update(gFrameIntervalSeconds);
            }
        }
    }
    // </WolfViewer>

    // One pass, one of two shaders.  Void water and region water share state.
    // There isn't a good reason anymore to really have void water run in a separate pass.
    // It also just introduced a bunch of weird state consistency stuff that we really don't need.
    // Not to mention, re-binding the the same shader and state for that shader is kind of wasteful.
    // - Geenz 2025-02-11
    // select shader
    if (underwater)
    {
        shader = &gUnderWaterProgram;
    }
    else
    {
        shader = &gWaterProgram;
    }

    gPipeline.bindDeferredShader(*shader, nullptr, &gPipeline.mWaterDis);

    // [WATER EARLY REJECT 2026-11-07] waterF.glsl writes gl_FragDepth (WOLF_WATER_FULL), which switches the GPU's early depth
    // test off: every water fragment behind a dock, a ship or the land ran the whole sea shader before the depth test threw it
    // away (2.5-4 ms a frame at 4096 m for 24-68k visible water samples, GPU timers 2026-11-07). The shader may now drop such a
    // fragment itself, before any work, when it is certain the depth test would fail. That needs depthMap (mWaterDis, copied
    // from mRT->deferredScreen's depth in beginPostDeferredPass, this frame, this pass) to be the depth the test uses, texel for
    // texel: the copy was made (sRenderTransparentWater), the depth buffer bound now is that one (deferredScreen shares it with
    // the screen: pipeline.cpp allocateScreenBuffer shareDepthBuffer), the viewport is the copy's whole size from 0,0 (not a
    // probe face, not a tile), and the test is on with LESS or LEQUAL. Otherwise 0: the shader runs as before.
    {
        static LLStaticHashedString s_early_reject("wolfEarlyDepthReject");
        bool reject_ok = !underwater && LLPipeline::sRenderTransparentWater && !gCubeSnapshot
            && gGLViewport[0] == 0 && gGLViewport[1] == 0
            && gGLViewport[2] == (S32)gPipeline.mWaterDis.getWidth() && gGLViewport[3] == (S32)gPipeline.mWaterDis.getHeight()
            && gPipeline.mRT && gGLViewport[2] == (S32)gPipeline.mRT->deferredScreen.getWidth()
            && gGLViewport[3] == (S32)gPipeline.mRT->deferredScreen.getHeight();
        if (reject_ok)
        {
            if (gGLManager.mIsNativeVulkan)
            {
                const GLenum func = LLGLDepthTest::wolfVkDepthFunc();
                reject_ok = LLGLDepthTest::wolfVkDepthEnabled() && (func == GL_LEQUAL || func == GL_LESS);
            }
            else
            {
                GLint func = 0;
                glGetIntegerv(GL_DEPTH_FUNC, &func);
                reject_ok = glIsEnabled(GL_DEPTH_TEST) && (func == GL_LEQUAL || func == GL_LESS);
            }
        }
        shader->uniform1f(s_early_reject, reject_ok ? 1.f : 0.f);
    }

    LLViewerTexture* tex_a = mWaterNormp[0];
    LLViewerTexture* tex_b = mWaterNormp[1];

    F32 blend_factor = (F32)pwater->getBlendFactor();

    auto bind_fallback_2d = [](LLGLSLShader* sh, S32 param)
    {
        const S32 ch = sh->enableTexture(param);
        if (ch > -1)
        {
            gGL.getTexUnit(ch)->bindManual(LLTexUnit::TT_TEXTURE, LLTexUnit::sWhiteTexture);
        }
    };

    if (tex_a && (!tex_b || (tex_a == tex_b)))
    {
        tex_a->setFilteringOption(filter_mode);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP, tex_a);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP2, tex_a);
        blend_factor = 0; // only one tex provided, no blending
    }
    else if (tex_b && !tex_a)
    {
        tex_b->setFilteringOption(filter_mode);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP, tex_b);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP2, tex_b);
        blend_factor = 0; // only one tex provided, no blending
    }
    else if (tex_a && tex_b && tex_b != tex_a)
    {
        tex_a->setFilteringOption(filter_mode);
        tex_b->setFilteringOption(filter_mode);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP, tex_a);
        shader->bindTexture(LLViewerShaderMgr::BUMP_MAP2, tex_b);
    }
    else
    {
        bind_fallback_2d(shader, LLViewerShaderMgr::BUMP_MAP);
        bind_fallback_2d(shader, LLViewerShaderMgr::BUMP_MAP2);
        blend_factor = 0;
    }

    shader->bindTexture(LLShaderMgr::WATER_EXCLUSIONTEX, &gPipeline.mWaterExclusionMask);

    shader->uniform1f(LLShaderMgr::BLEND_FACTOR, blend_factor);

    F32      fog_density = pwater->getModifiedWaterFogDensity(underwater);

    shader->bindTexture(LLShaderMgr::WATER_SCREENTEX, &gPipeline.mWaterDis);
    // <FS:Beq> set but unused "fog_color"
    // if (mShaderLevel == 1)
    // {
    //     fog_color.mV[VALPHA] = (F32)(log(fog_density) / log(2));
    // }
    // </FS:Beq>

    F32 water_height = environment.getWaterHeight();
    F32 camera_height = LLViewerCamera::getInstance()->getOrigin().mV[2];
    shader->uniform1f(LLShaderMgr::WATER_WATERHEIGHT, camera_height - water_height);
    // <WolfViewer 2026-10-07> the fade into the sky's ocean at the far clip (waterF.glsl)
    {
        static LLStaticHashedString s_wolf_sea_height("wolf_sea_height");
        static LLStaticHashedString s_wolf_far_clip("wolf_far_clip");
        shader->uniform1f(s_wolf_sea_height, WolfAltitudeSky::horizonSeaHeight());
        shader->uniform1f(s_wolf_far_clip, LLViewerCamera::getInstance()->getFar());
        // [STARFOLD 2026-11-24, polish] above a space line the water far below is the planet surface (waterF.glsl sf_space_on):
        // the sky's own fade (WolfStarfold::bindSpaceSky), 0 in a reflection-probe face
        static LLStaticHashedString s_sf_space_on("sf_space_on");
        shader->uniform1f(s_sf_space_on, gCubeSnapshot ? 0.f : WolfStarfold::instance().spaceFade());
    }
    shader->uniform1f(LLShaderMgr::WATER_TIME, phase_time);
    shader->uniform3fv(LLShaderMgr::WATER_EYEVEC, 1, LLViewerCamera::getInstance()->getOrigin().mV);

    shader->uniform3fv(LLShaderMgr::WATER_SPECULAR, 1, light_diffuse.mV);

    // [SMOOTH SEA 2026-10-28] the EASED directions (wolfUpdateSea), and the phases accumulated from them: the swell's
    // temporal phase, the breakers', the automatic surf's, and the normal maps' scroll (waterV.glsl wolfSeaClock /
    // wolfWaveScroll). Stock and every term before this multiplied `time` (hours into a session) by a speed the weather
    // sets, so a new speed moved every crest and ripple by time x the change at once.
    shader->uniform2fv(LLShaderMgr::WATER_WAVE_DIR1, 1, mSeaDir1.mV);
    shader->uniform2fv(LLShaderMgr::WATER_WAVE_DIR2, 1, mSeaDir2.mV);
    {
        static LLStaticHashedString s_sea_clock("wolfSeaClock");
        static LLStaticHashedString s_wave_scroll("wolfWaveScroll");
        // [HURRICANE 2026-10-30] w: the storm swell train's phase (SeaClocks::mStormSwell)
        shader->uniform4f(s_sea_clock, (F32)mSeaClocks.mSwell, (F32)mSeaClocks.mBreaker, (F32)mSeaClocks.mAutoSurf, (F32)mSeaClocks.mStormSwell);
        shader->uniform4f(s_wave_scroll, (F32)mScroll1X, (F32)mScroll1Y, (F32)mScroll2X, (F32)mScroll2Y);
    }

    shader->uniform3fv(LLShaderMgr::WATER_LIGHT_DIR, 1, light_dir.mV);

    shader->uniform3fv(LLShaderMgr::WATER_NORM_SCALE, 1, pwater->getNormalScale().mV);
    shader->uniform1f(LLShaderMgr::WATER_FRESNEL_SCALE, pwater->getFresnelScale());
    shader->uniform1f(LLShaderMgr::WATER_FRESNEL_OFFSET, pwater->getFresnelOffset());
    shader->uniform1f(LLShaderMgr::WATER_BLUR_MULTIPLIER, fmaxf(0, pwater->getBlurMultiplier()) * 2);

    // <FS:WolfViewer> Gerstner swell (waterV.glsl). Stock water has no wave geometry at
    // all, so there is no environment setting to read these from — they are viewer
    // settings, not EEP. The swell DIRECTION is not here: waterV.glsl takes it from the
    // region's own EEP waveDir1, already uploaded above.
    //
    // waveAmplitude is uploaded per FACE rather than here, in pushWaterPlanes, because it
    // has to be zero for the stretch-to-horizon void-water planes, which are a separate
    // object drawn in this same pass. The rest are constant for the whole pass.
    static LLCachedControl<F32> wave_scale(gSavedSettings, "WolfViewerWaterWaveScale", 0.1f);
    static LLCachedControl<F32> wave_speed(gSavedSettings, "WolfViewerWaterWaveSpeed", 1.f);
    static LLCachedControl<F32> wave_fade_start(gSavedSettings, "WolfViewerWaterWaveFadeStart", 320.f);
    static LLCachedControl<F32> wave_fade_end(gSavedSettings, "WolfViewerWaterWaveFadeEnd", 1024.f);
    // <WolfViewer 2026-09-06> wavelength from the sea state when the region drives it.
    static LLCachedControl<bool> sea_from_region2(gSavedSettings, "WolfViewerWaterSeaStateFromRegion", true);
    shader->uniform1f(LLShaderMgr::WATER_WAVE_FREQUENCY, sea_from_region2 ? mSeaState.mFrequency : llmax(0.001f, (F32)wave_scale));
    // </WolfViewer>
    shader->uniform1f(LLShaderMgr::WATER_WAVE_SPEED, (F32)wave_speed);
    // End must exceed start or the smoothstep in the shader is degenerate.
    F32 fade_start = llmax(0.f, (F32)wave_fade_start);
    F32 fade_end   = llmax(fade_start + 1.f, (F32)wave_fade_end);
    shader->uniform2f(LLShaderMgr::WATER_WAVE_FADE, fade_start, fade_end);
    // </FS:WolfViewer>

    // <WolfViewer 2026-09-06> Chaos and the crest backstop (Water.js stormChaos /
    // maxWaveHeight — 2.5x the amplitude: the six trains sum to ~1.5x, == amplitude
    // shears the tops off), the spectral cascades, the wake field, the shore switch.
    // Source: wolfstorm/js/world/sea_state.js applyToUniforms, ocean_fft.js _push,
    // wake_field.js _pushUniforms.
    {
        static LLStaticHashedString s_storm_chaos("stormChaos");
        static LLStaticHashedString s_max_wave_height("maxWaveHeight");
        static LLStaticHashedString s_fft_ready("fftReady");
        static LLStaticHashedString s_fft_tile("fftTile");
        static LLStaticHashedString s_fft_fade("fftFade");
        static LLStaticHashedString s_wake_strength("wakeStrength");
        static LLStaticHashedString s_wake_region_size("wakeRegionSize");
        static LLStaticHashedString s_wake_origin("wakeOrigin");
        static LLStaticHashedString s_shore_on("shoreWavesEnabled");
        static LLCachedControl<bool> shore_on(gSavedSettings, "WolfViewerWaterShoreField", true);
        static LLCachedControl<F32> wake_strength(gSavedSettings, "WolfViewerWaterWakeStrength", 0.05f);
        static LLCachedControl<F32> manual_height2(gSavedSettings, "WolfViewerWaterWaveHeight", 0.22f);
        const F32 amp = sea_from_region2 ? mSeaState.mAmplitude : llclamp((F32)manual_height2, 0.f, 5.f);
        shader->uniform1f(s_storm_chaos, mSeaState.mChaos);
        shader->uniform1f(s_max_wave_height, amp * 2.5f);
        // [HURRICANE 2026-10-30] Paul: "hurricanes should affect the sea". The region's storm (ticket #367) sets the sea
        // index at each point of open water (waterV.glsl wolfStormSeaFactor; the model: wolfhurricane.cpp seaIndexAt /
        // stormSwellAmp / seaAmplitudeFactor, region-terrain-work/hurricane-2026-10-29/README.md "The sea", viewers per point).
        // S_eep = the index this water is drawn with (wolfUpdateSea: wolfseastate.h fromWater, eased; or the manual height's
        // indexForAmplitude), so a factor of 1 is the sea as it was. No storm running: x = 0 and the shader skips it.
        {
            static LLStaticHashedString s_sea_storm("wolfSeaStorm");
            static LLStaticHashedString s_sea_storm_eye("wolfSeaStormEye");
            static LLStaticHashedString s_sea_storm_wind("wolfSeaStormWind");
            static LLStaticHashedString s_sea_storm_misc("wolfSeaStormMisc");
            static LLStaticHashedString s_sea_storm_swell("wolfSeaStormSwell");   // [HURRICANE 2026-10-30/] the storm swell train
            const WolfHurricane* hu = WolfRegionWeather::instanceExists() ? WolfRegionWeather::instance().hurricane() : nullptr;
            LLViewerRegion* srgn = gAgent.getRegion();
            const F64 now = LLDate::now().secondsSinceEpoch();
            const WolfHurricane::Time T = hu ? hu->timeAt(now) : WolfHurricane::Time();
            if (hu && srgn && T.active())
            {
                F64 cx = 0.0, cy = 0.0;
                hu->centre(now, cx, cy);
                const F64 s_eep = (F64)mSeaState.mIndex;
                // [ROUND 10] the floor is the region's own sea, S_eep (wolfhurricane.cpp seaAmplitudeFactor): the storm only adds
                const F64 floor_idx = s_eep;
                // Source: llviewerregion.h:210 getOriginAgent - region metres -> agent
                const LLVector3 o = srgn->getOriginAgent();
                const F64 DEG = 3.14159265358979323846 / 180.0;
                const F64 H = hu->mHeading * DEG;
                const F64 F = hu->mAmbientFrom * DEG;
                const F64 B = (hu->mHeading + 90.0 * (F64)hu->mHemisphere) * DEG;   // README: the r < 1 m bearing
                shader->uniform4f(s_sea_storm, 1.f, (F32)T.W, (F32)hu->mHemisphere, (F32)floor_idx);
                shader->uniform4f(s_sea_storm_eye, (F32)((F64)o.mV[VX] + cx), (F32)((F64)o.mV[VY] + cy),
                                  (F32)hu->mRadius, (F32)hu->mEye);
                // the track velocity speed (sin H, cos H) and the ambient wind as the air moves (x = -S sin F, y = -S cos F)
                shader->uniform4f(s_sea_storm_wind, (F32)(hu->mSpeed * sin(H)), (F32)(hu->mSpeed * cos(H)),
                                  (F32)(-hu->mAmbientMs * sin(F)), (F32)(-hu->mAmbientMs * cos(F)));
                shader->uniform4f(s_sea_storm_misc, (F32)hu->mVmax, (F32)s_eep, (F32)sin(B), (F32)cos(B));
                // [ROUND 10] README "The storm swell": one train of L_STORM running out from the eye in rings over the whole region
                // (wolfhurricane.cpp stormSwellAmp): x A_MAX (m), y V_5 (the category 5 vmax, m/s), z 1 = on, w L_STORM
                shader->uniform4f(s_sea_storm_swell, (F32)WolfHurricane::STORM_SWELL_A_MAX, (F32)(137.0 * (1852.0 / 3600.0)), 1.f,
                                  (F32)WolfHurricane::STORM_SWELL_LENGTH);
            }
            else
            {
                shader->uniform4f(s_sea_storm, 0.f, 0.f, 1.f, 0.f);
                shader->uniform4f(s_sea_storm_swell, 0.f, 0.f, 0.f, (F32)WolfHurricane::STORM_SWELL_LENGTH);
            }
        }
        shader->uniform1f(s_shore_on, shore_on ? 1.f : 0.f);
        // [SURF 2026-09-07] The surf train's parameters (wolfwavezones.cpp): the current
        // region's saved ones, else the defaults (1.5 m waves, a set every 90 s); no region on
        // the grid = 0 = no surf train (other grids keep the ordinary waves). Source:
        // wolfstorm wave_zones.js bake().
        {
            static LLStaticHashedString s_surf_height("surfHeight");
            static LLStaticHashedString s_surf_set("surfSetInterval");
            static LLStaticHashedString s_surf_len("surfLength");
            static LLStaticHashedString s_surf_speed("surfSpeed");
            static LLStaticHashedString s_calm_ripple("calmRipple");
            static LLStaticHashedString s_small_scale("smallScale");   // [WAVES 2026-09-10]
            const WolfWaveZones::Region* wr = WolfWaveZones::instance().current();
            F32 surf_h = 0.f, surf_set = 90.f, surf_len = 36.f, calm = 0.03f, small = WolfWaveZones::SMALL_SCALE_DEFAULT;
            if (wr)
            {
                // The saved parameters, or the ones being previewed in About Land > Waves.
                const LLSD& p = WolfWaveZones::instance().params();
                surf_h = llclamp(p.has("surfHeight") ? (F32)p["surfHeight"].asReal() : 3.f, 0.2f, 30.f);   // Paul 09-07: up to 20 m; 10-01: 30 m
                surf_set = llclamp(p.has("setInterval") ? (F32)p["setInterval"].asReal() : 90.f, 30.f, 600.f);
                surf_len = llclamp(p.has("surfLength") ? (F32)p["surfLength"].asReal() : 36.f, 12.f, 400.f);
                calm = llclamp(p.has("calmRipple") ? (F32)p["calmRipple"].asReal() : 0.03f, 0.f, 0.1f);
                // [WAVES 2026-09-10] the small-wave cells' swell as a fraction of the open sea (php/waves.php clamp)
                small = llclamp(p.has("smallScale") ? (F32)p["smallScale"].asReal() : WolfWaveZones::SMALL_SCALE_DEFAULT, 0.05f, 0.8f);
            }
            shader->uniform1f(s_surf_height, surf_h);
            shader->uniform1f(s_surf_set, surf_set);
            shader->uniform1f(s_surf_len, surf_len);
            shader->uniform1f(s_surf_speed, 1.f);
            shader->uniform1f(s_calm_ripple, calm);
            shader->uniform1f(s_small_scale, small);
            mSurfHeight = surf_h;
            mSurfSetInterval = surf_set;
            mSurfLength = surf_len;
        }
        // [OPEN SEA SHORES 2026-10-26] The automatic surf on every open-sea beach (waterV.glsl wolfAutoSurf; Paul
        // 2026-10-26: shores "should behave MORE like waves"): the sea state's own swell arriving at the coast. Height at
        // the break 2 x the swell amplitude (the dominant train's crest to trough), deep-water wavelength the dominant
        // train's (2 / waveFrequency, waterV.glsl w1) but never steeper than the painted surf allows (12 H), sets on the
        // painted surf's default 90 s. Off with the swell (basic water from up high; Second Life: amp 0).
        // wolfboatrock.cpp seaNow() same formula.
        {
            static LLStaticHashedString s_auto_surf("wolfAutoSurf");
            const F32 freq = sea_from_region2 ? mSeaState.mFrequency : llmax(0.001f, (F32)wave_scale);
            const F32 auto_h = 2.f * amp;
            const F32 auto_len = llmax(llmax(2.f / (freq + 0.001f), 12.f * auto_h), 12.f);
            const bool auto_on = amp > 0.001f && !mBasicWater && WolfGrid::showsBasicWolfSea();
            shader->uniform4f(s_auto_surf, auto_h, 90.f, auto_len, auto_on ? 1.f : 0.f);
        }
        WolfOceanFFT& fft = WolfOceanFFT::instance();
        if (fft.isReady() && WolfGrid::showsBasicWolfSea())   // [WOLF GRID GATE 2026-10-17/] see the update above [BASIC WOLF SEA 2026-10-19/] updated on every OpenSim grid now
        {
            shader->bindTexture(LLShaderMgr::WOLF_FFT_DISP0, fft.finalTarget(0), false, LLTexUnit::TFO_TRILINEAR, 0);
            shader->bindTexture(LLShaderMgr::WOLF_FFT_DERIV0, fft.finalTarget(0), false, LLTexUnit::TFO_TRILINEAR, 1);
            shader->bindTexture(LLShaderMgr::WOLF_FFT_DISP1, fft.finalTarget(1), false, LLTexUnit::TFO_TRILINEAR, 0);
            shader->bindTexture(LLShaderMgr::WOLF_FFT_DERIV1, fft.finalTarget(1), false, LLTexUnit::TFO_TRILINEAR, 1);
            shader->uniform2f(s_fft_tile, fft.getTile(0), fft.getTile(1));
            shader->uniform2f(s_fft_fade, fft.getFade(0), fft.getFade(1));
            shader->uniform1f(s_fft_ready, 1.f);
        }
        else
        {
            bind_fallback_2d(shader, LLShaderMgr::WOLF_FFT_DISP0);
            bind_fallback_2d(shader, LLShaderMgr::WOLF_FFT_DERIV0);
            bind_fallback_2d(shader, LLShaderMgr::WOLF_FFT_DISP1);
            bind_fallback_2d(shader, LLShaderMgr::WOLF_FFT_DERIV1);
            shader->uniform1f(s_fft_ready, 0.f);
        }
        WolfWakeField& wake = WolfWakeField::instance();
        if (wake.isReady())
        {
            shader->bindTexture(LLShaderMgr::WOLF_WAKE_SAMPLER, wake.texture(), false, LLTexUnit::TFO_BILINEAR, 0);
            // <WolfViewer 2026-10-06> the field's window (at most 512 m, about the camera)
            shader->uniform2f(s_wake_region_size, wake.getFieldSize(), wake.getFieldSize());
            shader->uniform2f(s_wake_origin, wake.getFieldOriginX(), wake.getFieldOriginY());
        }
        else
        {
            bind_fallback_2d(shader, LLShaderMgr::WOLF_WAKE_SAMPLER);
        }
        shader->uniform1f(s_wake_strength, llclamp((F32)wake_strength, 0.f, WolfWakeField::MAX_STRENGTH));
    }
    // </WolfViewer>

    // [DRY BUILDS 2026-10-26] The waterline clearance field (wolfwaterfield.h WolfWaterClearance) for waterV.glsl's cap.
    // It is not one of LLShaderMgr's reserved samplers (adding one would rebuild every file that includes llshadermgr.h),
    // so it takes the first texture unit this program left unassigned (LLGLSLShader::mapUniformTextureChannel hands
    // units out from 0 up), and the sampler is pointed at it here. Not ready, or no unit free: ready 0, and the shader
    // draws a flat sea - never a wet one.
    {
        static LLStaticHashedString s_clear_field("wolfClearField");
        static LLStaticHashedString s_clear_level("wolfClearLevel");
        static LLStaticHashedString s_clear_misc("wolfClearMisc");
        const WolfWaterClearance& clear = WolfWaterClearance::instance();
        const S32 unit = shader->mActiveTextureChannels;
        const bool has_slot = unit < (S32)LL_NUM_TEXTURE_LAYERS && shader->getUniformLocation(s_clear_field) >= 0;
        const bool ready = has_slot && clear.isReady() && clear.texture();
        // The cap levels, then [OPEN SEA SHORES 2026-10-26] the terrain blocks waterF.glsl holds the land with.
        constexpr S32 BLOCKS = WolfWaterClearance::LEVELS + WolfWaterClearance::TBLOCKS;
        F32 levels[BLOCKS * 4] = {};
        if (has_slot)
        {
            shader->uniform1i(s_clear_field, unit);
            gGL.getTexUnit(unit)->bindManual(LLTexUnit::TT_TEXTURE, ready ? clear.texture() : LLTexUnit::sWhiteTexture);
        }
        if (ready)
        {
            for (S32 k = 0; k < WolfWaterClearance::LEVELS; ++k)
            {
                const LLVector2 o = clear.levelOriginAgent(k);
                levels[k * 4 + 0] = o.mV[VX];
                levels[k * 4 + 1] = o.mV[VY];
                levels[k * 4 + 2] = WolfWaterClearance::TEXEL_M[k];
            }
            for (S32 b = 0; b < WolfWaterClearance::TBLOCKS; ++b)
            {
                const LLVector2 o = clear.terrainOriginAgent(b);
                const S32 k = WolfWaterClearance::LEVELS + b;
                levels[k * 4 + 0] = o.mV[VX];
                levels[k * 4 + 1] = o.mV[VY];
                levels[k * 4 + 2] = WolfWaterClearance::TERRAIN_M[b];
            }
        }
        shader->uniform4fv(s_clear_level, BLOCKS, levels);
        shader->uniform4f(s_clear_misc, clear.minSourceZ(), ready ? 1.f : 0.f, 0.f, 0.f);
    }
    // [DRY BUILDS 2026-10-26/]

    // [T871 SUN BEHIND TERRAIN 2026-11-15] The terrain blocks (wolfsunterrain.h) waterF.glsl hides the sun's or moon's glint
    // with where a hill stands between the water and the light. Not a reserved sampler either: it takes the unit after the
    // clearance field's (which takes mActiveTextureChannels, above), whether or not that one was bound this frame. Not ready,
    // or no unit free: ready 0, and the glint is the shadow map's alone, as before.
    {
        static LLStaticHashedString s_sun_terrain("wolfSunTerrain");
        static LLStaticHashedString s_sun_terrain_block("wolfSunTerrainBlock");
        static LLStaticHashedString s_sun_terrain_misc("wolfSunTerrainMisc");
        const WolfSunTerrain& st = WolfSunTerrain::instance();
        const S32 unit = shader->mActiveTextureChannels + 1;
        const bool has_slot = unit < (S32)LL_NUM_TEXTURE_LAYERS && shader->getUniformLocation(s_sun_terrain) >= 0;
        const bool ready = has_slot && st.isReady() && st.texture();
        F32 blocks[WolfSunTerrain::BLOCKS * 4] = {};
        if (has_slot)
        {
            shader->uniform1i(s_sun_terrain, unit);
            gGL.getTexUnit(unit)->bindManual(LLTexUnit::TT_TEXTURE, ready ? st.texture() : LLTexUnit::sWhiteTexture);
        }
        if (ready)
        {
            for (S32 b = 0; b < WolfSunTerrain::BLOCKS; ++b)
            {
                if (!st.blockReady(b))
                {
                    continue;   // texel 0: the shader skips the block
                }
                const LLVector2 o = st.blockOriginAgent(b);
                blocks[b * 4 + 0] = o.mV[VX];
                blocks[b * 4 + 1] = o.mV[VY];
                blocks[b * 4 + 2] = WolfSunTerrain::TEXEL_M[b];
            }
        }
        shader->uniform4fv(s_sun_terrain_block, WolfSunTerrain::BLOCKS, blocks);
        // The light the glint is of: LLEnvironment::getLightDirection (light_dir above) is the sun while it is up, else the
        // moon (llenvironment.cpp getLightDirection; llsettingssky.cpp getLightDirection), so its disc is the same body's.
        const F32 disc = sun_up ? WolfSunTerrain::SUN_RADIUS_RAD : WolfSunTerrain::MOON_RADIUS_RAD;
        shader->uniform4f(s_sun_terrain_misc, ready ? 1.f : 0.f, st.highestZ(), disc, 0.f);
    }
    // [T871 SUN BEHIND TERRAIN 2026-11-15/]

    static LLStaticHashedString s_exposure("exposure");
    static LLStaticHashedString tonemap_mix("tonemap_mix");
    static LLStaticHashedString tonemap_type("tonemap_type");

    static LLCachedControl<F32> exposure(gSavedSettings, "RenderExposure", 1.f);

    F32 e = llclamp(exposure(), 0.5f, 4.f);

    static LLCachedControl<bool> should_auto_adjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);

    shader->uniform1f(s_exposure, e);
    static LLCachedControl<U32> tonemap_type_setting(gSavedSettings, "RenderTonemapType", 0U);
    shader->uniform1i(tonemap_type, tonemap_type_setting);
    shader->uniform1f(tonemap_mix, psky->getTonemapMix(should_auto_adjust()));

    F32 sunAngle = llmax(0.f, light_dir.mV[1]);
    F32 scaledAngle = 1.f - sunAngle;

    shader->uniform1i(LLShaderMgr::SUN_UP_FACTOR, sun_up ? 1 : 0);

    // SL-15861 This was changed from getRotatedLightNorm() as it was causing
    // lightnorm in shaders\class1\windlight\atmosphericsFuncs.glsl in have inconsistent additive lighting for 180 degrees of the FOV.
    LLVector4 rotated_light_direction = LLEnvironment::instance().getClampedLightNorm();
    shader->uniform3fv(LLViewerShaderMgr::LIGHTNORM, 1, rotated_light_direction.mV);

    shader->uniform3fv(LLShaderMgr::WL_CAMPOSLOCAL, 1, LLViewerCamera::getInstance()->getOrigin().mV);

    if (LLViewerCamera::getInstance()->cameraUnderWater())
    {
        shader->uniform1f(LLShaderMgr::WATER_REFSCALE, pwater->getScaleBelow());
    }
    else
    {
        shader->uniform1f(LLShaderMgr::WATER_REFSCALE, pwater->getScaleAbove());
    }

    LLGLDisable cullface(GL_CULL_FACE);

    // Only push the water planes once.
    // Previously we did this twice: once for void water and one for region water.
    // However, the void water and region water shaders are the same exact shader.
    // They also had the same exact state with the sole exception setting an edge water flag.
    // That flag was not actually used anywhere in the shaders.
    // - Geenz 2025-02-11
    pushWaterPlanes(0);

    // clean up
    gPipeline.unbindDeferredShader(*shader);

    // <WolfViewer 2026-09-07> [SURF phase 2] THE BARREL: the curl ribbons along the break
    // line, a separate mesh with its own program (wolfsurfcurl.cpp), drawn over the sea it
    // rides. Not inside a cube snapshot or the mirror pass (the sea's own rule, above), not
    // under water, not for a zero surf height (other grids).
    {
        static LLCachedControl<bool> curl_on(gSavedSettings, "WolfViewerWaterSurfCurl", false);   // <WolfViewer 2026-09-20/> off: Paul "drop the ribbon"
        if (curl_on && !underwater && !gCubeSnapshot && !gPipeline.mHeroProbeManager.isMirrorPass()
            && mSurfHeight > 0.01f && !mBasicWater)
        {
            WolfSurfCurl::instance().render(mSurfHeight, mSurfSetInterval, mSurfLength, phase_time,
                                            light_dir, light_diffuse, pwater, mWaterNormp[0]);
        }
    }
    // </WolfViewer>

    gGL.setColorMask(true, false);
}

void LLDrawPoolWater::pushWaterPlanes(int pass)
{
    // <FS:WolfViewer> Swell amplitude, per face.
    //
    // Region water and the stretch-to-horizon VOID water are drawn together in this one
    // loop (see Geenz's note at the call site), but only region water carries a lattice
    // fine enough to hold a wave: LLVOWater::updateGeometry leaves edge patches at the
    // stock ~32m step, where displacing a vertex produces a torn horizon rather than a
    // swell. Uploading amplitude here rather than once per pass is what lets the two share
    // a shader — the edge planes simply get zero and take the shader's flat path.
    static LLCachedControl<F32> wave_height(gSavedSettings, "WolfViewerWaterWaveHeight", 0.22f);
    LLGLSLShader* cur_shader = LLGLSLShader::sCurBoundShaderPtr;
    // <WolfViewer 2026-09-06> the region's own sea state unless a manual height is pinned.
    static LLCachedControl<bool> sea_from_region(gSavedSettings, "WolfViewerWaterSeaStateFromRegion", true);
    const F32 amplitude = sea_from_region ? mSeaState.mAmplitude : llclamp((F32)wave_height, 0.f, 5.f);
    static LLStaticHashedString s_depth_ready("depthReady");
    static LLStaticHashedString s_region_origin("wolfRegionOrigin");
    static LLStaticHashedString s_depth_region_size("depthRegionSize");
    static LLStaticHashedString s_depth_origin("depthOrigin");   // <WolfViewer 2026-09-20/> the field window's origin
    static LLStaticHashedString s_depth_water_level("depthWaterLevel");
    static LLStaticHashedString s_expo_origin("exposureOrigin");
    static LLStaticHashedString s_expo_size("exposureSize");
    static LLStaticHashedString s_expo_ready("exposureReady");
    // [WAVES 2026-09-07] the painted wave zones (wolfwavezones.cpp), baked with the fields.
    static LLStaticHashedString s_zone_origin("zoneOrigin");
    static LLStaticHashedString s_zone_size("zoneSize");
    static LLStaticHashedString s_zone_ready("zoneReady");
    static LLStaticHashedString s_wake_ready("wakeReady");
    static LLStaticHashedString s_surf_path_k0("surfPathK0");   // <WolfViewer 2026-09-21/>
    // </WolfViewer>
    // </FS:WolfViewer>

    LLVOWater* water = nullptr;
    for (LLFace* const& face : mDrawFace)
    {
        water = static_cast<LLVOWater*>(face->getViewerObject());
        // <WolfViewer 2026-09-10> re-tessellate a plane about the camera once it has moved
        // (LLVOWater::wolfFollowCamera; idleUpdate never runs for water).
        water->wolfFollowCamera();

        // <FS:WolfViewer>
        if (cur_shader)
        {
            // <WolfViewer> a waterfall sheet has no swell: its motion is the fall itself.
            // Neither has a STREAM (a terrain-conforming mesh, LLVOWater::setConformingMesh):
            // ocean swell on a four-metre brook is wrong, and its motion is the flow, which
            // the shader scrolls along the ribbon from wolfStream (surface speed, m/s).
            // <WolfViewer 2026-09-06> Edge (void) water swells too now: LLVOWater tessellates
            // it on a distance-graded lattice, so the sea no longer goes flat at the border.
            // <WolfViewer 2026-09-10> ...nor a STILL pool the terrain analysis found: waves inside
            // a region exist only where About Land > Waves painted them (wolfnaturalwater.cpp).
            // <WolfViewer 2026-09-13> ...nor when the LITE water program is running (an Apple GPU:
            // 16 fragment texture units, our fields compiled out — llviewershadermgr.cpp
            // sWolfWaterFull). The Gerstner swell in waterV.glsl is NOT behind WOLF_WATER_FULL, and
            // with the exposure and zone fields gone every vertex counted as open sea at the
            // maximum 1.3x scale — full swell against every shore and in every harbour, and the
            // fragment's whitecaps, foam lace and crest glow all keyed off that amplitude with
            // nothing to calm them (arabian sands' white glittering sea, "the water flashes" on
            // an M4, 09-13). Amplitude 0 is, by the shader's own contract, stock Firestorm water:
            // no displacement, and every one of those effects is gated on waveAmplitude > 0.001.
            // <WolfViewer 2026-09-22> ...nor on another grid. The wave EDITOR was always Wolf
            // Territories only (wolfwavezones.cpp), but the WATER ITSELF rendered everywhere,
            // so Second Life residents were running our sea (Paul 09-22: "someone told me they
            // were using the water stuff on second life, these features are for wolf
            // territories grid only"). Amplitude 0 is, by this shader's own contract, stock
            // Firestorm water: no displacement, and every dependent effect — whitecaps, foam
            // lace, crest glow, breakers, the surf train — is gated on waveAmplitude > 0.001.
            // The same one line therefore switches the whole feature off cleanly.
            const bool no_swell = water->getWaterfall() > 0.f || water->getStreamFlow() > 0.f || water->getStillWater()
                               || !LLViewerShaderMgr::wolfWaterFull()
                               || !WolfGrid::showsBasicWolfSea()   // [BASIC WOLF SEA 2026-10-19/] every OpenSim grid, never Second Life (wolfgrid.h; the 09-22 note above)
                               || mBasicWater;   // <WolfViewer 2026-10-07/> basic water from up high
            cur_shader->uniform1f(LLShaderMgr::WATER_WAVE_AMPLITUDE, no_swell ? 0.f : amplitude);

            // The depth + exposure fields and the wake belong to a region's OWN water plane
            // (LLSurface::getWaterObj): hole and edge water reuse the agent region's object
            // pointer but lie elsewhere, and bounded / stream surfaces have their own rules.
            // Source: wolfstorm terrain_manager.js — fields are per region water mesh.
            LLViewerRegion* rgn = water->getRegion();
            // [WolfViewer 2026-10-13 round 13, round 15] Tears between regions (Paul's 10-13 screenshot: black seams along region
            // borders between two swell crests several metres apart). A NEIGHBOURING region's own plane rolled its swell toward
            // ITS centre (wolfSwellCentre below) while the agent region's plane and the hole / edge planes rolled toward the
            // agent's: two swell phases met at the shared border. Every plain water plane of another region now rolls toward the
            // agent region's centre, so the crests run on across a border. Each region keeps its own fields (below).
            LLViewerRegion* agent_rgn = gAgent.getRegion();
            const bool neighbour_plane = rgn && agent_rgn && rgn != agent_rgn && !water->getIsEdgePatch()
                                      && water->getBoundedWaterDepth() <= 0.f && !water->hasConformingMesh()
                                      && water->getWaterfall() <= 0.f && water->getStreamFlow() <= 0.f
                                      && rgn->getLand().getWaterObj() == water;
            LLViewerRegion* wave_rgn = neighbour_plane ? agent_rgn : rgn;
            // <WolfViewer 2026-09-26> The swell converges on the centre of the region this
            // water belongs to (waterV.glsl wolfSwellCentre). Hole and edge planes carry the
            // agent region's pointer (llworld.cpp updateWaterObjects), so they roll in toward it.
            {
                static LLStaticHashedString s_swell_centre("wolfSwellCentre");
                static LLStaticHashedString s_swell_half("wolfSwellHalf");
                if (wave_rgn)
                {
                    const LLVector3 o = wave_rgn->getOriginAgent();
                    const F32 half = wave_rgn->getWidth() * 0.5f;
                    cur_shader->uniform2f(s_swell_centre, o.mV[VX] + half, o.mV[VY] + half);
                    cur_shader->uniform1f(s_swell_half, half);
                }
                else
                {
                    cur_shader->uniform1f(s_swell_half, 0.f);   // no region: the EEP heading
                }
            }
            const bool own_plane = rgn && !water->getIsEdgePatch() && water->getBoundedWaterDepth() <= 0.f
                                && !water->hasConformingMesh() && water->getWaterfall() <= 0.f
                                && rgn->getLand().getWaterObj() == water;
            // <WolfViewer 2026-09-07> [SURF] The void (edge) and hole water planes around the
            // agent's region carry its region pointer (llworld.cpp updateWaterObjects) and lie
            // in its 3x-span fields, so they get the SAME fields: a surf train that rears up
            // 8 m at the region's edge met flat void water there — a tear along the border.
            const bool span_plane = !own_plane && rgn && rgn == gAgent.getRegion()
                                 && water->getBoundedWaterDepth() <= 0.f && !water->hasConformingMesh()
                                 && water->getWaterfall() <= 0.f && water->getStreamFlow() <= 0.f;
            // [WolfViewer round 15] the fields stay each region's OWN (its land shelters its lakes and rivers; round 13 gave a
            // neighbour the agent's, whose span may not cover it - "1.0 (open sea) outside its span", wolfwaterfield.h - and
            // so carried ocean swell onto a sheltered river: Paul's wall of water, 2026-10-13 images/24.png); only the swell
            // CENTRE is shared across a border (wave_rgn above), which is what put the crests out of phase there.
            const WolfWaterField::Field* fld = (own_plane || span_plane) ? WolfWaterField::instance().get(rgn) : nullptr;
            // [WolfViewer round 15] before a region's own fields are known its water is FLAT, then the swell fades in over
            // FIELD_FADE_S: without them every vertex counted as open sea at the shader's maximum scale (the note above,
            // 2026-09-13) - right after a teleport or crossing a river stood up as a wall until the fields arrived
            {
                static const F64 FIELD_FADE_S = 5.0;
                static std::map<const LLViewerRegion*, F64> s_fieldSince;
                // [WOLF VISITOR SEES 2026-10-18] With the shore field switched off (WolfViewerWaterShoreField) no field ever
                // comes (WolfWaterField::idle resets them), so waiting for one held the swell flat for good. Then the swell
                // fades in on the same FIELD_FADE_S timer from the moment the plane is first drawn, as open sea everywhere -
                // which is what the setting asks for (no calming toward shores). With the field on nothing changes: flat until
                // the region's own fields are known (the round-15 wall-of-water fix above).
                static LLCachedControl<bool> shore_field_on(gSavedSettings, "WolfViewerWaterShoreField", true);
                F32 fade = 1.f;
                if ((own_plane || span_plane) && rgn)
                {
                    if (!fld && shore_field_on) { s_fieldSince.erase(rgn); fade = 0.f; }
                    else
                    {
                        const F64 now = LLFrameTimer::getElapsedSeconds();
                        auto it = s_fieldSince.find(rgn);
                        if (it == s_fieldSince.end()) it = s_fieldSince.emplace(rgn, now).first;
                        fade = (F32)llclamp((now - it->second) / FIELD_FADE_S, 0.0, 1.0);
                    }
                    if (s_fieldSince.size() > 64) s_fieldSince.clear();   // regions come and go; a stale pointer only restarts a fade
                }
                cur_shader->uniform1f(LLShaderMgr::WATER_WAVE_AMPLITUDE, no_swell ? 0.f : amplitude * fade);
            }
            if (fld)
            {
                // [T1042 ONE SEA 2026-11-24] The exposure and zone bakes (the surf train's weight, distances, optical path and
                // k0, the swell's shelter, the painted zones) come from ONE field wherever it reaches: a neighbour's own plane
                // lying wholly inside the agent field's span reads the agent region's (WolfWaterField::seaField), so it
                // computes the same surf height and phase as the agent region's plane and the void planes at the shared edge
                // (ticket 1042: two trains of up to 14.7 m out of step tore the sea along Indigo Blue Realm's border, the sky
                // and the sea floor showing through). Its DEPTH field stays its own; every lookup is then in that one field's
                // region frame (wolfRegionOrigin), the depth field's origin moved into it. The agent's own plane and the void /
                // hole planes are unchanged (frame = their own region, the agent's).
                LLViewerRegion* frame_rgn = rgn;
                const WolfWaterField::Field* efld = own_plane ? WolfWaterField::instance().seaField(rgn, &frame_rgn) : fld;
                if (!efld)
                {
                    efld = fld;
                    frame_rgn = rgn;
                }
                const LLVector3 origin = frame_rgn->getOriginAgent();
                const LLVector3 depth_off = rgn->getOriginAgent() - origin;   // the own depth field's origin in that frame
                S32 ch = cur_shader->enableTexture(LLShaderMgr::WOLF_DEPTH_FIELD);
                if (ch > -1) gGL.getTexUnit(ch)->bindManual(LLTexUnit::TT_TEXTURE, fld->mDepthTex);
                ch = cur_shader->enableTexture(LLShaderMgr::WOLF_EXPOSURE_FIELD);
                if (ch > -1) gGL.getTexUnit(ch)->bindManual(LLTexUnit::TT_TEXTURE, efld->mExpoTex);
                cur_shader->uniform2f(s_region_origin, origin.mV[VX], origin.mV[VY]);
                cur_shader->uniform2f(s_depth_region_size, fld->mSizeX, fld->mSizeY);
                cur_shader->uniform2f(s_depth_origin, fld->mX0 + depth_off.mV[VX], fld->mY0 + depth_off.mV[VY]);   // <WolfViewer 2026-09-20/>
                cur_shader->uniform1f(s_depth_water_level, fld->mWaterLevel);
                cur_shader->uniform2f(s_expo_origin, efld->mExpoX0, efld->mExpoY0);
                cur_shader->uniform2f(s_expo_size, efld->mExpoSX, efld->mExpoSY);
                cur_shader->uniform1f(s_depth_ready, 1.f);
                cur_shader->uniform1f(s_expo_ready, 1.f);
                // <WolfViewer 2026-09-21> the k0 the exposure bake's A channel (the surf's
                // optical path) was integrated with — waterV.glsl multiplies the path by it.
                cur_shader->uniform1f(s_surf_path_k0, efld->mSurfK0);
                // [WAVES 2026-09-07] zone energy, same span as the exposure field.
                ch = cur_shader->enableTexture(LLShaderMgr::WOLF_ZONE_FIELD);
                if (ch > -1) gGL.getTexUnit(ch)->bindManual(LLTexUnit::TT_TEXTURE, efld->mZoneTex ? efld->mZoneTex : LLTexUnit::sWhiteTexture);
                cur_shader->uniform2f(s_zone_origin, efld->mZoneX0, efld->mZoneY0);
                cur_shader->uniform2f(s_zone_size, efld->mZoneSX, efld->mZoneSY);
                cur_shader->uniform1f(s_zone_ready, efld->mZoneTex ? 1.f : 0.f);
            }
            else
            {
                auto bind_fallback_2d = [](LLGLSLShader* sh, S32 param)
                {
                    const S32 ch = sh->enableTexture(param);
                    if (ch > -1)
                    {
                        gGL.getTexUnit(ch)->bindManual(LLTexUnit::TT_TEXTURE, LLTexUnit::sWhiteTexture);
                    }
                };
                bind_fallback_2d(cur_shader, LLShaderMgr::WOLF_DEPTH_FIELD);
                bind_fallback_2d(cur_shader, LLShaderMgr::WOLF_EXPOSURE_FIELD);
                bind_fallback_2d(cur_shader, LLShaderMgr::WOLF_ZONE_FIELD);
                cur_shader->uniform1f(s_depth_ready, 0.f);
                cur_shader->uniform1f(s_expo_ready, 0.f);
                cur_shader->uniform1f(s_zone_ready, 0.f);
                cur_shader->uniform1f(s_surf_path_k0, 0.f);   // <WolfViewer 2026-09-21/>
            }
            const bool wake_here = own_plane && rgn == gAgent.getRegion() && WolfWakeField::instance().isReady()
                                && WolfGrid::showsBasicWolfSea();   // [WOLF GRID GATE 2026-10-17/] as no_swell [BASIC WOLF SEA 2026-10-19/]
            cur_shader->uniform1f(s_wake_ready, wake_here ? 1.f : 0.f);
            // </WolfViewer>
            static LLStaticHashedString s_wolf_waterfall("wolfWaterfall");
            cur_shader->uniform1f(s_wolf_waterfall, water->getWaterfall());
            static LLStaticHashedString s_wolf_stream("wolfStream");
            cur_shader->uniform1f(s_wolf_stream, water->getStreamFlow());
            // Terrain-LOD lift for conforming meshes (LLVOWater::ConformingMesh::mLodLift):
            // the same stride-per-distance the terrain uses, LLSurfacePatch::updateVisibility
            // (DEFAULT_DELTA_ANGLE 0.15 / metres per grid) over updateCameraDistanceRegion's
            // LOD factor. 0 = no lift (region water, or terrain LOD off).
            static LLStaticHashedString s_wolf_lod("wolfTerrainLod");
            F32 lod = 0.f;
            if (water->hasConformingMesh() && LLPipeline::sDynamicLOD && water->getRegion())
            {
                lod = (0.15f / water->getRegion()->getLand().getMetersPerGrid())
                    / llmax(LLVOSurfacePatch::sLODFactor, 0.1f);
            }
            cur_shader->uniform1f(s_wolf_lod, lod);
            // <WolfViewer 2026-09-21> The lattice this plane was tessellated with
            // (llvowater.cpp wolf_graded_axis): the camera it was graded about and the per-axis
            // step scale. waterV.glsl needs it to know how many vertices a wave has here, and
            // so to stop asking the lattice for crests it cannot draw — see wolfLatticeStep().
            static LLStaticHashedString s_wolf_lattice("wolfLatticeGrade");
            const LLVector4& grade = water->getWolfLatticeGrade();
            cur_shader->uniform4f(s_wolf_lattice, grade.mV[VX], grade.mV[VY], grade.mV[VZ], grade.mV[VW]);
            // </WolfViewer>
            // 0 for the region's own water, the prim's Z extent for a wolfwater surface.
            // See LLVOWater::setBoundedWaterDepth for what the shader does with it.
            cur_shader->uniform1f(LLShaderMgr::WATER_BOUNDED_DEPTH,
                                  water->getBoundedWaterDepth());
        }
        // </FS:WolfViewer>

        // [W112 WATERFALLS 2026-11-24] Ticket 1039: with Transparent Water off (Graphics presets Low to Mid-High,
        // featuretable.txt "RenderTransparentWater 1 0") there is no refraction copy, and the water shader puts 2 km of
        // water fog behind every surface - right for the sea, an opaque sheet for a stream a few centimetres deep, and with
        // a fall's white on it, a white wall. A STREAM mesh (conforming, wolfnaturalwater.cpp) is drawn BLENDED over the
        // ground already in the frame instead: waterF.glsl writes its colour and, as alpha, what it covers (the same
        // composite the Transparent Water path makes with the refraction copy). The target's alpha moves toward the 0 the
        // water writes, by the coverage. Everything else stays unblended (renderPostDeferred's LLGLDisable blend).
        if (water->hasConformingMesh() && water->getStreamFlow() > 0.f && !LLPipeline::sRenderTransparentWater)
        {
            LLGLEnable blend_stream(GL_BLEND);
            gGL.blendFunc(LLRender::BF_SOURCE_ALPHA, LLRender::BF_ONE_MINUS_SOURCE_ALPHA,
                          LLRender::BF_ZERO, LLRender::BF_ONE_MINUS_SOURCE_ALPHA);
            face->renderIndexed();
            gGL.setSceneBlendType(LLRender::BT_ALPHA);
        }
        else
        {
            face->renderIndexed();
        }

        // Note non-void water being drawn, updates required
        // Previously we had some logic to determine if this pass was also our water edge pass.
        // Now we only have one pass.  Check if we're doing a region water plane or void water plane.
        // - Geenz 2025-02-11
        if (!water->getIsEdgePatch())
        {
            sNeedsReflectionUpdate = true;
            sNeedsDistortionUpdate = true;
        }
    }
}

// <WolfViewer 2026-10-07> BASIC WATER FROM UP HIGH. Paul, flying the Concorde: "at that height the
// viewer should only draw basic water". From an aircraft the swell, foam lace, crest glow and surf
// are too small to see, yet the spectral cascades and the wake field still ran every frame.
// Above WolfViewerWaterBasicAboveM (camera over the water level) the planes get amplitude 0, which
// is by waterV/waterF's own contract stock water: no displacement, and every effect gated on
// waveAmplitude > 0.001 off. The FFT and the wake stop updating. It comes back BASIC_WATER_HYST_M
// lower so a camera at about that height does not flick between the two. 0 = never.
// [SMOOTH SEA 2026-10-28] THE SEA FOLLOWS THE WEATHER SMOOTHLY. Jimmy Olsen (TROMSO, W83) and Paul: once an hour, when the
// region's weather updates, "the water suddenly goes really fast and changes weirdly"; it should be a smooth transition.
//
// The cause. The automatic environment (WolfSim WolfAutoEnvironmentModule.cs ApplyWind, and the Wolf Environment
// document's water look, WolfEnvironment.cs) sets the region's EEP wave1_direction to the real wind: its direction
// downwind, its length 1.1308968 x the sea state index (3 + 3 index m/s). Every wave term here is driven by the EEP water
// (wolfseastate.h fromWater: amplitude, wavelength, chaos, the cascades' wind), and every one of them was phased as
// `time` x a speed: waterV.glsl gerstnerWave k (dot(d, pos) - c time waveSpeed) with c from the wavelength, the shore
// breakers time x 4.5 |wave1|, the automatic surf omega0 time, and the normal maps' scroll waveDir1 x time x 0.055 (stock
// Firestorm's too). `time` is the session clock (hours in: thousands), so a new speed moved every crest by time x the
// change: an instant jump on a hard switch, and during the sky's fade (120 s, wolf_region_transition) a sea racing
// sideways at thousands of seconds x the rate of change - "really fast", then settling. And the new values themselves
// arrived on the sky's fade or at once.
//
// The fix. (1) The inputs are eased: the sea state index and both EEP wave directions (as angle, the short way round,
// and length) pass through two equal first-order stages of WOLF_SEA_EASE_TAU_S (a critically damped response: no step
// in the value or its rate, 95 % there after 2 minutes, 99.5 % after 3); everything derived from them - swell height and
// wavelength, chaos, the cascades' wind, the automatic surf - follows. (2) The phases are accumulated, phase += rate x dt,
// so a change of speed changes how fast the crests move from now on and never where they are. Once the change has
// finished the sea is exactly the new weather's (rough stays rough). Snapped, not eased: login, a teleport arrival
// (wolfSeaArrival), a manual wave height (a setting, not weather), and after a gap of more than WOLF_SEA_GAP_SNAP_S
// (a hitch, a minimised window) - the clocks still run through the gap at the rates in force, so nothing jumps there.
namespace
{
    constexpr F64 WOLF_SEA_EASE_TAU_S = 25.0;     // each of the two stages, real seconds
    constexpr F64 WOLF_SEA_LOGIN_SNAP_S = 30.0;   // in-world after login: the region's own water arriving is not a change
    constexpr F64 WOLF_SEA_GAP_SNAP_S = 2.0;
    constexpr F64 WOLF_PI = 3.14159265358979323846;
    constexpr F64 WOLF_TWO_PI = 2.0 * WOLF_PI;

    F64 wolf_wrap_pi(F64 a)
    {
        a = fmod(a + WOLF_PI, WOLF_TWO_PI);
        if (a < 0.0) a += WOLF_TWO_PI;
        return a - WOLF_PI;
    }

    // Wrapped to a period at which every use is unchanged: the clocks are only used inside sin / cos / fract(x / 2 pi)
    // (2 pi), the scroll in texture coordinates that repeat every 1 (waterV.glsl: wolfWaveScroll.xy x 0.055 and x 0.1,
    // 200 x both whole numbers; .zw x 0.13, 100 x it whole).
    F64 wolf_wrap(F64 v, F64 period)
    {
        v = fmod(v, period);
        return v < 0.0 ? v + period : v;
    }
}

bool LLDrawPoolWater::wolfSeaArrival()
{
    static F64 s_in_world_since = -1.0;
    if (LLStartUp::getStartupState() < STATE_STARTED)
    {
        s_in_world_since = -1.0;
        return true;
    }
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (s_in_world_since < 0.0)
    {
        s_in_world_since = now;
    }
    return now - s_in_world_since < WOLF_SEA_LOGIN_SNAP_S || LLEnvironment::wolfTeleportArrival();
}

LLDrawPoolWater::SeaClocks LLDrawPoolWater::seaClocksAt(F64 t) const
{
    const F64 d = llmax(t - mSeaLastT, 0.0);
    SeaClocks c;
    c.mSwell = mSeaClocks.mSwell + mSeaRates.mSwell * d;
    c.mBreaker = wolf_wrap(mSeaClocks.mBreaker + mSeaRates.mBreaker * d, WOLF_TWO_PI);
    c.mAutoSurf = wolf_wrap(mSeaClocks.mAutoSurf + mSeaRates.mAutoSurf * d, WOLF_TWO_PI);
    c.mStormSwell = wolf_wrap(mSeaClocks.mStormSwell + mSeaRates.mStormSwell * d, WOLF_TWO_PI);   // [HURRICANE 2026-10-30/]
    return c;
}

void LLDrawPoolWater::wolfUpdateSea(const LLSettingsWater::ptr_t& pwater)
{
    static LLCachedControl<bool> sea_from_region(gSavedSettings, "WolfViewerWaterSeaStateFromRegion", true);
    static LLCachedControl<F32> manual_height(gSavedSettings, "WolfViewerWaterWaveHeight", 0.22f);
    static LLCachedControl<F32> wave_scale(gSavedSettings, "WolfViewerWaterWaveScale", 0.1f);
    static LLCachedControl<F32> wave_speed(gSavedSettings, "WolfViewerWaterWaveSpeed", 1.f);

    // The shader's clock: phase_time in renderPostDeferred. LLFrameTimer::getElapsedSeconds is the frame's time, so the
    // cube snapshot and mirror passes that re-enter within a frame add nothing.
    const F64 t = LLFrameTimer::getElapsedSeconds() * 0.5;
    const F64 dtau = mSeaInit ? llmax(t - mSeaLastT, 0.0) : 0.0;
    const F64 dt_real = dtau * 2.0;

    // The clocks first, over the interval just gone, at the rates that were in force during it (what seaClocksAt
    // extrapolated for the boat rocker meanwhile).
    if (mSeaInit)
    {
        mSeaClocks.mSwell += mSeaRates.mSwell * dtau;
        mSeaClocks.mBreaker = wolf_wrap(mSeaClocks.mBreaker + mSeaRates.mBreaker * dtau, WOLF_TWO_PI);
        mSeaClocks.mAutoSurf = wolf_wrap(mSeaClocks.mAutoSurf + mSeaRates.mAutoSurf * dtau, WOLF_TWO_PI);
        mSeaClocks.mStormSwell = wolf_wrap(mSeaClocks.mStormSwell + mSeaRates.mStormSwell * dtau, WOLF_TWO_PI);   // [HURRICANE 2026-10-30/]
        mScroll1X = wolf_wrap(mScroll1X + mSeaDir1.mV[VX] * dtau, 200.0);
        mScroll1Y = wolf_wrap(mScroll1Y + mSeaDir1.mV[VY] * dtau, 200.0);
        mScroll2X = wolf_wrap(mScroll2X + mSeaDir2.mV[VX] * dtau, 100.0);
        mScroll2Y = wolf_wrap(mScroll2Y + mSeaDir2.mV[VY] * dtau, 100.0);
    }
    mSeaLastT = t;

    // The targets: the EEP water now (already on the sky's own fade), as wolfseastate.h reads it.
    const LLVector2 w1 = pwater->getWave1Dir();
    const LLVector2 w2 = pwater->getWave2Dir();
    const F64 target_index = sea_from_region ? (F64)WolfSeaState::fromWater(pwater).mIndex
                                             : (F64)WolfSeaState::indexForAmplitude(manual_height);
    const bool snap = !mSeaInit || dt_real > WOLF_SEA_GAP_SNAP_S || wolfSeaArrival();
    const F64 a = snap ? 1.0 : 1.0 - exp(-dt_real / WOLF_SEA_EASE_TAU_S);
    auto ease = [](F64& A, F64& B, F64 target, F64 alpha)
    {
        A += (target - A) * alpha;
        B += (A - B) * alpha;
    };
    auto ease_dir = [&](const LLVector2& w, F64& angA, F64& angB, F64& lenA, F64& lenB) -> LLVector2
    {
        const F64 len = w.length();
        // a direction with no length has no angle: keep the one there is
        const F64 ang = len > 1e-4 ? atan2((F64)w.mV[VY], (F64)w.mV[VX]) : angA;
        angA = wolf_wrap_pi(angA + wolf_wrap_pi(ang - angA) * a);
        angB = wolf_wrap_pi(angB + wolf_wrap_pi(angA - angB) * a);
        ease(lenA, lenB, len, a);
        return LLVector2((F32)(lenB * cos(angB)), (F32)(lenB * sin(angB)));
    };
    // A manual wave height is a setting the resident moves, not weather: it applies at once.
    ease(mSeaIndexA, mSeaIndexB, target_index, sea_from_region ? a : 1.0);
    mSeaDir1 = ease_dir(w1, mDir1AngA, mDir1AngB, mDir1LenA, mDir1LenB);
    mSeaDir2 = ease_dir(w2, mDir2AngA, mDir2AngB, mDir2LenA, mDir2LenB);

    // Everything else follows the index and the direction (wolfseastate.h fromIndex, the one mapping).
    mSeaState = WolfSeaState::fromIndex((F32)mSeaIndexB, mSeaDir1);
    if (!sea_from_region)
    {
        mSeaState.mAmplitude = llclamp((F32)manual_height, 0.f, 5.f);
    }

    // The rates for the next interval, from the values the shader is given this frame (renderPostDeferred):
    //   swell     waterV.glsl gerstnerWave: the temporal phase of a train of wavenumber k is
    //             sqrt(9.8 k) x time x waveSpeed = sqrt(9.8 k / (waveFrequency + 0.001)) x [sqrt(waveFrequency + 0.001)
    //             x waveSpeed x time], the bracket being this clock (k is 2 pi / (multiple / (waveFrequency + 0.001)));
    //   breaker   waterV.glsl: 4.5 x clamp(|waveDir1| x 0.885, 0.4, 2.0);
    //   autoSurf  waterV.glsl autoS omega0 = sqrt(9.81 k0), k0 = 2 pi / max(lambda, 8), lambda = the wolfAutoSurf.z
    //             computed below in renderPostDeferred (it is never shorter than 12 x the surf's height).
    const F32 freq = sea_from_region ? mSeaState.mFrequency : llmax(0.001f, (F32)wave_scale);
    // the amplitude renderPostDeferred gives wolfAutoSurf: the sea state's (0 from up high, mBasicWater) or the manual one
    const F32 amp = sea_from_region ? (mBasicWater ? 0.f : mSeaState.mAmplitude) : llclamp((F32)manual_height, 0.f, 5.f);
    const F32 auto_len = llmax(llmax(2.f / (freq + 0.001f), 12.f * (2.f * amp)), 12.f);
    mSeaRates.mSwell = sqrt((F64)freq + 0.001) * (F64)(F32)wave_speed;
    mSeaRates.mBreaker = 4.5 * (F64)llclamp(mSeaDir1.length() * 0.885f, 0.4f, 2.0f);
    mSeaRates.mAutoSurf = sqrt(9.81 * WOLF_TWO_PI / (F64)llmax(auto_len, 8.f));
    // [HURRICANE 2026-10-30] the storm swell train (waterV.glsl wS): omega = sqrt(9.8 k_S) x waveSpeed, k_S = 2 pi / L_STORM - the
    // gerstnerWave dispersion (k = 2 pi / wl, sqrt(9.8 k)) at its fixed length. It used wolfSwellPhaseT(300), sqrt(9.8 k /
    // (waveFrequency + 0.001)) x the swell clock: right speed in a steady sea, but the factor jumps with every change of the
    // frequency (an index ease under the storm), and multiplied by the whole clock that raced the long crests (index 1 -> 3 after
    // an hour: hundreds of radians in a minute).
    mSeaRates.mStormSwell = sqrt(9.8 * WOLF_TWO_PI / WolfHurricane::STORM_SWELL_LENGTH) * (F64)(F32)wave_speed;
    if (!mSeaInit)
    {
        // Start where the old `time` x rate phases stood, so the first frame is the sea it always was.
        mSeaClocks.mSwell = mSeaRates.mSwell * t;
        mSeaClocks.mBreaker = wolf_wrap(mSeaRates.mBreaker * t, WOLF_TWO_PI);
        mSeaClocks.mAutoSurf = wolf_wrap(mSeaRates.mAutoSurf * t, WOLF_TWO_PI);
        mSeaClocks.mStormSwell = wolf_wrap(mSeaRates.mStormSwell * t, WOLF_TWO_PI);   // [HURRICANE 2026-10-30/]
        mScroll1X = wolf_wrap(mSeaDir1.mV[VX] * t, 200.0);
        mScroll1Y = wolf_wrap(mSeaDir1.mV[VY] * t, 200.0);
        mScroll2X = wolf_wrap(mSeaDir2.mV[VX] * t, 100.0);
        mScroll2Y = wolf_wrap(mSeaDir2.mV[VY] * t, 100.0);
        mSeaInit = true;
    }
}

void LLDrawPoolWater::wolfUpdateBasicWater(F32 camera_above_water)
{
    static const F32 BASIC_WATER_HYST_M = 30.f;
    static LLCachedControl<F32> basic_above(gSavedSettings, "WolfViewerWaterBasicAboveM", 150.f);
    const F32 start = (F32)basic_above;
    if (start <= 0.f)
    {
        mBasicWater = false;
        return;
    }
    mBasicWater = mBasicWater ? camera_above_water >= start - BASIC_WATER_HYST_M
                              : camera_above_water >= start;
}
// </WolfViewer>

LLViewerTexture *LLDrawPoolWater::getDebugTexture()
{
    return LLViewerTextureManager::getFetchedTexture(IMG_SMOKE);
}

LLColor3 LLDrawPoolWater::getDebugColor() const
{
    return LLColor3(0.f, 1.f, 1.f);
}

// <FS:Zi> Render speedup for water parameters
void LLDrawPoolWater::onRenderWaterMipNormalChanged()
{
    mRenderWaterMipNormal = (bool)gSavedSettings.getBOOL("RenderWaterMipNormal");
}
// </FS:Zi>
