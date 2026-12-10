/**
 * @file wolfmachinima.cpp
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

#include "llviewerprecompiledheaders.h"

#include "wolfmachinima.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "llagent.h"
#include "llagentcamera.h"
#include "llcharacter.h"
#include "llfocusmgr.h"
#include "llgl.h"
#include "llimage.h"
#include "llrender.h"
#include "llrender2dutils.h"
#include "llselectmgr.h"
#include "llsnapshotmodel.h"
#include "llspeakers.h"
#include "llstartup.h"
#include "llviewercontrol.h"
#include "llviewercamera.h"
#include "llviewerdisplay.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewershadermgr.h"
#include "llviewertexture.h"
#include "llviewerwindow.h"
#include "llvoavatar.h"
#include "llvoavatarself.h"
#include "llvoiceclient.h"
#include "llworld.h"
#include "wolfrecorder.h"

extern bool gSnapshot;
extern bool gCubeSnapshot;
extern bool gDisplaySwapBuffers;

namespace
{
    F64 nowSec()
    {
        return LLFrameTimer::getElapsedSeconds();
    }

    F32 smoothstep(F32 t)
    {
        const F32 c = llclamp(t, 0.f, 1.f);
        return c * c * (3.f - 2.f * c);
    }

    std::string trimResidentSuffix(std::string name)
    {
        static const std::string kSuffix = " Resident";
        if (name.size() > kSuffix.size() &&
            name.compare(name.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0)
        {
            name.resize(name.size() - kSuffix.size());
        }
        return name.empty() ? std::string("Resident") : name;
    }

    LLVector3d globalFromAgent(const LLVector3& agent_pos)
    {
        return gAgent.getPosGlobalFromAgent(agent_pos);
    }

    LLVector3 safeNormXY(LLVector3 v, const LLVector3& fallback)
    {
        v.mV[VZ] = 0.f;
        if (v.lengthSquared() < 1e-5f)
        {
            LLVector3 f = fallback;
            f.mV[VZ] = 0.f;
            if (f.lengthSquared() < 1e-5f) return LLVector3::x_axis;
            f.normalize();
            return f;
        }
        v.normalize();
        return v;
    }

    LLVector3 subjectHeadOrCenterAgent(LLViewerObject* obj)
    {
        if (!obj) return gAgent.getPositionAgent() + LLVector3(0.f, 0.f, 0.7f);
        if (obj->isAvatar())
        {
            LLVOAvatar* av = static_cast<LLVOAvatar*>(obj);
            if (av->mHeadp) return av->mHeadp->getWorldPosition();
            return av->getRenderPosition() + LLVector3(0.f, 0.f, 0.72f);
        }
        return obj->getRenderPosition();
    }

    LLVector3 subjectForwardXY(LLViewerObject* obj)
    {
        if (!obj) return LLVector3::x_axis;
        if (obj->isAvatar())
        {
            LLVOAvatar* av = static_cast<LLVOAvatar*>(obj);
            const LLQuaternion q = av->mPelvisp ? av->mPelvisp->getWorldRotation() : av->getRenderRotation();
            return safeNormXY(LLVector3::x_axis * q, LLVector3::x_axis);
        }
        const LLVector3 vel = obj->getVelocity();
        if (vel.lengthSquared() > 1.0f)
        {
            return safeNormXY(vel, LLVector3::x_axis);
        }
        if (isAgentAvatarValid() && gAgentAvatarp->isSitting() && gAgentAvatarp->getRootEdit() == obj && gAgentAvatarp->mPelvisp)
        {
            return safeNormXY(LLVector3::x_axis * gAgentAvatarp->mPelvisp->getWorldRotation(), LLVector3::x_axis);
        }
        return safeNormXY(LLVector3::x_axis * obj->getRenderRotation(), LLVector3::x_axis);
    }

    LLVector3d clampAboveGround(LLVector3d pos_global, F32 min_clear_m)
    {
        if (LLWorld* world = LLWorld::getInstance())
        {
            const F32 land_z = world->resolveLandHeightGlobal(pos_global);
            if (pos_global.mdV[VZ] < (F64)(land_z + min_clear_m))
            {
                pos_global.mdV[VZ] = (F64)(land_z + min_clear_m);
            }
        }
        return pos_global;
    }

    struct NearbyAvatar
    {
        LLVOAvatar* av = nullptr;
        LLUUID id;
        std::string name;
        LLVector3 head_agent;
        F32 dist_to_agent = 0.f;
    };

    std::vector<NearbyAvatar> gatherNearbyAvatars(F32 max_dist_m)
    {
        std::vector<NearbyAvatar> out;
        const LLVector3 my_pos = isAgentAvatarValid() ? gAgentAvatarp->getRenderPosition() : gAgent.getPositionAgent();
        for (LLCharacter* c : LLCharacter::sInstances)
        {
            LLVOAvatar* av = dynamic_cast<LLVOAvatar*>(c);
            if (!av || av->isDead() || av->isControlAvatar() || av->isUIAvatar()) continue;
            const LLVector3 head = subjectHeadOrCenterAgent(av);
            const F32 d = (av->getRenderPosition() - my_pos).length();
            if (d <= max_dist_m)
            {
                NearbyAvatar n;
                n.av = av;
                n.id = av->getID();
                n.name = trimResidentSuffix(av->getFullname());
                n.head_agent = head;
                n.dist_to_agent = d;
                out.push_back(n);
            }
        }
        std::sort(out.begin(), out.end(), [](const NearbyAvatar& a, const NearbyAvatar& b) {
            if (a.av && b.av && a.av->isSelf() != b.av->isSelf()) return !a.av->isSelf();
            return a.dist_to_agent < b.dist_to_agent;
        });
        return out;
    }
}

WolfMachinima::WolfMachinima()
{
    mStatusSummary = "Choose a 1-click Scene Preset or click any empty tile to capture a camera angle.";
}

const WolfMachinima::CameraSlot& WolfMachinima::slot(S32 index) const
{
    static const CameraSlot kEmpty;
    if (index < 0 || index >= kCameraCount) return kEmpty;
    return mSlots[(size_t)index];
}

void WolfMachinima::setFloaterOpen(bool open)
{
    mFloaterOpen = open;
    if (open)
    {
        refreshAllThumbnails();
    }
}

void WolfMachinima::setSelectedCamera(S32 index)
{
    if (index >= 0 && index < kCameraCount)
    {
        mSelectedCam = index;
    }
}

S32 WolfMachinima::transitionTargetCamera() const
{
    return mInTransition ? mTransTargetCam : -1;
}

F32 WolfMachinima::transitionProgress() const
{
    if (!mInTransition || mTransDurationSec <= 0.001f) return 1.f;
    return smoothstep((F32)((nowSec() - mTransStartSec) / (F64)mTransDurationSec));
}

F32 WolfMachinima::lensFovRadians(ELensPreset lens)
{
    // 16:9 full-frame vertical gate height = 20.25 mm -> half-height = 10.125 mm.
    F32 focal_mm = 50.f;
    switch (lens)
    {
    case LENS_24MM: focal_mm = 24.f; break;
    case LENS_35MM: focal_mm = 35.f; break;
    case LENS_50MM: focal_mm = 50.f; break;
    case LENS_85MM: focal_mm = 85.f; break;
    }
    return 2.f * std::atan(10.125f / focal_mm);
}

const char* WolfMachinima::lensLabel(ELensPreset lens)
{
    switch (lens)
    {
    case LENS_24MM: return "24mm";
    case LENS_35MM: return "35mm";
    case LENS_50MM: return "50mm";
    case LENS_85MM: return "85mm";
    }
    return "50mm";
}

const char* WolfMachinima::rigLabel(ERigMode rig)
{
    switch (rig)
    {
    case RIG_TRIPOD:         return "TRIPOD";
    case RIG_TRACK_SUBJECT:  return "PAN";
    case RIG_FOLLOW_SUBJECT: return "FOLLOW";
    case RIG_TWO_SHOT:       return "2-SHOT";
    case RIG_ORBIT:          return "ORBIT";
    case RIG_DOLLY:          return "DOLLY";
    }
    return "CAM";
}

F32 WolfMachinima::transitionDurationSec(ETransitionMode mode)
{
    switch (mode)
    {
    case TRANS_CUT:           return 0.f;
    case TRANS_SMOOTH_FAST:   return 0.9f;
    case TRANS_SMOOTH_NORMAL: return 1.8f;
    case TRANS_SMOOTH_SLOW:   return 3.2f;
    }
    return 1.8f;
}

F64 WolfMachinima::paceHoldSec(EDirectorPace pace)
{
    switch (pace)
    {
    case PACE_FAST:      return 2.5;
    case PACE_NORMAL:    return 4.5;
    case PACE_CINEMATIC: return 7.5;
    }
    return 4.5;
}

void WolfMachinima::clearFollowSmoothing(S32 index)
{
    if (index >= 0 && index < kCameraCount)
    {
        mSlots[(size_t)index].follow_smoothed_valid = false;
    }
}

void WolfMachinima::switchToCamera(S32 index, bool force_cut)
{
    if (index < 0 || index >= kCameraCount) return;
    CameraSlot& dst = mSlots[(size_t)index];
    if (!dst.configured)
    {
        setSlotFromCurrentView(index);
    }

    const F64 now = nowSec();
    dst.activated_at_sec = now;
    clearFollowSmoothing(index);

    // For Action Fly-By pan cameras: if the tripod is behind or far from the moving subject,
    // leapfrog it ahead along the subject's path so each cut delivers a fresh pass.
    if (mPreset == SCENE_ACTION && dst.rig == RIG_TRACK_SUBJECT && dst.subject_id.notNull())
    {
        if (LLViewerObject* subj = gObjectList.findObject(dst.subject_id))
        {
            const LLVector3 subj_pos = subjectHeadOrCenterAgent(subj);
            const LLVector3 fwd = subjectForwardXY(subj);
            const LLVector3 side(-fwd.mV[VY], fwd.mV[VX], 0.f);
            const LLVector3 cur_cam_agent = gAgent.getPosAgentFromGlobal(dst.pos_global);
            const LLVector3 to_cam = cur_cam_agent - subj_pos;
            const F32 ahead_proj = to_cam * fwd;
            const F32 dist = to_cam.length();
            if (ahead_proj < 4.f || dist > 65.f)
            {
                const F32 speed = subj->getVelocity().length();
                const F32 lead_dist = llclamp(18.f + speed * 1.4f, 18.f, 45.f);
                const F32 sign_side = ((mActionSeqIdx % 2) == 0) ? 1.f : -1.f;
                LLVector3d new_pos = globalFromAgent(subj_pos + fwd * lead_dist + side * (5.f * sign_side) + LLVector3(0.f, 0.f, 1.4f));
                dst.pos_global = clampAboveGround(new_pos, 1.4f);
                dst.thumb_dirty = true;
            }
        }
    }

    const auto mode = (ETransitionMode)llclamp(gSavedSettings.getS32("WolfMachinimaTransition"), 0, 3);
    const F32 dur = transitionDurationSec(mode);
    LLViewerCamera* cam = LLViewerCamera::getInstance();

    if (!force_cut && dur > 0.05f && cam)
    {
        if (mHasCurrentPose && isActive())
        {
            mTransStartPos = mCurrentPose.pos_global;
            mTransStartFocus = mCurrentPose.focus_global;
            mTransStartUp = mCurrentPose.up;
            mTransStartFov = mCurrentPose.fov_rad;
        }
        else
        {
            const LLVector3 org = cam->getOrigin();
            mTransStartPos = globalFromAgent(org);
            mTransStartFocus = globalFromAgent(org + cam->getAtAxis() * 6.f);
            mTransStartUp = cam->getUpAxis();
            mTransStartFov = cam->getView();
        }
        mInTransition = true;
        mTransTargetCam = index;
        mTransStartSec = now;
        mTransDurationSec = dur;
    }
    else
    {
        mInTransition = false;
        mTransTargetCam = -1;
    }

    mActiveCam = index;
    mSelectedCam = index;
    mLastCutSec = now;
}

void WolfMachinima::releaseCamera()
{
    mActiveCam = -1;
    mAutoDirector = false;
    mInTransition = false;
    mTransTargetCam = -1;
    mHasCurrentPose = false;
    if (LLViewerCamera* cam = LLViewerCamera::getInstance())
    {
        cam->setViewNoBroadcast(cam->getDefaultFOV());
    }
}

void WolfMachinima::setSlotFromCurrentView(S32 index)
{
    if (index < 0 || index >= kCameraCount) return;
    LLViewerCamera* cam = LLViewerCamera::getInstance();
    if (!cam) return;

    CameraSlot& s = mSlots[(size_t)index];
    const LLVector3 pos_agent = cam->getOrigin();
    const LLVector3 focus_agent = pos_agent + cam->getAtAxis() * 8.f;
    s = CameraSlot();
    s.configured = true;
    s.rig = RIG_TRIPOD;
    s.lens = LENS_50MM;
    s.pos_global = globalFromAgent(pos_agent);
    s.focus_global = globalFromAgent(focus_agent);
    s.label = llformat("Cam %d", index + 1);
    s.thumb_dirty = true;
    mSelectedCam = index;
    mStatusSummary = s.label + " captured from current view.";
}

bool WolfMachinima::setSlotDollyEndFromCurrentView(S32 index)
{
    if (index < 0 || index >= kCameraCount) return false;
    LLViewerCamera* cam = LLViewerCamera::getInstance();
    if (!cam) return false;

    CameraSlot& s = mSlots[(size_t)index];
    if (!s.configured)
    {
        setSlotFromCurrentView(index);
    }
    const LLVector3 pos_agent = cam->getOrigin();
    const LLVector3 focus_agent = pos_agent + cam->getAtAxis() * 8.f;
    s.rig = RIG_DOLLY;
    s.dolly_end_pos_global = globalFromAgent(pos_agent);
    s.dolly_end_focus_global = globalFromAgent(focus_agent);
    s.dolly_duration_sec = 8.f;
    s.activated_at_sec = nowSec();
    s.label = llformat("Cam %d Dolly", index + 1);
    s.thumb_dirty = true;
    mStatusSummary = s.label + " endpoint set (smooth A to B glide).";
    return true;
}

bool WolfMachinima::lockSlotToSelectionOrNearest(S32 index, std::string& out_status)
{
    if (index < 0 || index >= kCameraCount) return false;

    LLViewerObject* target = nullptr;
    if (LLSelectMgr* sel_mgr = LLSelectMgr::getInstance())
    {
        if (LLSelectNode* node = sel_mgr->getSelection()->getFirstRootNode())
        {
            target = node->getObject();
        }
    }
    if (!target)
    {
        std::vector<NearbyAvatar> near_avs = gatherNearbyAvatars(35.f);
        for (const NearbyAvatar& n : near_avs)
        {
            if (n.av && !n.av->isSelf())
            {
                target = n.av;
                break;
            }
        }
    }
    if (!target && isAgentAvatarValid())
    {
        target = gAgentAvatarp->isSitting() ? gAgentAvatarp->getRootEdit() : (LLViewerObject*)gAgentAvatarp;
    }
    if (!target)
    {
        out_status = "No avatar or object nearby to lock onto.";
        mStatusSummary = out_status;
        return false;
    }

    CameraSlot& s = mSlots[(size_t)index];
    const LLVector3 tgt_pos = subjectHeadOrCenterAgent(target);
    const LLVector3 fwd = subjectForwardXY(target);

    s = CameraSlot();
    s.configured = true;
    s.subject_id = target->getID();
    s.follow_smoothed_valid = false;

    if (target->isAvatar())
    {
        LLVOAvatar* av = static_cast<LLVOAvatar*>(target);
        const std::string short_name = trimResidentSuffix(av->getFullname());
        s.rig = RIG_FOLLOW_SUBJECT;
        s.lens = LENS_85MM;
        s.local_pos_offset = LLVector3(1.85f, 0.38f, 0.04f);
        s.local_focus_offset = LLVector3(0.f, 0.f, 0.02f);
        s.pos_global = globalFromAgent(tgt_pos + fwd * 1.85f);
        s.focus_global = globalFromAgent(tgt_pos);
        s.label = "Close: " + short_name;
        out_status = llformat("Cam %d locked onto %s (85mm portrait follow).", index + 1, short_name.c_str());
    }
    else
    {
        s.rig = RIG_ORBIT;
        s.lens = LENS_35MM;
        s.anchor_global = target->getPositionGlobal();
        s.orbit_radius = llclamp(target->getScale().magVec() * 1.6f, 4.f, 22.f);
        s.orbit_height = 2.5f;
        s.orbit_speed = 0.18f;
        s.pos_global = clampAboveGround(s.anchor_global + LLVector3d(s.orbit_radius, 0.0, s.orbit_height), 1.0f);
        s.focus_global = s.anchor_global;
        s.label = llformat("Orbit Cam %d", index + 1);
        out_status = llformat("Cam %d orbiting selected build/object.", index + 1);
    }

    s.thumb_dirty = true;
    mSelectedCam = index;
    mStatusSummary = out_status;
    return true;
}

void WolfMachinima::setSlotLens(S32 index, ELensPreset lens)
{
    if (index < 0 || index >= kCameraCount) return;
    mSlots[(size_t)index].lens = lens;
    mSlots[(size_t)index].thumb_dirty = true;
}

void WolfMachinima::setAutoDirector(bool on)
{
    mAutoDirector = on;
    if (on)
    {
        if (mPreset == SCENE_NONE)
        {
            std::string tmp;
            setupScene(SCENE_CONVERSATION, tmp);
        }
        if (mActiveCam < 0)
        {
            switchToCamera(0, true);
        }
        mLastCutSec = nowSec();
    }
}

void WolfMachinima::refreshAllThumbnails()
{
    for (CameraSlot& s : mSlots)
    {
        if (s.configured) s.thumb_dirty = true;
    }
}

void WolfMachinima::setupScene(EScenePreset preset, std::string& out_status)
{
    mPreset = preset;
    const F64 now = nowSec();
    for (S32 i = 0; i < kCameraCount; ++i)
    {
        mSlots[(size_t)i] = CameraSlot();
        mSlots[(size_t)i].activated_at_sec = now;
    }

    if (preset == SCENE_CONVERSATION)
    {
        std::vector<NearbyAvatar> avs = gatherNearbyAvatars(25.f);
        LLVOAvatar* a = nullptr;
        LLVOAvatar* b = nullptr;
        if (avs.size() >= 2)
        {
            a = avs[0].av;
            b = avs[1].av;
        }
        else if (avs.size() == 1)
        {
            a = avs[0].av;
        }
        else if (isAgentAvatarValid())
        {
            a = gAgentAvatarp;
        }

        if (a && b)
        {
            mConvActorA = a->getID();
            mConvActorB = b->getID();
            mSeenChatTimeA = -1.f;
            mSeenChatTimeB = -1.f;
            mChatActiveUntilA = 0.0;
            mChatActiveUntilB = 0.0;
            if (LLLocalSpeakerMgr* mgr = LLLocalSpeakerMgr::getInstance())
            {
                if (LLPointer<LLSpeaker> sa = mgr->findSpeaker(mConvActorA); sa.notNull() && sa->mHasSpoken)
                {
                    mSeenChatTimeA = sa->mLastSpokeTime;
                }
                if (LLPointer<LLSpeaker> sb = mgr->findSpeaker(mConvActorB); sb.notNull() && sb->mHasSpoken)
                {
                    mSeenChatTimeB = sb->mLastSpokeTime;
                }
            }
            const std::string nameA = trimResidentSuffix(a->getFullname());
            const std::string nameB = trimResidentSuffix(b->getFullname());
            const LLVector3 headA = subjectHeadOrCenterAgent(a);
            const LLVector3 headB = subjectHeadOrCenterAgent(b);
            const LLVector3 mid = (headA + headB) * 0.5f;
            LLVector3 ab = headB - headA;
            const F32 sep = llmax(1.2f, ab.length());
            ab.normalize();
            const LLVector3 side(-ab.mV[VY], ab.mV[VX], 0.f);
            const LLVector3 side_n = safeNormXY(side, LLVector3::y_axis);

            // CAM 1: Wide 2-shot
            mSlots[0].configured = true;
            mSlots[0].label = "Wide 2-Shot";
            mSlots[0].rig = RIG_TWO_SHOT;
            mSlots[0].lens = LENS_35MM;
            mSlots[0].subject_id = mConvActorA;
            mSlots[0].secondary_subject_id = mConvActorB;
            mSlots[0].local_pos_offset = LLVector3(0.f, llclamp(sep * 1.45f, 2.8f, 6.5f), 0.18f);
            mSlots[0].pos_global = globalFromAgent(mid + side_n * mSlots[0].local_pos_offset.mV[VY] + LLVector3(0.f, 0.f, 0.18f));
            mSlots[0].focus_global = globalFromAgent(mid);

            // CAM 2: Close-up Actor A (looks at A from toward B + slight angle)
            mSlots[1].configured = true;
            mSlots[1].label = "Close: " + nameA;
            mSlots[1].rig = RIG_FOLLOW_SUBJECT;
            mSlots[1].lens = LENS_85MM;
            mSlots[1].subject_id = mConvActorA;
            mSlots[1].local_pos_offset = LLVector3(1.65f, 0.35f, 0.03f);
            mSlots[1].local_focus_offset = LLVector3(0.f, 0.f, 0.02f);

            // CAM 3: Close-up Actor B
            mSlots[2].configured = true;
            mSlots[2].label = "Close: " + nameB;
            mSlots[2].rig = RIG_FOLLOW_SUBJECT;
            mSlots[2].lens = LENS_85MM;
            mSlots[2].subject_id = mConvActorB;
            mSlots[2].local_pos_offset = LLVector3(1.65f, -0.35f, 0.03f);
            mSlots[2].local_focus_offset = LLVector3(0.f, 0.f, 0.02f);

            // CAM 4: Over-Shoulder A -> B
            mSlots[3].configured = true;
            mSlots[3].label = "OTS -> " + nameB;
            mSlots[3].rig = RIG_FOLLOW_SUBJECT;
            mSlots[3].lens = LENS_50MM;
            mSlots[3].subject_id = mConvActorB;
            mSlots[3].local_pos_offset = LLVector3(2.35f, 0.62f, 0.12f);
            mSlots[3].local_focus_offset = LLVector3(0.f, -0.05f, 0.0f);

            // CAM 5: Over-Shoulder B -> A
            mSlots[4].configured = true;
            mSlots[4].label = "OTS -> " + nameA;
            mSlots[4].rig = RIG_FOLLOW_SUBJECT;
            mSlots[4].lens = LENS_50MM;
            mSlots[4].subject_id = mConvActorA;
            mSlots[4].local_pos_offset = LLVector3(2.35f, -0.62f, 0.12f);
            mSlots[4].local_focus_offset = LLVector3(0.f, 0.05f, 0.0f);

            // CAM 6: Slow Dialogue Orbit
            mSlots[5].configured = true;
            mSlots[5].label = "Slow Orbit";
            mSlots[5].rig = RIG_ORBIT;
            mSlots[5].lens = LENS_35MM;
            mSlots[5].anchor_global = globalFromAgent(mid);
            mSlots[5].orbit_radius = llclamp(sep * 1.6f, 3.2f, 6.0f);
            mSlots[5].orbit_height = 0.65f;
            mSlots[5].orbit_speed = 0.10f;
            mSlots[5].orbit_phase = 0.4f;

            out_status = "Conversation rig ready (" + nameA + " & " + nameB + "). Auto-Director cuts on voice & local chat.";
        }
        else
        {
            // Solo Presenter / Monologue fallback around user
            mConvActorA = a ? a->getID() : gAgentID;
            mConvActorB.setNull();
            const std::string solo_name = a ? trimResidentSuffix(a->getFullname()) : std::string("You");
            const LLVector3 head = subjectHeadOrCenterAgent(a);
            const LLVector3 fwd = subjectForwardXY(a);
            const LLVector3 side(-fwd.mV[VY], fwd.mV[VX], 0.f);

            mSlots[0].configured = true; mSlots[0].label = "Wide Front"; mSlots[0].rig = RIG_FOLLOW_SUBJECT; mSlots[0].lens = LENS_24MM;
            mSlots[0].subject_id = mConvActorA; mSlots[0].local_pos_offset = LLVector3(3.4f, 0.f, 0.25f);
            mSlots[1].configured = true; mSlots[1].label = "Close: " + solo_name; mSlots[1].rig = RIG_FOLLOW_SUBJECT; mSlots[1].lens = LENS_85MM;
            mSlots[1].subject_id = mConvActorA; mSlots[1].local_pos_offset = LLVector3(1.55f, 0.15f, 0.02f);
            mSlots[2].configured = true; mSlots[2].label = "Angle Left"; mSlots[2].rig = RIG_FOLLOW_SUBJECT; mSlots[2].lens = LENS_50MM;
            mSlots[2].subject_id = mConvActorA; mSlots[2].local_pos_offset = LLVector3(2.1f, 1.3f, 0.12f);
            mSlots[3].configured = true; mSlots[3].label = "Angle Right"; mSlots[3].rig = RIG_FOLLOW_SUBJECT; mSlots[3].lens = LENS_50MM;
            mSlots[3].subject_id = mConvActorA; mSlots[3].local_pos_offset = LLVector3(2.1f, -1.3f, 0.12f);
            mSlots[4].configured = true; mSlots[4].label = "Dolly Push-In"; mSlots[4].rig = RIG_DOLLY; mSlots[4].lens = LENS_35MM;
            mSlots[4].pos_global = globalFromAgent(head + fwd * 4.5f + side * 0.6f + LLVector3(0.f, 0.f, 0.5f));
            mSlots[4].focus_global = globalFromAgent(head);
            mSlots[4].dolly_end_pos_global = globalFromAgent(head + fwd * 1.9f + side * 0.2f + LLVector3(0.f, 0.f, 0.1f));
            mSlots[4].dolly_end_focus_global = globalFromAgent(head);
            mSlots[5].configured = true; mSlots[5].label = "Presenter Orbit"; mSlots[5].rig = RIG_ORBIT; mSlots[5].lens = LENS_35MM;
            mSlots[5].subject_id = mConvActorA; mSlots[5].anchor_global = globalFromAgent(head);
            mSlots[5].orbit_radius = 2.8f; mSlots[5].orbit_height = 0.35f; mSlots[5].orbit_speed = 0.15f;

            out_status = "Solo presenter rig ready around " + solo_name + " (no 2nd avatar within 25 m).";
        }
    }
    else if (preset == SCENE_CLUB)
    {
        std::vector<NearbyAvatar> avs = gatherNearbyAvatars(30.f);
        LLViewerObject* star = nullptr;
        if (LLSelectMgr* sel = LLSelectMgr::getInstance())
        {
            if (LLSelectNode* node = sel->getSelection()->getFirstRootNode())
            {
                star = node->getObject();
            }
        }
        if (!star && !avs.empty())
        {
            for (const NearbyAvatar& n : avs)
            {
                if (isSubjectSpeaking(n.id)) { star = n.av; break; }
            }
            if (!star) star = avs[0].av;
        }
        if (!star && isAgentAvatarValid()) star = gAgentAvatarp;

        const LLVector3 center = subjectHeadOrCenterAgent(star);
        const LLVector3 fwd = subjectForwardXY(star);
        const LLVector3 side(-fwd.mV[VY], fwd.mV[VX], 0.f);
        const LLUUID star_id = star ? star->getID() : LLUUID::null;

        mSlots[0].configured = true; mSlots[0].label = "Stage Wide"; mSlots[0].rig = RIG_TRIPOD; mSlots[0].lens = LENS_24MM;
        mSlots[0].pos_global = clampAboveGround(globalFromAgent(center + fwd * 9.5f + LLVector3(0.f, 0.f, 2.2f)), 1.0f);
        mSlots[0].focus_global = globalFromAgent(center + LLVector3(0.f, 0.f, 0.2f));

        mSlots[1].configured = true; mSlots[1].label = "Stage Tight"; mSlots[1].rig = RIG_FOLLOW_SUBJECT; mSlots[1].lens = LENS_85MM;
        mSlots[1].subject_id = star_id; mSlots[1].local_pos_offset = LLVector3(2.2f, 0.45f, 0.05f);

        mSlots[2].configured = true; mSlots[2].label = "Crane Rise L"; mSlots[2].rig = RIG_DOLLY; mSlots[2].lens = LENS_35MM;
        mSlots[2].pos_global = clampAboveGround(globalFromAgent(center + fwd * 5.0f + side * 4.5f + LLVector3(0.f, 0.f, 0.2f)), 0.8f);
        mSlots[2].focus_global = globalFromAgent(center);
        mSlots[2].dolly_end_pos_global = globalFromAgent(center + fwd * 6.5f + side * 2.5f + LLVector3(0.f, 0.f, 4.2f));
        mSlots[2].dolly_end_focus_global = globalFromAgent(center);

        mSlots[3].configured = true; mSlots[3].label = "Low Hero R"; mSlots[3].rig = RIG_TRIPOD; mSlots[3].lens = LENS_35MM;
        mSlots[3].pos_global = clampAboveGround(globalFromAgent(center + fwd * 3.4f - side * 2.8f - LLVector3(0.f, 0.f, 0.45f)), 0.6f);
        mSlots[3].focus_global = globalFromAgent(center + LLVector3(0.f, 0.f, 0.15f));

        mSlots[4].configured = true; mSlots[4].label = "Crowd Reverse"; mSlots[4].rig = RIG_TRIPOD; mSlots[4].lens = LENS_24MM;
        mSlots[4].pos_global = clampAboveGround(globalFromAgent(center - fwd * 2.6f + side * 1.4f + LLVector3(0.f, 0.f, 1.3f)), 1.0f);
        mSlots[4].focus_global = globalFromAgent(center + fwd * 5.0f);

        mSlots[5].configured = true; mSlots[5].label = "Club Sweep"; mSlots[5].rig = RIG_ORBIT; mSlots[5].lens = LENS_35MM;
        mSlots[5].anchor_global = globalFromAgent(center);
        mSlots[5].orbit_radius = 6.2f; mSlots[5].orbit_height = 2.0f; mSlots[5].orbit_speed = 0.22f;

        out_status = "Club / Concert 6-cam rig built. Auto-Director cycles wide, tight, crane & crowd shots.";
    }
    else if (preset == SCENE_SHOWCASE)
    {
        LLVector3d center_global = gAgent.getPositionGlobal();
        F32 radius = 8.0f;
        LLViewerObject* sel_obj = nullptr;
        if (LLSelectMgr* sel = LLSelectMgr::getInstance())
        {
            if (LLSelectNode* node = sel->getSelection()->getFirstRootNode())
            {
                sel_obj = node->getObject();
                center_global = sel->getSelectionCenterGlobal();
                if (sel_obj) radius = llclamp(sel_obj->getScale().magVec() * 2.2f, 5.f, 26.f);
            }
        }
        if (!sel_obj)
        {
            if (LLViewerCamera* cam = LLViewerCamera::getInstance())
            {
                center_global = globalFromAgent(cam->getOrigin() + cam->getAtAxis() * 10.f);
            }
        }
        const LLVector3 fwd = LLViewerCamera::getInstance()
            ? safeNormXY(LLViewerCamera::getInstance()->getAtAxis(), LLVector3::x_axis)
            : LLVector3::x_axis;
        const LLVector3 side(-fwd.mV[VY], fwd.mV[VX], 0.f);
        const LLVector3d fwd_d(fwd.mV[VX], fwd.mV[VY], 0.0);
        const LLVector3d side_d(side.mV[VX], side.mV[VY], 0.0);

        mSlots[0].configured = true; mSlots[0].label = "Push-In Reveal"; mSlots[0].rig = RIG_DOLLY; mSlots[0].lens = LENS_35MM;
        mSlots[0].pos_global = clampAboveGround(center_global - fwd_d * (radius * 1.45) + LLVector3d(0.0, 0.0, 2.0), 1.0f);
        mSlots[0].focus_global = center_global;
        mSlots[0].dolly_end_pos_global = clampAboveGround(center_global - fwd_d * (radius * 0.72) + LLVector3d(0.0, 0.0, 1.4), 1.0f);
        mSlots[0].dolly_end_focus_global = center_global;

        mSlots[1].configured = true; mSlots[1].label = "Drone Orbit"; mSlots[1].rig = RIG_ORBIT; mSlots[1].lens = LENS_24MM;
        mSlots[1].anchor_global = center_global;
        mSlots[1].orbit_radius = radius * 1.35f; mSlots[1].orbit_height = radius * 0.65f; mSlots[1].orbit_speed = 0.14f;

        mSlots[2].configured = true; mSlots[2].label = "Slider L -> R"; mSlots[2].rig = RIG_DOLLY; mSlots[2].lens = LENS_50MM;
        mSlots[2].pos_global = clampAboveGround(center_global - fwd_d * radius - side_d * (radius * 0.7) + LLVector3d(0.0, 0.0, 1.5), 1.0f);
        mSlots[2].focus_global = center_global;
        mSlots[2].dolly_end_pos_global = clampAboveGround(center_global - fwd_d * radius + side_d * (radius * 0.7) + LLVector3d(0.0, 0.0, 1.5), 1.0f);
        mSlots[2].dolly_end_focus_global = center_global;

        mSlots[3].configured = true; mSlots[3].label = "Low Glide"; mSlots[3].rig = RIG_DOLLY; mSlots[3].lens = LENS_24MM;
        mSlots[3].pos_global = clampAboveGround(center_global - fwd_d * (radius * 0.9) + side_d * (radius * 0.4) + LLVector3d(0.0, 0.0, -0.5), 0.7f);
        mSlots[3].focus_global = center_global + LLVector3d(0.0, 0.0, 1.2);
        mSlots[3].dolly_end_pos_global = clampAboveGround(center_global - fwd_d * (radius * 0.5) + side_d * (radius * 0.25) + LLVector3d(0.0, 0.0, 3.2), 1.0f);
        mSlots[3].dolly_end_focus_global = center_global;

        mSlots[4].configured = true; mSlots[4].label = "Detail 85mm"; mSlots[4].rig = RIG_ORBIT; mSlots[4].lens = LENS_85MM;
        mSlots[4].anchor_global = center_global;
        mSlots[4].orbit_radius = llmax(3.5f, radius * 0.75f); mSlots[4].orbit_height = 1.2f; mSlots[4].orbit_speed = -0.10f; mSlots[4].orbit_phase = 1.1f;

        mSlots[5].configured = true; mSlots[5].label = "Crane Pullback"; mSlots[5].rig = RIG_DOLLY; mSlots[5].lens = LENS_35MM;
        mSlots[5].pos_global = clampAboveGround(center_global - fwd_d * (radius * 0.65) + LLVector3d(0.0, 0.0, 1.5), 1.0f);
        mSlots[5].focus_global = center_global;
        mSlots[5].dolly_end_pos_global = clampAboveGround(center_global - fwd_d * (radius * 1.75) + LLVector3d(0.0, 0.0, radius * 0.9), 1.5f);
        mSlots[5].dolly_end_focus_global = center_global;

        out_status = sel_obj
            ? "Showcase dolly & drone rig framed on selected object."
            : "Showcase dolly & drone rig framed on view target (tip: select a build first to lock exact center).";
    }
    else if (preset == SCENE_ACTION)
    {
        LLViewerObject* craft = nullptr;
        if (isAgentAvatarValid())
        {
            craft = gAgentAvatarp->isSitting() ? gAgentAvatarp->getRootEdit() : (LLViewerObject*)gAgentAvatarp;
        }
        if (!craft)
        {
            out_status = "No vehicle or avatar active yet for Action rig.";
            mStatusSummary = out_status;
            return;
        }
        const LLUUID craft_id = craft->getID();
        const LLVector3 anchor = subjectHeadOrCenterAgent(craft);
        const LLVector3 fwd = subjectForwardXY(craft);
        const LLVector3 side(-fwd.mV[VY], fwd.mV[VX], 0.f);

        mSlots[0].configured = true; mSlots[0].label = "Chase Cam"; mSlots[0].rig = RIG_FOLLOW_SUBJECT; mSlots[0].lens = LENS_35MM;
        mSlots[0].subject_id = craft_id; mSlots[0].local_pos_offset = LLVector3(-7.5f, 0.f, 2.3f); mSlots[0].local_focus_offset = LLVector3(2.f, 0.f, 0.4f);

        mSlots[1].configured = true; mSlots[1].label = "Low Side Mount"; mSlots[1].rig = RIG_FOLLOW_SUBJECT; mSlots[1].lens = LENS_24MM;
        mSlots[1].subject_id = craft_id; mSlots[1].local_pos_offset = LLVector3(-2.6f, 2.8f, 0.45f); mSlots[1].local_focus_offset = LLVector3(1.5f, 0.f, 0.3f);

        mSlots[2].configured = true; mSlots[2].label = "Look-Back Nose"; mSlots[2].rig = RIG_FOLLOW_SUBJECT; mSlots[2].lens = LENS_50MM;
        mSlots[2].subject_id = craft_id; mSlots[2].local_pos_offset = LLVector3(5.2f, 1.3f, 1.3f); mSlots[2].local_focus_offset = LLVector3(-0.5f, 0.f, 0.5f);

        mSlots[3].configured = true; mSlots[3].label = "Fly-By Pan"; mSlots[3].rig = RIG_TRACK_SUBJECT; mSlots[3].lens = LENS_50MM;
        mSlots[3].subject_id = craft_id;
        mSlots[3].pos_global = clampAboveGround(globalFromAgent(anchor + fwd * 22.f + side * 5.f + LLVector3(0.f, 0.f, 1.5f)), 1.4f);
        mSlots[3].focus_global = globalFromAgent(anchor);

        mSlots[4].configured = true; mSlots[4].label = "Heli Chase Orbit"; mSlots[4].rig = RIG_ORBIT; mSlots[4].lens = LENS_35MM;
        mSlots[4].subject_id = craft_id; mSlots[4].anchor_global = globalFromAgent(anchor);
        mSlots[4].orbit_radius = 10.5f; mSlots[4].orbit_height = 4.2f; mSlots[4].orbit_speed = 0.24f;

        mSlots[5].configured = true; mSlots[5].label = "High Tail Wide"; mSlots[5].rig = RIG_FOLLOW_SUBJECT; mSlots[5].lens = LENS_24MM;
        mSlots[5].subject_id = craft_id; mSlots[5].local_pos_offset = LLVector3(-12.f, -2.5f, 5.2f); mSlots[5].local_focus_offset = LLVector3(3.f, 0.f, 0.3f);

        out_status = (isAgentAvatarValid() && gAgentAvatarp->isSitting())
            ? "Vehicle / Action rig locked onto your current vehicle (with auto-leapfrogging Fly-By Pan)."
            : "Action / Chase rig locked onto your avatar (tip: sit in a vehicle/train/aircraft first for vehicle mounts).";
    }

    mShowcaseSeqIdx = 0;
    mClubSeqIdx = 0;
    mActionSeqIdx = 0;
    mStatusSummary = out_status;
    refreshAllThumbnails();
    switchToCamera(0, true);
}

bool WolfMachinima::isSubjectSpeaking(const LLUUID& id) const
{
    if (id.isNull()) return false;
    if (LLVoiceClient* vc = LLVoiceClient::getInstance())
    {
        if (vc->getIsSpeaking(id)) return true;
    }
    if (id == gAgentID)
    {
        F32 post[WolfRecorder::SOURCE_COUNT] = {};
        WolfRecorder::levels(post);
        if (post[WolfRecorder::SOURCE_MIC] > 0.045f) return true;
    }
    return false;
}

void WolfMachinima::tickAutoDirector(F64 now_sec)
{
    const auto pace = (EDirectorPace)llclamp(gSavedSettings.getS32("WolfMachinimaPace"), 0, 2);
    const F64 hold = paceHoldSec(pace);
    const F64 since_cut = now_sec - mLastCutSec;

    if (mPreset == SCENE_CONVERSATION && mConvActorA.notNull() && mConvActorB.notNull())
    {
        bool a_speak = isSubjectSpeaking(mConvActorA);
        bool b_speak = isSubjectSpeaking(mConvActorB);

        // Local chat speaker fallback: track mLastSpokeTime changes from LLLocalSpeakerMgr
        if (LLLocalSpeakerMgr* mgr = LLLocalSpeakerMgr::getInstance())
        {
            if (LLPointer<LLSpeaker> sa = mgr->findSpeaker(mConvActorA); sa.notNull() && sa->mHasSpoken)
            {
                if (sa->mLastSpokeTime != mSeenChatTimeA)
                {
                    if (mSeenChatTimeA >= 0.f) mChatActiveUntilA = now_sec + 3.5;
                    mSeenChatTimeA = sa->mLastSpokeTime;
                }
            }
            if (LLPointer<LLSpeaker> sb = mgr->findSpeaker(mConvActorB); sb.notNull() && sb->mHasSpoken)
            {
                if (sb->mLastSpokeTime != mSeenChatTimeB)
                {
                    if (mSeenChatTimeB >= 0.f) mChatActiveUntilB = now_sec + 3.5;
                    mSeenChatTimeB = sb->mLastSpokeTime;
                }
            }
        }
        if (now_sec < mChatActiveUntilA) a_speak = true;
        if (now_sec < mChatActiveUntilB) b_speak = true;

        if (a_speak && b_speak)
        {
            mLastSpeakerActivitySec = now_sec;
            if (since_cut >= hold && mActiveCam != 0)
            {
                switchToCamera(0, false);
                return;
            }
        }
        else if (a_speak || b_speak)
        {
            mLastSpeakerActivitySec = now_sec;
            const LLUUID target_speaker = a_speak ? mConvActorA : mConvActorB;
            if (target_speaker.notNull() && since_cut >= hold)
            {
                const S32 want_cam = (target_speaker == mConvActorA)
                    ? ((mActiveCam == 1) ? 4 : 1)
                    : ((mActiveCam == 2) ? 3 : 2);
                if (want_cam != mActiveCam)
                {
                    mLastSpeakerCutId = target_speaker;
                    switchToCamera(want_cam, false);
                    return;
                }
            }
        }

        // If nobody has triggered a speaker switch after hold * 1.45, alternate establishing / orbit cleanly
        if (since_cut >= hold * 1.45)
        {
            const S32 fallback_order[4] = { 0, 3, 4, 5 };
            S32 next_cam = 0;
            for (int k = 0; k < 4; ++k)
            {
                if (fallback_order[k] == mActiveCam)
                {
                    next_cam = fallback_order[(k + 1) % 4];
                    break;
                }
            }
            switchToCamera(next_cam, false);
        }
        return;
    }

    if (since_cut < hold) return;

    if (mPreset == SCENE_CLUB)
    {
        static constexpr S32 kClubOrder[6] = { 0, 2, 1, 3, 5, 4 };
        mClubSeqIdx = (mClubSeqIdx + 1) % 6;
        switchToCamera(kClubOrder[mClubSeqIdx], false);
    }
    else if (mPreset == SCENE_SHOWCASE)
    {
        mShowcaseSeqIdx = (mShowcaseSeqIdx + 1) % kCameraCount;
        switchToCamera(mShowcaseSeqIdx, false);
    }
    else if (mPreset == SCENE_ACTION)
    {
        static constexpr S32 kActionOrder[6] = { 0, 3, 1, 3, 4, 2 };
        mActionSeqIdx = (mActionSeqIdx + 1) % 6;
        switchToCamera(kActionOrder[mActionSeqIdx], false);
    }
    else
    {
        // Generic configured-slot cycle when Auto-Director is turned on with custom cameras
        for (S32 step = 1; step <= kCameraCount; ++step)
        {
            const S32 cand = (llmax(0, mActiveCam) + step) % kCameraCount;
            if (mSlots[(size_t)cand].configured)
            {
                switchToCamera(cand, false);
                break;
            }
        }
    }
}

WolfMachinima::EvaluatedPose WolfMachinima::evaluateSlot(S32 index, F64 now_sec, F32 dt_sec)
{
    EvaluatedPose out;
    if (index < 0 || index >= kCameraCount) return out;
    CameraSlot& s = mSlots[(size_t)index];
    if (!s.configured) return out;

    out.valid = true;
    out.fov_rad = lensFovRadians(s.lens);
    out.up = LLVector3::z_axis;
    out.pos_global = s.pos_global;
    out.focus_global = s.focus_global;

    switch (s.rig)
    {
    case RIG_TRIPOD:
        break;

    case RIG_TRACK_SUBJECT:
    {
        if (LLViewerObject* obj = gObjectList.findObject(s.subject_id))
        {
            out.focus_global = globalFromAgent(subjectHeadOrCenterAgent(obj) + s.local_focus_offset);
            s.focus_global = out.focus_global;
        }
        break;
    }

    case RIG_FOLLOW_SUBJECT:
    {
        if (LLViewerObject* obj = gObjectList.findObject(s.subject_id))
        {
            const LLVector3 head = subjectHeadOrCenterAgent(obj);
            const LLVector3 fwd = subjectForwardXY(obj);
            const LLVector3 left(-fwd.mV[VY], fwd.mV[VX], 0.f);
            const LLVector3 raw_pos_agent = head
                + fwd * s.local_pos_offset.mV[VX]
                + left * s.local_pos_offset.mV[VY]
                + LLVector3(0.f, 0.f, s.local_pos_offset.mV[VZ]);
            const LLVector3 raw_focus_agent = head
                + fwd * s.local_focus_offset.mV[VX]
                + left * s.local_focus_offset.mV[VY]
                + LLVector3(0.f, 0.f, s.local_focus_offset.mV[VZ]);

            const LLVector3d raw_pos_g = clampAboveGround(globalFromAgent(raw_pos_agent), 0.35f);
            const LLVector3d raw_focus_g = globalFromAgent(raw_focus_agent);

            if (!s.follow_smoothed_valid || dt_sec <= 0.f)
            {
                s.follow_smoothed_pos = raw_pos_g;
                s.follow_smoothed_focus = raw_focus_g;
                s.follow_smoothed_valid = true;
            }
            else
            {
                const F64 alpha = 1.0 - std::exp(-(F64)dt_sec * 6.5);
                s.follow_smoothed_pos = s.follow_smoothed_pos + (raw_pos_g - s.follow_smoothed_pos) * alpha;
                s.follow_smoothed_focus = s.follow_smoothed_focus + (raw_focus_g - s.follow_smoothed_focus) * alpha;
            }
            out.pos_global = s.follow_smoothed_pos;
            out.focus_global = s.follow_smoothed_focus;
            s.pos_global = out.pos_global;
            s.focus_global = out.focus_global;
        }
        break;
    }

    case RIG_TWO_SHOT:
    {
        LLViewerObject* objA = gObjectList.findObject(s.subject_id);
        LLViewerObject* objB = gObjectList.findObject(s.secondary_subject_id);
        if (objA && objB)
        {
            const LLVector3 headA = subjectHeadOrCenterAgent(objA);
            const LLVector3 headB = subjectHeadOrCenterAgent(objB);
            const LLVector3 mid = (headA + headB) * 0.5f;
            LLVector3 ab = headB - headA;
            const F32 sep = llmax(1.2f, ab.length());
            const LLVector3 side(-ab.mV[VY], ab.mV[VX], 0.f);
            const LLVector3 side_n = safeNormXY(side, LLVector3::y_axis);
            const F32 dist = llclamp(sep * 1.45f, 2.8f, 7.0f);
            out.pos_global = clampAboveGround(globalFromAgent(mid + side_n * dist + LLVector3(0.f, 0.f, s.local_pos_offset.mV[VZ])), 0.5f);
            out.focus_global = globalFromAgent(mid);
            s.pos_global = out.pos_global;
            s.focus_global = out.focus_global;
        }
        break;
    }

    case RIG_ORBIT:
    {
        LLVector3d center = s.anchor_global;
        if (s.subject_id.notNull())
        {
            if (LLViewerObject* obj = gObjectList.findObject(s.subject_id))
            {
                center = globalFromAgent(subjectHeadOrCenterAgent(obj));
                s.anchor_global = center;
            }
        }
        const F64 angle = (F64)s.orbit_phase + now_sec * (F64)s.orbit_speed;
        const F64 ox = std::cos(angle) * (F64)s.orbit_radius;
        const F64 oy = std::sin(angle) * (F64)s.orbit_radius;
        out.pos_global = clampAboveGround(center + LLVector3d(ox, oy, (F64)s.orbit_height), 0.6f);
        out.focus_global = center;
        s.pos_global = out.pos_global;
        s.focus_global = out.focus_global;
        break;
    }

    case RIG_DOLLY:
    {
        const F32 dur = llmax(0.5f, s.dolly_duration_sec);
        const F32 u = smoothstep((F32)((now_sec - s.activated_at_sec) / (F64)dur));
        out.pos_global = lerp(s.pos_global, s.dolly_end_pos_global, (F64)u);
        out.focus_global = lerp(s.focus_global, s.dolly_end_focus_global, (F64)u);
        break;
    }
    }

    return out;
}

void WolfMachinima::updateLiveProgramThumbnail()
{
    if (!WolfRecorder::isRecording() || !isActive() || mInTransition) return;
    if (!WolfRecorder::previewPicture(mRecPreviewSerial, mRecPreviewRGB)) return;
    uploadThumbnailRGB(mSlots[(size_t)mActiveCam], mRecPreviewRGB);
}

void WolfMachinima::uploadThumbnailRGB(CameraSlot& slot, const std::vector<U8>& rgb)
{
    if (rgb.size() != (size_t)kThumbWidth * kThumbHeight * 3) return;
    static_assert((kThumbWidth & (kThumbWidth - 1)) == 0 && kThumbHeight <= kThumbWidth,
                  "Machinima thumbnail backing texture must be power-of-two");
    LLPointer<LLImageRaw> raw = new LLImageRaw((U16)kThumbWidth, (U16)kThumbWidth, 3);
    std::memset(raw->getData(), 0, (size_t)kThumbWidth * kThumbWidth * 3);
    std::memcpy(raw->getData(), rgb.data(), rgb.size());
    if (slot.thumb_tex.isNull() || !slot.thumb_tex->getGLTexture() || !slot.thumb_tex->getGLTexture()->getTexName())
    {
        slot.thumb_tex = LLViewerTextureManager::getLocalTexture(raw.get(), false);
    }
    else
    {
        slot.thumb_tex->getGLTexture()->setSubImage(raw, 0, 0, (S32)kThumbWidth, (S32)kThumbWidth);
    }
}

void WolfMachinima::updateAndApplyCamera()
{
    if (mCapturingThumb) return;
    if (LLStartUp::getStartupState() != STATE_STARTED || gDisconnected)
    {
        if (isActive()) releaseCamera();
        return;
    }

    const F64 now = nowSec();
    const F32 dt = (mLastUpdateSec > 0.0) ? llclamp((F32)(now - mLastUpdateSec), 0.f, 0.25f) : 0.f;
    mLastUpdateSec = now;

    if (mAutoDirector)
    {
        tickAutoDirector(now);
    }

    updateLiveProgramThumbnail();

    if (!isActive())
    {
        mHasCurrentPose = false;
        return;
    }

    LLViewerCamera* cam = LLViewerCamera::getInstance();
    if (!cam) return;

    EvaluatedPose pose = evaluateSlot(mActiveCam, now, dt);
    if (!pose.valid) return;

    if (mInTransition)
    {
        const F32 t = smoothstep((F32)((now - mTransStartSec) / (F64)llmax(0.05f, mTransDurationSec)));
        pose.pos_global = lerp(mTransStartPos, pose.pos_global, (F64)t);
        pose.focus_global = lerp(mTransStartFocus, pose.focus_global, (F64)t);
        pose.up = lerp(mTransStartUp, pose.up, t);
        if (pose.up.lengthSquared() < 1e-5f) pose.up = LLVector3::z_axis;
        else pose.up.normalize();
        pose.fov_rad = lerp(mTransStartFov, pose.fov_rad, t);
        if (t >= 0.9999f)
        {
            mInTransition = false;
            mTransTargetCam = -1;
        }
    }

    mCurrentPose = pose;
    mHasCurrentPose = true;

    LLVector3 pos_agent = gAgent.getPosAgentFromGlobal(pose.pos_global);
    LLVector3 focus_agent = gAgent.getPosAgentFromGlobal(pose.focus_global);
    LLVector3 up = pose.up;

    // Subtle organic handheld breathing when enabled
    if (gSavedSettings.getBOOL("WolfMachinimaHandheld"))
    {
        const F32 sx = (F32)(std::sin(now * 2.15) * 0.011 + std::sin(now * 5.2) * 0.005);
        const F32 sy = (F32)(std::cos(now * 1.75) * 0.011 + std::sin(now * 4.3) * 0.005);
        const F32 sz = (F32)(std::sin(now * 1.25) * 0.014);
        const LLVector3 drift(sx, sy, sz);
        pos_agent += drift;
        focus_agent += drift * 1.4f;

        LLVector3 fwd = focus_agent - pos_agent;
        if (fwd.lengthSquared() > 1e-4f)
        {
            fwd.normalize();
            const F32 roll_rad = (F32)(std::sin(now * 0.9) * 0.0055);
            const LLQuaternion q(roll_rad, fwd);
            up = up * q;
        }
    }

    LLVector3 dir = focus_agent - pos_agent;
    if (dir.lengthSquared() < 0.02f)
    {
        focus_agent = pos_agent + LLVector3::x_axis;
    }

    cam->updateCameraLocation(pos_agent, up, focus_agent);
    cam->setViewNoBroadcast(llclamp(pose.fov_rad, 0.12f, 2.2f));
}

void WolfMachinima::capturePendingThumbnailsIdle()
{
    if (mCapturingThumb || !mFloaterOpen || WolfRecorder::isRecording()) return;
    if (LLStartUp::getStartupState() != STATE_STARTED || gDisconnected) return;
    if (gSnapshot || gCubeSnapshot || !gViewerWindow) return;
    if (gFocusMgr.getMouseCapture() != nullptr) return;

    const F64 now = nowSec();
    if (now - mLastThumbSec < 0.04) return;

    S32 dirty_idx = -1;
    for (S32 i = 0; i < kCameraCount; ++i)
    {
        if (mSlots[(size_t)i].configured && mSlots[(size_t)i].thumb_dirty)
        {
            dirty_idx = i;
            break;
        }
    }
    if (dirty_idx < 0) return;

    LLViewerCamera* cam = LLViewerCamera::getInstance();
    if (!cam) return;

    CameraSlot& s = mSlots[(size_t)dirty_idx];
    s.thumb_dirty = false;
    mLastThumbSec = now;

    const EvaluatedPose pose = evaluateSlot(dirty_idx, now, 0.f);
    if (!pose.valid) return;

    const LLVector3 orig_pos = cam->getOrigin();
    const LLVector3 orig_at = cam->getAtAxis();
    const LLVector3 orig_up = cam->getUpAxis();
    const F32 orig_fov = cam->getView();
    const bool orig_swap = gDisplaySwapBuffers;

    mCapturingThumb = true;
    const LLVector3 p_agent = gAgent.getPosAgentFromGlobal(pose.pos_global);
    LLVector3 f_agent = gAgent.getPosAgentFromGlobal(pose.focus_global);
    if ((f_agent - p_agent).lengthSquared() < 0.02f) f_agent = p_agent + LLVector3::x_axis;
    cam->updateCameraLocation(p_agent, pose.up, f_agent);
    cam->setViewNoBroadcast(llclamp(pose.fov_rad, 0.12f, 2.2f));

    LLPointer<LLImageRaw> raw = new LLImageRaw;
    const bool ok = gViewerWindow->thumbnailSnapshot(
        raw.get(), (S32)kThumbWidth, (S32)kThumbHeight, false, false, false, false, LLSnapshotModel::SNAPSHOT_TYPE_COLOR);

    cam->updateCameraLocation(orig_pos, orig_up, orig_pos + orig_at);
    cam->setViewNoBroadcast(orig_fov);
    gDisplaySwapBuffers = orig_swap;
    mCapturingThumb = false;

    if (ok && raw && !raw->isBufferInvalid() &&
        raw->getWidth() == (S32)kThumbWidth &&
        raw->getHeight() == (S32)kThumbHeight &&
        raw->getComponents() >= 3)
    {
        const S32 comps = raw->getComponents();
        const U8* src = raw->getData();
        std::vector<U8> rgb((size_t)kThumbWidth * kThumbHeight * 3);
        for (size_t i = 0; i < (size_t)kThumbWidth * kThumbHeight; ++i)
        {
            rgb[i * 3 + 0] = src[i * comps + 0];
            rgb[i * 3 + 1] = src[i * comps + 1];
            rgb[i * 3 + 2] = src[i * comps + 2];
        }
        uploadThumbnailRGB(s, rgb);
    }
}

// static
void WolfMachinima::shutdown()
{
    if (!WolfMachinima::instanceExists()) return;
    WolfMachinima& inst = WolfMachinima::instance();
    inst.mFloaterOpen = false;
    inst.releaseCamera();
    for (CameraSlot& s : inst.mSlots)
    {
        s.thumb_tex = nullptr;
    }
}

// static
bool WolfMachinima::quietOnSetActive()
{
    if (!WolfMachinima::instanceExists()) return false;
    const WolfMachinima& inst = WolfMachinima::instance();
    if (inst.mCapturingThumb) return true;
    if (!gSavedSettings.getBOOL("WolfMachinimaQuietOnSet")) return false;
    return inst.mFloaterOpen || inst.isActive();
}

// static
bool WolfMachinima::wantsLetterbox()
{
    if (gSnapshot || gCubeSnapshot || !gViewerWindow) return false;
    if (gSavedSettings.getS32("WolfMachinimaLetterbox") <= 0) return false;
    if (!WolfMachinima::instanceExists()) return false;
    const WolfMachinima& inst = WolfMachinima::instance();
    if (inst.mCapturingThumb) return false;
    return inst.mFloaterOpen || inst.isActive();
}

// static
void WolfMachinima::drawLetterboxWorld()
{
    if (!wantsLetterbox()) return;
    const S32 mode = gSavedSettings.getS32("WolfMachinimaLetterbox");
    const F32 target_ratio = (mode == LETTERBOX_239) ? 2.39f : 1.85f;
    const S32 W = gViewerWindow->getWindowWidthScaled();
    const S32 H = gViewerWindow->getWindowHeightScaled();
    if (W <= 0 || H <= 0) return;

    const F32 win_ratio = (F32)W / (F32)H;
    if (win_ratio >= target_ratio) return;

    const F32 active_h = (F32)W / target_ratio;
    const S32 bar_h = (S32)std::lround(((F32)H - active_h) * 0.5f);
    if (bar_h < 2) return;

    gGL.pushMatrix();
    gViewerWindow->setup2DRender();
    gUIProgram.bind();
    gGL.setColorMask(true, true);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    {
        LLGLDepthTest depth(GL_FALSE);
        LLGLDisable blend(GL_BLEND);
        gl_rect_2d(0, H, W, H - bar_h, LLColor4(0.f, 0.f, 0.f, 1.f), true);
        gl_rect_2d(0, bar_h, W, 0, LLColor4(0.f, 0.f, 0.f, 1.f), true);
    }
    gGL.flush();
    gUIProgram.unbind();
    gViewerWindow->setup3DRender();
    gGL.popMatrix();
}
