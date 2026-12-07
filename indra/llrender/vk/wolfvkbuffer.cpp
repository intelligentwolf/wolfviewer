/**
 * @file wolfvkbuffer.cpp
 * @brief Thin PIMPL facade over WolfCore's Vulkan buffers, staging ring, and vertex buffers.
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
#include "wolfvkbuffer.h"
#include "wolfvkdevice.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"

// ---- WolfVkBuffer ----

WolfVkBuffer::~WolfVkBuffer()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->buffer_destroy_handle(mImpl);
        }
        mImpl = nullptr;
    }
}

bool WolfVkBuffer::create(WolfVkDevice& device, VkDeviceSize size, VkBufferUsageFlags usage, bool host_only, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle)
    {
        error = "WolfCore Vulkan runtime not available";
        return false;
    }
    if (!mImpl) mImpl = vk->buffer_create_handle();
    if (!mImpl)
    {
        error = "failed to allocate WolfCore buffer handle";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->buffer_create(mImpl, dev_handle, static_cast<uint64_t>(size), static_cast<uint32_t>(usage), host_only ? 1u : 0u, err, sizeof(err)) != 0u;
    if (!ok) error = WolfVkCast::copyError(err, "buffer create failed");
    return ok;
}

void WolfVkBuffer::destroy()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->buffer_destroy(mImpl);
    }
}

bool WolfVkBuffer::isValid() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return vk && mImpl && vk->buffer_is_valid(mImpl) != 0u;
}

VkBuffer WolfVkBuffer::buffer() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? WolfVkCast::fromU64<VkBuffer>(vk->buffer_vk_handle(mImpl)) : VK_NULL_HANDLE;
}

VkDeviceSize WolfVkBuffer::size() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? static_cast<VkDeviceSize>(vk->buffer_size(mImpl)) : 0;
}

uint8_t* WolfVkBuffer::hostData() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->buffer_host_data(mImpl) : nullptr;
}

void WolfVkBuffer::invalidateForRead()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->buffer_invalidate_for_read(mImpl);
    }
}

void WolfVkBuffer::write(VkDeviceSize offset, const void* data, VkDeviceSize size)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->buffer_write(mImpl, static_cast<uint64_t>(offset), data, static_cast<uint64_t>(size));
    }
}

void WolfVkBuffer::markDirty(VkDeviceSize offset, VkDeviceSize size)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->buffer_mark_dirty(mImpl, static_cast<uint64_t>(offset), static_cast<uint64_t>(size));
    }
}

bool WolfVkBuffer::hasPendingUploads() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return vk && mImpl && vk->buffer_has_pending_uploads(mImpl) != 0u;
}

void WolfVkBuffer::recordUploads(VkCommandBuffer cmd, VkPipelineStageFlags dst_stages, VkAccessFlags dst_access, WolfVkStagingRing* ring)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->buffer_record_uploads(mImpl, static_cast<void*>(cmd), static_cast<uint32_t>(dst_stages), static_cast<uint32_t>(dst_access), ring ? ring->nativeHandle() : nullptr);
        }
    }
}

bool WolfVkBuffer::uploadNow(VkPipelineStageFlags dst_stages, VkAccessFlags dst_access, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "no buffer";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->buffer_upload_now(mImpl, static_cast<uint32_t>(dst_stages), static_cast<uint32_t>(dst_access), err, sizeof(err)) != 0u;
    if (!ok) error = WolfVkCast::copyError(err, "uploadNow failed");
    return ok;
}

// ---- WolfVkStagingRing ----

WolfVkStagingRing::~WolfVkStagingRing()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->staging_ring_destroy_handle(mImpl);
        mImpl = nullptr;
    }
}

bool WolfVkStagingRing::init(WolfVkDevice& device, VkDeviceSize bytes_per_frame, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle)
    {
        error = "WolfCore Vulkan runtime not available";
        return false;
    }
    if (!mImpl) mImpl = vk->staging_ring_create_handle();
    if (!mImpl)
    {
        error = "failed to allocate WolfCore staging ring handle";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->staging_ring_init(mImpl, dev_handle, static_cast<uint64_t>(bytes_per_frame), err, sizeof(err)) != 0u;
    if (!ok) error = WolfVkCast::copyError(err, "staging ring init failed");
    return ok;
}

void WolfVkStagingRing::destroy()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->staging_ring_destroy(mImpl);
    }
}

void WolfVkStagingRing::beginFrame(uint32_t frame_index)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->staging_ring_begin_frame(mImpl, frame_index);
    }
}

bool WolfVkStagingRing::allocate(VkDeviceSize size, VkBuffer& buffer, VkDeviceSize& offset, uint8_t*& host)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl) return false;
    uint64_t buf_u64 = 0, off_u64 = 0;
    const bool ok = vk->staging_ring_allocate(mImpl, static_cast<uint64_t>(size), &buf_u64, &off_u64, &host) != 0u;
    buffer = WolfVkCast::fromU64<VkBuffer>(buf_u64);
    offset = static_cast<VkDeviceSize>(off_u64);
    return ok;
}

void WolfVkStagingRing::flush(VkDeviceSize offset, VkDeviceSize size)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->staging_ring_flush(mImpl, static_cast<uint64_t>(offset), static_cast<uint64_t>(size));
    }
}

VkDeviceSize WolfVkStagingRing::used() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? static_cast<VkDeviceSize>(vk->staging_ring_used(mImpl)) : 0;
}

VkDeviceSize WolfVkStagingRing::bytesPerFrame() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? static_cast<VkDeviceSize>(vk->staging_ring_bytes_per_frame(mImpl)) : 0;
}

// ---- WolfVkVertexBuffer ----

const uint32_t WolfVkVertexBuffer::sTypeSize[WolfVkVertexBuffer::TYPE_MAX] =
{
    12, 12, 8, 8, 8, 8, 4, 4, 16, 4, 16, 16, 16, 4
};

const char* const WolfVkVertexBuffer::sAttribName[WolfVkVertexBuffer::TYPE_MAX] =
{
    "position", "normal", "texcoord0", "texcoord1", "texcoord2", "texcoord3", "diffuse_color", "emissive",
    "tangent", "weight", "weight4", "clothing", "joint", "texture_index"
};

WolfVkVertexBuffer::AttribFormat WolfVkVertexBuffer::attribFormat(AttributeType type)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        uint32_t fmt = 0, sz = 0;
        uint8_t is_int = 0u;
        vk->vbuf_attrib_format(static_cast<uint32_t>(type), &fmt, &sz, &is_int);
        return { static_cast<VkFormat>(fmt), sz, is_int != 0u };
    }
    return { VK_FORMAT_UNDEFINED, 0, false };
}

WolfVkVertexBuffer::~WolfVkVertexBuffer()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->vbuf_destroy_handle(mImpl);
        mImpl = nullptr;
    }
}

bool WolfVkVertexBuffer::ensureHandle()
{
    if (mImpl) return true;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return false;
    mImpl = vk->vbuf_create_handle();
    return mImpl != nullptr;
}

uint32_t WolfVkVertexBuffer::calcOffsets(uint32_t typemask, uint32_t* offsets, uint32_t num_vertices)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        return vk->vbuf_calc_offsets(typemask, offsets, num_vertices);
    }
    return 0;
}

void WolfVkVertexBuffer::init(WolfVkDevice& device, uint32_t typemask)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (vk && dev_handle && ensureHandle())
    {
        vk->vbuf_init(mImpl, dev_handle, typemask);
    }
}

void WolfVkVertexBuffer::initExternal(uint32_t typemask, uint32_t nverts, uint32_t nindices, VkBuffer vertex_buffer, VkDeviceSize vertex_offset,
                                      VkBuffer index_buffer, VkDeviceSize index_offset, VkIndexType index_type)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (vk && ensureHandle())
    {
        vk->vbuf_init_external(mImpl, typemask, nverts, nindices,
                               WolfVkCast::toU64(vertex_buffer), static_cast<uint64_t>(vertex_offset),
                               WolfVkCast::toU64(index_buffer), static_cast<uint64_t>(index_offset),
                               static_cast<uint32_t>(index_type));
    }
}

bool WolfVkVertexBuffer::isExternal() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl) return false;
    uint8_t ext = 0u;
    vk->vbuf_get_stats(mImpl, nullptr, nullptr, nullptr, nullptr, nullptr, &ext, nullptr, nullptr, nullptr, nullptr);
    return ext != 0u;
}

bool WolfVkVertexBuffer::allocateBuffer(uint32_t nverts, uint32_t nindices, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl)
    {
        error = "WolfVkVertexBuffer not initialised";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->vbuf_allocate(mImpl, nverts, nindices, err, sizeof(err)) != 0u;
    if (!ok) error = WolfVkCast::copyError(err, "vertex buffer allocate failed");
    return ok;
}

void WolfVkVertexBuffer::destroy()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->vbuf_destroy(mImpl);
    }
}

uint8_t* WolfVkVertexBuffer::mapVertexBuffer(AttributeType type, uint32_t index, int32_t count)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->vbuf_map_vertex(mImpl, static_cast<uint32_t>(type), index, count) : nullptr;
}

uint8_t* WolfVkVertexBuffer::mapIndexBuffer(uint32_t index, int32_t count)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->vbuf_map_index(mImpl, index, count) : nullptr;
}

void WolfVkVertexBuffer::unmapBuffer()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->vbuf_unmap(mImpl);
    }
}

bool WolfVkVertexBuffer::hasPendingUploads() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return vk && mImpl && vk->vbuf_has_pending_uploads(mImpl) != 0u;
}

void WolfVkVertexBuffer::recordUploads(VkCommandBuffer cmd, WolfVkStagingRing* ring)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->vbuf_record_uploads(mImpl, static_cast<void*>(cmd), ring ? ring->nativeHandle() : nullptr);
        }
    }
}

void WolfVkVertexBuffer::bind(VkCommandBuffer cmd, uint32_t attrib_mask) const
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->vbuf_bind(mImpl, static_cast<void*>(cmd), attrib_mask);
    }
}

void WolfVkVertexBuffer::drawRange(VkCommandBuffer cmd, uint32_t count, uint32_t indices_offset) const
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->vbuf_draw_range(mImpl, static_cast<void*>(cmd), count, indices_offset);
    }
}

void WolfVkVertexBuffer::drawArrays(VkCommandBuffer cmd, uint32_t first, uint32_t count) const
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->vbuf_draw_arrays(mImpl, static_cast<void*>(cmd), first, count);
    }
}

uint32_t WolfVkVertexBuffer::getNumVerts() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint32_t v = 0;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, &v, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    return v;
}

uint32_t WolfVkVertexBuffer::getNumIndices() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint32_t v = 0;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, nullptr, &v, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    return v;
}

uint32_t WolfVkVertexBuffer::getTypeMask() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint32_t v = 0;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, nullptr, nullptr, &v, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    return v;
}

uint32_t WolfVkVertexBuffer::getOffset(AttributeType type) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->vbuf_get_offset(mImpl, static_cast<uint32_t>(type)) : 0u;
}

uint8_t* WolfVkVertexBuffer::getMappedData() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint8_t* p = nullptr;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &p, nullptr);
    return p;
}

uint8_t* WolfVkVertexBuffer::getMappedIndices() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint8_t* p = nullptr;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &p);
    return p;
}

uint32_t WolfVkVertexBuffer::getSize() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint32_t v = 0;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, nullptr, nullptr, nullptr, &v, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    return v;
}

uint32_t WolfVkVertexBuffer::getIndicesSize() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint32_t v = 0;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, nullptr, nullptr, nullptr, nullptr, &v, nullptr, nullptr, nullptr, nullptr, nullptr);
    return v;
}

VkBuffer WolfVkVertexBuffer::vertexBuffer() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint64_t h = 0;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &h, nullptr, nullptr, nullptr);
    return WolfVkCast::fromU64<VkBuffer>(h);
}

VkBuffer WolfVkVertexBuffer::indexBuffer() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    uint64_t h = 0;
    if (vk && mImpl) vk->vbuf_get_stats(mImpl, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &h, nullptr, nullptr);
    return WolfVkCast::fromU64<VkBuffer>(h);
}
