/**
 * @file wolfvkswapchain.cpp
 * @brief Thin PIMPL facade over WolfCore's Vulkan swapchain implementation.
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
#include "wolfvkswapchain.h"
#include "wolfvkdevice.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"
#include <cstring>

WolfVkSwapchain::~WolfVkSwapchain()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->swapchain_destroy_handle(mImpl);
        }
        mImpl = nullptr;
    }
}

bool WolfVkSwapchain::ensureHandle()
{
    if (mImpl) return true;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return false;
    mImpl = vk->swapchain_create_handle();
    return mImpl != nullptr;
}

void WolfVkSwapchain::refreshInfo()
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        std::memset(&mInfo, 0, sizeof(mInfo));
        return;
    }
    vk->swapchain_get_info(mImpl, &mInfo);
}

bool WolfVkSwapchain::create(WolfVkDevice& device, VkSurfaceKHR surface, uint32_t width, uint32_t height, bool vsync, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle || !ensureHandle())
    {
        error = "WolfCore Vulkan runtime not available";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->swapchain_create(mImpl, dev_handle, WolfVkCast::toU64(surface), width, height, vsync ? 1u : 0u, err, sizeof(err)) != 0u;
    refreshInfo();
    if (!ok) error = WolfVkCast::copyError(err, "swapchain create failed");
    return ok;
}

bool WolfVkSwapchain::recreate(uint32_t width, uint32_t height, bool vsync, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "swapchain not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->swapchain_recreate(mImpl, width, height, vsync ? 1u : 0u, err, sizeof(err)) != 0u;
    refreshInfo();
    if (!ok) error = WolfVkCast::copyError(err, "swapchain recreate failed");
    return ok;
}

void WolfVkSwapchain::setPresentModeOverride(VkPresentModeKHR mode)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (vk && ensureHandle())
    {
        vk->swapchain_set_present_mode_override(mImpl, static_cast<uint32_t>(mode));
    }
}

bool WolfVkSwapchain::destroy()
{
    bool clean = true;
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            clean = vk->swapchain_destroy(mImpl) != 0u;
        }
    }
    refreshInfo();
    return clean;
}

void WolfVkSwapchain::forget()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->swapchain_forget(mImpl);
    }
    refreshInfo();
}

bool WolfVkSwapchain::acquire(VkSemaphore signal, uint32_t& image_index, bool& out_of_date, bool& timed_out, std::string& error)
{
    image_index = 0;
    out_of_date = false;
    timed_out = false;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "swapchain not initialized";
        return false;
    }
    uint8_t ood = 0u, to = 0u;
    char err[512] = {};
    const bool ok = vk->swapchain_acquire(mImpl, WolfVkCast::toU64(signal), &image_index, &ood, &to, err, sizeof(err)) != 0u;
    out_of_date = ood != 0u;
    timed_out = to != 0u;
    if (!ok && !out_of_date && !timed_out) error = WolfVkCast::copyError(err, "swapchain acquire failed");
    return ok;
}

bool WolfVkSwapchain::present(VkQueue queue, VkSemaphore render_done, uint32_t image_index, bool& out_of_date, std::string& error)
{
    out_of_date = false;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "swapchain not initialized";
        return false;
    }
    uint8_t ood = 0u;
    char err[512] = {};
    const bool ok = vk->swapchain_present(mImpl, static_cast<void*>(queue), WolfVkCast::toU64(render_done), image_index, &ood, err, sizeof(err)) != 0u;
    out_of_date = ood != 0u;
    if (!ok && !out_of_date) error = WolfVkCast::copyError(err, "swapchain present failed");
    return ok;
}

VkImage WolfVkSwapchain::image(uint32_t i) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? WolfVkCast::fromU64<VkImage>(vk->swapchain_get_image(mImpl, i)) : VK_NULL_HANDLE;
}

VkImageView WolfVkSwapchain::view(uint32_t i) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? WolfVkCast::fromU64<VkImageView>(vk->swapchain_get_view(mImpl, i)) : VK_NULL_HANDLE;
}

VkSemaphore WolfVkSwapchain::renderDone(uint32_t i) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? WolfVkCast::fromU64<VkSemaphore>(vk->swapchain_get_render_done(mImpl, i)) : VK_NULL_HANDLE;
}

const char* WolfVkSwapchain::presentModeString() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->swapchain_present_mode_string(mImpl) : "";
}

const char* WolfVkSwapchain::formatString() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->swapchain_format_string(mImpl) : "";
}
