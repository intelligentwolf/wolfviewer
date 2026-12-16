/**
 * @file wolfregiongroups.h
 * @brief WolfViewer: per-region and per-grid automatic active group switcher (Ticket #1384).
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

#ifndef WOLF_REGIONGROUPS_H
#define WOLF_REGIONGROUPS_H

#include <map>
#include <optional>
#include <string>
#include <vector>

#include <boost/signals2.hpp>

#include "llsingleton.h"
#include "lluuid.h"

/**
 * Remembers the resident's preferred active group per region (keyed by grid + region name
 * so Hypergrid regions never collide) and optional per-grid default group.
 * Automatically activates the saved group on region entry/teleport, verifies activation,
 * and avoids fighting manual mid-visit changes.
 */
class WolfRegionGroups : public LLSingleton<WolfRegionGroups>
{
    LLSINGLETON(WolfRegionGroups);
    ~WolfRegionGroups() override;

public:
    struct RegionRule
    {
        std::string key;
        std::string grid;
        std::string region;
        LLUUID      group_id;   // LLUUID::null = explicit "None (no active group)"
        std::string group_name;
    };

    struct GridDefault
    {
        std::string grid;
        LLUUID      group_id;   // LLUUID::null = explicit "None (no active group)"
        std::string group_name;
    };

    enum ERuleSource
    {
        RULE_NONE = 0,
        RULE_GRID_DEFAULT,
        RULE_REGION
    };

    using changed_signal_t = boost::signals2::signal<void()>;

    static bool allowedOnCurrentGrid();
    static bool enabled();
    static void setEnabled(bool on);
    static void toggleEnabled();

    static std::string normalizeGrid(std::string raw);
    static std::string normalizeRegion(std::string raw);
    static std::string makeRegionKey(const std::string& grid, const std::string& region);
    static std::string currentGridKey();
    static std::string currentRegionName();
    static std::string resolveGroupName(const LLUUID& group_id, const std::string& fallback_name = std::string());

    /** Called every frame from llappviewer.cpp idle; throttled internally. */
    void idle();
    /** Ensure XML rules are loaded before reading/displaying in UI. */
    void ensureReady();

    /** Effective rule for the current region+grid. */
    ERuleSource effectiveRule(LLUUID& out_group_id, std::string& out_group_name) const;
    std::optional<RegionRule> currentRegionRule() const;
    std::optional<GridDefault> currentGridDefault() const;
    bool hasRuleForCurrentRegion() const;
    bool hasDefaultForCurrentGrid() const;

    /** Mutating actions (persist atomically to wolf_region_groups.xml). */
    bool rememberActiveForCurrentRegion();
    bool setGroupForCurrentRegion(const LLUUID& group_id, const std::string& group_name);
    bool forgetCurrentRegion();
    bool forgetRegionByKey(const std::string& key);

    bool setActiveAsCurrentGridDefault();
    bool setCurrentGridDefault(const LLUUID& group_id, const std::string& group_name);
    bool clearCurrentGridDefault();

    /** Force an immediate activation attempt for the current effective rule. */
    void applyNow();

    std::vector<RegionRule> listRegionRules() const;

    /** Observable state for floater, menu, and optional toolbar button. */
    const std::string& statusText() const { return mStatusText; }
    bool statusIsError() const { return mStatusError; }
    bool isActiveMatch() const { return mActiveMatch; }
    bool canSwitchNow() const;

    boost::signals2::connection setChangedCallback(const changed_signal_t::slot_type& cb);

private:
    void ensureLoaded();
    void resetInMemory();
    bool saveToDisk() const;
    std::string storagePath() const;

    void evaluateState(bool force_apply);
    void setStatus(const std::string& text, bool error, bool match);
    void sendActivate(const LLUUID& group_id);

    bool mLoaded = false;
    std::string mLoadedPath;

    std::map<std::string, RegionRule> mRegions;
    std::map<std::string, GridDefault> mDefaults;

    // Current visit tracking
    LLUUID      mVisitRegionID;
    std::string mVisitGridKey;
    std::string mVisitRegionName;
    LLUUID      mLastObservedActiveGroup;
    std::size_t mLastObservedGroupCount = 0;
    bool        mLastObservedEnabled = false;

    F64         mLastIdleCheck = 0.0;
    F64         mRegionEnteredAt = 0.0;
    F64         mStartedAt = 0.0;

    bool        mAppliedForCurrentVisit = false;
    bool        mPendingVerify = false;
    LLUUID      mPendingTarget;
    F64         mVerifyDeadline = 0.0;
    S32         mRetryCount = 0;

    std::string mStatusText = "Auto-switching is off.";
    bool        mStatusError = false;
    bool        mActiveMatch = false;

    changed_signal_t mChangedSignal;
};

#endif // WOLF_REGIONGROUPS_H
