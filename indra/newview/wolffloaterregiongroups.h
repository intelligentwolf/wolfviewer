/**
 * @file wolffloaterregiongroups.h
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

#ifndef WOLF_FLOATERREGIONGROUPS_H
#define WOLF_FLOATERREGIONGROUPS_H

#include <cstddef>
#include <string>

#include <boost/signals2.hpp>

#include "llfloater.h"
#include "lluuid.h"

class LLButton;
class LLCheckBoxCtrl;
class LLComboBox;
class LLScrollListCtrl;
class LLTextBox;

class WolfFloaterRegionGroups : public LLFloater
{
public:
    explicit WolfFloaterRegionGroups(const LLSD& key);
    ~WolfFloaterRegionGroups() override;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void draw() override;

private:
    void refreshAll();
    void populateCombos();
    void populateSavedList();

    void onSaveRegion();
    void onUseActive();
    void onForgetRegion();
    void onSaveDefault();
    void onClearDefault();
    void onSwitchNow();
    void onRemoveSelected();
    void setFeedback(const std::string& text, bool error);

    LLCheckBoxCtrl*   mAutoSwitchCheck = nullptr;
    LLTextBox*        mRegionLabel = nullptr;
    LLTextBox*        mActiveGroupLabel = nullptr;
    LLTextBox*        mSavedRuleLabel = nullptr;
    LLTextBox*        mStatusText = nullptr;
    LLButton*         mSwitchNowBtn = nullptr;

    LLComboBox*       mRegionGroupCombo = nullptr;
    LLButton*         mSaveRegionBtn = nullptr;
    LLButton*         mUseActiveBtn = nullptr;
    LLButton*         mForgetRegionBtn = nullptr;

    LLTextBox*        mGridDefaultLabel = nullptr;
    LLComboBox*       mDefaultGroupCombo = nullptr;
    LLButton*         mSaveDefaultBtn = nullptr;
    LLButton*         mClearDefaultBtn = nullptr;

    LLScrollListCtrl* mSavedList = nullptr;
    LLButton*         mRemoveSelectedBtn = nullptr;
    LLTextBox*        mFeedbackText = nullptr;

    boost::signals2::connection mChangedConn;
    std::size_t mLastComboGroupCount = static_cast<std::size_t>(-1);
    std::string mLastComboRegionKey;
    LLUUID      mLastObservedActive;
    bool        mDirty = true;
};

#endif // WOLF_FLOATERREGIONGROUPS_H
