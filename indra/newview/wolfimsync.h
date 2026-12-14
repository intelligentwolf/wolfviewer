/**
 * @file wolfimsync.h
 * @brief WolfViewer: V26.5 encrypted 1-to-1 IM history sync across devices & account privacy controls.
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

#ifndef WOLF_IM_SYNC_H
#define WOLF_IM_SYNC_H

#include "lluuid.h"
#include <string>

// [WOLF IM SYNC 2026-12-14] V26.5 PersistentChatConversationsRequest / PersistentChatHistoryRequest client,
// plus Wolf Territories resident privacy toggle and wipe controls (imhistoryprivacy.php).
//
// Wire compatibility:
//  - Works with any OpenSim / SL region providing PersistentChatConversationsRequest + PersistentChatHistoryRequest
//    capabilities (Linden V26.5 LLSD XML format).
//  - Merges 1-to-1 ("direct") IM transcripts chronologically into WolfViewer's per-account P2P .txt log files
//    without duplicates (tracking msg_id + formatted line cursors in wolf_im_sync_state.llsd), refreshes open
//    IM sessions, and honours the resident's local mute list and transcript logging preferences.
//  - On Wolf Territories accounts, Preferences > Privacy > Logs & Transcripts also manages the encrypted 14-day
//    server backup opt-out toggle and instant server-side wipe via https://www.wolf-grid.com/imhistoryprivacy.php.
namespace WolfImSync
{
    /** LLAppViewer idle. Polls account sync status (on Wolf Territories) and runs periodic/prioritized V26.5 IM sync. */
    void idle();

    /** Prioritizes a P2P peer for the next IM sync pass (called when an IM session loads history). */
    void prioritizePeer(const LLUUID& peer_id);

    // Resident's own account privacy state on Wolf Territories (UNAVAILABLE on non-Wolf grids or visitor accounts)
    enum class Own { UNAVAILABLE, LOADING, KNOWN, SAVING, WIPING };

    /** Queries the website once per login when not known yet; returns current state. */
    Own ownState();
    /** True when server-side 14-day encrypted IM sync is enabled on this Wolf Territories account. */
    bool ownEnabled();
    /** Number of encrypted synced IM messages currently stored on the server for this account (-1 if unknown). */
    S32 ownStoredCount();
    /** Last error or plain-English status line suitable for display in Preferences. */
    std::string ownStatusText();

    /** Saves sync enabled/opted-out state on Wolf Territories (restores prior state and alerts user on error). */
    void setOwn(bool sync_enabled);
    /** Permanently deletes all encrypted synced IMs stored on Wolf Territories for this account (local files untouched). */
    void wipeOwn();
}

#endif // WOLF_IM_SYNC_H
