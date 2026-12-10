/**
 * @file wolfmachinima.h
 * @brief WolfViewer: Machinima Studio multi-camera switcher and Auto-Director engine.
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

#ifndef WOLF_MACHINIMA_H
#define WOLF_MACHINIMA_H

#include <array>
#include <string>
#include <vector>

#include "llframetimer.h"
#include "llpointer.h"
#include "llsingleton.h"
#include "lluuid.h"
#include "v3dmath.h"
#include "v3math.h"

class LLViewerTexture;

/**
 * Multi-camera virtual studio switcher and Auto-Director for WolfViewer.
 * Holds up to 6 virtual cameras (tripod, tracking fly-by pan, subject-follow rig,
 * two-shot conversation frame, continuous orbit, and A->B dolly), drives smooth
 * cubic transitions or hard cuts, auto-cuts on voice/chat activity or scene rhythm,
 * manages non-destructive Quiet-on-Set hiding and cinema letterboxing, and updates
 * camera tile thumbnails safely across both OpenGL and Native Vulkan.
 */
class WolfMachinima : public LLSingleton<WolfMachinima>
{
    LLSINGLETON(WolfMachinima);
    ~WolfMachinima() override = default;

public:
    static constexpr S32 kCameraCount = 6;
    static constexpr U32 kThumbWidth = 256;
    static constexpr U32 kThumbHeight = 144;

    enum EScenePreset
    {
        SCENE_NONE = 0,
        SCENE_CONVERSATION,
        SCENE_CLUB,
        SCENE_SHOWCASE,
        SCENE_ACTION
    };

    enum ERigMode
    {
        RIG_TRIPOD = 0,
        RIG_TRACK_SUBJECT,
        RIG_FOLLOW_SUBJECT,
        RIG_TWO_SHOT,
        RIG_ORBIT,
        RIG_DOLLY
    };

    enum ELensPreset
    {
        LENS_24MM = 0,
        LENS_35MM,
        LENS_50MM,
        LENS_85MM
    };

    enum ETransitionMode
    {
        TRANS_CUT = 0,
        TRANS_SMOOTH_FAST,
        TRANS_SMOOTH_NORMAL,
        TRANS_SMOOTH_SLOW
    };

    enum EDirectorPace
    {
        PACE_FAST = 0,
        PACE_NORMAL,
        PACE_CINEMATIC
    };

    enum ELetterboxMode
    {
        LETTERBOX_OFF = 0,
        LETTERBOX_185,
        LETTERBOX_239
    };

    struct CameraSlot
    {
        bool configured = false;
        std::string label;
        ERigMode rig = RIG_TRIPOD;
        ELensPreset lens = LENS_50MM;

        LLVector3d pos_global;
        LLVector3d focus_global;
        LLVector3d dolly_end_pos_global;
        LLVector3d dolly_end_focus_global;
        F32 dolly_duration_sec = 8.f;
        F64 activated_at_sec = 0.0;

        LLUUID subject_id;
        LLUUID secondary_subject_id;
        LLVector3 local_pos_offset;
        LLVector3 local_focus_offset;

        LLVector3d anchor_global;
        F32 orbit_radius = 6.f;
        F32 orbit_height = 2.2f;
        F32 orbit_speed = 0.16f;
        F32 orbit_phase = 0.f;

        bool follow_smoothed_valid = false;
        LLVector3d follow_smoothed_pos;
        LLVector3d follow_smoothed_focus;

        LLPointer<LLViewerTexture> thumb_tex;
        bool thumb_dirty = false;
    };

    /** Called by WolfFloaterMachinima when opened/closed or minimized. */
    void setFloaterOpen(bool open);
    bool isFloaterOpen() const { return mFloaterOpen; }

    /** -1 when Free Camera (normal viewer controls), or 0..5 when a studio cam is Program. */
    S32 activeCamera() const { return mActiveCam; }
    /** -1 when not blending, or 0..5 for the destination cam during a smooth transition. */
    S32 transitionTargetCamera() const;
    /** 0..1 progress of active blend. */
    F32 transitionProgress() const;
    bool isActive() const { return mActiveCam >= 0 && mActiveCam < kCameraCount; }

