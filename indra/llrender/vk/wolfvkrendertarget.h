/**
 * @file wolfvkrendertarget.h
 * @brief Thin PIMPL facade over WolfCore's Vulkan render target implementation.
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

#ifndef WOLF_VK_RENDER_TARGET_H
#define WOLF_VK_RENDER_TARGET_H

#include "wolfvkimage.h"
#include "wolfcore_api.h"
#include <memory>
#include <string>
#include <vector>

struct WolfCoreVkRenderTarget;
class WolfVkDevice;

class WolfVkRenderTarget
{
public:
    static constexpr uint32_t MAX_COLOR_ATTACHMENTS = 8;

    WolfVkRenderTarget() = default;
    ~WolfVkRenderTarget();
    WolfVkRenderTarget(const WolfVkRenderTarget&) = delete;
    WolfVkRenderTarget& operator=(const WolfVkRenderTarget&) = delete;

    void init(WolfVkDevice& device);
    WolfCoreVkRenderTarget* nativeHandle() const { return mImpl; }

    bool allocate(uint32_t resx, uint32_t resy, uint32_t gl_color_fmt, bool depth, bool shared, std::string& error);
    bool addColorAttachment(uint32_t gl_color_fmt, std::string& error);
    bool allocateDepth(std::string& error);
    void setExternalDepth(WolfVkImage* depth);
    void release();
    bool resize(uint32_t resx, uint32_t resy, std::string& error);

    bool isComplete() const { return mInfo.is_complete != 0u; }
    uint32_t getWidth() const { return mInfo.width; }
    uint32_t getHeight() const { return mInfo.height; }
    uint32_t getNumTextures() const { return mInfo.num_textures; }
    VkImageLayout colorLayout() const { return static_cast<VkImageLayout>(mInfo.color_layout); }
    WolfVkImage* image(uint32_t i) { return i < mColorViews.size() ? mColorViews[i].get() : nullptr; }
    bool addExternalColorAttachment(WolfVkImage* image, std::string& error);
    bool addExternalLayerAttachment(WolfVkImage* image, uint32_t layer, std::string& error);
    void setColorLayout(VkImageLayout layout);
    WolfVkImage* depthImage() { return mExternalDepth ? mExternalDepth : mDepthView.get(); }
    bool ensurePass(std::string& error);
    VkRenderPass renderPass(bool depth_read_only = false) const;
    VkFramebuffer framebuffer() const;
    VkFormat colorFormat(uint32_t i) const;
    bool hasDepth() const { return mInfo.has_depth != 0u; }

    void begin(VkCommandBuffer cmd, bool clear_color, bool clear_depth, const float clear_rgba[4], float depth_value,
               const VkRect2D* viewport = nullptr, bool secondary_contents = false,
               VkRenderPass* out_active_pass = nullptr, VkFramebuffer* out_active_fb = nullptr,
               bool depth_read_only = false);
    void end(VkCommandBuffer cmd);

    bool readPixels(uint32_t attachment, std::vector<uint8_t>& out, std::string& error);

private:
    bool ensureHandle();
    void syncState();

    WolfCoreVkRenderTarget*                   mImpl = nullptr;
    WolfCoreVkRenderTargetInfo                mInfo{};
    std::vector<std::unique_ptr<WolfVkImage>> mColorViews;
    std::unique_ptr<WolfVkImage>              mDepthView;
    WolfVkImage*                              mExternalDepth = nullptr;
};

#endif // WOLF_VK_RENDER_TARGET_H
