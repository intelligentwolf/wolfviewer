/**
 * @file wolfvkdevice.cpp
 * @brief Thin PIMPL facade over WolfCore's Vulkan device implementation.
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
#include "wolfvkdevice.h"
#include "wolfvkbuffer.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"
#include <cstring>
#include <memory>

WolfVkDevice gWolfVkDevice;

namespace
{
    void hydratePhysicalDevice(const WolfCoreVkPhysicalDeviceInfo& src, WolfVkPhysicalDeviceInfo& dst)
    {
        dst = WolfVkPhysicalDeviceInfo{};
        dst.mHandle                                        = static_cast<VkPhysicalDevice>(src.handle);
        dst.mGraphicsPresentFamily                         = src.graphics_present_family;
        dst.mProperties.vendorID                           = src.vendor_id;
        dst.mProperties.deviceID                           = src.device_id;
        dst.mProperties.deviceType                         = static_cast<VkPhysicalDeviceType>(src.device_type);
        dst.mProperties.apiVersion                         = src.api_version;
        dst.mProperties.limits.maxSamplerAnisotropy        = src.max_sampler_anisotropy;
        dst.mProperties.limits.timestampPeriod             = src.timestamp_period;
        dst.mProperties.limits.minUniformBufferOffsetAlignment = static_cast<VkDeviceSize>(src.min_uniform_buffer_offset_alignment);
        static_assert(sizeof(dst.mProperties.deviceName) == sizeof(src.name), "deviceName size mismatch");
        std::memcpy(dst.mProperties.deviceName, src.name, sizeof(dst.mProperties.deviceName));
        dst.mDriver.driverID                               = static_cast<VkDriverId>(src.driver_id);
        std::memcpy(dst.mIds.deviceUUID, src.device_uuid, VK_UUID_SIZE);
        dst.mHasSwapchain                                  = src.has_swapchain != 0u;
        dst.mHasTimelineSemaphore                          = src.has_timeline_semaphore != 0u;
        dst.mHasPortabilitySubset                          = src.has_portability_subset != 0u;
        dst.mHasDriverProperties                           = src.has_driver_properties != 0u;
        dst.mHasDedicatedAllocation                        = src.has_dedicated_allocation != 0u;
        dst.mHasExternalSharing                            = src.has_external_sharing != 0u;
        dst.mHasDepthClipControl                           = src.has_depth_clip_control != 0u;
        dst.mHasImageCompressionControl                    = src.has_image_compression_control != 0u;
        dst.mImageCompressionControlFeature                = src.image_compression_control_feature != 0u;
        dst.mTriangleFans                                  = src.triangle_fans != 0u;
        dst.mMinVertexStrideAlignment                      = src.min_vertex_stride_alignment;
        dst.mHasHostQueryReset                             = src.has_host_query_reset != 0u;
        dst.mHasUpdateAfterBindSamplers                    = src.has_update_after_bind_samplers != 0u;
        dst.mMaxUpdateAfterBindPerStageSamplers            = src.max_update_after_bind_per_stage_samplers;
        dst.mMaxUpdateAfterBindPerStageSampledImages       = src.max_update_after_bind_per_stage_sampled_images;
        dst.mMaxUpdateAfterBindPerStageResources           = src.max_update_after_bind_per_stage_resources;
        dst.mMaxUpdateAfterBindDescriptorSetSamplers       = src.max_update_after_bind_descriptor_set_samplers;
        dst.mMaxUpdateAfterBindDescriptorSetSampledImages  = src.max_update_after_bind_descriptor_set_sampled_images;
        dst.mCachedDriver                                  = src.driver_string;
        dst.mCachedApiVersion                              = src.api_version_string;
        dst.mCachedType                                    = src.type_string[0] ? src.type_string : "other";
        dst.mCachedSwapchainMaint                          = src.swapchain_maintenance1;
        dst.mSwapchainMaintenance1                         = dst.mCachedSwapchainMaint.empty() ? nullptr : dst.mCachedSwapchainMaint.c_str();
        dst.mIsIntegrated                                  = src.is_integrated != 0u;
        dst.mIsLegacyIntelIntegrated                       = src.is_legacy_intel_integrated != 0u;

        if (dst.mHandle != VK_NULL_HANDLE)
        {
            if (gVk.vkGetPhysicalDeviceProperties)
            {
                gVk.vkGetPhysicalDeviceProperties(dst.mHandle, &dst.mProperties);
            }
            if (gVk.vkGetPhysicalDeviceMemoryProperties)
            {
                gVk.vkGetPhysicalDeviceMemoryProperties(dst.mHandle, &dst.mMemory);
            }
            if (gVk.vkGetPhysicalDeviceQueueFamilyProperties)
            {
                uint32_t qf_count = 0;
                gVk.vkGetPhysicalDeviceQueueFamilyProperties(dst.mHandle, &qf_count, nullptr);
                if (qf_count > 0)
                {
                    dst.mQueueFamilies.resize(qf_count);
                    gVk.vkGetPhysicalDeviceQueueFamilyProperties(dst.mHandle, &qf_count, dst.mQueueFamilies.data());
                }
            }
        }
    }

    void fillFrame(const WolfCoreVkFrameInfo& src, WolfVkDevice::Frame& dst)
    {
        dst.mPool           = WolfVkCast::fromU64<VkCommandPool>(src.cmd_pool);
        dst.mCmd            = static_cast<VkCommandBuffer>(src.cmd);
        dst.mPreCmd         = static_cast<VkCommandBuffer>(src.pre_cmd);
        dst.mPreCmdActive   = src.pre_cmd_active != 0u;
        dst.mFence          = WolfVkCast::fromU64<VkFence>(src.fence);
        dst.mAcquire        = WolfVkCast::fromU64<VkSemaphore>(src.acquire_semaphore);
        dst.mTimelineValue  = src.timeline_value;
        dst.mSubmitted      = src.submitted != 0u;
        dst.mFenceSubmitted = src.fence_submitted != 0u;
    }

    struct ExtraSyncBuf
    {
        std::vector<uint64_t> waits;
        std::vector<uint32_t> wait_stages;
        std::vector<uint64_t> signals;
        WolfCoreVkExtraSync   c{};

        explicit ExtraSyncBuf(const WolfVkDevice::ExtraSync& s)
        {
            waits.reserve(s.mWaits.size());
            for (VkSemaphore w : s.mWaits) waits.push_back(WolfVkCast::toU64(w));
            wait_stages.reserve(s.mWaitStages.size());
            for (VkPipelineStageFlags st : s.mWaitStages) wait_stages.push_back(static_cast<uint32_t>(st));
            signals.reserve(s.mSignals.size());
            for (VkSemaphore sig : s.mSignals) signals.push_back(WolfVkCast::toU64(sig));
            c.waits            = waits.empty() ? nullptr : waits.data();
            c.wait_count       = static_cast<uint32_t>(waits.size());
            c.wait_stages      = wait_stages.empty() ? nullptr : wait_stages.data();
            c.wait_stage_count = static_cast<uint32_t>(wait_stages.size());
            c.signals          = signals.empty() ? nullptr : signals.data();
            c.signal_count     = static_cast<uint32_t>(signals.size());
        }
    };

    struct DeferredFnWrap
    {
        std::function<void()> fn;
    };

    void WOLFCORE_CALL deferredBridgeCb(void* user_data, uint8_t invoke_vk)
    {
        std::unique_ptr<DeferredFnWrap> wrap(static_cast<DeferredFnWrap*>(user_data));
        if (invoke_vk != 0u && wrap && wrap->fn)
        {
            wrap->fn();
        }
    }
}

WolfVkDevice::~WolfVkDevice()
{
    destroy();
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->device_destroy_handle(mImpl);
        }
        mImpl = nullptr;
    }
}

bool WolfVkDevice::ensureHandle()
{
    if (mImpl) return true;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return false;
    mImpl = vk->device_create();
    if (mImpl)
    {
        mAllocator.setNativeHandle(vk->device_get_allocator(mImpl));
    }
    return mImpl != nullptr;
}

void WolfVkDevice::refreshCaps()
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        std::memset(&mCaps, 0, sizeof(mCaps));
        return;
    }
    vk->device_get_caps(mImpl, &mCaps);
}

void WolfVkDevice::refreshDevices(bool refresh_physical_list)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        mPhysicalDevices.clear();
        mChosen = WolfVkPhysicalDeviceInfo{};
        return;
    }
    if (refresh_physical_list)
    {
        const uint32_t count = vk->device_get_physical_device_count(mImpl);
        mPhysicalDevices.resize(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            WolfCoreVkPhysicalDeviceInfo info{};
            if (vk->device_get_physical_device_info(mImpl, i, &info) != 0u)
            {
                hydratePhysicalDevice(info, mPhysicalDevices[i]);
            }
        }
    }
    WolfCoreVkPhysicalDeviceInfo chosen{};
    vk->device_get_chosen_info(mImpl, &chosen);
    hydratePhysicalDevice(chosen, mChosen);
}

bool WolfVkDevice::createInstance(const Config& config, std::string& error)
{
    mConfig = config;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !ensureHandle())
    {
        error = "WolfCore Vulkan runtime not available";
        return false;
    }
    WolfCoreVkDeviceConfig c{};
    c.validation          = config.mValidation ? 1u : 0u;
    c.device_override     = config.mDeviceOverride.c_str();
    c.have_gl_device_uuid = config.mHaveGLDeviceUUID ? 1u : 0u;
    std::memcpy(c.gl_device_uuid, config.mGLDeviceUUID, VK_UUID_SIZE);
    c.gl_vendor_id        = config.mGLVendorID;
    c.gl_renderer         = config.mGLRenderer.c_str();
    c.frames_in_flight    = config.mFramesInFlight;
    c.application_name    = config.mApplicationName.c_str();
    c.application_version = config.mApplicationVersion;

    char err[512] = {};
    const bool ok = vk->device_create_instance(mImpl, &c, err, sizeof(err)) != 0u;
    WolfVkLoader::syncFunctions();
    refreshCaps();
    refreshDevices(true);
    if (!ok) error = WolfVkCast::copyError(err, "vkCreateInstance failed");
    return ok;
}

bool WolfVkDevice::chooseOnly(VkSurfaceKHR surface, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "WolfVkDevice not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->device_choose_only(mImpl, WolfVkCast::toU64(surface), err, sizeof(err)) != 0u;
    refreshCaps();
    refreshDevices(false);
    if (!ok) error = WolfVkCast::copyError(err, "no suitable Vulkan GPU");
    return ok;
}

bool WolfVkDevice::createDevice(VkSurfaceKHR surface, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "WolfVkDevice not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->device_create_device(mImpl, WolfVkCast::toU64(surface), err, sizeof(err)) != 0u;
    WolfVkLoader::syncFunctions();
    refreshCaps();
    refreshDevices(false);
    if (!ok) error = WolfVkCast::copyError(err, "vkCreateDevice failed");
    return ok;
}

void WolfVkDevice::destroy()
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (vk && mImpl)
    {
        vk->device_destroy(mImpl);
        WolfVkLoader::syncFunctions();
        refreshCaps();
        refreshDevices(true);
    }
}

void WolfVkDevice::abandon(const std::string& why)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->device_abandon(mImpl, why.c_str());
    }
    refreshCaps();
}

void WolfVkDevice::setStagingRing(WolfVkStagingRing* ring)
{
    mStagingRing = ring;
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->device_set_staging_ring(mImpl, ring ? ring->nativeHandle() : nullptr);
    }
}

void WolfVkDevice::setFramesInFlight(uint32_t count)
{
    mConfig.mFramesInFlight = count;
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (ensureHandle())
        {
            vk->device_set_frames_in_flight(mImpl, count);
            refreshCaps();
        }
    }
}

WolfVkDevice::Frame& WolfVkDevice::beginFrame()
{
    mCurrentFrame = Frame{};
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            WolfCoreVkFrameInfo f{};
            vk->device_begin_frame(mImpl, &f);
            fillFrame(f, mCurrentFrame);
            refreshCaps();
        }
    }
    return mCurrentFrame;
}

void WolfVkDevice::flushDeferred()
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->device_flush_deferred(mImpl);
    }
}

bool WolfVkDevice::endFrame(bool wait_acquire, VkSemaphore render_done, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no device";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->device_end_frame(mImpl, wait_acquire ? 1u : 0u, WolfVkCast::toU64(render_done), nullptr, err, sizeof(err)) != 0u;
    refreshCaps();
    if (!ok) error = WolfVkCast::copyError(err, "endFrame failed");
    return ok;
}

bool WolfVkDevice::endFrame(bool wait_acquire, VkSemaphore render_done, const ExtraSync& extra, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no device";
        return false;
    }
    ExtraSyncBuf sync(extra);
    char err[512] = {};
    const bool ok = vk->device_end_frame(mImpl, wait_acquire ? 1u : 0u, WolfVkCast::toU64(render_done), &sync.c, err, sizeof(err)) != 0u;
    refreshCaps();
    if (!ok) error = WolfVkCast::copyError(err, "endFrame failed");
    return ok;
}

WolfVkDevice::Frame& WolfVkDevice::currentFrame()
{
    mCurrentFrame = Frame{};
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            WolfCoreVkFrameInfo f{};
            vk->device_current_frame(mImpl, &f);
            fillFrame(f, mCurrentFrame);
        }
    }
    return mCurrentFrame;
}

bool WolfVkDevice::checkOrWaitFrameSubmit(uint64_t submit_frame_counter, uint64_t timeline_value, uint32_t frame_slot, uint64_t timeout_ns, bool& out_done)
{
    out_done = false;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl) return false;
    uint8_t done = 0u;
    const bool ok = vk->device_check_or_wait_frame_submit(mImpl, submit_frame_counter, timeline_value, frame_slot, timeout_ns, &done) != 0u;
    out_done = done != 0u;
    refreshCaps();
    return ok;
}

void WolfVkDevice::deferDestroy(std::function<void()> destroy_fn)
{
    if (!destroy_fn) return;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (vk && mImpl)
    {
        auto* wrap = new DeferredFnWrap{ std::move(destroy_fn) };
        vk->device_defer_destroy(mImpl, &deferredBridgeCb, wrap);
    }
    else
    {
        destroy_fn();
    }
}

VkCommandBuffer WolfVkDevice::beginOneTime()
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) return static_cast<VkCommandBuffer>(vk->device_begin_one_time(mImpl));
    }
    return VK_NULL_HANDLE;
}

bool WolfVkDevice::endOneTimeAndWait(VkCommandBuffer cmd, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no device";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->device_end_one_time_and_wait(mImpl, static_cast<void*>(cmd), err, sizeof(err)) != 0u;
    refreshCaps();
    if (!ok) error = WolfVkCast::copyError(err, "endOneTimeAndWait failed");
    return ok;
}

void WolfVkDevice::takeOneTimeStats(uint32_t& count, double& ms)
{
    count = 0;
    ms = 0.0;
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->device_take_one_time_stats(mImpl, &count, &ms);
    }
}

void WolfVkDevice::setCompressionQueryWanted(bool on)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        vk->device_set_compression_query_wanted(on ? 1u : 0u);
    }
}

bool WolfVkDevice::exportMemory(VkDeviceMemory memory, ExternalHandle& out, std::string& error)
{
    out = ExternalHandle{};
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no device";
        return false;
    }
    WolfCoreVkExternalHandle ch{};
    ch.fd = -1;
    char err[512] = {};
    const bool ok = vk->device_export_memory(mImpl, WolfVkCast::toU64(memory), &ch, err, sizeof(err)) != 0u;
    out.mFd    = ch.fd;
    out.mWin32 = ch.win32;
    if (!ok) error = WolfVkCast::copyError(err, "exportMemory failed");
    return ok;
}

bool WolfVkDevice::createExportedSemaphore(VkSemaphore& out, ExternalHandle& handle, std::string& error)
{
    out = VK_NULL_HANDLE;
    handle = ExternalHandle{};
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no device";
        return false;
    }
    uint64_t sem_u64 = 0;
    WolfCoreVkExternalHandle ch{};
    ch.fd = -1;
    char err[512] = {};
    const bool ok = vk->device_create_exported_semaphore(mImpl, &sem_u64, &ch, err, sizeof(err)) != 0u;
    out          = WolfVkCast::fromU64<VkSemaphore>(sem_u64);
    handle.mFd   = ch.fd;
    handle.mWin32 = ch.win32;
    if (!ok) error = WolfVkCast::copyError(err, "createExportedSemaphore failed");
    return ok;
}

void WolfVkDevice::closeExternalHandle(ExternalHandle& handle)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            WolfCoreVkExternalHandle ch{};
            ch.fd    = handle.mFd;
            ch.win32 = handle.mWin32;
            vk->device_close_external_handle(mImpl, &ch);
            handle.mFd    = ch.fd;
            handle.mWin32 = ch.win32;
            return;
        }
    }
    handle = ExternalHandle{};
}

VkCommandBuffer WolfVkDevice::beginMidFrame()
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) return static_cast<VkCommandBuffer>(vk->device_begin_mid_frame(mImpl));
    }
    return VK_NULL_HANDLE;
}

VkCommandBuffer WolfVkDevice::prePassTransferCmd()
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) return static_cast<VkCommandBuffer>(vk->device_pre_pass_transfer_cmd(mImpl));
    }
    return VK_NULL_HANDLE;
}

bool WolfVkDevice::submitMidFrame(VkCommandBuffer cmd, const ExtraSync& extra, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no device";
        return false;
    }
    ExtraSyncBuf sync(extra);
    char err[512] = {};
    const bool ok = vk->device_submit_mid_frame(mImpl, static_cast<void*>(cmd), &sync.c, err, sizeof(err)) != 0u;
    refreshCaps();
    if (!ok) error = WolfVkCast::copyError(err, "submitMidFrame failed");
    return ok;
}

void WolfVkDevice::discardMidFrame(VkCommandBuffer cmd)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->device_discard_mid_frame(mImpl, static_cast<void*>(cmd));
    }
}

bool WolfVkDevice::submitSync(VkCommandBuffer cmd, const ExtraSync& extra, bool wait, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no device";
        return false;
    }
    ExtraSyncBuf sync(extra);
    char err[512] = {};
    const bool ok = vk->device_submit_sync(mImpl, static_cast<void*>(cmd), &sync.c, wait ? 1u : 0u, err, sizeof(err)) != 0u;
    refreshCaps();
    if (!ok) error = WolfVkCast::copyError(err, "submitSync failed");
    return ok;
}

bool WolfVkDevice::submitTracked(VkCommandBuffer cmd, const ExtraSync& extra, VkFence fence, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no device";
        return false;
    }
    ExtraSyncBuf sync(extra);
    char err[512] = {};
    const bool ok = vk->device_submit_tracked(mImpl, static_cast<void*>(cmd), &sync.c, WolfVkCast::toU64(fence), err, sizeof(err)) != 0u;
    refreshCaps();
    if (!ok) error = WolfVkCast::copyError(err, "submitTracked failed");
    return ok;
}

void WolfVkDevice::waitIdleAndFlushDeferred()
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->device_wait_idle_and_flush_deferred(mImpl);
    }
    refreshCaps();
}

bool WolfVkDevice::waitIdle()
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            const bool ok = vk->device_wait_idle(mImpl) != 0u;
            refreshCaps();
            return ok;
        }
    }
    return true;
}

bool WolfVkDevice::queueWaitIdleBounded(const char* what)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            const bool ok = vk->device_queue_wait_idle_bounded(mImpl, what) != 0u;
            refreshCaps();
            return ok;
        }
    }
    return true;
}

std::string WolfVkDevice::hungReason() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            char buf[512] = {};
            const int32_t len = vk->device_get_hung_reason(mImpl, buf, sizeof(buf));
            if (len > 0) return std::string(buf, static_cast<size_t>(std::min<int32_t>(len, sizeof(buf) - 1)));
        }
    }
    return std::string();
}

void WolfVkDevice::declareHung(const std::string& reason)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->device_declare_hung(mImpl, reason.c_str());
    }
    refreshCaps();
}

bool WolfVkDevice::lost(VkResult res, const char* what)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            const bool is_lost = vk->device_lost(mImpl, static_cast<int32_t>(res), what) != 0u;
            refreshCaps();
            return is_lost;
        }
    }
    return false;
}

const std::string& WolfVkDevice::lastValidationMessage() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            char buf[1024] = {};
            const int32_t len = vk->device_get_last_validation_message(mImpl, buf, sizeof(buf));
            if (len > 0) mLastValidationCache.assign(buf, static_cast<size_t>(std::min<int32_t>(len, sizeof(buf) - 1)));
            else mLastValidationCache.clear();
        }
    }
    return mLastValidationCache;
}

std::string WolfVkDevice::aboutLine() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            char buf[512] = {};
            const int32_t len = vk->device_get_about_line(mImpl, buf, sizeof(buf));
            if (len > 0) return std::string(buf, static_cast<size_t>(std::min<int32_t>(len, sizeof(buf) - 1)));
        }
    }
    return std::string();
}

void WolfVkDevice::onValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types, const char* id, const char* message)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->device_on_validation_message(mImpl, static_cast<uint32_t>(severity), static_cast<uint32_t>(types), id, message);
    }
    refreshCaps();
}
