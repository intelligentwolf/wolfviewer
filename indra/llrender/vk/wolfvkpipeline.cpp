/**
 * @file wolfvkpipeline.cpp
 * @brief Thin PIMPL facade over WolfCore's Vulkan shader programs, topology helpers, and pipeline cache.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer Source Code
 * Copyright (C) 2026, IntelligentWolf Ltd
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "linden_common.h"
#include "wolfvkpipeline.h"
#include "wolfvkdevice.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"
#include <cstring>

namespace
{
    WolfCoreVkPipelineState toCPState(const WolfVkPipelineState& s)
    {
        WolfCoreVkPipelineState c{};
        c.blend_src_color     = s.mBlendSrcColor;
        c.blend_dst_color     = s.mBlendDstColor;
        c.blend_src_alpha     = s.mBlendSrcAlpha;
        c.blend_dst_alpha     = s.mBlendDstAlpha;
        c.blend_enable        = s.mBlendEnable ? 1u : 0u;
        for (int i = 0; i < 4; ++i) c.color_mask[i] = s.mColorMask[i] ? 1u : 0u;
        c.depth_test          = s.mDepthTest ? 1u : 0u;
        c.depth_write         = s.mDepthWrite ? 1u : 0u;
        c.depth_func          = s.mDepthFunc;
        c.cull_face           = s.mCullFace ? 1u : 0u;
        c.cull_front          = s.mCullFront ? 1u : 0u;
        c.wireframe           = s.mWireframe ? 1u : 0u;
        c.topology            = s.mTopology;
        c.attribute_mask      = s.mAttributeMask;
        c.zero_instance_mask  = s.mZeroInstanceMask;
        c.color_attachments   = s.mColorAttachments;
        c.coverage_attachment = s.mCoverageAttachment ? 1u : 0u;
        c.depth_bias_constant = s.mDepthBiasConstant;
        c.depth_bias_slope    = s.mDepthBiasSlope;
        c.depth_clamp         = s.mDepthClamp ? 1u : 0u;
        return c;
    }

    void hydrateStage(const WolfCoreVkApi* vk, WolfCoreVkProgram* prog, uint32_t stage_idx, WolfVkProgram::Stage& dst)
    {
        dst = WolfVkProgram::Stage{};
        if (!vk || !prog) return;
        uint64_t mod_u64 = 0;
        int32_t u_idx = -1, p_idx = -1;
        vk->program_get_stage_info(prog, stage_idx, &mod_u64, &u_idx, &p_idx);
        dst.mModule = WolfVkCast::fromU64<VkShaderModule>(mod_u64);
        if (dst.mModule != VK_NULL_HANDLE)
        {
            if (WolfCoreVkSpirvModule* native_mod = vk->program_copy_stage_spirv(prog, stage_idx))
            {
                WolfVkSpirv::hydrateFromNative(vk, native_mod, dst.mReflection);
                vk->spirv_reflect_destroy(native_mod);
                if (u_idx >= 0 && static_cast<size_t>(u_idx) < dst.mReflection.mBlocks.size())
                {
                    dst.mUniforms = &dst.mReflection.mBlocks[static_cast<size_t>(u_idx)];
                }
                if (p_idx >= 0 && static_cast<size_t>(p_idx) < dst.mReflection.mBlocks.size())
                {
                    dst.mPushConstants = &dst.mReflection.mBlocks[static_cast<size_t>(p_idx)];
                }
            }
        }
    }
}

namespace WolfVkTopology
{
    void fanToTriangleList(uint32_t first, uint32_t count, const uint16_t* indices, std::vector<uint32_t>& out)
    {
        out.clear();
        const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
        if (!vk) return;
        const uint32_t n = vk->topology_fan_to_triangle_list_u16(first, count, indices, nullptr, 0u);
        if (n > 0u)
        {
            out.resize(n);
            vk->topology_fan_to_triangle_list_u16(first, count, indices, out.data(), n);
        }
    }

    void fanToTriangleList(uint32_t first, uint32_t count, const uint32_t* indices, std::vector<uint32_t>& out)
    {
        out.clear();
        const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
        if (!vk) return;
        const uint32_t n = vk->topology_fan_to_triangle_list_u32(first, count, indices, nullptr, 0u);
        if (n > 0u)
        {
            out.resize(n);
            vk->topology_fan_to_triangle_list_u32(first, count, indices, out.data(), n);
        }
    }
}

// ---- WolfVkProgram ----

WolfVkProgram::~WolfVkProgram()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->program_destroy_handle(mImpl);
        mImpl = nullptr;
    }
}

bool WolfVkProgram::ensureHandle()
{
    if (mImpl) return true;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return false;
    mImpl = vk->program_create_handle();
    return mImpl != nullptr;
}

void WolfVkProgram::hydrate()
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || vk->program_is_valid(mImpl) == 0u)
    {
        mVertex = Stage{};
        mFragment = Stage{};
        mGeometry = Stage{};
        mSamplers.clear();
        mSamplerSlots.clear();
        mBlocks.clear();
        for (int i = 0; i < 3; ++i) mStageResources[i] = 0u;
        mAttributeMask = 0u;
        mUniformSetLayout = VK_NULL_HANDLE;
        mSamplerSetLayout = VK_NULL_HANDLE;
        mBlockSetLayout = VK_NULL_HANDLE;
        mPipelineLayout = VK_NULL_HANDLE;
        return;
    }

    hydrateStage(vk, mImpl, 0u, mVertex);
    hydrateStage(vk, mImpl, 1u, mFragment);
    hydrateStage(vk, mImpl, 2u, mGeometry);

    mPipelineLayout   = WolfVkCast::fromU64<VkPipelineLayout>(vk->program_pipeline_layout(mImpl));
    mUniformSetLayout = WolfVkCast::fromU64<VkDescriptorSetLayout>(vk->program_uniform_set_layout(mImpl));
    mSamplerSetLayout = WolfVkCast::fromU64<VkDescriptorSetLayout>(vk->program_sampler_set_layout(mImpl));
    mBlockSetLayout   = WolfVkCast::fromU64<VkDescriptorSetLayout>(vk->program_block_set_layout(mImpl));
    for (uint32_t i = 0; i < 3; ++i) mStageResources[i] = vk->program_stage_resources(mImpl, i);
    mAttributeMask = vk->program_attribute_mask(mImpl);

    const uint32_t n_sams = vk->program_sampler_count(mImpl);
    mSamplers.resize(n_sams);
    for (uint32_t i = 0; i < n_sams; ++i)
    {
        WolfVkSpirv::Sampler& s = mSamplers[i];
        const char* sname = nullptr;
        uint8_t arrayed = 0, shadow = 0, ms = 0, used = 0;
        vk->program_get_sampler(mImpl, i, &sname, &s.mSet, &s.mBinding, &s.mArraySize, &s.mDim, &arrayed, &shadow, &ms, &used);
        s.mName        = sname ? sname : "";
        s.mArrayed     = arrayed != 0u;
        s.mShadow      = shadow != 0u;
        s.mMultisampled = ms != 0u;
        s.mUsed        = used != 0u;
    }

    const uint32_t n_slots = vk->program_sampler_slot_count(mImpl);
    mSamplerSlots.resize(n_slots);
    for (uint32_t i = 0; i < n_slots; ++i)
    {
        WolfCoreVkSamplerSlot cs{};
        vk->program_get_sampler_slot(mImpl, i, &cs);
        mSamplerSlots[i].mBinding = cs.binding;
        mSamplerSlots[i].mCount   = cs.count;
        mSamplerSlots[i].mStages  = static_cast<VkShaderStageFlags>(cs.stages);
    }

    const uint32_t n_blocks = vk->program_block_count(mImpl);
    mBlocks.resize(n_blocks);
    for (uint32_t i = 0; i < n_blocks; ++i)
    {
        WolfCoreVkBlockBinding cb{};
        vk->program_get_block(mImpl, i, &cb);
        mBlocks[i].mName    = cb.name;
        mBlocks[i].mBinding = cb.binding;
        mBlocks[i].mSize    = cb.size;
        mBlocks[i].mUsed    = cb.used != 0u;
    }
}

bool WolfVkProgram::create(WolfVkDevice& device, const std::string& name, const std::vector<uint32_t>& vert, const std::vector<uint32_t>& geom,
                           const std::vector<uint32_t>& frag, std::string& error)
{
    mName = name;
    mSpecEntries.clear();
    mSpecData.clear();
    mSpecInfo = VkSpecializationInfo{};

    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle || !ensureHandle())
    {
        error = "WolfCore Vulkan runtime not available";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->program_create(
        mImpl, dev_handle, name.c_str(),
        vert.empty() ? nullptr : vert.data(), vert.size(),
        geom.empty() ? nullptr : geom.data(), geom.size(),
        frag.empty() ? nullptr : frag.data(), frag.size(),
        err, sizeof(err)) != 0u;
    hydrate();
    if (!ok) error = WolfVkCast::copyError(err, "program create failed");
    return ok;
}

void WolfVkProgram::destroy()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->program_destroy(mImpl);
    }
    mSpecEntries.clear();
    mSpecData.clear();
    mSpecInfo = VkSpecializationInfo{};
    hydrate();
}

void WolfVkProgram::setSpecConstant(uint32_t id, float value)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->program_set_spec_constant(mImpl, id, value);
    }
    for (size_t i = 0; i < mSpecEntries.size(); ++i)
    {
        if (mSpecEntries[i].constantID == id)
        {
            mSpecData[i] = value;
            return;
        }
    }
    VkSpecializationMapEntry entry{};
    entry.constantID = id;
    entry.offset     = static_cast<uint32_t>(mSpecData.size() * sizeof(float));
    entry.size       = sizeof(float);
    mSpecEntries.push_back(entry);
    mSpecData.push_back(value);
    mSpecInfo.mapEntryCount = static_cast<uint32_t>(mSpecEntries.size());
    mSpecInfo.pMapEntries   = mSpecEntries.data();
    mSpecInfo.dataSize      = mSpecData.size() * sizeof(float);
    mSpecInfo.pData         = mSpecData.data();
}

bool WolfVkProgram::hasSpecConstant(uint32_t id) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return vk && mImpl && vk->program_has_spec_constant(mImpl, id) != 0u;
}

int32_t WolfVkProgram::inputLocation(const char* attrib_name) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->program_input_location(mImpl, attrib_name) : -1;
}

WolfVkProgram::UniformRef WolfVkProgram::findUniform(const std::string& name) const
{
    for (const Stage* s : { &mVertex, &mFragment })
    {
        const WolfVkSpirv::UniformBlock* blk = s->mUniforms ? s->mUniforms : s->mPushConstants;
        if (!blk) continue;
        for (const WolfVkSpirv::BlockMember& m : blk->mMembers)
        {
            if (m.mName == name) return { s, &m };
        }
    }
    return { nullptr, nullptr };
}

bool WolfVkProgram::samplerInLayout(uint32_t binding) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return vk && mImpl && vk->program_sampler_in_layout(mImpl, binding) != 0u;
}

int32_t WolfVkProgram::samplerBinding(const std::string& name) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->program_sampler_binding(mImpl, name.c_str()) : -1;
}

// ---- WolfVkPipelineState ----

uint64_t WolfVkPipelineState::hash() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        const WolfCoreVkPipelineState cs = toCPState(*this);
        return vk->pipeline_state_hash(&cs);
    }
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
    mix(mBlendSrcColor); mix(mBlendDstColor); mix(mBlendSrcAlpha); mix(mBlendDstAlpha); mix(mBlendEnable ? 1u : 0u);
    mix((mColorMask[0] ? 1u : 0u) | (mColorMask[1] ? 2u : 0u) | (mColorMask[2] ? 4u : 0u) | (mColorMask[3] ? 8u : 0u));
    mix(mDepthTest ? 1u : 0u); mix(mDepthWrite ? 1u : 0u); mix(mDepthFunc); mix(mCullFace ? 1u : 0u); mix(mWireframe ? 1u : 0u);
    mix(mTopology); mix(mAttributeMask); mix(mZeroInstanceMask); mix(mColorAttachments); mix(mCoverageAttachment ? 1u : 0u);
    uint32_t bc = 0, bs = 0;
    std::memcpy(&bc, &mDepthBiasConstant, 4);
    std::memcpy(&bs, &mDepthBiasSlope, 4);
    mix(bc); mix(bs);
    mix((mCullFace && mCullFront) ? 1u : 0u);
    mix(mDepthClamp ? 1u : 0u);
    return h;
}

bool WolfVkPipelineState::operator==(const WolfVkPipelineState& o) const
{
    return mBlendSrcColor == o.mBlendSrcColor && mBlendDstColor == o.mBlendDstColor && mBlendSrcAlpha == o.mBlendSrcAlpha
        && mBlendDstAlpha == o.mBlendDstAlpha && mBlendEnable == o.mBlendEnable
        && mColorMask[0] == o.mColorMask[0] && mColorMask[1] == o.mColorMask[1] && mColorMask[2] == o.mColorMask[2] && mColorMask[3] == o.mColorMask[3]
        && mDepthTest == o.mDepthTest && mDepthWrite == o.mDepthWrite && mDepthFunc == o.mDepthFunc && mCullFace == o.mCullFace
        && (mCullFace && mCullFront) == (o.mCullFace && o.mCullFront)
        && mWireframe == o.mWireframe && mTopology == o.mTopology && mAttributeMask == o.mAttributeMask
        && mZeroInstanceMask == o.mZeroInstanceMask && mColorAttachments == o.mColorAttachments
        && mCoverageAttachment == o.mCoverageAttachment && mDepthBiasConstant == o.mDepthBiasConstant && mDepthBiasSlope == o.mDepthBiasSlope
        && mDepthClamp == o.mDepthClamp;
}

// ---- WolfVkPipelineCache ----

WolfVkPipelineCache::~WolfVkPipelineCache()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->pipeline_cache_destroy_handle(mImpl);
        mImpl = nullptr;
    }
}

bool WolfVkPipelineCache::ensureHandle()
{
    if (mImpl) return true;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return false;
    mImpl = vk->pipeline_cache_create_handle();
    return mImpl != nullptr;
}

void WolfVkPipelineCache::init(WolfVkDevice& device, const std::string& disk_file)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (vk && dev_handle && ensureHandle())
    {
        vk->pipeline_cache_init(mImpl, dev_handle, disk_file.c_str());
    }
}

void WolfVkPipelineCache::saveIfDue(double now_seconds)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->pipeline_cache_save_if_due(mImpl, now_seconds);
    }
}

void WolfVkPipelineCache::destroy()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->pipeline_cache_destroy(mImpl);
    }
}

void WolfVkPipelineCache::abandon()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->pipeline_cache_abandon(mImpl);
    }
}

VkPipeline WolfVkPipelineCache::get(const WolfVkProgram& program, const WolfVkPipelineState& state, VkRenderPass render_pass)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !program.nativeHandle()) return VK_NULL_HANDLE;
    const WolfCoreVkPipelineState cs = toCPState(state);
    return WolfVkCast::fromU64<VkPipeline>(vk->pipeline_cache_get(mImpl, program.nativeHandle(), &cs, WolfVkCast::toU64(render_pass)));
}

uint32_t WolfVkPipelineCache::pipelineCount() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->pipeline_cache_count(mImpl) : 0u;
}

void WolfVkPipelineCache::forgetRenderPass(VkRenderPass pass)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        vk->pipeline_cache_forget_render_pass(WolfVkCast::toU64(pass));
    }
}

void WolfVkPipelineCache::forgetProgram(const WolfVkProgram* program)
{
    if (!program) return;
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        vk->pipeline_cache_forget_program(program->nativeHandle());
    }
}
