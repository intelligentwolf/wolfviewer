/**
 * @file wolfsteam.h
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

#ifndef WOLF_STEAM_H
#define WOLF_STEAM_H

#include "stdtypes.h"   // U32

/**
 * Policy and runtime detection for builds distributed through Steam / SteamPipe.
 *
 * WHY. Valve's Steam Distribution Agreement forbids Free-to-Play Steam Store
 * builds from invoking their own self-updater or opening external web payment
 * checkouts directly from the client. Meanwhile, users launching the standalone
 * website build via "Add a Non-Steam Game" run with SteamAppId=0 and must keep
 * their standalone updater and links unchanged.
 */
namespace WolfSteam
{
    /// Parse a strictly positive decimal AppID (> 0); returns 0 on null, empty,
    /// non-numeric, zero, or overflowing inputs.
    U32 parsePositiveAppId(const char* text);

    /// Returns the active Steam Store AppID (> 0) from compile definitions
    /// (WOLF_STEAM_APPID), environment variables (SteamAppId / SteamGameId),
    /// or steam_appid.txt beside the installation; returns 0 otherwise.
    U32 steamAppId();

    /// True if built with -DWOLF_STEAM_BUILD=ON or running under a non-zero
    /// Steam Store AppID.
    bool isSteamBuild();

    /// True when launched inside SteamOS / Steam Deck Big Picture / Gamepad UI.
    bool isSteamDeck();

    /// True when external browser payment/donation links may be shown in-client.
    bool allowExternalCheckout();

    /// True when WolfViewer's own updater & Beta feed switcher should run.
    bool allowSelfUpdater();
}

#endif // WOLF_STEAM_H
