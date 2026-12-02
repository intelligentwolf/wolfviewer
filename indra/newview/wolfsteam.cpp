/**
 * @file wolfsteam.cpp
 * @brief WolfViewer: Steam distribution runtime detection & policy helpers.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer — Wolf Territories Grid
 * Copyright (C) 2026 IntelligentWolf Ltd.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "wolfsteam.h"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <mutex>
#include <string>

#include "lldir.h"

namespace WolfSteam
{

U32 parsePositiveAppId(const char* text)
{
    if (!text) return 0;

    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n')
    {
        ++text;
    }
    if (*text < '0' || *text > '9')
    {
        return 0;
    }

    errno = 0;
    char* end = nullptr;
    const unsigned long long val = std::strtoull(text, &end, 10);
    if (errno == ERANGE || end == text || val == 0 || val > std::numeric_limits<U32>::max())
    {
        return 0;
    }

    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
    {
        ++end;
    }
    if (*end != '\0')
    {
        return 0;
    }

    return static_cast<U32>(val);
}

namespace
{
    U32 detect_app_id()
    {
#if defined(WOLF_STEAM_APPID) && (WOLF_STEAM_APPID > 0)
        return static_cast<U32>(WOLF_STEAM_APPID);
#endif
        if (const U32 env_app = parsePositiveAppId(std::getenv("SteamAppId")))
        {
            return env_app;
        }
        if (const U32 env_game = parsePositiveAppId(std::getenv("SteamGameId")))
        {
            return env_game;
        }

        if (gDirUtilp)
        {
            const std::string delim = gDirUtilp->getDirDelimiter();
            const std::string exe_dir = gDirUtilp->getExecutableDir();
            const std::array<std::string, 3> candidates = {
                exe_dir + delim + "steam_appid.txt",
                exe_dir + delim + ".." + delim + "steam_appid.txt",
                gDirUtilp->getAppRODataDir() + delim + "steam_appid.txt",
            };
            for (const std::string& path : candidates)
            {
                std::ifstream in(path);
                if (!in.is_open()) continue;
                std::string line;
                if (std::getline(in, line))
                {
                    if (const U32 file_app = parsePositiveAppId(line.c_str()))
                    {
                        return file_app;
                    }
                }
            }
        }
        return 0;
    }
}

U32 steamAppId()
{
    static std::once_flag once;
    static U32 cached = 0;
    std::call_once(once, []() { cached = detect_app_id(); });
    return cached;
}

bool isSteamBuild()
{
#ifdef WOLF_STEAM_BUILD
    return true;
#else
    return steamAppId() > 0;
#endif
}

bool isSteamDeck()
{
    const char* deck = std::getenv("SteamDeck");
    return deck && std::string(deck) == "1";
}

bool allowExternalCheckout()
{
    return !isSteamBuild();
}

bool allowSelfUpdater()
{
    return !isSteamBuild();
}

} // namespace WolfSteam
