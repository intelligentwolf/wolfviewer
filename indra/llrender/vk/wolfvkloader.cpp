/**
 * @file wolfvkloader.cpp
 * @brief Thin facade forwarding Vulkan loader entry points to WolfCore.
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
#include "wolfvkloader.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"
#include <cstring>

WolfVkFunctions gVk;

namespace WolfVkLoader
{
    void syncFunctions()
    {
        static_assert(sizeof(WolfVkFunctions) % sizeof(void*) == 0u, "WolfVkFunctions must be pointer-sized slots");
        constexpr uint32_t count = static_cast<uint32_t>(sizeof(WolfVkFunctions) / sizeof(void*));
        const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
        if (!vk || vk->loader_copy_functions(nullptr, 0u) != count)
        {
            gVk = WolfVkFunctions{};
            return;
        }
        vk->loader_copy_functions(reinterpret_cast<void**>(&gVk), count);
    }

    bool loadLibrary(std::string& error, bool for_validation)
    {
        const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
        if (!vk)
        {
            error = "WolfCore runtime library is not available";
            return false;
        }
        char err[512] = {};
        const bool ok = vk->loader_load_library(for_validation ? 1u : 0u, err, sizeof(err)) != 0u;
        syncFunctions();
        if (!ok) error = WolfVkCast::copyError(err, "failed to load Vulkan library");
        return ok;
    }

    bool isLoaded()
    {
        const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
        return vk && vk->loader_is_loaded() != 0u;
    }

    bool loadInstanceFunctions(VkInstance instance, std::string& error)
    {
        const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
        if (!vk)
        {
            error = "WolfCore runtime library is not available";
            return false;
        }
        char err[512] = {};
        const bool ok = vk->loader_load_instance_functions(static_cast<void*>(instance), err, sizeof(err)) != 0u;
        syncFunctions();
        if (!ok) error = WolfVkCast::copyError(err, "failed to load Vulkan instance functions");
        return ok;
    }

    bool loadDeviceFunctions(VkDevice device, std::string& error)
    {
        const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
        if (!vk)
        {
            error = "WolfCore runtime library is not available";
            return false;
        }
        char err[512] = {};
        const bool ok = vk->loader_load_device_functions(static_cast<void*>(device), err, sizeof(err)) != 0u;
        syncFunctions();
        if (!ok) error = WolfVkCast::copyError(err, "failed to load Vulkan device functions");
        return ok;
    }

    void unloadLibrary()
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->loader_unload_library();
        }
        gVk = WolfVkFunctions{};
    }

    const std::string& libraryName()
    {
        static std::string sName;
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            const char* n = vk->loader_library_name();
            sName = n ? n : "";
        }
        else
        {
            sName.clear();
        }
        return sName;
    }

    const char* resultString(VkResult result)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            return vk->loader_result_string(static_cast<int32_t>(result));
        }
        return "VK_ERROR_UNKNOWN";
    }

    std::string versionString(uint32_t packed)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            char buf[64] = {};
            const int32_t len = vk->loader_version_string(packed, buf, sizeof(buf));
            if (len > 0) return std::string(buf, static_cast<size_t>(len));
        }
        return llformat("%u.%u.%u", VK_API_VERSION_MAJOR(packed), VK_API_VERSION_MINOR(packed), VK_API_VERSION_PATCH(packed));
    }
}
