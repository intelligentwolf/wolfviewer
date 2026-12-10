/**
 * @file lldrawpoolpbropaque.cpp
 * @brief LLDrawPoolGLTFPBR class implementation
 *
 * $LicenseInfo:firstyear=2022&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2022, Linden Research, Inc.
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

#include "lldrawpool.h"
#include "lldrawpoolpbropaque.h"
#include "wolfvkbridge.h"   // [VULKAN G-BUFFER S2 2026-11-26] ScopedGLOnly
#include "llviewershadermgr.h"
#include "pipeline.h"
#include "gltfscenemanager.h"
#include "llagent.h"
#include "wolfsnowtracks.h"
#include "wolfweather.h"

LLDrawPoolGLTFPBR::LLDrawPoolGLTFPBR(U32 type) :
    LLRenderPass(type)
{
    if (type == LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK)
    {
        mRenderType = LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK;
    }
    else
    {
        mRenderType = LLPipeline::RENDER_TYPE_PASS_GLTF_PBR;
    }
}

S32 LLDrawPoolGLTFPBR::getNumDeferredPasses()
{
    return 1;
}

void LLDrawPoolGLTFPBR::renderDeferred(S32 pass)
{
    llassert(!LLPipeline::sRenderingHUDs);

    if (mRenderType == LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK)
    {
        WolfVkBridge::ScopedGLOnly gltf_scene_on_gl;   // [S2 2026-11-26/] as below (this pool is after terrain: the phase is off anyway)
        LL::GLTFSceneManager::instance().renderOpaque();
    }

    gDeferredPBROpaqueProgram.bind();
    WolfWeather::instance().bindSnowCover(&gDeferredPBROpaqueProgram, gAgent.getRegion());
    WolfSnowTracks::instance().bind(&gDeferredPBROpaqueProgram, gAgent.getRegion());
    pushGLTFBatches(mRenderType);

    {
        // [VULKAN G-BUFFER S2 2026-11-26] the GLTF scene manager's own draws stay OpenGL's in this stage: its programs read
        // the GLTFNodes / GLTFMaterials / GLTFJoints blocks, whose bytes are not mirrored (wolfvkscene.cpp recordGBufferDraw)
        WolfVkBridge::ScopedGLOnly gltf_scene_on_gl;
        LL::GLTFSceneManager::instance().render(true, true);
    }

    WolfSnowTracks::instance().unbind(&gDeferredPBROpaqueProgram);
    WolfWeather::instance().unbindSnowCover(&gDeferredPBROpaqueProgram);
    gDeferredPBROpaqueProgram.bind(true);
    WolfWeather::instance().bindAvatarWeather(gDeferredPBROpaqueProgram.mRiggedVariant);
    pushRiggedGLTFBatches(mRenderType + 1);
}

S32 LLDrawPoolGLTFPBR::getNumPostDeferredPasses()
{
    return 1;
}

void LLDrawPoolGLTFPBR::renderPostDeferred(S32 pass)
{
    if (LLPipeline::sRenderingHUDs)
    {
        gHUDPBROpaqueProgram.bind();
        pushGLTFBatches(mRenderType);
    }
    else if (mRenderType == LLPipeline::RENDER_TYPE_PASS_GLTF_PBR) // HACK -- don't render glow except for the non-alpha masked implementation
    {
        gGL.setColorMask(false, true);
        gPBRGlowProgram.bind();
        pushGLTFBatches(LLRenderPass::PASS_GLTF_GLOW);

        gPBRGlowProgram.bind(true);
        pushRiggedGLTFBatches(LLRenderPass::PASS_GLTF_GLOW_RIGGED);

        gGL.setColorMask(true, false);
    }
}