    S32 selectedCamera() const { return mSelectedCam; }
    void setSelectedCamera(S32 index);

    const CameraSlot& slot(S32 index) const;

    /** Switch live Program camera; force_cut skips smooth blending. */
    void switchToCamera(S32 index, bool force_cut = false);
    /** Return camera control back to standard WolfViewer controls. */
    void releaseCamera();

    /** Frame or adjust individual camera slots from current view or selection. */
    void setSlotFromCurrentView(S32 index);
    bool setSlotDollyEndFromCurrentView(S32 index);
    bool lockSlotToSelectionOrNearest(S32 index, std::string& out_status);
    void setSlotLens(S32 index, ELensPreset lens);

    /** One-click 6-camera setup for common filming scenarios. */
    void setupScene(EScenePreset preset, std::string& out_status);
    void refreshAllThumbnails();

    bool autoDirector() const { return mAutoDirector; }
    void setAutoDirector(bool on);
    EScenePreset activePreset() const { return mPreset; }
    const std::string& statusSummary() const { return mStatusSummary; }

    bool isSubjectSpeaking(const LLUUID& id) const;

    static const char* lensLabel(ELensPreset lens);
    static const char* rigLabel(ERigMode rig);
    static F32 lensFovRadians(ELensPreset lens);

    /** Main loop hook right after gAgentCamera.updateCamera(). */
    void updateAndApplyCamera();
    /** Idle hook: captures at most one dirty camera thumbnail per frame when not recording. */
    void capturePendingThumbnailsIdle();

    /** Engine-wide static hooks guarded on instanceExists(). */
    static void shutdown();
    static bool quietOnSetActive();
    static bool wantsLetterbox();
    static void drawLetterboxWorld();

private:
    struct EvaluatedPose
    {
        bool valid = false;
        LLVector3d pos_global;
        LLVector3d focus_global;
        LLVector3 up = LLVector3::z_axis;
        F32 fov_rad = 0.564f;
    };

    EvaluatedPose evaluateSlot(S32 index, F64 now_sec, F32 dt_sec);
    void tickAutoDirector(F64 now_sec);
    void updateLiveProgramThumbnail();
    void uploadThumbnailRGB(CameraSlot& slot, const std::vector<U8>& rgb);
    void clearFollowSmoothing(S32 index);

    static F32 transitionDurationSec(ETransitionMode mode);
    static F64 paceHoldSec(EDirectorPace pace);

    std::array<CameraSlot, kCameraCount> mSlots;
    S32 mActiveCam = -1;
    S32 mSelectedCam = 0;
    EScenePreset mPreset = SCENE_NONE;

    bool mFloaterOpen = false;
    bool mAutoDirector = false;
    bool mCapturingThumb = false;

    bool mInTransition = false;
    S32 mTransTargetCam = -1;
    LLVector3d mTransStartPos;
    LLVector3d mTransStartFocus;
    LLVector3 mTransStartUp = LLVector3::z_axis;
    F32 mTransStartFov = 0.564f;
    F64 mTransStartSec = 0.0;
    F32 mTransDurationSec = 1.8f;

    bool mHasCurrentPose = false;
    EvaluatedPose mCurrentPose;

    F64 mLastCutSec = 0.0;
    F64 mLastUpdateSec = 0.0;
    F64 mLastThumbSec = 0.0;
    S32 mShowcaseSeqIdx = 0;
    S32 mClubSeqIdx = 0;
    S32 mActionSeqIdx = 0;

    LLUUID mConvActorA;
    LLUUID mConvActorB;
    LLUUID mLastSpeakerCutId;
    F64 mLastSpeakerActivitySec = 0.0;
    F32 mSeenChatTimeA = -1.f;
    F32 mSeenChatTimeB = -1.f;
    F64 mChatActiveUntilA = 0.0;
    F64 mChatActiveUntilB = 0.0;

    std::string mStatusSummary;

    U32 mRecPreviewSerial = 0;
    std::vector<U8> mRecPreviewRGB;
};

#endif // WOLF_MACHINIMA_H
