/**
 * @file wolfvkhandlecast.h
 * @brief Internal helpers for converting Vulkan handles and error buffers across WolfCoreVkApi.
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

#ifndef WOLF_VK_HANDLE_CAST_H
#define WOLF_VK_HANDLE_CAST_H

#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>

namespace WolfVkCast
{
    template <typename H>
    inline uint64_t toU64(H h)
    {
        if constexpr (std::is_pointer_v<H>)
        {
            return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(h));
        }
        else
        {
            return static_cast<uint64_t>(h);
        }
    }

    template <typename H>
    inline H fromU64(uint64_t v)
    {
        if constexpr (std::is_pointer_v<H>)
        {
            return reinterpret_cast<H>(static_cast<uintptr_t>(v));
        }
        else
        {
            return static_cast<H>(v);
        }
    }

    inline std::string copyError(const char* buf, const char* fallback)
    {
        if (buf && buf[0] != '\0')
        {
            return std::string(buf);
        }
        return fallback ? std::string(fallback) : std::string();
    }
}

#endif // WOLF_VK_HANDLE_CAST_H
