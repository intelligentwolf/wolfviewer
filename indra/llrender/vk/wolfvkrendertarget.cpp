/**
 * @file wolfvkrendertarget.cpp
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

#include "linden_common.h"
#include "wolfvkrendertarget.h"
#include "wolfvkdevice.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"
#include <cstring>

namespace
{
    void WOLFCORE_CALL rtBytesSink(const uint8_t* data, size_t size, void* user_data)
    {
        auto* out = static_cast<std::vector<uint8_t>*>(user_data);
        if (out && data && size > 0u) out->assign(data, data + size);
        else if (out) out->clear();
    }
}

WolfVkRenderTarget::~WolfVkRenderTarget()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->rt_destroy_handle(mImpl);
        }
        mImpl = nullptr;
    }
}

bool WolfVkRenderTarget::ensureHandle()
{
    if (mImpl) return true;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return false;
    mImpl = vk->rt_create_handle();
    return mImpl != nullptr;
}

void WolfVkRenderTarget::syncState()
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        std::memset(&mInfo, 0, sizeof(mInfo));
        mColorViews.clear();
        mDepthView.reset();
        return;
    }
    vk->rt_get_info(mImpl, &mInfo);

    mColorViews.resize(mInfo.num_textures);
    for (uint32_t i = 0; i < mInfo.num_textures; ++i)
    {
        if (!mColorViews[i]) mColorViews[i].reset(new WolfVkImage());
        mColorViews[i]->attachNonOwned(vk->rt_get_image(mImpl, i));
    }

    WolfCoreVkImage* d_native = vk->rt_get_depth_image(mImpl);
    if (mExternalDepth)
    {
        mExternalDepth->refreshInfo();
        mDepthView.reset();
    }
    else if (d_native)
    {
        if (!mDepthView) mDepthView.reset(new WolfVkImage());
        mDepthView->attachNonOwned(d_native);
    }
    else
    {
        mDepthView.reset();
    }
}

void WolfVkRenderTarget::init(WolfVkDevice& device)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (vk && dev_handle && ensureHandle())
    {
        vk->rt_init(mImpl, dev_handle);
    }
}

bool WolfVkRenderTarget::allocate(uint32_t resx, uint32_t resy, uint32_t gl_color_fmt, bool depth, bool shared, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "render target not initialized";
        return false;
    }
    mExternalDepth = nullptr;
    char err[512] = {};
    const bool ok = vk->rt_allocate(mImpl, resx, resy, gl_color_fmt, depth ? 1u : 0u, shared ? 1u : 0u, err, sizeof(err)) != 0u;
    syncState();
    if (!ok) error = WolfVkCast::copyError(err, "render target allocate failed");
    return ok;
}

bool WolfVkRenderTarget::addColorAttachment(uint32_t gl_color_fmt, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "render target not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->rt_add_color_attachment(mImpl, gl_color_fmt, err, sizeof(err)) != 0u;
    syncState();
    if (!ok) error = WolfVkCast::copyError(err, "addColorAttachment failed");
    return ok;
}

bool WolfVkRenderTarget::allocateDepth(std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "render target not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->rt_allocate_depth(mImpl, err, sizeof(err)) != 0u;
    syncState();
    if (!ok) error = WolfVkCast::copyError(err, "allocateDepth failed");
    return ok;
}

void WolfVkRenderTarget::setExternalDepth(WolfVkImage* depth)
{
    mExternalDepth = depth;
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->rt_set_external_depth(mImpl, depth ? depth->nativeHandle() : nullptr);
    }
    syncState();
}

void WolfVkRenderTarget::release()
{
    mExternalDepth = nullptr;
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->rt_release(mImpl);
    }
    syncState();
}

bool WolfVkRenderTarget::resize(uint32_t resx, uint32_t resy, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "render target not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->rt_resize(mImpl, resx, resy, err, sizeof(err)) != 0u;
    syncState();
    if (!ok) error = WolfVkCast::copyError(err, "render target resize failed");
    return ok;
}

bool WolfVkRenderTarget::addExternalColorAttachment(WolfVkImage* image, std::string& error)
{
    return addExternalLayerAttachment(image, 0, error);
}

bool WolfVkRenderTarget::addExternalLayerAttachment(WolfVkImage* image, uint32_t layer, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "render target not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->rt_add_external_layer_attachment(mImpl, image ? image->nativeHandle() : nullptr, layer, err, sizeof(err)) != 0u;
    syncState();
    if (!ok) error = WolfVkCast::copyError(err, "addExternalLayerAttachment failed");
    return ok;
}

void WolfVkRenderTarget::setColorLayout(VkImageLayout layout)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->rt_set_color_layout(mImpl, static_cast<uint32_t>(layout));
    }
    syncState();
}

bool WolfVkRenderTarget::ensurePass(std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "render target not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->rt_ensure_pass(mImpl, err, sizeof(err)) != 0u;
    syncState();
    if (!ok) error = WolfVkCast::copyError(err, "ensurePass failed");
    return ok;
}

VkRenderPass WolfVkRenderTarget::renderPass(bool depth_read_only) const
{
    return WolfVkCast::fromU64<VkRenderPass>(
        (depth_read_only && mInfo.render_pass_ro != 0u) ? mInfo.render_pass_ro : mInfo.render_pass_rw);
}

VkFramebuffer WolfVkRenderTarget::framebuffer() const
{
    return WolfVkCast::fromU64<VkFramebuffer>(mInfo.framebuffer);
}

VkFormat WolfVkRenderTarget::colorFormat(uint32_t i) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? static_cast<VkFormat>(vk->rt_color_format(mImpl, i)) : VK_FORMAT_UNDEFINED;
}

void WolfVkRenderTarget::begin(VkCommandBuffer cmd, bool clear_color, bool clear_depth, const float clear_rgba[4], float depth_value,
                               const VkRect2D* viewport, bool secondary_contents,
                               VkRenderPass* out_active_pass, VkFramebuffer* out_active_fb,
                               bool depth_read_only)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl) return;
    uint64_t ap = 0, af = 0;
    vk->rt_begin(mImpl, static_cast<void*>(cmd),
                 clear_color ? 1u : 0u, clear_depth ? 1u : 0u, clear_rgba, depth_value,
                 viewport ? 1u : 0u,
                 viewport ? viewport->offset.x : 0,
                 viewport ? viewport->offset.y : 0,
                 viewport ? viewport->extent.width : 0u,
                 viewport ? viewport->extent.height : 0u,
                 secondary_contents ? 1u : 0u,
                 out_active_pass ? &ap : nullptr,
                 out_active_fb ? &af : nullptr,
                 depth_read_only ? 1u : 0u);
    if (out_active_pass) *out_active_pass = WolfVkCast::fromU64<VkRenderPass>(ap);
    if (out_active_fb)   *out_active_fb   = WolfVkCast::fromU64<VkFramebuffer>(af);
    syncState();
}

void WolfVkRenderTarget::end(VkCommandBuffer cmd)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->rt_end(mImpl, static_cast<void*>(cmd));
    }
    syncState();
}

bool WolfVkRenderTarget::readPixels(uint32_t attachment, std::vector<uint8_t>& out, std::string& error)
{
    out.clear();
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "render target not initialized";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->rt_read_pixels(mImpl, attachment, &rtBytesSink, &out, err, sizeof(err)) != 0u;
    syncState();
    if (!ok) error = WolfVkCast::copyError(err, "readPixels failed");
    return ok;
}
