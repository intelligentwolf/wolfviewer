/**
 * @file wolfregiongroups.cpp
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

#include "llviewerprecompiledheaders.h"

#include "wolfregiongroups.h"

#include <algorithm>
#include <cctype>
#include <fstream>

#include "lfsimfeaturehandler.h"
#include "llagent.h"
#include "lldir.h"
#include "llfile.h"
#include "llframetimer.h"
#include "llgroupactions.h"
#include "llsdserialize.h"
#include "llstartup.h"
#include "llstring.h"
#include "llviewercontrol.h"
#include "llviewernetwork.h"
#include "llviewerregion.h"

namespace
{
    const char* const SETTING_ENABLED = "WolfRegionGroupsEnabled";
    const char* const STORAGE_FILE    = "wolf_region_groups.xml";
    const char* const NONE_LABEL      = "None (no active group)";

    constexpr F64 IDLE_INTERVAL_S     = 0.5;
    constexpr F64 FEATURES_WAIT_S     = 3.0;
    constexpr F64 GROUPS_WAIT_S       = 15.0;
    constexpr F64 VERIFY_TIMEOUT_S    = 6.0;
    constexpr S32 MAX_RETRIES         = 1;

    std::string trimLower(std::string s)
    {
        LLStringUtil::trim(s);
        LLStringUtil::toLower(s);
        return s;
    }

    std::string trimCopy(std::string s)
    {
        LLStringUtil::trim(s);
        return s;
    }
}

WolfRegionGroups::WolfRegionGroups() = default;
WolfRegionGroups::~WolfRegionGroups() = default;

bool WolfRegionGroups::allowedOnCurrentGrid()
{
    return !(LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife());
}

bool WolfRegionGroups::enabled()
{
    return gSavedPerAccountSettings.controlExists(SETTING_ENABLED)
        && gSavedPerAccountSettings.getBOOL(SETTING_ENABLED);
}

void WolfRegionGroups::setEnabled(bool on)
{
    if (gSavedPerAccountSettings.controlExists(SETTING_ENABLED))
    {
        gSavedPerAccountSettings.setBOOL(SETTING_ENABLED, on);
    }
    if (instanceExists())
    {
        WolfRegionGroups& self = instance();
        if (on)
        {
            self.mAppliedForCurrentVisit = false;
            self.mPendingVerify = false;
            self.mRetryCount = 0;
        }
        else
        {
            self.mPendingVerify = false;
        }
        self.evaluateState(on);
    }
}

void WolfRegionGroups::toggleEnabled()
{
    setEnabled(!enabled());
}

std::string WolfRegionGroups::normalizeGrid(std::string raw)
{
    raw = trimLower(std::move(raw));
    const size_t scheme = raw.find("://");
    if (scheme != std::string::npos)
    {
        raw.erase(0, scheme + 3);
    }
    const size_t slash = raw.find('/');
    if (slash != std::string::npos)
    {
        raw.erase(slash);
    }
    while (!raw.empty() && raw.back() == '.')
    {
        raw.pop_back();
    }
    return raw;
}

std::string WolfRegionGroups::normalizeRegion(std::string raw)
{
    return trimLower(std::move(raw));
}

std::string WolfRegionGroups::makeRegionKey(const std::string& grid, const std::string& region)
{
    return normalizeGrid(grid) + "|" + normalizeRegion(region);
}

std::string WolfRegionGroups::currentGridKey()
{
    if (LFSimFeatureHandler::instanceExists())
    {
        const LFSimFeatureHandler& f = LFSimFeatureHandler::instance();
        const LLViewerRegion* region = gAgent.getRegion();
        if (region && region->getRegionID() == f.featuresRegionID()
            && f.gridURLFromRegion() && !f.hyperGridURL().empty())
        {
            return normalizeGrid(f.hyperGridURL());
        }
    }
    if (LLGridManager::instanceExists())
    {
        return normalizeGrid(LLGridManager::getInstance()->getGrid());
    }
    return std::string();
}

std::string WolfRegionGroups::currentRegionName()
{
    const LLViewerRegion* region = gAgent.getRegion();
    return region ? trimCopy(region->getName()) : std::string();
}

std::string WolfRegionGroups::resolveGroupName(const LLUUID& group_id, const std::string& fallback_name)
{
    if (group_id.isNull())
    {
        return NONE_LABEL;
    }
    for (const LLGroupData& g : gAgent.mGroups)
    {
        if (g.mID == group_id && !g.mName.empty())
        {
            return g.mName;
        }
    }
    if (gAgent.getGroupID() == group_id && !gAgent.getGroupName().empty())
    {
        return gAgent.getGroupName();
    }
    if (!fallback_name.empty())
    {
        return fallback_name;
    }
    return group_id.asString();
}

std::string WolfRegionGroups::storagePath() const
{
    if (!gDirUtilp)
    {
        return std::string();
    }
    return gDirUtilp->getExpandedFilename(LL_PATH_PER_SL_ACCOUNT, STORAGE_FILE);
}

void WolfRegionGroups::resetInMemory()
{
    mRegions.clear();
    mDefaults.clear();
    mVisitRegionID.setNull();
    mVisitGridKey.clear();
    mVisitRegionName.clear();
    mAppliedForCurrentVisit = false;
    mPendingVerify = false;
    mPendingTarget.setNull();
    mRetryCount = 0;
}

void WolfRegionGroups::ensureLoaded()
{
    if (LLStartUp::getStartupState() < STATE_STARTED)
    {
        return;
    }
    const std::string path = storagePath();
    if (path.empty())
    {
        return;
    }
    if (mLoaded && mLoadedPath == path)
    {
        return;
    }

    resetInMemory();
    mLoaded = true;
    mLoadedPath = path;

    if (!LLFile::isfile(path))
    {
        return;
    }

    llifstream file(path.c_str());
    LLSD data;
    if (!file.is_open() || LLSDParser::PARSE_FAILURE == LLSDSerialize::fromXML(data, file, false) || !data.isMap())
    {
        LL_WARNS("WolfRegionGroups") << "could not read saved region groups from " << path << LL_ENDL;
        return;
    }

    if (data.has("regions") && data["regions"].isMap())
    {
        const LLSD& regions = data["regions"];
        for (LLSD::map_const_iterator it = regions.beginMap(); it != regions.endMap(); ++it)
        {
            const LLSD& entry = it->second;
            if (!entry.isMap()) continue;

            const std::string grid = normalizeGrid(entry["grid"].asString());
            const std::string region = trimCopy(entry["region"].asString());
            if (grid.empty() || region.empty()) continue;

            LLUUID gid;
            const std::string gid_str = trimCopy(entry["group_id"].asString());
            if (!gid_str.empty())
            {
                if (!gid.set(gid_str, false)) continue;
            }

            RegionRule rule;
            rule.grid = grid;
            rule.region = region;
            rule.key = makeRegionKey(grid, region);
            rule.group_id = gid;
            rule.group_name = trimCopy(entry["group_name"].asString());
            if (rule.group_name.empty())
            {
                rule.group_name = resolveGroupName(gid);
            }
            mRegions[rule.key] = rule;
        }
    }

    if (data.has("defaults") && data["defaults"].isMap())
    {
        const LLSD& defaults = data["defaults"];
        for (LLSD::map_const_iterator it = defaults.beginMap(); it != defaults.endMap(); ++it)
        {
            const LLSD& entry = it->second;
            if (!entry.isMap()) continue;

            const std::string grid = normalizeGrid(entry.has("grid") ? entry["grid"].asString() : it->first);
            if (grid.empty()) continue;

            LLUUID gid;
            const std::string gid_str = trimCopy(entry["group_id"].asString());
            if (!gid_str.empty())
            {
                if (!gid.set(gid_str, false)) continue;
            }

            GridDefault def;
            def.grid = grid;
            def.group_id = gid;
            def.group_name = trimCopy(entry["group_name"].asString());
            if (def.group_name.empty())
            {
                def.group_name = resolveGroupName(gid);
            }
            mDefaults[grid] = def;
        }
    }
}

bool WolfRegionGroups::saveToDisk() const
{
    const std::string path = storagePath();
    if (path.empty())
    {
        return false;
    }

    LLSD out;
    out["version"] = 1;

    LLSD regions = LLSD::emptyMap();
    for (const auto& kv : mRegions)
    {
        const RegionRule& r = kv.second;
        LLSD item;
        item["grid"] = r.grid;
        item["region"] = r.region;
        item["group_id"] = r.group_id.asString();
        item["group_name"] = r.group_name;
        regions[r.key] = item;
    }
    out["regions"] = regions;

    LLSD defaults = LLSD::emptyMap();
    for (const auto& kv : mDefaults)
    {
        const GridDefault& d = kv.second;
        LLSD item;
        item["grid"] = d.grid;
        item["group_id"] = d.group_id.asString();
        item["group_name"] = d.group_name;
        defaults[d.grid] = item;
    }
    out["defaults"] = defaults;

    const std::string tmp = path + ".tmp";
    {
        llofstream ofs(tmp.c_str());
        if (!ofs.is_open())
        {
            LL_WARNS("WolfRegionGroups") << "could not open " << tmp << " for writing" << LL_ENDL;
            return false;
        }
        LLSDSerialize::toPrettyXML(out, ofs);
        ofs.flush();
        if (!ofs.good())
        {
            ofs.close();
            LLFile::remove(tmp);
            return false;
        }
    }

    if (LLFile::rename(tmp, path) != 0)
    {
        LLFile::remove(tmp);
        LL_WARNS("WolfRegionGroups") << "could not rename " << tmp << " to " << path << LL_ENDL;
        return false;
    }
    return true;
}

WolfRegionGroups::ERuleSource WolfRegionGroups::effectiveRule(LLUUID& out_group_id, std::string& out_group_name) const
{
    const std::string grid = currentGridKey();
    const std::string region = currentRegionName();
    if (!grid.empty() && !region.empty())
    {
        const auto rit = mRegions.find(makeRegionKey(grid, region));
        if (rit != mRegions.end())
        {
            out_group_id = rit->second.group_id;
            out_group_name = resolveGroupName(out_group_id, rit->second.group_name);
            return RULE_REGION;
        }
    }
    if (!grid.empty())
    {
        const auto dit = mDefaults.find(grid);
        if (dit != mDefaults.end())
        {
            out_group_id = dit->second.group_id;
            out_group_name = resolveGroupName(out_group_id, dit->second.group_name);
            return RULE_GRID_DEFAULT;
        }
    }
    out_group_id.setNull();
    out_group_name.clear();
    return RULE_NONE;
}

std::optional<WolfRegionGroups::RegionRule> WolfRegionGroups::currentRegionRule() const
{
    const std::string grid = currentGridKey();
    const std::string region = currentRegionName();
    if (grid.empty() || region.empty())
    {
        return std::nullopt;
    }
    const auto it = mRegions.find(makeRegionKey(grid, region));
    if (it == mRegions.end())
    {
        return std::nullopt;
    }
    return it->second;
}

std::optional<WolfRegionGroups::GridDefault> WolfRegionGroups::currentGridDefault() const
{
    const std::string grid = currentGridKey();
    if (grid.empty())
    {
        return std::nullopt;
    }
    const auto it = mDefaults.find(grid);
    if (it == mDefaults.end())
    {
        return std::nullopt;
    }
    return it->second;
}

bool WolfRegionGroups::hasRuleForCurrentRegion() const
{
    return currentRegionRule().has_value();
}

bool WolfRegionGroups::hasDefaultForCurrentGrid() const
{
    return currentGridDefault().has_value();
}

bool WolfRegionGroups::canSwitchNow() const
{
    if (!allowedOnCurrentGrid() || LLStartUp::getStartupState() < STATE_STARTED || !gAgent.getRegion())
    {
        return false;
    }
    LLUUID target;
    std::string name;
    if (effectiveRule(target, name) == RULE_NONE)
    {
        return false;
    }
    return gAgent.getGroupID() != target;
}

boost::signals2::connection WolfRegionGroups::setChangedCallback(const changed_signal_t::slot_type& cb)
{
    return mChangedSignal.connect(cb);
}

void WolfRegionGroups::setStatus(const std::string& text, bool error, bool match)
{
    if (mStatusText != text || mStatusError != error || mActiveMatch != match)
    {
        mStatusText = text;
        mStatusError = error;
        mActiveMatch = match;
        mChangedSignal();
    }
}

void WolfRegionGroups::sendActivate(const LLUUID& group_id)
{
    LL_INFOS("WolfRegionGroups") << "activating group " << group_id
                                 << " (" << resolveGroupName(group_id) << ")"
                                 << " for region " << currentRegionName()
                                 << " on " << currentGridKey() << LL_ENDL;
    LLGroupActions::activate(group_id);
}

bool WolfRegionGroups::rememberActiveForCurrentRegion()
{
    return setGroupForCurrentRegion(gAgent.getGroupID(), resolveGroupName(gAgent.getGroupID()));
}

bool WolfRegionGroups::setGroupForCurrentRegion(const LLUUID& group_id, const std::string& group_name)
{
    if (!allowedOnCurrentGrid() || LLStartUp::getStartupState() < STATE_STARTED)
    {
        return false;
    }
    ensureLoaded();
    const std::string grid = currentGridKey();
    const std::string region = currentRegionName();
    if (grid.empty() || region.empty())
    {
        return false;
    }

    RegionRule rule;
    rule.grid = grid;
    rule.region = region;
    rule.key = makeRegionKey(grid, region);
    rule.group_id = group_id;
    rule.group_name = resolveGroupName(group_id, trimCopy(group_name));
    mRegions[rule.key] = rule;

    if (!enabled() && gSavedPerAccountSettings.controlExists(SETTING_ENABLED))
    {
        gSavedPerAccountSettings.setBOOL(SETTING_ENABLED, true);
    }

    if (!saveToDisk())
    {
        setStatus("Could not write wolf_region_groups.xml to disk.", true, false);
        return false;
    }

    mAppliedForCurrentVisit = false;
    mPendingVerify = false;
    mRetryCount = 0;
    mChangedSignal();
    evaluateState(true);
    return true;
}

bool WolfRegionGroups::forgetCurrentRegion()
{
    if (!allowedOnCurrentGrid() || LLStartUp::getStartupState() < STATE_STARTED)
    {
        return false;
    }
    ensureLoaded();
    const std::string grid = currentGridKey();
    const std::string region = currentRegionName();
    if (grid.empty() || region.empty())
    {
        return false;
    }
    return forgetRegionByKey(makeRegionKey(grid, region));
}

bool WolfRegionGroups::forgetRegionByKey(const std::string& key)
{
    ensureLoaded();
    if (mRegions.erase(key) == 0)
    {
        return false;
    }
    if (!saveToDisk())
    {
        setStatus("Could not write wolf_region_groups.xml to disk.", true, false);
        return false;
    }
    mAppliedForCurrentVisit = false;
    mPendingVerify = false;
    mRetryCount = 0;
    mChangedSignal();
    evaluateState(false);
    return true;
}

bool WolfRegionGroups::setActiveAsCurrentGridDefault()
{
    return setCurrentGridDefault(gAgent.getGroupID(), resolveGroupName(gAgent.getGroupID()));
}

bool WolfRegionGroups::setCurrentGridDefault(const LLUUID& group_id, const std::string& group_name)
{
    if (!allowedOnCurrentGrid() || LLStartUp::getStartupState() < STATE_STARTED)
    {
        return false;
    }
    ensureLoaded();
    const std::string grid = currentGridKey();
    if (grid.empty())
    {
        return false;
    }

    GridDefault def;
    def.grid = grid;
    def.group_id = group_id;
    def.group_name = resolveGroupName(group_id, trimCopy(group_name));
    mDefaults[grid] = def;

    if (!enabled() && gSavedPerAccountSettings.controlExists(SETTING_ENABLED))
    {
        gSavedPerAccountSettings.setBOOL(SETTING_ENABLED, true);
    }

    if (!saveToDisk())
    {
        setStatus("Could not write wolf_region_groups.xml to disk.", true, false);
        return false;
    }

    mAppliedForCurrentVisit = false;
    mPendingVerify = false;
    mRetryCount = 0;
    mChangedSignal();
    evaluateState(!hasRuleForCurrentRegion());
    return true;
}

bool WolfRegionGroups::clearCurrentGridDefault()
{
    if (!allowedOnCurrentGrid() || LLStartUp::getStartupState() < STATE_STARTED)
    {
        return false;
    }
    ensureLoaded();
    const std::string grid = currentGridKey();
    if (grid.empty() || mDefaults.erase(grid) == 0)
    {
        return false;
    }
    if (!saveToDisk())
    {
        setStatus("Could not write wolf_region_groups.xml to disk.", true, false);
        return false;
    }
    mAppliedForCurrentVisit = false;
    mPendingVerify = false;
    mRetryCount = 0;
    mChangedSignal();
    evaluateState(false);
    return true;
}

void WolfRegionGroups::applyNow()
{
    if (!allowedOnCurrentGrid() || LLStartUp::getStartupState() < STATE_STARTED || !gAgent.getRegion())
    {
        return;
    }
    ensureLoaded();
    mAppliedForCurrentVisit = false;
    mPendingVerify = false;
    mRetryCount = 0;
    evaluateState(true);
}

std::vector<WolfRegionGroups::RegionRule> WolfRegionGroups::listRegionRules() const
{
    std::vector<RegionRule> out;
    out.reserve(mRegions.size());
    for (const auto& kv : mRegions)
    {
        out.push_back(kv.second);
    }
    std::sort(out.begin(), out.end(), [](const RegionRule& a, const RegionRule& b)
    {
        if (a.grid != b.grid) return a.grid < b.grid;
        return trimLower(a.region) < trimLower(b.region);
    });
    return out;
}

void WolfRegionGroups::ensureReady()
{
    ensureLoaded();
    if (LLStartUp::getStartupState() >= STATE_STARTED && gAgent.getRegion())
    {
        evaluateState(false);
    }
}

void WolfRegionGroups::idle()
{
    if (!allowedOnCurrentGrid())
    {
        return;
    }
    if (LLStartUp::getStartupState() < STATE_STARTED)
    {
        mStartedAt = 0.0;
        return;
    }
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (mStartedAt <= 0.0)
    {
        mStartedAt = now;
    }
    if (now - mLastIdleCheck < IDLE_INTERVAL_S)
    {
        return;
    }
    mLastIdleCheck = now;

    ensureLoaded();
    evaluateState(false);
}

void WolfRegionGroups::evaluateState(bool force_apply)
{
    const LLViewerRegion* region = gAgent.getRegion();
    if (!region)
    {
        setStatus("Not connected to a region.", false, false);
        return;
    }

    const F64 now = LLFrameTimer::getElapsedSeconds();
    const LLUUID rid = region->getRegionID();
    const std::string rname = currentRegionName();

    // Detect region change first so we can allow SimulatorFeatures GridURL a brief moment to settle on HG jumps.
    if (rid != mVisitRegionID || rname != mVisitRegionName)
    {
        mVisitRegionID = rid;
        mVisitRegionName = rname;
        mVisitGridKey.clear();
        mRegionEnteredAt = now;
        mAppliedForCurrentVisit = false;
        mPendingVerify = false;
        mRetryCount = 0;
        mChangedSignal();
    }

    // Wait briefly for this region's SimulatorFeatures GridURL before committing to a grid key,
    // unless features already confirmed it for this regionID.
    if (LFSimFeatureHandler::instanceExists())
    {
        const LFSimFeatureHandler& f = LFSimFeatureHandler::instance();
        if (f.featuresRegionID() != rid && (now - mRegionEnteredAt) < FEATURES_WAIT_S)
        {
            setStatus("Reading region grid details...", false, false);
            return;
        }
    }

    const std::string grid = currentGridKey();
    if (grid != mVisitGridKey)
    {
        mVisitGridKey = grid;
        mAppliedForCurrentVisit = false;
        mPendingVerify = false;
        mRetryCount = 0;
        mChangedSignal();
    }

    const LLUUID active_id = gAgent.getGroupID();
    const std::size_t group_count = gAgent.mGroups.size();
    const bool is_on = enabled();
    if (active_id != mLastObservedActiveGroup || group_count != mLastObservedGroupCount || is_on != mLastObservedEnabled)
    {
        mLastObservedActiveGroup = active_id;
        mLastObservedGroupCount = group_count;
        mLastObservedEnabled = is_on;
        mChangedSignal();
    }

    LLUUID target_id;
    std::string target_name;
    const ERuleSource source = effectiveRule(target_id, target_name);

    if (source == RULE_NONE)
    {
        mPendingVerify = false;
        if (!is_on)
        {
            setStatus("Auto-switching is off. No group saved for " + rname + ".", false, false);
        }
        else
        {
            setStatus("No saved group for " + rname + ". Pick one below to remember it.", false, false);
        }
        return;
    }

    const std::string source_label = (source == RULE_REGION) ? "saved for region" : "grid default";

    if (!is_on && !force_apply)
    {
        mPendingVerify = false;
        setStatus("Auto-switching is off (" + source_label + ": " + target_name + ").", false, false);
        return;
    }

    // Wait for group list at login before claiming the resident is no longer in a saved group.
    if (target_id.notNull() && !gAgent.isInGroup(target_id))
    {
        if (group_count == 0 && (now - mStartedAt) < GROUPS_WAIT_S)
        {
            setStatus("Waiting for your group list to finish loading...", false, false);
            return;
        }
        mPendingVerify = false;
        setStatus("You are not in \"" + target_name + "\" on this account. Pick another group or forget this region.", true, false);
        return;
    }

    if (active_id == target_id)
    {
        mPendingVerify = false;
        mAppliedForCurrentVisit = true;
        setStatus("Matched: " + target_name + " (" + source_label + ").", false, true);
        return;
    }

    if (!mAppliedForCurrentVisit && !mPendingVerify)
    {
        sendActivate(target_id);
        mAppliedForCurrentVisit = true;
        mPendingVerify = true;
        mPendingTarget = target_id;
        mVerifyDeadline = now + VERIFY_TIMEOUT_S;
        mRetryCount = 0;
        setStatus("Switching active group to \"" + target_name + "\" (" + source_label + ")...", false, false);
        return;
    }

    if (mPendingVerify)
    {
        if (mPendingTarget != target_id)
        {
            // Rule changed mid-flight.
            sendActivate(target_id);
            mPendingTarget = target_id;
            mVerifyDeadline = now + VERIFY_TIMEOUT_S;
            mRetryCount = 0;
            setStatus("Switching active group to \"" + target_name + "\" (" + source_label + ")...", false, false);
            return;
        }
        if (now >= mVerifyDeadline)
        {
            if (mRetryCount < MAX_RETRIES)
            {
                ++mRetryCount;
                sendActivate(target_id);
                mVerifyDeadline = now + VERIFY_TIMEOUT_S;
                setStatus("Retrying \"" + target_name + "\"...", false, false);
                return;
            }
            mPendingVerify = false;
            setStatus("Could not verify \"" + target_name + "\" as active (check RLVa or region permissions). Click Switch Now to retry.", true, false);
            return;
        }
        setStatus("Switching active group to \"" + target_name + "\" (" + source_label + ")...", false, false);
        return;
    }

    // Resident changed group manually after we already applied once this visit.
    const std::string active_name = resolveGroupName(active_id);
    setStatus("Active: " + active_name + " — saved (" + source_label + "): " + target_name + ".", false, false);
}
