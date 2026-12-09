/**
 * @file wolffloaterroads.h
 * @brief WolfViewer: Build Roads, Bridges & Tunnels window (WolfRouteHost + WolfToolTunnel).
 *
 * Persona: A landowner or builder on Wolf Territories who wants to connect hills, rivers, and valleys
 *          with smooth roads without manually aligning dozens of prims.
 * Story:   "I click out a road route across hills, rivers, or ravines — seeing bridges and tunnels
 *           previewed automatically — and click Build Road to lay it in under a minute."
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

#ifndef WOLF_FLOATER_ROADS_H
#define WOLF_FLOATER_ROADS_H

#include <string>
#include <vector>

#include "lleditmenuhandler.h"
#include "llfloater.h"
#include "llsettingsdaycycle.h"
#include "llsettingssky.h"
#include "llsettingswater.h"
#include "lluuid.h"
#include "v3math.h"
#include "v3dmath.h"
#include "wolffloatertunnels.h"
#include "wolfroadsmath.h"

class LLButton;
class LLCheckBoxCtrl;
class LLComboBox;
class LLPanel;
class LLScrollContainer;
class LLSpinCtrl;
class LLTextBox;
class WolfDigProgress;

class WolfFloaterRoads : public LLFloater, public WolfRouteHost, public LLEditMenuHandler
{
public:
    explicit WolfFloaterRoads(const LLSD& key);
    ~WolfFloaterRoads() override;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void onClose(bool app_quitting) override;
    void onFocusReceived() override;
    void draw() override;

    // WolfRouteHost overrides (pen interaction + 3D/2D live preview)
    void clickAt(F32 x, F32 y) override;
    void moveClick(S32 k, F32 x, F32 y, bool done) override;
    void undoPoint() override;
    void removeClick(S32 k) override;
    void insertClickNear(F32 x, F32 y) override;
    void setStatus(const std::string& text, bool error) override;
    void penStopped() override;
    bool customSurface() const override;
    bool pickSurface(S32 x, S32 y, LLVector3& out) const override;
    bool surfaceZ(F32 x, F32 y, F32& z) const override;
    F32 planeHeight() const override;
    const std::vector<LLVector2>& clicks() const override { return mClicks; }
    bool routeEditing() const override;
    std::string noGroundText(bool underground) const override;
    std::string escapeText() const override;
    F32 cursorRadius() const override;
    std::string markerLabel(size_t k) const override;
    std::string routeHint() const override;
    void renderRouteExtras(LLViewerRegion* rgn) override;
    void drawRouteExtras(LLViewerRegion* rgn) override;
    bool joinClicks() const override { return false; }
    bool markersMovable() const override { return !mBuilding && !mUndoing; }

    // LLEditMenuHandler (Ctrl+Z removes last waypoint while editing)
    void undo() override;
    bool canUndo() const override;
    void replaceHistoryRoot(const LLUUID& oldRoot, const std::vector<LLUUID>& newRoots);

    struct BuiltRoadRecord
    {
        LLUUID mRegionId;
        std::vector<LLUUID> mRootIds;
        std::vector<U32> mRootLocalIds;
        std::vector<S32> mTunnelBoxIds;
        S32 mTerraformSteps = 0;
        std::string mLabel;
    };

private:
    WolfRoadsMath::Params readParams() const;
    F32 currentAirAltitudeM() const;
    bool airModeActive() const;
    F32 avatarFootRegionZ() const;
    void replan();
    void updateControls();
    void relayout();
    void keepPen();
    bool penAllowed() const;
    void lookDown();
    void giveCameraBack();
    void updateSeeThrough();
    void applyMiddayMode();
    void restoreMiddayMode();
    void onToggleMidday();
    void askQuestion(const std::string& prompt);
    void clearQuestion();

    void onUndoPoint();
    void onStartOver();
    void onConfirmYes();
    void onConfirmNo();
    void onSettingChanged();
    void onUseMyHeight();
    void onUseGround();
    void onBuild();
    void onUndoLastRoad();

    static void buildCoro(LLHandle<LLFloater> handle,
                          LLUUID regionId,
                          std::vector<LLVector2> waypoints,
                          WolfRoadsMath::Params params,
                          WolfRoadsMath::Plan plan);
    static void undoCoro(LLHandle<LLFloater> handle, BuiltRoadRecord rec);

    std::vector<LLVector2> mClicks;
    WolfRoadsMath::Plan mPlan;
    bool mPlanDirty = true;
    F64 mPlanAt = 0.0;
    F64 mNextPropsPollAt = 0.0;
    size_t mLastKnownRoadProps = 0;
    S32 mLastStyle = 0;
    S32 mObstacleCount = 0;
    bool mAirZAutoSet = false;

    LLUUID mRegionId;
    bool mPenWanted = false;
    bool mStartPending = false;
    bool mBuilding = false;
    bool mUndoing = false;
    bool mConfirmClear = false;
    bool mSeeThroughActive = false;

    bool mCamSaved = false;
    bool mCamWasOnAvatar = true;
    LLVector3d mCamPos;
    LLVector3d mCamFocus;
    LLVector3d mCamFocusSet;

    bool mMiddayApplied = false;
    bool mHadLocalEnv = false;
    bool mSavedSkyFixed = false;
    LLSettingsDay::ptr_t mSavedDay;
    LLSettingsDay::Seconds mSavedDayLength{ 0 };
    LLSettingsDay::Seconds mSavedDayOffset{ 0 };
    LLSettingsSky::ptr_t mSavedSky;
    LLSettingsWater::ptr_t mSavedWater;
    LLSettingsSky::ptr_t mAppliedMiddaySky;

    std::vector<BuiltRoadRecord> mHistory;

    LLScrollContainer* mScroll = nullptr;
    LLPanel* mContent = nullptr;
    S32 mHeaderH = 0;
    S32 mContentW = 0;
    S32 mContentH = 0;
    S32 mAreaH = -1;

    LLTextBox* mHint = nullptr;
    LLTextBox* mAskText = nullptr;
    LLTextBox* mSummary = nullptr;
    LLTextBox* mStatus = nullptr;
    LLButton* mUndoPtBtn = nullptr;
    LLButton* mClearBtn = nullptr;
    LLButton* mTopViewBtn = nullptr;
    LLButton* mAskYesBtn = nullptr;
    LLButton* mAskNoBtn = nullptr;
    LLButton* mUndoBuildBtn = nullptr;
    LLButton* mBuildBtn = nullptr;
    LLComboBox* mModeCombo = nullptr;
    LLComboBox* mStyleCombo = nullptr;
    LLSpinCtrl* mWidthSpin = nullptr;
    LLSpinCtrl* mMaxGradeSpin = nullptr;
    LLSpinCtrl* mAirZSpin = nullptr;
    LLButton* mUseMyHeightBtn = nullptr;
    LLButton* mUseGroundBtn = nullptr;
    LLCheckBoxCtrl* mSidewalksCheck = nullptr;
    LLCheckBoxCtrl* mLightsCheck = nullptr;
    LLCheckBoxCtrl* mTerraformCheck = nullptr;
    LLCheckBoxCtrl* mMiddayCheck = nullptr;
    WolfDigProgress* mProgress = nullptr;
};

#endif // WOLF_FLOATER_ROADS_H
