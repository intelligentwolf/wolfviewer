/**
 * @file wolfvkallocator.h
 * @brief Thin PIMPL facade over WolfCore's Vulkan memory allocator.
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

#ifndef WOLF_VK_ALLOCATOR_H
#define WOLF_VK_ALLOCATOR_H

#include "wolfvkloader.h"
#include <string>

struct WolfCoreVkAllocator;

struct WolfVkAllocation
{
    VkDeviceMemory mMemory = VK_NULL_HANDLE;
    VkDeviceSize   mOffset = 0;
    VkDeviceSize   mSize = 0;
    uint8_t*       mMapped = nullptr;
    uint32_t       mMemoryType = 0;
    uint32_t       mBlock = 0;
    bool           mDedicated = false;
    bool           mCoherent = true;

    bool isValid() const { return mMemory != VK_NULL_HANDLE; }
};

class WolfVkAllocator
{
public:
    static constexpr VkDeviceSize BLOCK_SIZE = 64u * 1024u * 1024u;

    WolfVkAllocator() = default;
    ~WolfVkAllocator() = default;

    void setNativeHandle(WolfCoreVkAllocator* impl) { mImpl = impl; }
    WolfCoreVkAllocator* nativeHandle() const { return mImpl; }

    bool allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags required,
                  VkMemoryPropertyFlags preferred, bool linear, bool dedicated,
                  VkBuffer dedicated_buffer, VkImage dedicated_image, WolfVkAllocation& out, std::string& error,
                  VkExternalMemoryHandleTypeFlags export_types = 0);

    void free(WolfVkAllocation& allocation);
    void abandon();

    void flush(const WolfVkAllocation& allocation, VkDeviceSize offset, VkDeviceSize size);
    void invalidate(const WolfVkAllocation& allocation, VkDeviceSize offset, VkDeviceSize size);

    uint32_t findMemoryType(uint32_t type_bits, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred) const;

    VkDeviceSize bytesAllocated() const;
    VkDeviceSize bytesUsed() const;
    uint32_t allocationCount() const;
    uint32_t maxAllocationCount() const;
    VkDeviceSize bufferImageGranularity() const;

private:
    WolfCoreVkAllocator* mImpl = nullptr;
};

#endif // WOLF_VK_ALLOCATOR_H
