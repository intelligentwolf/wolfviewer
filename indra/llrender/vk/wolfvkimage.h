/**
 * @file wolfvkimage.h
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

#ifndef WOLF_VK_IMAGE_H
#define WOLF_VK_IMAGE_H

#include "wolfvkallocator.h"
#include "wolfvkdevice.h"
#include <string>
#include <vector>

struct WolfCoreVkImage;
struct WolfCoreVkSamplerCache;
class WolfVkDevice;

class WolfVkImage
{
public:
    struct Format
    {
        VkFormat           mFormat = VK_FORMAT_UNDEFINED;
        uint32_t           mTexelBytes = 0;
        uint32_t           mBlockBytes = 0;
        uint32_t           mSourceChannels = 0;
        uint32_t           mSourceBytesPerChannel = 1;
        bool               mExpandRGB = false;
        bool               mDepth = false;
        bool               mStencil = false;
        VkComponentMapping mSwizzle = { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY };
        bool valid() const { return mFormat != VK_FORMAT_UNDEFINED; }
    };
    static Format formatFor(uint32_t gl_internal_format, uint32_t gl_pixel_type);
    static const char* formatName(VkFormat format);

    enum class Kind { TEXTURE_2D, TEXTURE_CUBE, TEXTURE_2D_ARRAY, TEXTURE_3D, TEXTURE_CUBE_ARRAY };

    static Format sharedDepthFormat(WolfVkDevice& device, Kind kind, VkImageUsageFlags usage, uint32_t& gl_internal_format, bool& is_d24);

    WolfVkImage() = default;
    ~WolfVkImage();
    WolfVkImage(const WolfVkImage&) = delete;
    WolfVkImage& operator=(const WolfVkImage&) = delete;

    WolfCoreVkImage* nativeHandle() const { return mImpl; }
    void attachNonOwned(WolfCoreVkImage* native);

    bool create(WolfVkDevice& device, Kind kind, const Format& format, uint32_t width, uint32_t height, uint32_t layers,
                uint32_t mip_levels, VkImageUsageFlags usage, bool dedicated, std::string& error);
    bool createExternal(WolfVkDevice& device, const Format& format, uint32_t width, uint32_t height, VkImageUsageFlags usage, std::string& error);
    bool createExternal(WolfVkDevice& device, Kind kind, const Format& format, uint32_t width, uint32_t height, uint32_t layers,
                        uint32_t mip_levels, VkImageUsageFlags usage, std::string& error);
    static bool externalFormatSupported(WolfVkDevice& device, Kind kind, const Format& format, VkImageUsageFlags usage, bool& dedicated_only, std::string& error);
    static bool externalFormatSupported(WolfVkDevice& device, const Format& format, VkImageUsageFlags usage, bool& dedicated_only, std::string& error);

    VkImageView createView(VkImageViewType view_type, uint32_t base_mip, uint32_t mip_count, uint32_t base_layer, uint32_t layer_count, std::string& error,
                           bool attachment = false);
    const WolfVkAllocation& allocation() const { return mAllocation; }
    bool dedicatedAllocation() const { return mDedicatedAllocation; }
    bool exportMemory(WolfVkDevice::ExternalHandle& out, std::string& error);
    VkDeviceSize allocationSize() const { return mAllocation.mSize; }
    void destroy();
    bool isValid() const { return mImage != VK_NULL_HANDLE; }

    bool upload(VkCommandBuffer cmd, uint32_t mip, uint32_t layer, uint32_t width, uint32_t height, const void* data,
                uint32_t gl_pixel_type, bool swap_bytes, std::string& error);
    bool uploadSubRect(VkCommandBuffer cmd, uint32_t mip, uint32_t layer, uint32_t x_offset, uint32_t y_offset,
                       uint32_t width, uint32_t height, uint32_t src_row_pixels, const void* data,
                       uint32_t gl_pixel_format, uint32_t gl_pixel_type, bool swap_bytes, std::string& error);
    void generateMipmaps(VkCommandBuffer cmd);
    void transition(VkCommandBuffer cmd, VkImageLayout new_layout, VkPipelineStageFlags dst_stages, VkAccessFlags dst_access);
    VkImageLayout layout() const { return mLayout; }
    void noteLayout(VkImageLayout layout, VkPipelineStageFlags stages, VkAccessFlags access);
    bool readBack(std::vector<uint8_t>& out, std::string& error);

    VkImage image() const { return mImage; }
    VkImageView view() const { return mView; }
    VkImageUsageFlags usage() const { return mUsage; }
    const Format& format() const { return mFormat; }
    uint32_t width() const { return mWidth; }
    uint32_t height() const { return mHeight; }
    uint32_t layers() const { return mLayers; }
    uint32_t mipLevels() const { return mMipLevels; }
    Kind kind() const { return mKind; }
    VkImageAspectFlags aspect() const { return mAspect; }

    void refreshInfo();

private:
    bool ensureOwnedHandle();

    WolfCoreVkImage*   mImpl = nullptr;
    bool               mOwnsImpl = true;
    VkImage            mImage = VK_NULL_HANDLE;
    VkImageView        mView = VK_NULL_HANDLE;
    VkImageUsageFlags  mUsage = 0;
    Format             mFormat;
    uint32_t           mWidth = 0, mHeight = 0, mLayers = 1, mMipLevels = 1;
    Kind               mKind = Kind::TEXTURE_2D;
    VkImageAspectFlags mAspect = 0;
    VkImageLayout      mLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    WolfVkAllocation   mAllocation;
    bool               mDedicatedAllocation = false;
};

class WolfVkSamplerCache
{
public:
    enum Filter : uint32_t { TFO_POINT = 0, TFO_BILINEAR, TFO_TRILINEAR, TFO_ANISOTROPIC };
    enum Address : uint32_t { TAM_WRAP = 0, TAM_MIRROR, TAM_CLAMP };

    WolfVkSamplerCache() = default;
    ~WolfVkSamplerCache();
    WolfVkSamplerCache(const WolfVkSamplerCache&) = delete;
    WolfVkSamplerCache& operator=(const WolfVkSamplerCache&) = delete;

    void init(WolfVkDevice& device, float max_anisotropy);
    void destroy();
    VkSampler get(Filter filter, Address address, bool has_mips, bool shadow_compare = false);

private:
    WolfCoreVkSamplerCache* mImpl = nullptr;
};

#endif // WOLF_VK_IMAGE_H
