/**
 * @file wolfvkpipeline.h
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

#ifndef WOLF_VK_PIPELINE_H
#define WOLF_VK_PIPELINE_H

#include "wolfvkspirv.h"
#include "wolfvkloader.h"
#include <string>
#include <vector>

struct WolfCoreVkProgram;
struct WolfCoreVkPipelineCache;
class WolfVkDevice;

namespace WolfVkTopology
{
    void fanToTriangleList(uint32_t first, uint32_t count, const uint16_t* indices, std::vector<uint32_t>& out);
    void fanToTriangleList(uint32_t first, uint32_t count, const uint32_t* indices, std::vector<uint32_t>& out);
}

class WolfVkProgram
{
public:
    static constexpr uint32_t SET_UNIFORMS = 0;
    static constexpr uint32_t SET_SAMPLERS = 1;
    static constexpr uint32_t BINDING_UNIFORMS_VERT = 0;
    static constexpr uint32_t BINDING_UNIFORMS_FRAG = 1;
    static constexpr uint32_t SET_BLOCKS = 2;
    static constexpr uint32_t MAX_PROMOTED_PUSH_CONSTANT_BYTES = 256u;

    struct BlockBinding
    {
        std::string mName;
        uint32_t    mBinding = 0;
        uint32_t    mSize = 0;
        bool        mUsed = false;
    };

    struct Stage
    {
        VkShaderModule                    mModule = VK_NULL_HANDLE;
        WolfVkSpirv::Module               mReflection;
        const WolfVkSpirv::UniformBlock*  mUniforms = nullptr;
        const WolfVkSpirv::UniformBlock*  mPushConstants = nullptr;
    };

    struct SamplerSlot
    {
        uint32_t           mBinding = 0;
        uint32_t           mCount = 1;
        VkShaderStageFlags mStages = 0;
    };

    struct UniformRef { const Stage* mStage; const WolfVkSpirv::BlockMember* mMember; };

    WolfVkProgram() = default;
    ~WolfVkProgram();
    WolfVkProgram(const WolfVkProgram&) = delete;
    WolfVkProgram& operator=(const WolfVkProgram&) = delete;

    WolfCoreVkProgram* nativeHandle() const { return mImpl; }

    bool create(WolfVkDevice& device, const std::string& name, const std::vector<uint32_t>& vert, const std::vector<uint32_t>& geom,
                const std::vector<uint32_t>& frag, std::string& error);
    void destroy();
    bool isValid() const { return mPipelineLayout != VK_NULL_HANDLE; }

    const std::string& name() const { return mName; }
    const Stage& vertex() const { return mVertex; }
    const Stage& fragment() const { return mFragment; }
    const Stage& geometry() const { return mGeometry; }
    bool hasGeometry() const { return mGeometry.mModule != VK_NULL_HANDLE; }
    void setSpecConstant(uint32_t id, float value);
    bool hasSpecConstant(uint32_t id) const;
    const VkSpecializationInfo* specialization() const { return mSpecEntries.empty() ? nullptr : &mSpecInfo; }
    VkPipelineLayout pipelineLayout() const { return mPipelineLayout; }
    VkDescriptorSetLayout uniformSetLayout() const { return mUniformSetLayout; }
    VkDescriptorSetLayout samplerSetLayout() const { return mSamplerSetLayout; }
    const std::vector<WolfVkSpirv::Sampler>& samplers() const { return mSamplers; }
    const std::vector<SamplerSlot>& samplerSlots() const { return mSamplerSlots; }
    bool samplerInLayout(uint32_t binding) const;
    uint32_t stageResources(uint32_t stage) const { return stage < 3 ? mStageResources[stage] : 0u; }
    int32_t inputLocation(const char* attrib_name) const;
    uint32_t attributeMask() const { return mAttributeMask; }

    UniformRef findUniform(const std::string& name) const;
    int32_t samplerBinding(const std::string& name) const;
    const std::vector<BlockBinding>& blocks() const { return mBlocks; }
    VkDescriptorSetLayout blockSetLayout() const { return mBlockSetLayout; }

private:
    bool ensureHandle();
    void hydrate();

    WolfCoreVkProgram*               mImpl = nullptr;
    std::string                      mName;
    Stage                            mVertex;
    Stage                            mFragment;
    Stage                            mGeometry;
    std::vector<VkSpecializationMapEntry> mSpecEntries;
    std::vector<float>               mSpecData;
    VkSpecializationInfo             mSpecInfo{};
    std::vector<WolfVkSpirv::Sampler> mSamplers;
    std::vector<SamplerSlot>         mSamplerSlots;
    uint32_t                         mStageResources[3] = { 0, 0, 0 };
    uint32_t                         mAttributeMask = 0;
    VkDescriptorSetLayout            mUniformSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout            mSamplerSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout            mBlockSetLayout = VK_NULL_HANDLE;
    std::vector<BlockBinding>        mBlocks;
    VkPipelineLayout                 mPipelineLayout = VK_NULL_HANDLE;
};

struct WolfVkPipelineState
{
    uint8_t  mBlendSrcColor = 7;
    uint8_t  mBlendDstColor = 9;
    uint8_t  mBlendSrcAlpha = 7;
    uint8_t  mBlendDstAlpha = 9;
    bool     mBlendEnable = false;
    bool     mColorMask[4] = { true, true, true, true };
    bool     mDepthTest = true;
    bool     mDepthWrite = true;
    uint32_t mDepthFunc = 0x0203;
    bool     mCullFace = true;
    bool     mCullFront = false;
    bool     mWireframe = false;
    uint8_t  mTopology = 0;
    uint32_t mAttributeMask = 0;
    uint32_t mZeroInstanceMask = 0;
    uint32_t mColorAttachments = 1;
    bool     mCoverageAttachment = false;
    float    mDepthBiasConstant = 0.f;
    float    mDepthBiasSlope = 0.f;
    bool     mDepthClamp = false;

    uint64_t hash() const;
    bool operator==(const WolfVkPipelineState& o) const;
};

class WolfVkPipelineCache
{
public:
    WolfVkPipelineCache() = default;
    ~WolfVkPipelineCache();
    WolfVkPipelineCache(const WolfVkPipelineCache&) = delete;
    WolfVkPipelineCache& operator=(const WolfVkPipelineCache&) = delete;

    void init(WolfVkDevice& device, const std::string& disk_file = std::string());
    void saveIfDue(double now_seconds);
    void destroy();
    void abandon();
    VkPipeline get(const WolfVkProgram& program, const WolfVkPipelineState& state, VkRenderPass render_pass);
    uint32_t pipelineCount() const;
    static void forgetRenderPass(VkRenderPass pass);
    static void forgetProgram(const WolfVkProgram* program);

private:
    bool ensureHandle();
    WolfCoreVkPipelineCache* mImpl = nullptr;
};

#endif // WOLF_VK_PIPELINE_H
