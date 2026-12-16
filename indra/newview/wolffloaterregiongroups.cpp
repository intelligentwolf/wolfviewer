/**
 * @file wolffloaterregiongroups.cpp
 * @brief WolfViewer: Region Groups floater — save, manage, and auto-switch active groups per region (Ticket #1384).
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

#include "wolffloaterregiongroups.h"

#include <algorithm>
#include <vector>

#include "llagent.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llcombobox.h"
#include "llscrolllistctrl.h"
#include "llstring.h"
#include "lltextbox.h"
#include "lluicolortable.h"
#include "wolfregiongroups.h"

namespace
{
    std::string lowerCopy(std::string s)
    {
        LLStringUtil::toLower(s);
        return s;
    }

    struct GroupOption
    {
        LLUUID id;
        std::string name;
    };

    std::vector<GroupOption> sortedGroups()
    {
        std::vector<GroupOption> out;
        out.reserve(gAgent.mGroups.size());
        for (const LLGroupData& g : gAgent.mGroups)
        {
            if (g.mID.isNull()) continue;
            out.push_back({ g.mID, g.mName.empty() ? g.mID.asString() : g.mName });
        }
        std::sort(out.begin(), out.end(), [](const GroupOption& a, const GroupOption& b)
        {
            return lowerCopy(a.name) < lowerCopy(b.name);
        });
        return out;
    }
}

WolfFloaterRegionGroups::WolfFloaterRegionGroups(const LLSD& key)
    : LLFloater(key)
{
}

WolfFloaterRegionGroups::~WolfFloaterRegionGroups()
{
    mChangedConn.disconnect();
}

bool WolfFloaterRegionGroups::postBuild()
{
    mAutoSwitchCheck   = getChild<LLCheckBoxCtrl>("auto_switch_check");
    mRegionLabel       = getChild<LLTextBox>("region_label");
    mActiveGroupLabel  = getChild<LLTextBox>("active_group_label");
    mSavedRuleLabel    = getChild<LLTextBox>("saved_rule_label");
    mStatusText        = getChild<LLTextBox>("status_text");
    mSwitchNowBtn      = getChild<LLButton>("switch_now_btn");

    mRegionGroupCombo  = getChild<LLComboBox>("region_group_combo");
    mSaveRegionBtn     = getChild<LLButton>("save_region_btn");
    mUseActiveBtn      = getChild<LLButton>("use_active_btn");
    mForgetRegionBtn   = getChild<LLButton>("forget_region_btn");

    mGridDefaultLabel  = getChild<LLTextBox>("grid_default_label");
    mDefaultGroupCombo = getChild<LLComboBox>("default_group_combo");
    mSaveDefaultBtn    = getChild<LLButton>("save_default_btn");
    mClearDefaultBtn   = getChild<LLButton>("clear_default_btn");

    mSavedList         = getChild<LLScrollListCtrl>("saved_regions_list");
    mRemoveSelectedBtn = getChild<LLButton>("remove_selected_btn");
    mFeedbackText      = getChild<LLTextBox>("feedback_text");

    mAutoSwitchCheck->setCommitCallback([this](LLUICtrl*, const LLSD& val)
    {
        WolfRegionGroups::setEnabled(val.asBoolean());
        mDirty = true;
    });

    mSaveRegionBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSaveRegion(); });
    mUseActiveBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onUseActive(); });
    mForgetRegionBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onForgetRegion(); });
    mSwitchNowBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSwitchNow(); });

    mSaveDefaultBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSaveDefault(); });
    mClearDefaultBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClearDefault(); });

    mSavedList->setCommitOnSelectionChange(true);
    mSavedList->setCommitCallback([this](LLUICtrl*, const LLSD&)
    {
        if (mRemoveSelectedBtn && mSavedList)
        {
            mRemoveSelectedBtn->setEnabled(mSavedList->getFirstSelected() != nullptr);
        }
    });
    mRemoveSelectedBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRemoveSelected(); });

    mChangedConn = WolfRegionGroups::instance().setChangedCallback([this]()
    {
        mDirty = true;
    });

    return true;
}

void WolfFloaterRegionGroups::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    if (!WolfRegionGroups::allowedOnCurrentGrid())
    {
        closeFloater();
        return;
    }
    WolfRegionGroups::instance().ensureReady();
    mLastComboGroupCount = static_cast<std::size_t>(-1);
    mLastComboRegionKey.clear();
    mDirty = true;
    setFeedback(std::string(), false);
    refreshAll();
}

void WolfFloaterRegionGroups::draw()
{
    if (!WolfRegionGroups::allowedOnCurrentGrid())
    {
        closeFloater();
        return;
    }

    const LLUUID active_id = gAgent.getGroupID();
    const std::string cur_key = WolfRegionGroups::makeRegionKey(
        WolfRegionGroups::currentGridKey(), WolfRegionGroups::currentRegionName());
    if (mDirty
        || mLastComboGroupCount != gAgent.mGroups.size()
        || mLastComboRegionKey != cur_key
        || mLastObservedActive != active_id)
    {
        refreshAll();
    }

    LLFloater::draw();
}

void WolfFloaterRegionGroups::populateCombos()
{
    if (!mRegionGroupCombo || !mDefaultGroupCombo)
    {
        return;
    }

    const std::string prev_region_sel = mRegionGroupCombo->getSelectedValue().asString();
    const std::string prev_default_sel = mDefaultGroupCombo->getSelectedValue().asString();
    const std::string cur_key = WolfRegionGroups::makeRegionKey(
        WolfRegionGroups::currentGridKey(), WolfRegionGroups::currentRegionName());
    const bool region_changed = (mLastComboRegionKey != cur_key);

    const std::vector<GroupOption> groups = sortedGroups();

    auto fill_combo = [&groups](LLComboBox* combo)
    {
        combo->removeall();
        combo->add("None (no active group)", LLSD(LLUUID::null.asString()));
        for (const GroupOption& g : groups)
        {
            combo->add(g.name, LLSD(g.id.asString()));
        }
    };

    fill_combo(mRegionGroupCombo);
    fill_combo(mDefaultGroupCombo);

    const auto rule = WolfRegionGroups::instance().currentRegionRule();
    if (!region_changed && !prev_region_sel.empty())
    {
        mRegionGroupCombo->setValue(LLSD(prev_region_sel));
    }
    else if (rule.has_value())
    {
        mRegionGroupCombo->setValue(LLSD(rule->group_id.asString()));
    }
    else
    {
        mRegionGroupCombo->setValue(LLSD(gAgent.getGroupID().asString()));
    }

    const auto def = WolfRegionGroups::instance().currentGridDefault();
    if (!region_changed && !prev_default_sel.empty())
    {
        mDefaultGroupCombo->setValue(LLSD(prev_default_sel));
    }
    else if (def.has_value())
    {
        mDefaultGroupCombo->setValue(LLSD(def->group_id.asString()));
    }
    else
    {
        mDefaultGroupCombo->setValue(LLSD(gAgent.getGroupID().asString()));
    }

    mLastComboGroupCount = gAgent.mGroups.size();
    mLastComboRegionKey = cur_key;
}

void WolfFloaterRegionGroups::populateSavedList()
{
    if (!mSavedList)
    {
        return;
    }
    const std::string prev_sel = mSavedList->getSelectedValue().asString();
    mSavedList->deleteAllItems();

    const std::vector<WolfRegionGroups::RegionRule> rules = WolfRegionGroups::instance().listRegionRules();
    for (const WolfRegionGroups::RegionRule& r : rules)
    {
        LLSD row;
        row["value"] = r.key;
        row["columns"][0]["column"] = "region";
        row["columns"][0]["value"] = r.region;
        row["columns"][1]["column"] = "group";
        row["columns"][1]["value"] = WolfRegionGroups::resolveGroupName(r.group_id, r.group_name);
        row["columns"][2]["column"] = "grid";
        row["columns"][2]["value"] = r.grid;
        mSavedList->addElement(row);
    }

    if (!prev_sel.empty())
    {
        mSavedList->selectByValue(LLSD(prev_sel));
    }
    if (mRemoveSelectedBtn)
    {
        mRemoveSelectedBtn->setEnabled(mSavedList->getFirstSelected() != nullptr);
    }
}

void WolfFloaterRegionGroups::refreshAll()
{
    mDirty = false;
    WolfRegionGroups& mgr = WolfRegionGroups::instance();

    const std::string region = WolfRegionGroups::currentRegionName();
    const std::string grid = WolfRegionGroups::currentGridKey();
    const LLUUID active_id = gAgent.getGroupID();
    mLastObservedActive = active_id;

    if (mAutoSwitchCheck)
    {
        mAutoSwitchCheck->set(WolfRegionGroups::enabled());
    }

    if (mRegionLabel)
    {
        const std::string rtext = region.empty()
            ? std::string("Region: (not connected)")
            : ("Region: " + region + (grid.empty() ? std::string() : ("  (" + grid + ")")));
        mRegionLabel->setText(rtext);
    }

    if (mActiveGroupLabel)
    {
        mActiveGroupLabel->setText("Active group: " + WolfRegionGroups::resolveGroupName(active_id));
    }

    const auto rule = mgr.currentRegionRule();
    const auto def = mgr.currentGridDefault();

    if (mSavedRuleLabel)
    {
        if (rule.has_value())
        {
            mSavedRuleLabel->setText("Saved for this region: " + WolfRegionGroups::resolveGroupName(rule->group_id, rule->group_name));
        }
        else if (def.has_value())
        {
            mSavedRuleLabel->setText("Saved for this region: Not set (using grid default: "
                + WolfRegionGroups::resolveGroupName(def->group_id, def->group_name) + ")");
        }
        else
        {
            mSavedRuleLabel->setText(std::string("Saved for this region: Not set (keeps current group)"));
        }
    }

    if (mStatusText)
    {
        mStatusText->setText(mgr.statusText());
        const char* color_name = mgr.statusIsError() ? "AlertCautionTextColor" : "LabelTextColor";
        mStatusText->setColor(LLUIColorTable::instance().getColor(color_name));
    }

    if (mSwitchNowBtn)
    {
        mSwitchNowBtn->setEnabled(mgr.canSwitchNow());
    }

    const bool has_region = !region.empty() && !grid.empty();
    if (mSaveRegionBtn)   mSaveRegionBtn->setEnabled(has_region);
    if (mUseActiveBtn)    mUseActiveBtn->setEnabled(has_region);
    if (mForgetRegionBtn) mForgetRegionBtn->setEnabled(has_region && mgr.hasRuleForCurrentRegion());

    if (mGridDefaultLabel)
    {
        const std::string gname = grid.empty() ? std::string("current grid") : grid;
        if (def.has_value())
        {
            mGridDefaultLabel->setText("Default for " + gname + ": "
                + WolfRegionGroups::resolveGroupName(def->group_id, def->group_name));
        }
        else
        {
            mGridDefaultLabel->setText("Default for " + gname + ": Not set (keeps current group)");
        }
    }
    if (mSaveDefaultBtn)  mSaveDefaultBtn->setEnabled(!grid.empty());
    if (mClearDefaultBtn) mClearDefaultBtn->setEnabled(!grid.empty() && def.has_value());

    populateCombos();
    populateSavedList();
}

void WolfFloaterRegionGroups::setFeedback(const std::string& text, bool error)
{
    if (!mFeedbackText)
    {
        return;
    }
    mFeedbackText->setText(text);
    mFeedbackText->setColor(LLUIColorTable::instance().getColor(error ? "AlertCautionTextColor" : "LabelTextColor"));
}

void WolfFloaterRegionGroups::onSaveRegion()
{
    if (!mRegionGroupCombo) return;
    LLUUID gid;
    const std::string val = mRegionGroupCombo->getSelectedValue().asString();
    if (!val.empty() && !gid.set(val, false))
    {
        setFeedback("Please pick a valid group from the list.", true);
        return;
    }
    const std::string gname = WolfRegionGroups::resolveGroupName(gid);
    if (WolfRegionGroups::instance().setGroupForCurrentRegion(gid, gname))
    {
        setFeedback("Saved \"" + gname + "\" for " + WolfRegionGroups::currentRegionName() + ".", false);
        refreshAll();
    }
    else
    {
        setFeedback("Could not save rule for the current region.", true);
    }
}

void WolfFloaterRegionGroups::onUseActive()
{
    if (WolfRegionGroups::instance().rememberActiveForCurrentRegion())
    {
        const std::string gname = WolfRegionGroups::resolveGroupName(gAgent.getGroupID());
        setFeedback("Remembered active group \"" + gname + "\" for " + WolfRegionGroups::currentRegionName() + ".", false);
        refreshAll();
    }
    else
    {
        setFeedback("Could not save active group for the current region.", true);
    }
}

void WolfFloaterRegionGroups::onForgetRegion()
{
    const std::string region = WolfRegionGroups::currentRegionName();
    if (WolfRegionGroups::instance().forgetCurrentRegion())
    {
        setFeedback("Forgot saved group for " + region + ".", false);
        refreshAll();
    }
    else
    {
        setFeedback("No saved group to forget for this region.", true);
    }
}

void WolfFloaterRegionGroups::onSaveDefault()
{
    if (!mDefaultGroupCombo) return;
    LLUUID gid;
    const std::string val = mDefaultGroupCombo->getSelectedValue().asString();
    if (!val.empty() && !gid.set(val, false))
    {
        setFeedback("Please pick a valid group for the grid default.", true);
        return;
    }
    const std::string gname = WolfRegionGroups::resolveGroupName(gid);
    if (WolfRegionGroups::instance().setCurrentGridDefault(gid, gname))
    {
        setFeedback("Saved grid default \"" + gname + "\".", false);
        refreshAll();
    }
    else
    {
        setFeedback("Could not save grid default.", true);
    }
}

void WolfFloaterRegionGroups::onClearDefault()
{
    if (WolfRegionGroups::instance().clearCurrentGridDefault())
    {
        setFeedback("Cleared default group for this grid.", false);
        refreshAll();
    }
    else
    {
        setFeedback("No grid default was set.", true);
    }
}

void WolfFloaterRegionGroups::onSwitchNow()
{
    WolfRegionGroups::instance().applyNow();
    refreshAll();
}

void WolfFloaterRegionGroups::onRemoveSelected()
{
    if (!mSavedList) return;
    LLScrollListItem* item = mSavedList->getFirstSelected();
    if (!item)
    {
        setFeedback("Select a saved region in the list first.", true);
        return;
    }
    const std::string key = item->getValue().asString();
    if (WolfRegionGroups::instance().forgetRegionByKey(key))
    {
        setFeedback("Removed saved region entry.", false);
        refreshAll();
    }
    else
    {
        setFeedback("Could not remove the selected entry.", true);
    }
}
