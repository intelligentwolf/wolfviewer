/**
 * @file wolffloatermachinima.h
 * @brief WolfViewer: Machinima Studio broadcast multi-cam switcher floater.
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

#ifndef WOLF_FLOATER_MACHINIMA_H
#define WOLF_FLOATER_MACHINIMA_H

#include <string>

#include "llfloater.h"

class LLButton;
class LLComboBox;
class LLTextBox;
class LLView;
class WolfMachinimaMonitorDesk;

class WolfFloaterMachinima : public LLFloater
{
public:
    WolfFloaterMachinima(const LLSD& key);
    ~WolfFloaterMachinima() override;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void onClose(bool app_quitting) override;
    void draw() override;
    bool handleKeyHere(KEY key, MASK mask) override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;

    void onTileActivated(S32 index, bool force_cut);
    void onTileSelectedOnly(S32 index);

private:
    void refresh() override;
    void drawStatusStrip();

    void onPresetClicked(S32 preset);
    void onToggleAutoDirector();
    void onRecord();
    void startRecordingNow();
    void onPause();
    void onSetFromView();
    void onSetDollyEnd();
    void onLockSubject();
    void onFreeCam();
    void onLensChanged();
    void onPlaySaved();

    LLButton* mPresetConvBtn = nullptr;
    LLButton* mPresetClubBtn = nullptr;
    LLButton* mPresetShowBtn = nullptr;
    LLButton* mPresetActionBtn = nullptr;
    LLButton* mRefreshThumbsBtn = nullptr;
    LLButton* mAutoDirectorBtn = nullptr;
    LLButton* mFreeCamBtn = nullptr;

    LLComboBox* mPaceCombo = nullptr;
    LLComboBox* mTransitionCombo = nullptr;
    LLComboBox* mLensCombo = nullptr;
    LLComboBox* mLetterboxCombo = nullptr;

    LLComboBox* mSelectedCamCombo = nullptr;
    LLButton* mSetViewBtn = nullptr;
    LLButton* mSetDollyBtn = nullptr;
    LLButton* mLockSubjectBtn = nullptr;

    LLTextBox* mStatusText = nullptr;
    LLButton* mRecordBtn = nullptr;
    LLButton* mPauseBtn = nullptr;
    LLButton* mPlayBtn = nullptr;
    LLButton* mOpenFolderBtn = nullptr;
    LLButton* mAudioSettingsBtn = nullptr;
    LLTextBox* mRecDetailText = nullptr;

    WolfMachinimaMonitorDesk* mMonitorDesk = nullptr;
    LLView* mRecStatusBar = nullptr;

    std::string mStartError;
    std::string mActionFeedback;
    F64 mFeedbackUntil = 0.0;
    std::string mSavedFile;
    U64 mSavedBytes = 0;

    F32 mMeterL = 0.f;
    F32 mMeterR = 0.f;
    F64 mLastMeterSec = 0.0;
};

#endif // WOLF_FLOATER_MACHINIMA_H
