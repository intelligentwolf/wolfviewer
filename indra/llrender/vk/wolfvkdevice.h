/**
 * @file wolfvkdevice.h
 * @brief Thin PIMPL facade over WolfCore's Vulkan device, queues, frame sync, and physical device selection.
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

#ifndef WOLF_VK_DEVICE_H
#define WOLF_VK_DEVICE_H

#include "wolfvkloader.h"
#include "wolfvkallocator.h"
#include "wolfcore_api.h"
#include <functional>
#include <string>
#include <vector>

struct WolfCoreVkDevice;
class WolfVkStagingRing;

struct WolfVkPhysicalDeviceInfo
{
    VkPhysicalDevice                     mHandle = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties           mProperties{};
    VkPhysicalDeviceIDProperties         mIds{};
    VkPhysicalDeviceDriverProperties     mDriver{};
    VkPhysicalDeviceMemoryProperties     mMemory{};
    std::vector<VkQueueFamilyProperties> mQueueFamilies;
    bool        mHasSwapchain = false;
    bool        mHasTimelineSemaphore = false;
    bool        mHasPortabilitySubset = false;
    bool        mHasDriverProperties = false;
    bool        mHasDedicatedAllocation = false;
    bool        mHasExternalSharing = false;
    const char* mSwapchainMaintenance1 = nullptr;
    bool        mHasDepthClipControl = false;
    bool        mHasImageCompressionControl = false;
    bool        mImageCompressionControlFeature = false;
    bool        mTriangleFans = true;
    uint32_t    mMinVertexStrideAlignment = 1;
    bool        mHasHostQueryReset = false;
    bool        mHasUpdateAfterBindSamplers = false;
    uint32_t    mMaxUpdateAfterBindPerStageSamplers = 0;
    uint32_t    mMaxUpdateAfterBindPerStageSampledImages = 0;
    uint32_t    mMaxUpdateAfterBindPerStageResources = 0;
    uint32_t    mMaxUpdateAfterBindDescriptorSetSamplers = 0;
    uint32_t    mMaxUpdateAfterBindDescriptorSetSampledImages = 0;
    uint32_t    mGraphicsPresentFamily = UINT32_MAX;

    std::string mCachedDriver;
    std::string mCachedApiVersion;
    std::string mCachedType = "other";
    std::string mCachedSwapchainMaint;
    bool        mIsIntegrated = false;
    bool        mIsLegacyIntelIntegrated = false;

    std::string name() const { return mProperties.deviceName; }
    std::string driverString() const { return mCachedDriver; }
    std::string apiVersionString() const { return mCachedApiVersion; }
    const char* typeString() const { return mCachedType.c_str(); }
    bool isIntegrated() const { return mIsIntegrated; }
    bool isLegacyIntelIntegrated() const { return mIsLegacyIntelIntegrated; }
};

class WolfVkDevice
{
public:
    struct Config
    {
        bool        mValidation = false;
        std::string mDeviceOverride;
        bool        mHaveGLDeviceUUID = false;
        uint8_t     mGLDeviceUUID[VK_UUID_SIZE] = {};
        uint32_t    mGLVendorID = 0;
        std::string mGLRenderer;
        uint32_t    mFramesInFlight = 2;
        std::string mApplicationName = "WolfViewer";
        uint32_t    mApplicationVersion = 0;
    };

    static constexpr uint32_t VENDOR_NVIDIA = 0x10DE;
    static constexpr uint32_t VENDOR_AMD    = 0x1002;
    static constexpr uint32_t VENDOR_INTEL  = 0x8086;
    static constexpr uint32_t VENDOR_APPLE  = 0x106B;

    struct Frame
    {
        VkCommandPool   mPool = VK_NULL_HANDLE;
        VkCommandBuffer mCmd = VK_NULL_HANDLE;
        VkCommandBuffer mPreCmd = VK_NULL_HANDLE;
        bool            mPreCmdActive = false;
        VkFence         mFence = VK_NULL_HANDLE;
        VkSemaphore     mAcquire = VK_NULL_HANDLE;
        uint64_t        mTimelineValue = 0;
        bool            mSubmitted = false;
        bool            mFenceSubmitted = false;
    };

    WolfVkDevice() = default;
    ~WolfVkDevice();
    WolfVkDevice(const WolfVkDevice&) = delete;
    WolfVkDevice& operator=(const WolfVkDevice&) = delete;

    WolfCoreVkDevice* nativeHandle() { ensureHandle(); return mImpl; }
    WolfCoreVkDevice* nativeHandleConst() const { return mImpl; }

    bool createInstance(const Config& config, std::string& error);
    const std::vector<WolfVkPhysicalDeviceInfo>& physicalDevices() const { return mPhysicalDevices; }
    const Config& config() const { return mConfig; }
    bool chooseOnly(VkSurfaceKHR surface, std::string& error);
    bool noCandidates() const { return mCaps.no_candidates != 0u; }
    bool createDevice(VkSurfaceKHR surface, std::string& error);
    void destroy();
    void abandon(const std::string& why);

    bool hasInstance() const { return mCaps.has_instance != 0u; }
    bool hasDevice() const { return mCaps.has_device != 0u; }

    VkInstance instance() const { return static_cast<VkInstance>(mCaps.instance); }
    VkPhysicalDevice physical() const { return static_cast<VkPhysicalDevice>(mCaps.physical); }
    VkDevice device() const { return static_cast<VkDevice>(mCaps.device); }
    VkQueue queue() const { return static_cast<VkQueue>(mCaps.queue); }
    uint32_t queueFamily() const { return mCaps.queue_family; }
    const WolfVkPhysicalDeviceInfo& chosen() const { return mChosen; }
    const VkPhysicalDeviceLimits& limits() const { return mChosen.mProperties.limits; }
    bool triangleFans() const { return mCaps.triangle_fans != 0u; }
    uint32_t minVertexStrideAlignment() const { return mCaps.min_vertex_stride_alignment; }
    uint32_t apiVersion() const { return mCaps.api_version; }
    bool hasTimeline() const { return mCaps.has_timeline != 0u; }
    bool cubeArrays() const { return mCaps.cube_arrays != 0u; }
    bool depthClamp() const { return mCaps.depth_clamp != 0u; }
    bool multiDrawIndirect() const { return mCaps.multi_draw_indirect != 0u; }
    bool hostQueryReset() const { return mCaps.host_query_reset != 0u && gVk.vkResetQueryPool != nullptr; }
    bool updateAfterBindSamplers() const { return mCaps.update_after_bind_samplers != 0u; }
    uint32_t maxPerStageSamplers() const { return mCaps.max_per_stage_samplers; }
    uint32_t maxPerStageSampledImages() const { return mCaps.max_per_stage_sampled_images; }
    uint32_t maxPerStageResources() const { return mCaps.max_per_stage_resources; }
    uint32_t maxDescriptorSetSamplers() const { return mCaps.max_descriptor_set_samplers; }
    uint32_t maxDescriptorSetSampledImages() const { return mCaps.max_descriptor_set_sampled_images; }
    void setStagingRing(WolfVkStagingRing* ring);
    WolfVkStagingRing* stagingRing() const { return mStagingRing; }
    void setFramesInFlight(uint32_t count);
    bool validationEnabled() const { return mCaps.validation_enabled != 0u; }
    WolfVkAllocator& allocator() { return mAllocator; }
    uint32_t framesInFlight() const { return mCaps.frames_in_flight; }

    Frame& beginFrame();
    void flushDeferred();
    bool endFrame(bool wait_acquire, VkSemaphore render_done, std::string& error);
    Frame& currentFrame();
    uint32_t frameIndex() const { return mCaps.frame_index; }
    uint64_t frameCounter() const { return mCaps.frame_counter; }
    uint64_t lastTimelineValue() const { return mCaps.last_timeline_value; }
    bool checkOrWaitFrameSubmit(uint64_t submit_frame_counter, uint64_t timeline_value, uint32_t frame_slot, uint64_t timeout_ns, bool& out_done);

    void deferDestroy(std::function<void()> destroy);

    VkCommandBuffer beginOneTime();
    bool endOneTimeAndWait(VkCommandBuffer cmd, std::string& error);
    void takeOneTimeStats(uint32_t& count, double& ms);

    bool externalSharing() const { return mCaps.external_sharing != 0u; }
    bool presentFences() const { return mCaps.present_fences != 0u; }
    bool glDepthRange() const { return mCaps.gl_depth_range != 0u; }
    bool geometryShaders() const { return mCaps.geometry_shaders != 0u; }
    static void setCompressionQueryWanted(bool on);
    bool compressionQuery() const { return mCaps.compression_query != 0u && gVk.vkGetImageSubresourceLayout2 != nullptr; }
    VkExternalMemoryHandleTypeFlags externalHandleType() const { return static_cast<VkExternalMemoryHandleTypeFlags>(mCaps.external_handle_type); }
    struct ExternalHandle { int mFd = -1; void* mWin32 = nullptr; bool valid() const { return mFd >= 0 || mWin32 != nullptr; } };
    bool exportMemory(VkDeviceMemory memory, ExternalHandle& out, std::string& error);
    bool createExportedSemaphore(VkSemaphore& out, ExternalHandle& handle, std::string& error);
    void closeExternalHandle(ExternalHandle& handle);

    struct ExtraSync
    {
        std::vector<VkSemaphore> mWaits;
        std::vector<VkPipelineStageFlags> mWaitStages;
        std::vector<VkSemaphore> mSignals;
    };
    bool endFrame(bool wait_acquire, VkSemaphore render_done, const ExtraSync& extra, std::string& error);
    VkCommandBuffer beginMidFrame();
    VkCommandBuffer prePassTransferCmd();
    bool submitMidFrame(VkCommandBuffer cmd, const ExtraSync& extra, std::string& error);
    void discardMidFrame(VkCommandBuffer cmd);
    bool submitSync(VkCommandBuffer cmd, const ExtraSync& extra, bool wait, std::string& error);
    bool submitTracked(VkCommandBuffer cmd, const ExtraSync& extra, VkFence fence, std::string& error);

    void waitIdleAndFlushDeferred();
    bool waitIdle();
    bool queueWaitIdleBounded(const char* what);

    static constexpr uint64_t FRAME_WAIT_LIMIT_NS = 8ull * 1000000000ull;
    bool hung() const { return mCaps.hung != 0u; }
    std::string hungReason() const;
    void declareHung(const std::string& reason);
    bool lost(VkResult res, const char* what);

    uint32_t validationMessageCount() const { return mCaps.validation_messages; }
    const std::string& lastValidationMessage() const;
    std::string aboutLine() const;

    void onValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, const char* id, const char* message);

private:
    bool ensureHandle();
    void refreshCaps();
    void refreshDevices(bool refresh_physical_list);

    WolfCoreVkDevice*                   mImpl = nullptr;
    Config                              mConfig;
    WolfCoreVkDeviceCaps                mCaps{};
    WolfVkAllocator                     mAllocator;
    WolfVkStagingRing*                  mStagingRing = nullptr;
    std::vector<WolfVkPhysicalDeviceInfo> mPhysicalDevices;
    WolfVkPhysicalDeviceInfo            mChosen;
    Frame                               mCurrentFrame;
    mutable std::string                 mLastValidationCache;
};

extern WolfVkDevice gWolfVkDevice;

#endif // WOLF_VK_DEVICE_H
