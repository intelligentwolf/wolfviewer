/**
 * @file wolfvkimage.cpp
 * @brief Thin PIMPL facade over WolfCore's Vulkan textures and sampler cache.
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
#include "wolfvkimage.h"
#include "wolfvkdevice.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"
#include <cstring>

namespace
{
    WolfCoreVkImageFormat toCFmt(const WolfVkImage::Format& f)
    {
        WolfCoreVkImageFormat c{};
        c.vk_format                = static_cast<uint32_t>(f.mFormat);
        c.texel_bytes              = f.mTexelBytes;
        c.block_bytes              = f.mBlockBytes;
        c.source_channels          = f.mSourceChannels;
        c.source_bytes_per_channel = f.mSourceBytesPerChannel;
        c.expand_rgb               = f.mExpandRGB ? 1u : 0u;
        c.depth                    = f.mDepth ? 1u : 0u;
        c.stencil                  = f.mStencil ? 1u : 0u;
        c.swizzle[0]               = static_cast<uint32_t>(f.mSwizzle.r);
        c.swizzle[1]               = static_cast<uint32_t>(f.mSwizzle.g);
        c.swizzle[2]               = static_cast<uint32_t>(f.mSwizzle.b);
        c.swizzle[3]               = static_cast<uint32_t>(f.mSwizzle.a);
        return c;
    }

    WolfVkImage::Format fromCFmt(const WolfCoreVkImageFormat& c)
    {
        WolfVkImage::Format f;
        f.mFormat                = static_cast<VkFormat>(c.vk_format);
        f.mTexelBytes            = c.texel_bytes;
        f.mBlockBytes            = c.block_bytes;
        f.mSourceChannels        = c.source_channels;
        f.mSourceBytesPerChannel = c.source_bytes_per_channel;
        f.mExpandRGB             = c.expand_rgb != 0u;
        f.mDepth                 = c.depth != 0u;
        f.mStencil               = c.stencil != 0u;
        f.mSwizzle.r             = static_cast<VkComponentSwizzle>(c.swizzle[0]);
        f.mSwizzle.g             = static_cast<VkComponentSwizzle>(c.swizzle[1]);
        f.mSwizzle.b             = static_cast<VkComponentSwizzle>(c.swizzle[2]);
        f.mSwizzle.a             = static_cast<VkComponentSwizzle>(c.swizzle[3]);
        return f;
    }

    void WOLFCORE_CALL bytesSinkVec(const uint8_t* data, size_t size, void* user_data)
    {
        auto* out = static_cast<std::vector<uint8_t>*>(user_data);
        if (out && data && size > 0u)
        {
            out->assign(data, data + size);
        }
        else if (out)
        {
            out->clear();
        }
    }
}

WolfVkImage::Format WolfVkImage::formatFor(uint32_t gl_internal_format, uint32_t gl_pixel_type)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        WolfCoreVkImageFormat c{};
        vk->image_format_for(gl_internal_format, gl_pixel_type, &c);
        return fromCFmt(c);
    }
    return Format{};
}

const char* WolfVkImage::formatName(VkFormat format)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        return vk->image_format_name(static_cast<uint32_t>(format));
    }
    return "VK_FORMAT_OTHER";
}

WolfVkImage::Format WolfVkImage::sharedDepthFormat(WolfVkDevice& device, Kind kind, VkImageUsageFlags usage, uint32_t& gl_internal_format, bool& is_d24)
{
    gl_internal_format = 0;
    is_d24 = false;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle) return Format{};
    WolfCoreVkImageFormat c{};
    uint8_t d24 = 0u;
    vk->image_shared_depth_format(dev_handle, static_cast<uint32_t>(kind), static_cast<uint32_t>(usage), &c, &gl_internal_format, &d24);
    is_d24 = d24 != 0u;
    return fromCFmt(c);
}

WolfVkImage::~WolfVkImage()
{
    if (mOwnsImpl && mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->image_destroy_handle(mImpl);
        }
    }
    mImpl = nullptr;
}

bool WolfVkImage::ensureOwnedHandle()
{
    if (!mOwnsImpl)
    {
        mImpl = nullptr;
        mOwnsImpl = true;
    }
    if (mImpl) return true;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return false;
    mImpl = vk->image_create_handle();
    return mImpl != nullptr;
}

void WolfVkImage::attachNonOwned(WolfCoreVkImage* native)
{
    if (mOwnsImpl && mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->image_destroy_handle(mImpl);
    }
    mImpl = native;
    mOwnsImpl = false;
    refreshInfo();
}

void WolfVkImage::refreshInfo()
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        mImage = VK_NULL_HANDLE;
        mView = VK_NULL_HANDLE;
        mUsage = 0;
        mFormat = Format{};
        mWidth = mHeight = 0;
        mLayers = mMipLevels = 1;
        mKind = Kind::TEXTURE_2D;
        mAspect = 0;
        mLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        mAllocation = WolfVkAllocation{};
        mDedicatedAllocation = false;
        return;
    }
    WolfCoreVkImageInfo info{};
    vk->image_get_info(mImpl, &info);
    mImage                   = WolfVkCast::fromU64<VkImage>(info.image);
    mView                    = WolfVkCast::fromU64<VkImageView>(info.view);
    mUsage                   = static_cast<VkImageUsageFlags>(info.usage);
    mFormat                  = fromCFmt(info.format);
    mWidth                   = info.width;
    mHeight                  = info.height;
    mLayers                  = info.layers;
    mMipLevels               = info.mip_levels;
    mKind                    = static_cast<Kind>(info.kind);
    mAspect                  = static_cast<VkImageAspectFlags>(info.aspect);
    mLayout                  = static_cast<VkImageLayout>(info.layout);
    mAllocation.mMemory      = WolfVkCast::fromU64<VkDeviceMemory>(info.allocation.memory);
    mAllocation.mOffset      = static_cast<VkDeviceSize>(info.allocation.offset);
    mAllocation.mSize        = static_cast<VkDeviceSize>(info.allocation.size);
    mAllocation.mMapped      = info.allocation.mapped;
    mAllocation.mMemoryType  = info.allocation.memory_type;
    mAllocation.mBlock       = info.allocation.block;
    mAllocation.mDedicated   = info.allocation.dedicated != 0u;
    mAllocation.mCoherent    = info.allocation.coherent != 0u;
    mDedicatedAllocation     = info.dedicated_allocation != 0u;
}

bool WolfVkImage::create(WolfVkDevice& device, Kind kind, const Format& format, uint32_t width, uint32_t height, uint32_t layers,
                         uint32_t mip_levels, VkImageUsageFlags usage, bool dedicated, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle || !ensureOwnedHandle())
    {
        error = "WolfCore Vulkan runtime not available";
        return false;
    }
    const WolfCoreVkImageFormat cf = toCFmt(format);
    char err[512] = {};
    const bool ok = vk->image_create(mImpl, dev_handle, static_cast<uint32_t>(kind), &cf, width, height, layers, mip_levels,
                                     static_cast<uint32_t>(usage), dedicated ? 1u : 0u, err, sizeof(err)) != 0u;
    refreshInfo();
    if (!ok) error = WolfVkCast::copyError(err, "image create failed");
    return ok;
}

bool WolfVkImage::createExternal(WolfVkDevice& device, const Format& format, uint32_t width, uint32_t height, VkImageUsageFlags usage, std::string& error)
{
    return createExternal(device, Kind::TEXTURE_2D, format, width, height, 1, 1, usage, error);
}

bool WolfVkImage::createExternal(WolfVkDevice& device, Kind kind, const Format& format, uint32_t width, uint32_t height, uint32_t layers,
                                 uint32_t mip_levels, VkImageUsageFlags usage, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle || !ensureOwnedHandle())
    {
        error = "WolfCore Vulkan runtime not available";
        return false;
    }
    const WolfCoreVkImageFormat cf = toCFmt(format);
    char err[512] = {};
    const bool ok = vk->image_create_external(mImpl, dev_handle, static_cast<uint32_t>(kind), &cf, width, height, layers, mip_levels,
                                              static_cast<uint32_t>(usage), err, sizeof(err)) != 0u;
    refreshInfo();
    if (!ok) error = WolfVkCast::copyError(err, "external image create failed");
    return ok;
}

bool WolfVkImage::externalFormatSupported(WolfVkDevice& device, Kind kind, const Format& format, VkImageUsageFlags usage, bool& dedicated_only, std::string& error)
{
    dedicated_only = false;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle)
    {
        error = "no device";
        return false;
    }
    const WolfCoreVkImageFormat cf = toCFmt(format);
    uint8_t ded = 0u;
    char err[512] = {};
    const bool ok = vk->image_external_format_supported(dev_handle, static_cast<uint32_t>(kind), &cf, static_cast<uint32_t>(usage), &ded, err, sizeof(err)) != 0u;
    dedicated_only = ded != 0u;
    if (!ok) error = WolfVkCast::copyError(err, "external format not supported");
    return ok;
}

bool WolfVkImage::externalFormatSupported(WolfVkDevice& device, const Format& format, VkImageUsageFlags usage, bool& dedicated_only, std::string& error)
{
    return externalFormatSupported(device, Kind::TEXTURE_2D, format, usage, dedicated_only, error);
}

VkImageView WolfVkImage::createView(VkImageViewType view_type, uint32_t base_mip, uint32_t mip_count, uint32_t base_layer, uint32_t layer_count, std::string& error, bool attachment)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no image";
        return VK_NULL_HANDLE;
    }
    char err[512] = {};
    const uint64_t v = vk->image_create_view(mImpl, static_cast<uint32_t>(view_type), base_mip, mip_count, base_layer, layer_count, attachment ? 1u : 0u, err, sizeof(err));
    if (v == 0u) error = WolfVkCast::copyError(err, "createView failed");
    return WolfVkCast::fromU64<VkImageView>(v);
}

bool WolfVkImage::exportMemory(WolfVkDevice::ExternalHandle& out, std::string& error)
{
    out = WolfVkDevice::ExternalHandle{};
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no image";
        return false;
    }
    WolfCoreVkExternalHandle ch{};
    ch.fd = -1;
    char err[512] = {};
    const bool ok = vk->image_export_memory(mImpl, &ch, err, sizeof(err)) != 0u;
    out.mFd    = ch.fd;
    out.mWin32 = ch.win32;
    if (!ok) error = WolfVkCast::copyError(err, "exportMemory failed");
    return ok;
}

void WolfVkImage::destroy()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->image_destroy(mImpl);
    }
    refreshInfo();
}

bool WolfVkImage::upload(VkCommandBuffer cmd, uint32_t mip, uint32_t layer, uint32_t width, uint32_t height, const void* data,
                         uint32_t gl_pixel_type, bool swap_bytes, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no image";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->image_upload(mImpl, static_cast<void*>(cmd), mip, layer, width, height, data, gl_pixel_type, swap_bytes ? 1u : 0u, err, sizeof(err)) != 0u;
    refreshInfo();
    if (!ok) error = WolfVkCast::copyError(err, "image upload failed");
    return ok;
}

bool WolfVkImage::uploadSubRect(VkCommandBuffer cmd, uint32_t mip, uint32_t layer, uint32_t x_offset, uint32_t y_offset,
                                uint32_t width, uint32_t height, uint32_t src_row_pixels, const void* data,
                                uint32_t gl_pixel_format, uint32_t gl_pixel_type, bool swap_bytes, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no image";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->image_upload_sub_rect(mImpl, static_cast<void*>(cmd), mip, layer, x_offset, y_offset, width, height, src_row_pixels,
                                              data, gl_pixel_format, gl_pixel_type, swap_bytes ? 1u : 0u, err, sizeof(err)) != 0u;
    refreshInfo();
    if (!ok) error = WolfVkCast::copyError(err, "image uploadSubRect failed");
    return ok;
}

void WolfVkImage::generateMipmaps(VkCommandBuffer cmd)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->image_generate_mipmaps(mImpl, static_cast<void*>(cmd));
        refreshInfo();
    }
}

void WolfVkImage::transition(VkCommandBuffer cmd, VkImageLayout new_layout, VkPipelineStageFlags dst_stages, VkAccessFlags dst_access)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->image_transition(mImpl, static_cast<void*>(cmd), static_cast<uint32_t>(new_layout), static_cast<uint32_t>(dst_stages), static_cast<uint32_t>(dst_access));
        }
        mLayout = new_layout;
    }
}

void WolfVkImage::noteLayout(VkImageLayout layout, VkPipelineStageFlags stages, VkAccessFlags access)
{
    mLayout = layout;
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->image_note_layout(mImpl, static_cast<uint32_t>(layout), static_cast<uint32_t>(stages), static_cast<uint32_t>(access));
        }
    }
}

bool WolfVkImage::readBack(std::vector<uint8_t>& out, std::string& error)
{
    out.clear();
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no image";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->image_read_back(mImpl, &bytesSinkVec, &out, err, sizeof(err)) != 0u;
    refreshInfo();
    if (!ok) error = WolfVkCast::copyError(err, "image readBack failed");
    return ok;
}

// ---- WolfVkSamplerCache ----

WolfVkSamplerCache::~WolfVkSamplerCache()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->sampler_cache_destroy_handle(mImpl);
        mImpl = nullptr;
    }
}

void WolfVkSamplerCache::init(WolfVkDevice& device, float max_anisotropy)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle) return;
    if (!mImpl) mImpl = vk->sampler_cache_create_handle();
    if (mImpl) vk->sampler_cache_init(mImpl, dev_handle, max_anisotropy);
}

void WolfVkSamplerCache::destroy()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->sampler_cache_destroy(mImpl);
    }
}

VkSampler WolfVkSamplerCache::get(Filter filter, Address address, bool has_mips, bool shadow_compare)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl) return VK_NULL_HANDLE;
    return WolfVkCast::fromU64<VkSampler>(vk->sampler_cache_get(mImpl, static_cast<uint32_t>(filter), static_cast<uint32_t>(address), has_mips ? 1u : 0u, shadow_compare ? 1u : 0u));
}
