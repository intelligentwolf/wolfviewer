/**
 * @file wolfvkallocator.cpp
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

#include "linden_common.h"
#include "wolfvkallocator.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"

namespace
{
    WolfCoreVkAllocation toCAlloc(const WolfVkAllocation& a)
    {
        WolfCoreVkAllocation c{};
        c.memory      = WolfVkCast::toU64(a.mMemory);
        c.offset      = static_cast<uint64_t>(a.mOffset);
        c.size        = static_cast<uint64_t>(a.mSize);
        c.mapped      = a.mMapped;
        c.memory_type = a.mMemoryType;
        c.block       = a.mBlock;
        c.dedicated   = a.mDedicated ? 1u : 0u;
        c.coherent    = a.mCoherent ? 1u : 0u;
        return c;
    }

    WolfVkAllocation fromCAlloc(const WolfCoreVkAllocation& c)
    {
        WolfVkAllocation a;
        a.mMemory     = WolfVkCast::fromU64<VkDeviceMemory>(c.memory);
        a.mOffset     = static_cast<VkDeviceSize>(c.offset);
        a.mSize       = static_cast<VkDeviceSize>(c.size);
        a.mMapped     = c.mapped;
        a.mMemoryType = c.memory_type;
        a.mBlock      = c.block;
        a.mDedicated  = c.dedicated != 0u;
        a.mCoherent   = c.coherent != 0u;
        return a;
    }
}

bool WolfVkAllocator::allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags required,
                               VkMemoryPropertyFlags preferred, bool linear, bool dedicated,
                               VkBuffer dedicated_buffer, VkImage dedicated_image, WolfVkAllocation& out,
                               std::string& error, VkExternalMemoryHandleTypeFlags export_types)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "WolfCore Vulkan allocator not initialized";
        return false;
    }
    WolfCoreVkAllocation c{};
    char err[512] = {};
    const bool ok = vk->allocator_allocate(
        mImpl,
        static_cast<uint64_t>(requirements.size),
        static_cast<uint64_t>(requirements.alignment),
        requirements.memoryTypeBits,
        static_cast<uint32_t>(required),
        static_cast<uint32_t>(preferred),
        linear ? 1u : 0u,
        dedicated ? 1u : 0u,
        WolfVkCast::toU64(dedicated_buffer),
        WolfVkCast::toU64(dedicated_image),
        static_cast<uint32_t>(export_types),
        &c,
        err,
        sizeof(err)) != 0u;
    out = fromCAlloc(c);
    if (!ok) error = WolfVkCast::copyError(err, "Vulkan allocation failed");
    return ok;
}

void WolfVkAllocator::free(WolfVkAllocation& allocation)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (vk && mImpl)
    {
        WolfCoreVkAllocation c = toCAlloc(allocation);
        vk->allocator_free(mImpl, &c);
        allocation = fromCAlloc(c);
    }
    else
    {
        allocation = WolfVkAllocation();
    }
}

void WolfVkAllocator::abandon()
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) vk->allocator_abandon(mImpl);
    }
}

void WolfVkAllocator::flush(const WolfVkAllocation& allocation, VkDeviceSize offset, VkDeviceSize size)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            WolfCoreVkAllocation c = toCAlloc(allocation);
            vk->allocator_flush(mImpl, &c, static_cast<uint64_t>(offset), static_cast<uint64_t>(size));
        }
    }
}

void WolfVkAllocator::invalidate(const WolfVkAllocation& allocation, VkDeviceSize offset, VkDeviceSize size)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            WolfCoreVkAllocation c = toCAlloc(allocation);
            vk->allocator_invalidate(mImpl, &c, static_cast<uint64_t>(offset), static_cast<uint64_t>(size));
        }
    }
}

uint32_t WolfVkAllocator::findMemoryType(uint32_t type_bits, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred) const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl)
        {
            return vk->allocator_find_memory_type(mImpl, type_bits, static_cast<uint32_t>(required), static_cast<uint32_t>(preferred));
        }
    }
    return UINT32_MAX;
}

VkDeviceSize WolfVkAllocator::bytesAllocated() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) return static_cast<VkDeviceSize>(vk->allocator_bytes_allocated(mImpl));
    }
    return 0;
}

VkDeviceSize WolfVkAllocator::bytesUsed() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) return static_cast<VkDeviceSize>(vk->allocator_bytes_used(mImpl));
    }
    return 0;
}

uint32_t WolfVkAllocator::allocationCount() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) return vk->allocator_allocation_count(mImpl);
    }
    return 0;
}

uint32_t WolfVkAllocator::maxAllocationCount() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) return vk->allocator_max_allocation_count(mImpl);
    }
    return 0;
}

VkDeviceSize WolfVkAllocator::bufferImageGranularity() const
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        if (mImpl) return static_cast<VkDeviceSize>(vk->allocator_buffer_image_granularity(mImpl));
    }
    return 0;
}
