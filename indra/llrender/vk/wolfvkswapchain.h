/**
 * @file wolfvkswapchain.h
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

#ifndef WOLF_VK_SWAPCHAIN_H
#define WOLF_VK_SWAPCHAIN_H

#include "wolfvkloader.h"
#include "wolfcore_api.h"
#include <string>

struct WolfCoreVkSwapchain;
class WolfVkDevice;

class WolfVkSwapchain
{
public:
    static constexpr uint64_t ACQUIRE_WAIT_NS = 100ull * 1000000ull;

    WolfVkSwapchain() = default;
    ~WolfVkSwapchain();
    WolfVkSwapchain(const WolfVkSwapchain&) = delete;
    WolfVkSwapchain& operator=(const WolfVkSwapchain&) = delete;

    bool create(WolfVkDevice& device, VkSurfaceKHR surface, uint32_t width, uint32_t height, bool vsync, std::string& error);
    bool recreate(uint32_t width, uint32_t height, bool vsync, std::string& error);
    void setPresentModeOverride(VkPresentModeKHR mode);
    bool destroy();
    void forget();
    bool noSize() const { return mInfo.no_size != 0u; }

    bool acquire(VkSemaphore signal, uint32_t& image_index, bool& out_of_date, bool& timed_out, std::string& error);
    bool present(VkQueue queue, VkSemaphore render_done, uint32_t image_index, bool& out_of_date, std::string& error);

    bool isValid() const { return mInfo.is_valid != 0u; }
    VkFormat format() const { return static_cast<VkFormat>(mInfo.format); }
    VkImageUsageFlags usage() const { return static_cast<VkImageUsageFlags>(mInfo.usage); }
    bool isSrgb() const { return mInfo.is_srgb != 0u; }
    VkExtent2D extent() const { return { mInfo.extent_w, mInfo.extent_h }; }
    uint32_t imageCount() const { return mInfo.image_count; }
    VkImage image(uint32_t i) const;
    VkImageView view(uint32_t i) const;
    VkSemaphore renderDone(uint32_t i) const;
    VkPresentModeKHR presentMode() const { return static_cast<VkPresentModeKHR>(mInfo.present_mode); }
    const char* presentModeString() const;
    const char* formatString() const;

private:
    bool ensureHandle();
    void refreshInfo();

    WolfCoreVkSwapchain*    mImpl = nullptr;
    WolfCoreVkSwapchainInfo mInfo{};
};

#endif // WOLF_VK_SWAPCHAIN_H
