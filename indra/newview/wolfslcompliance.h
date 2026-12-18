/**
 * @file wolfslcompliance.h
 * @brief WolfViewer: pure helpers for Second Life ToS / TPV policy scoping.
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

#ifndef WOLF_SL_COMPLIANCE_H
#define WOLF_SL_COMPLIANCE_H

#include <cctype>
#include <string>
#include <string_view>

inline std::string wolfAsciiLowerTrim(std::string_view input)
{
    while (!input.empty() && std::isspace(static_cast<unsigned char>(input.front())))
    {
        input.remove_prefix(1);
    }
    while (!input.empty() && std::isspace(static_cast<unsigned char>(input.back())))
    {
        input.remove_suffix(1);
    }
    std::string out(input);
    for (char& ch : out)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

inline bool wolfHostMatchesDomain(std::string_view host, std::string_view domain)
{
    if (host.empty() || domain.empty())
    {
        return false;
    }
    if (host == domain)
    {
        return true;
    }
    if (host.size() <= domain.size() + 1)
    {
        return false;
    }
    const size_t suffix_pos = host.size() - domain.size();
    return host[suffix_pos - 1] == '.' && host.substr(suffix_pos) == domain;
}

/**
 * Extracts and lowercases the hostname from a URL or bare host[:port] string.
 */
inline std::string wolfExtractHost(std::string_view url_or_host)
{
    std::string s = wolfAsciiLowerTrim(url_or_host);
    if (s.empty())
    {
        return s;
    }
    const size_t scheme = s.find("://");
    if (scheme != std::string::npos)
    {
        s.erase(0, scheme + 3);
    }
    const size_t path_pos = s.find_first_of("/?#");
    if (path_pos != std::string::npos)
    {
        s.erase(path_pos);
    }
    const size_t at_pos = s.rfind('@');
    if (at_pos != std::string::npos)
    {
        s.erase(0, at_pos + 1);
    }
    if (!s.empty() && s.front() == '[')
    {
        const size_t close = s.find(']');
        if (close != std::string::npos)
        {
            s = s.substr(1, close - 1);
        }
    }
    else
    {
        const size_t colon = s.find(':');
        if (colon != std::string::npos)
        {
            s.erase(colon);
        }
    }
    while (!s.empty() && s.back() == '.')
    {
        s.pop_back();
    }
    return s;
}

/**
 * Returns true if url_or_host resolves to wolf-grid.com, wolfterritories.org,
 * or wolfstorm.app (exact host or subdomain). Pure ASCII string check so it can
 * be unit-tested standalone without viewer globals.
 */
inline bool wolfIsWolfManagedHost(std::string_view url_or_host)
{
    const std::string host = wolfExtractHost(url_or_host);
    return wolfHostMatchesDomain(host, "wolf-grid.com")
        || wolfHostMatchesDomain(host, "wolfterritories.org")
        || wolfHostMatchesDomain(host, "wolfstorm.app");
}

/**
 * Returns true when crash metadata or log tail came from a Second Life (Agni/Aditi) session
 * so cross-grid deferred crash uploads never send SL crash dumps or logs to wolf-grid.com.
 */
inline bool wolfIsSecondLifeCrash(
    std::string_view grid_name,
    std::string_view sim_host,
    std::string_view log_snippet)
{
    const std::string grid = wolfAsciiLowerTrim(grid_name);
    if (grid == "second life"
        || grid == "second life beta"
        || grid.find("lindenlab.com") != std::string::npos)
    {
        return true;
    }
    const std::string sim = wolfAsciiLowerTrim(sim_host);
    if (sim.find("lindenlab.com") != std::string::npos
        || wolfHostMatchesDomain(sim, "secondlife.io"))
    {
        return true;
    }
    const std::string log_low = wolfAsciiLowerTrim(log_snippet);
    return log_low.find("login.agni.lindenlab.com") != std::string::npos
        || log_low.find("login.aditi.lindenlab.com") != std::string::npos;
}

inline std::string wolfTrimAscii(std::string_view input)
{
    while (!input.empty() && std::isspace(static_cast<unsigned char>(input.front())))
    {
        input.remove_prefix(1);
    }
    while (!input.empty() && std::isspace(static_cast<unsigned char>(input.back())))
    {
        input.remove_suffix(1);
    }
    return std::string(input);
}

/**
 * Strips upstream Firestorm's hardcoded Primfeed viewer API key so WolfViewer never
 * authenticates to third-party services under Firestorm's identity.
 */
inline std::string wolfEffectivePrimfeedApiKey(std::string_view key)
{
    std::string trimmed = wolfTrimAscii(key);
    static constexpr std::string_view FS_KEY =
        "xAcXYt8SBius3Lor4wHle8L96PDHYlAZuWYXIYQUdW4b09mjhQUAwiqmWp5UNYXLpq5GSUtuKHuDYLwaueACPkew93l6MRY8jfBKSH09kv0zyGglpky07X7X7Sp4Rzin";
    if (trimmed.empty() || trimmed == FS_KEY)
    {
        return std::string();
    }
    return trimmed;
}

/**
 * Strips upstream Firestorm's hardcoded Discord Application ID so Rich Presence
 * never presents WolfViewer sessions as Firestorm's Discord app.
 */
inline std::string wolfEffectiveDiscordAppId(std::string_view app_id)
{
    std::string trimmed = wolfTrimAscii(app_id);
    if (trimmed.empty() || trimmed == "427641535253708801")
    {
        return std::string();
    }
    return trimmed;
}

/**
 * Strips upstream Firestorm/Exodus's hardcoded Flickr OAuth consumer key.
 */
inline std::string wolfEffectiveFlickrConsumerKey(std::string_view key)
{
    std::string trimmed = wolfTrimAscii(key);
    if (trimmed.empty() || trimmed == "daaabff93a967e0f" "37fa18863bb43b29")
    {
        return std::string();
    }
    return trimmed;
}

/**
 * Returns the Second Life login home page URL, replacing empty values or cached
 * Firestorm / Wolf fallback URLs (e.g. from older grids.user.xml) with
 * https://secondlife.com/ while preserving explicit user/SL URLs.
 */
inline std::string wolfEffectiveSecondLifeLoginPage(std::string_view configured_login_page)
{
    const std::string trimmed = wolfTrimAscii(configured_login_page);
    if (trimmed.empty())
    {
        return "https://secondlife.com/";
    }
    const std::string host = wolfExtractHost(trimmed);
    if (host.empty()
        || wolfIsWolfManagedHost(host)
        || wolfHostMatchesDomain(host, "phoenixviewer.com")
        || wolfHostMatchesDomain(host, "firestormviewer.org"))
    {
        return "https://secondlife.com/";
    }
    return trimmed;
}

#endif // WOLF_SL_COMPLIANCE_H
