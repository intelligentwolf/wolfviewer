/**
 * @file wolfvkbuffer.h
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

#ifndef WOLF_VK_BUFFER_H
#define WOLF_VK_BUFFER_H

#include "wolfvkallocator.h"
#include <string>

struct WolfCoreVkBuffer;
struct WolfCoreVkStagingRing;
struct WolfCoreVkVertexBuffer;
class WolfVkDevice;
class WolfVkStagingRing;

class WolfVkBuffer
{
public:
    WolfVkBuffer() = default;
    ~WolfVkBuffer();
    WolfVkBuffer(const WolfVkBuffer&) = delete;
    WolfVkBuffer& operator=(const WolfVkBuffer&) = delete;

    WolfCoreVkBuffer* nativeHandle() const { return mImpl; }

    bool create(WolfVkDevice& device, VkDeviceSize size, VkBufferUsageFlags usage, bool host_only, std::string& error);
    void destroy();

    bool isValid() const;
    VkBuffer buffer() const;
    VkDeviceSize size() const;
    uint8_t* hostData() const;
    void invalidateForRead();

    void write(VkDeviceSize offset, const void* data, VkDeviceSize size);
    void markDirty(VkDeviceSize offset, VkDeviceSize size);
    bool hasPendingUploads() const;
    void recordUploads(VkCommandBuffer cmd, VkPipelineStageFlags dst_stages, VkAccessFlags dst_access, WolfVkStagingRing* ring = nullptr);
    bool uploadNow(VkPipelineStageFlags dst_stages, VkAccessFlags dst_access, std::string& error);

private:
    WolfCoreVkBuffer* mImpl = nullptr;
};

class WolfVkStagingRing
{
public:
    WolfVkStagingRing() = default;
    ~WolfVkStagingRing();
    WolfVkStagingRing(const WolfVkStagingRing&) = delete;
    WolfVkStagingRing& operator=(const WolfVkStagingRing&) = delete;

    WolfCoreVkStagingRing* nativeHandle() const { return mImpl; }

    bool init(WolfVkDevice& device, VkDeviceSize bytes_per_frame, std::string& error);
    void destroy();
    void beginFrame(uint32_t frame_index);
    bool allocate(VkDeviceSize size, VkBuffer& buffer, VkDeviceSize& offset, uint8_t*& host);
    void flush(VkDeviceSize offset, VkDeviceSize size);
    VkDeviceSize used() const;
    VkDeviceSize bytesPerFrame() const;

private:
    WolfCoreVkStagingRing* mImpl = nullptr;
};

class WolfVkVertexBuffer
{
public:
    enum AttributeType : uint32_t
    {
        TYPE_VERTEX = 0, TYPE_NORMAL, TYPE_TEXCOORD0, TYPE_TEXCOORD1, TYPE_TEXCOORD2, TYPE_TEXCOORD3, TYPE_COLOR, TYPE_EMISSIVE,
        TYPE_TANGENT, TYPE_WEIGHT, TYPE_WEIGHT4, TYPE_CLOTHWEIGHT, TYPE_JOINT, TYPE_TEXTURE_INDEX, TYPE_MAX
    };
    static const uint32_t sTypeSize[TYPE_MAX];
    static const char* const sAttribName[TYPE_MAX];

    struct AttribFormat
    {
        VkFormat mFormat;
        uint32_t mSize;
        bool     mInteger;
    };
    static AttribFormat attribFormat(AttributeType type);

    WolfVkVertexBuffer() = default;
    ~WolfVkVertexBuffer();
    WolfVkVertexBuffer(const WolfVkVertexBuffer&) = delete;
    WolfVkVertexBuffer& operator=(const WolfVkVertexBuffer&) = delete;

    void init(WolfVkDevice& device, uint32_t typemask);
    void initExternal(uint32_t typemask, uint32_t nverts, uint32_t nindices, VkBuffer vertex_buffer, VkDeviceSize vertex_offset,
                      VkBuffer index_buffer, VkDeviceSize index_offset, VkIndexType index_type);
    bool isExternal() const;
    bool allocateBuffer(uint32_t nverts, uint32_t nindices, std::string& error);
    void destroy();

    uint8_t* mapVertexBuffer(AttributeType type, uint32_t index, int32_t count = -1);
    uint8_t* mapIndexBuffer(uint32_t index, int32_t count = -1);
    void unmapBuffer();
    bool hasPendingUploads() const;
    void recordUploads(VkCommandBuffer cmd, WolfVkStagingRing* ring = nullptr);

    void bind(VkCommandBuffer cmd, uint32_t attrib_mask) const;
    void drawRange(VkCommandBuffer cmd, uint32_t count, uint32_t indices_offset) const;
    void drawArrays(VkCommandBuffer cmd, uint32_t first, uint32_t count) const;

    uint32_t getNumVerts() const;
    uint32_t getNumIndices() const;
    uint32_t getTypeMask() const;
    uint32_t getOffset(AttributeType type) const;
    uint8_t* getMappedData() const;
    uint8_t* getMappedIndices() const;
    uint32_t getSize() const;
    uint32_t getIndicesSize() const;
    VkBuffer vertexBuffer() const;
    VkBuffer indexBuffer() const;

    static uint32_t calcOffsets(uint32_t typemask, uint32_t* offsets, uint32_t num_vertices);

private:
    bool ensureHandle();
    WolfCoreVkVertexBuffer* mImpl = nullptr;
};

#endif // WOLF_VK_BUFFER_H
