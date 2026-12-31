/**
 * @file wolffloatercoasters.h
 * @brief WolfViewer: Roller Coasters and Waterslides Studio (ticket 1537).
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

#ifndef WOLF_FLOATER_COASTERS_H
#define WOLF_FLOATER_COASTERS_H

#include <string>
#include <utility>
#include <vector>

#include "llfloater.h"
#include "llframetimer.h"
#include "lluuid.h"
#include "llview.h"
#include "v2math.h"
#include "v3math.h"
#include "wolffloatertunnels.h"

class LLButton;
class LLComboBox;
class LLProgressBar;
class LLTextBox;

namespace WolfRidePreviewData { struct MeshDef; }

namespace WolfCoasters
{
    /** A "WolfRide1|..." line from an object to this agent (llRegionSayTo): the Coasters window's, never chat. */
    bool onObjectChat(const LLUUID& source, const LLUUID& owner, U8 chat_type, const std::string& text);
}

/** Interactive 3D turntable preview widget displaying the real sculpted v2 ride vehicles (coaster cars / inner tube). */
class WolfRidePreview : public LLView
{
public:
    explicit WolfRidePreview(const Params& p);
    void setKind(S32 kind); // 0 = wood coaster car, 1 = steel coaster car, 2 = waterslide inner-tube
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    void onMouseCaptureLost() override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    void draw() override;

private:
    S32 mKind = 0;
    const WolfRidePreviewData::MeshDef* mMesh = nullptr;
    F32 mYaw = -0.68f;
    F32 mPhase = 0.f;
    bool mDragging = false;
    S32 mLastX = 0;
    LLFrameTimer mTurn;
    std::vector<LLVector3> mProj;
    std::vector<std::pair<F32, U32>> mOrder;
};

class WolfFloaterCoasters : public LLFloater, public WolfRouteHost
{
public:
    explicit WolfFloaterCoasters(const LLSD& key);
    ~WolfFloaterCoasters() override;
    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void onClose(bool app_quitting) override;
    void draw() override;

    // WolfRouteHost (the pen)
    void clickAt(F32 x, F32 y) override;
    void moveClick(S32 k, F32 x, F32 y, bool done) override;
    void undoPoint() override;
    void removeClick(S32 k) override;
    void insertClickNear(F32 x, F32 y) override;
    void setStatus(const std::string& text, bool error) override;
    void penStopped() override;
    F32 planeHeight() const override;
    const std::vector<LLVector2>& clicks() const override { return mClicks; }
    bool routeEditing() const override;
    std::string noGroundText(bool underground) const override;
    std::string escapeText() const override;
    std::string markerLabel(size_t k) const override;
    std::string routeHint() const override;
    bool joinClicks() const override;
    void renderRouteExtras(LLViewerRegion* rgn) override;

    /** A line from the set up box (WolfCoasters::onObjectChat). */
    void onBoxLine(const LLUUID& source, const std::string& text);

private:
    struct Node
    {
        LLVector3 mPos;    // region metres
        F32 mGround = 0.f;
        S32 mKind = 2;     // 0 = station/launch/pool, 1 = vertical support, 2 = air spline point
    };
    struct RegionRide
    {
        std::string mKey;
        std::string mRideId;
        S32 mLine = 0;
        std::string mLabel;
        std::vector<LLUUID> mRoots;
    };
    enum EBox { BOX_NONE, BOX_FINDING, BOX_READY };
    enum EConfirm { CONFIRM_NONE, CONFIRM_START_OVER, CONFIRM_CLEAR_ONE, CONFIRM_CLEAR_ALL };

    size_t minPoints() const;
    bool isCoaster() const;
    std::string kindWord() const;
    std::string kindName() const;
    std::string heightWord() const;
    std::string nextRideId() const;
    std::string pointsText() const;
    void selectKind(S32 idx);
    void selectHeight(S32 idx);
    void setConfirm(EConfirm c);
    void cancelClearConfirm();
    void scanRegionRides();
    const RegionRide* selectedRegionRide() const;
    void onClearOne();
    void onClearAll();
    void executeClearRide(const RegionRide& r);
    void executeClearAllRides();
    static void clearDerezCoro(std::vector<LLUUID> targets, LLUUID region_id);
    void changed();
    bool sendWithPoints(const std::string& head, const std::string& tail, const std::string& token);
    void extendLoop();
    void sendPlan();
    void onBuild();
    void startOver();
    void lookFromAbove();
    void giveCameraBack();
    bool penAllowed() const;
    void keepPen();
    void updateControls();
    void say(const std::string& text);
    void needBox();
    static void boxCoro(LLHandle<LLFloater> h, U32 gen);
    void boxFailed(const std::string& why);
    void stopBox();
    void endBuilding(const std::string& why, bool error);
    void setTextIfChanged(LLTextBox* box, const std::string& text);

    LLTextBox* mPtsPill = nullptr;
    LLTextBox* mHint = nullptr;
    WolfRidePreview* mPreview = nullptr;
    LLButton* mKindBtn[3] = {};
    LLButton* mHeightBtn[3] = {};
    LLTextBox* mStatLen = nullptr;
    LLTextBox* mStatDrop = nullptr;
    LLTextBox* mStatSup = nullptr;
    LLTextBox* mStatSpeed = nullptr;
    LLButton* mUndoBtn = nullptr;
    LLButton* mExtendBtn = nullptr;
    LLButton* mStartOverBtn = nullptr;
    LLButton* mKeepBtn = nullptr;
    LLButton* mTopViewBtn = nullptr;
    LLTextBox* mPlanInfo = nullptr;
    LLTextBox* mRidesCount = nullptr;
    LLComboBox* mRidesCombo = nullptr;
    LLButton* mClearOneBtn = nullptr;
    LLButton* mClearAllBtn = nullptr;
    LLButton* mBuildBtn = nullptr;
    LLProgressBar* mProgress = nullptr;
    LLTextBox* mStatus = nullptr;

    S32 mKindIdx = 0;    // 0 wood, 1 steel, 2 slide
    S32 mHeightIdx = 1;  // 0 low (Gentle), 1 med (Thrill), 2 high (Tall)
    EConfirm mConfirm = CONFIRM_NONE;
    std::string mStatLenStr = "--";
    std::string mStatDropStr = "--";
    std::string mStatSupStr = "--";
    std::string mStatSpeedStr = "--";

    std::vector<RegionRide> mRegionRides;
    std::string mSelectedRideKey;
    F64 mLastRideScan = 0.0;

    std::vector<LLVector2> mClicks;
    LLUUID mRegionAt;
    bool mPenWanted = false;
    bool mStartPending = false;

    EBox mBox = BOX_NONE;
    LLUUID mBoxId;
    std::string mBox8;
    LLUUID mWaitFor;
    bool mBoxCoroRunning = false;
    U32 mBoxGen = 0;
    F64 mBoxRetryAt = 0.0;
    F64 mBoxBackoff = 0.0;
    bool mBoxAlerted = false;
    bool mBusyKitSeen = false;

    bool mPlanDirty = false;
    F64 mChangedAt = 0.0;
    S32 mPlanReq = 0;
    bool mPlanOk = false;
    std::vector<Node> mPlan;
    std::vector<Node> mPlanPending;
    S32 mPlanPendingReq = 0;
    std::string mPlanText;

    bool mBuilding = false;
    F64 mBuildNewsAt = 0.0;
    bool mQuietSaid = false;
    std::string mOpenNote;

    bool mCamSaved = false, mCamWasOnAvatar = true;
    LLVector3d mCamPos, mCamFocus, mCamFocusSet;
};

#endif // WOLF_FLOATER_COASTERS_H
