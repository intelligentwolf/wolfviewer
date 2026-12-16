/**
 * @file wolfsnowtracks.cpp
 * @brief WolfViewer: sliding GPU snow track field for footprints, skis, snowboards, sledges & snow discs.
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

#include "wolfsnowtracks.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "llagent.h"
#include "llcharacter.h"
#include "llframetimer.h"
#include "llgl.h"
#include "llglslshader.h"
#include "llrender.h"
#include "llshadermgr.h"
#include "llsurface.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewernetwork.h"
#include "llviewerobject.h"
#include "llviewerregion.h"
#include "llviewershadermgr.h"
#include "llviewertexturelist.h"
#include "llvoavatar.h"
#include "llvoavatarself.h"
#include "llvovolume.h"
#include "llworld.h"
#include "pipeline.h"
#include "wolffloatertunnels.h"
#include "wolfobjectprops.h"
#include "wolfskis.h"
#include "wolfterrainlevels.h"
#include "wolfweather.h"

extern bool gCubeSnapshot;

namespace
{
    constexpr F32 MAX_TRACK_DIST_M = 56.f;
    constexpr F32 STEP_DIST_M = 0.32f;
    constexpr F32 FOOT_GROUND_TOL_M = 0.30f;
    constexpr F32 RIDER_GROUND_TOL_M = 0.55f;

    F32 supportHeightRegion(LLViewerRegion* regionp, const LLVector3& region_pos)
    {
        if (!regionp) return 0.f;
        const F32 w = regionp->getWidth();
        const bool in_tunnel = (regionp == gAgent.getRegion()) && WolfTunnels::contains(region_pos);
        F32 land_z = 0.f;
        if (region_pos.mV[VX] >= 0.f && region_pos.mV[VY] >= 0.f && region_pos.mV[VX] < w && region_pos.mV[VY] < w)
        {
            if (WolfTerrainLevels* sky = regionp->getWolfSkyLevels(); sky && sky->hasLevels())
            {
                land_z = sky->resolveSupportHeight(region_pos.mV[VX], region_pos.mV[VY], region_pos.mV[VZ], 1.f);
            }
            else
            {
                land_z = regionp->getLand().resolveHeightRegion(region_pos.mV[VX], region_pos.mV[VY]);
            }
        }
        else
        {
            land_z = regionp->getLand().resolveHeightRegion(region_pos.mV[VX], region_pos.mV[VY]);
        }
        if (in_tunnel && land_z > region_pos.mV[VZ] + 0.5f)
        {
            return -1.e9f;
        }
        return land_z;
    }

    F32 resolveSurfaceHeightRegion(LLViewerRegion* regionp,
                                   LLVOAvatar* av,
                                   const LLVector3& probe_reg,
                                   F32 av_base_reg_z,
                                   bool allow_ray,
                                   F32& io_prim_z,
                                   LLVector2& io_ray_xy,
                                   F64& io_ray_at,
                                   F64 now)
    {
        F32 gz = supportHeightRegion(regionp, probe_reg);

        // OpenSim sends CollisionPlane = Vector4.UnitW (0, 0, 0, 1) when airborne or without prim contact
        // (ScenePresence.cs:5238-5263), so only accept valid upward-facing planes near the avatar's feet.
        const LLVector3 fp_n(av->mFootPlane.mV[VX], av->mFootPlane.mV[VY], av->mFootPlane.mV[VZ]);
        if (fp_n.lengthSquared() > 0.5f && fp_n.mV[VZ] > 0.35f)
        {
            const F32 plane_z = (av->mFootPlane.mV[VW] - probe_reg.mV[VX] * fp_n.mV[VX] - probe_reg.mV[VY] * fp_n.mV[VY]) / fp_n.mV[VZ];
            if (fabsf(av_base_reg_z - plane_z) <= 0.85f)
            {
                gz = llmax(gz, plane_z);
            }
        }

        const LLVector2 xy(probe_reg.mV[VX], probe_reg.mV[VY]);
        if (allow_ray && regionp && ((now - io_ray_at >= 0.12) || (xy - io_ray_xy).lengthSquared() >= 0.04f))
        {
            const LLVector3 origin_agent = regionp->getOriginAgent();
            const F32 z_top = origin_agent.mV[VZ] + llmax(probe_reg.mV[VZ], av_base_reg_z) + 0.55f;
            const F32 z_bot = origin_agent.mV[VZ] + av_base_reg_z - 0.70f;
            const LLVector3 s3(origin_agent.mV[VX] + xy.mV[VX], origin_agent.mV[VY] + xy.mV[VY], z_top);
            const LLVector3 e3(origin_agent.mV[VX] + xy.mV[VX], origin_agent.mV[VY] + xy.mV[VY], z_bot);
            LLVector4a start, end, hit, hit_norm;
            start.load3(s3.mV);
            end.load3(e3.mV);
            LLVOVolume::sWolfRoofProbe = true;
            LLViewerObject* obj = gPipeline.lineSegmentIntersectInWorld(start, end, true, false, true, false,
                                                                        nullptr, nullptr, nullptr, &hit, nullptr, &hit_norm);
            LLVOVolume::sWolfRoofProbe = false;
            io_prim_z = -1.e9f;
            io_ray_xy = xy;
            io_ray_at = now;
            if (obj && !obj->isDead() && obj->getPCode() == LL_PCODE_VOLUME
                && !obj->isAttachment() && !obj->getAvatar() && !obj->isAvatar())
            {
                LLVector3 hn(hit_norm.getF32ptr());
                if (hn.normVec() > 1e-3f && hn.mV[VZ] > 0.45f)
                {
                    io_prim_z = hit.getF32ptr()[2] - origin_agent.mV[VZ];
                }
            }
        }
        if (io_prim_z > -1.e8f && fabsf(av_base_reg_z - io_prim_z) <= 0.90f)
        {
            gz = llmax(gz, io_prim_z);
        }

        return gz;
    }

    S32 detectRideKind(LLVOAvatar* av, bool& in_air, F32& carve_scale)
    {
        in_air = false;
        carve_scale = 1.f;
        if (!av || !av->isSitting()) return -1;

        if (isAgentAvatarValid() && av == gAgentAvatarp && WolfSkis::instanceExists() && WolfSkis::instance().riding())
        {
            const WolfSkis& ws = WolfSkis::instance();
            const WolfSkis::Shown& sh = ws.shown();
            in_air = sh.mInAir;
            if (sh.mMode == "brake" || sh.mMode == "carve_l" || sh.mMode == "carve_r" || sh.mMode == "wipe")
            {
                carve_scale = 1.35f;
            }
            switch (ws.kind())
            {
            case WolfSkis::KIND_SKIS:      return 1;
            case WolfSkis::KIND_SNOWBOARD: return 2;
            case WolfSkis::KIND_SLEDGE:    return 3;
            case WolfSkis::KIND_SNOWDISC:  return 4;
            default: break;
            }
        }

        LLViewerObject* seat = static_cast<LLViewerObject*>(av->getParent());
        while (seat && seat->getParent())
        {
            seat = static_cast<LLViewerObject*>(seat->getParent());
        }
        if (!seat || seat->isDead() || seat->isAvatar()) return -1;

        WolfObjectProps& props_mgr = WolfObjectProps::instance();
        props_mgr.want(seat);
        const WolfObjectProps::Props* props = props_mgr.get(seat->getID());
        if (!props) return -1;

        const std::string& d = props->mDescriptionLower;
        if (d.find("wolfvehicle:skis") != std::string::npos)      return 1;
        if (d.find("wolfvehicle:snowboard") != std::string::npos) return 2;
        if (d.find("wolfvehicle:sledge") != std::string::npos)    return 3;
        if (d.find("wolfvehicle:snowdisc") != std::string::npos)  return 4;
        return -1;
    }

    bool isExcludedSnowVehicle(LLViewerObject* seat)
    {
        if (!seat) return true;
        WolfObjectProps& props_mgr = WolfObjectProps::instance();
        props_mgr.want(seat);
        const WolfObjectProps::Props* props = props_mgr.get(seat->getID());
        if (!props) return false;
        const std::string& d = props->mDescriptionLower;
        return d.find("wolfvehicle:warship") != std::string::npos
            || d.find("wolfvehicle:speedboat") != std::string::npos
            || d.find("wolfvehicle:sailboat") != std::string::npos;
    }

    // Same 8-corner linkset transform as WolfBoatRock::hullZBounds (wolfboatrock.cpp:1475-1503).
    void vehicleBoundsAndWidth(const LLViewerObject* root, const LLVector2& right_dir, F32& out_zlo, F32& out_width)
    {
        const LLVector3 rp = root->getPositionRegion();
        const LLQuaternion rr = root->getRotation();
        out_zlo = rp.mV[VZ];
        F32 min_proj = rp.mV[VX] * right_dir.mV[VX] + rp.mV[VY] * right_dir.mV[VY];
        F32 max_proj = min_proj;
        bool first = true;
        auto add_box = [&](const LLVector3& scale, const LLQuaternion& rot, const LLVector3& off)
        {
            const LLVector3 half = scale * 0.5f;
            for (S32 c = 0; c < 8; ++c)
            {
                const LLVector3 corner((c & 1) ? half.mV[VX] : -half.mV[VX],
                                       (c & 2) ? half.mV[VY] : -half.mV[VY],
                                       (c & 4) ? half.mV[VZ] : -half.mV[VZ]);
                const LLVector3 world_pt = (corner * rot + off) * rr + rp;
                const F32 proj = world_pt.mV[VX] * right_dir.mV[VX] + world_pt.mV[VY] * right_dir.mV[VY];
                if (first)
                {
                    out_zlo = world_pt.mV[VZ];
                    min_proj = proj;
                    max_proj = proj;
                    first = false;
                }
                else
                {
                    out_zlo = llmin(out_zlo, world_pt.mV[VZ]);
                    min_proj = llmin(min_proj, proj);
                    max_proj = llmax(max_proj, proj);
                }
            }
        };
        add_box(root->getScale(), LLQuaternion(), LLVector3::zero);
        const LLViewerObject::const_child_list_t& kids = root->getChildren();
        for (LLViewerObject::child_list_t::const_iterator ki = kids.begin(); ki != kids.end(); ++ki)
        {
            const LLViewerObject* kid = *ki;
            if (!kid || kid->isAvatar()) continue;
            add_box(kid->getScale(), kid->getRotation(), kid->getPosition());
        }
        out_width = llmax(0.f, max_proj - min_proj);
    }
}

WolfSnowTracks::WolfSnowTracks() = default;

WolfSnowTracks::~WolfSnowTracks()
{
    release();
}

// static
bool WolfSnowTracks::supported()
{
    return gGLManager.mNumTextureImageUnits > 16;
}

void WolfSnowTracks::release()
{
    mRT[0].release();
    mRT[1].release();
    mQuadVB = nullptr;
    mAllocated = false;
    mReady = false;
    mAnyStampsEver = false;
    mAvatars.clear();
    mVehicles.clear();
}

bool WolfSnowTracks::allocate()
{
    if (mAllocated || mFailed) return mAllocated;
    if (!supported()) return false;

    for (S32 i = 0; i < 2; ++i)
    {
        if (!mRT[i].allocate(RES, RES, GL_RGBA8, false))
        {
            LL_WARNS("WolfSnowTracks") << "render target unavailable - snow tracks disabled" << LL_ENDL;
            mFailed = true;
            release();
            return false;
        }
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mRT[i].getTexture(0));
        gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
        gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }

    mQuadVB = new LLVertexBuffer(LLVertexBuffer::MAP_VERTEX);
    if (!mQuadVB->allocateBuffer(4, 6))
    {
        mFailed = true;
        release();
        return false;
    }
    LLStrider<LLVector3> vert;
    LLStrider<U16> idx;
    mQuadVB->getVertexStrider(vert);
    mQuadVB->getIndexStrider(idx);
    vert[0].set(-0.5f, -0.5f, 0.f);
    vert[1].set( 0.5f, -0.5f, 0.f);
    vert[2].set( 0.5f,  0.5f, 0.f);
    vert[3].set(-0.5f,  0.5f, 0.f);
    idx[0] = 0; idx[1] = 1; idx[2] = 2;
    idx[3] = 0; idx[4] = 2; idx[5] = 3;
    mQuadVB->unmapBuffer();

    mAllocated = true;
    clear();
    LL_INFOS("WolfSnowTracks") << "initialised " << RES << "x" << RES << " RGBA8 snow track field (" << FIELD_M << " m)" << LL_ENDL;
    return true;
}

void WolfSnowTracks::clear()
{
    if (!mAllocated) return;
    for (S32 i = 0; i < 2; ++i)
    {
        mRT[i].bindTarget();
        LLGLState::wolfClearColor(0.f, 0.f, 0.f, 1.f);
        mRT[i].clear(GL_COLOR_BUFFER_BIT);
        mRT[i].flush();
    }
    mIdleSecs = 0.f;
    mAnyStampsEver = false;
}

void WolfSnowTracks::stampQuad(S32 kind, const LLVector2& center_region, const LLVector2& dir,
                               F32 width_m, F32 length_m, F32 strength, F32 width_ratio)
{
    const F32 u = (center_region.mV[VX] - mFieldOX) / FIELD_M;
    const F32 v = (center_region.mV[VY] - mFieldOY) / FIELD_M;
    if (u < -0.1f || u > 1.1f || v < -0.1f || v > 1.1f) return;

    LLVector2 f = dir;
    if (f.lengthSquared() < 1e-6f) f.set(0.f, 1.f);
    else f.normVec();
    const LLVector2 r(f.mV[VY], -f.mV[VX]);

    static LLStaticHashedString s_uCenter("uCenter");
    static LLStaticHashedString s_uAxisX("uAxisX");
    static LLStaticHashedString s_uAxisY("uAxisY");
    static LLStaticHashedString s_uStampKind("uStampKind");
    static LLStaticHashedString s_uStrength("uStrength");
    static LLStaticHashedString s_uWidthRatio("uWidthRatio");

    LLGLSLShader& sh = gWolfSnowTrackStampProgram;
    LLRenderTarget& dst = mRT[mCur];
    dst.bindTarget();
    sh.bind();
    sh.uniform2f(s_uCenter, u, v);
    sh.uniform2f(s_uAxisX, r.mV[VX] * width_m / FIELD_M, r.mV[VY] * width_m / FIELD_M);
    sh.uniform2f(s_uAxisY, f.mV[VX] * length_m / FIELD_M, f.mV[VY] * length_m / FIELD_M);
    sh.uniform1i(s_uStampKind, kind);
    sh.uniform1f(s_uStrength, llclamp(strength, 0.f, 1.f));
    sh.uniform1f(s_uWidthRatio, width_ratio);
    mQuadVB->setBuffer();
    mQuadVB->drawRange(LLRender::TRIANGLES, 0, 3, 6, 0);
    sh.unbind();
    dst.flush();
    mAnyStampsEver = true;
    mIdleSecs = 0.f;
}

void WolfSnowTracks::stampSegment(S32 kind, const LLVector2& a, const LLVector2& b,
                                  F32 width_m, F32 seg_overlap_m, F32 strength, F32 width_ratio)
{
    LLVector2 delta = b - a;
    const F32 len = delta.length();
    if (len < 1e-4f) return;
    const LLVector2 dir = delta / len;
    const F32 step = 0.85f;
    const S32 n = llclamp((S32)ceilf(len / step), 1, 16);
    const F32 piece_len = (len / (F32)n) + seg_overlap_m;
    for (S32 i = 0; i < n; ++i)
    {
        const F32 f = ((F32)i + 0.5f) / (F32)n;
        stampQuad(kind, a + delta * f, dir, width_m, piece_len, strength, width_ratio);
    }
}

void WolfSnowTracks::update(F32 dt)
{
    if (LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        if (mAllocated) release();
        return;
    }
    if (gCubeSnapshot || LLPipeline::sShadowRender || !(dt > 0.f) || mFailed || !supported()) return;
    const U32 frame = LLFrameTimer::getFrameCount();
    if (frame == mLastUpdateFrame) return;
    mLastUpdateFrame = frame;

    const F32 cover = WolfWeather::instanceExists() ? WolfWeather::instance().snowCover() : 0.f;
    if (cover <= 0.03f)
    {
        if (mAllocated) release();
        return;
    }

    LLViewerRegion* regionp = gAgent.getRegion();
    if (!regionp) return;
    if (!gWolfSnowTrackDecayProgram.isComplete() || !gWolfSnowTrackStampProgram.isComplete()) return;
    if (!allocate()) return;

    dt = llmin(dt, 0.1f);
    if (regionp->getHandle() != mRegionHandle)
    {
        mRegionHandle = regionp->getHandle();
        mAvatars.clear();
        mVehicles.clear();
        mFieldOX = mFieldOY = 0.f;
        mShiftU = mShiftV = 0.f;
        clear();
    }

    const LLVector3 cam_region = LLViewerCamera::getInstance()->getOrigin() - regionp->getOriginAgent();
    const F32 texel = FIELD_M / (F32)RES;
    auto snapOrigin = [&](F32 c, F32 old_o) -> F32
    {
        if (fabsf(c - (old_o + FIELD_M * 0.5f)) <= FIELD_M * 0.15f && mAnyStampsEver) return old_o;
        return floorf((c - FIELD_M * 0.5f) / texel + 0.5f) * texel;
    };
    const F32 nx = snapOrigin(cam_region.mV[VX], mFieldOX);
    const F32 ny = snapOrigin(cam_region.mV[VY], mFieldOY);
    mShiftU += (nx - mFieldOX) / FIELD_M;
    mShiftV += (ny - mFieldOY) / FIELD_M;
    mFieldOX = nx;
    mFieldOY = ny;

    struct PendingStamp
    {
        bool mSegment = false;
        S32 mKind = 0;
        LLVector2 mA;
        LLVector2 mB;
        F32 mWidth = 0.3f;
        F32 mLength = 0.35f;
        F32 mStrength = 0.85f;
        F32 mWidthRatio = 0.35f;
    };
    std::vector<PendingStamp> pending;
    pending.reserve(32);

    const F64 now = LLFrameTimer::getElapsedSeconds();
    const F32 water_z = regionp->getWaterHeight();
    const LLVector3 origin_agent = regionp->getOriginAgent();
    const F32 cover_str = llclamp(cover * 1.4f, 0.25f, 1.0f);
    std::set<LLUUID> stamped_vehicles;

    for (LLCharacter* ch : LLCharacter::sInstances)
    {
        LLVOAvatar* av = static_cast<LLVOAvatar*>(ch);
        if (!av || av->isDead() || av->isControlAvatar() || av->isUIAvatar()) continue;
        if (av->getOverallAppearance() == LLVOAvatar::AOA_INVISIBLE || av->isInMuteList()) continue;

        const LLVector3 av_region = av->getPositionAgent() - origin_agent;
        const F32 d2 = (av_region.mV[VX] - cam_region.mV[VX]) * (av_region.mV[VX] - cam_region.mV[VX])
                     + (av_region.mV[VY] - cam_region.mV[VY]) * (av_region.mV[VY] - cam_region.mV[VY]);
        if (d2 > MAX_TRACK_DIST_M * MAX_TRACK_DIST_M) continue;

        AvatarTrackState& st = mAvatars[av->getID()];
        st.mSeenAt = now;

        F32 carve_scale = 1.f;
        bool ride_air = false;
        const S32 ride_kind = detectRideKind(av, ride_air, carve_scale);
        if (ride_kind >= 1)
        {
            const LLVector3 ride_pos = av_region;
            const F32 rider_base_reg_z = (ride_kind == 3 || ride_kind == 4)
                                       ? (ride_pos.mV[VZ] - 0.35f)
                                       : (ride_pos.mV[VZ] - av->getPelvisToFoot());
            const F32 ground_z = resolveSurfaceHeightRegion(regionp, av, ride_pos, rider_base_reg_z, true,
                                                            st.mPrimSupportZ, st.mLastRayXY, st.mLastRayAt, now);
            const bool airborne = ride_air || (ride_pos.mV[VZ] - ground_z > RIDER_GROUND_TOL_M + 0.65f);
            const LLVector3 open_probe(origin_agent.mV[VX] + ride_pos.mV[VX],
                                       origin_agent.mV[VY] + ride_pos.mV[VY],
                                       origin_agent.mV[VZ] + ground_z);
            const bool open_sky = ground_z > water_z + 0.05f
                               && WolfWeather::instance().isSnowOpenAtAgent(open_probe);
            if (!airborne && open_sky && st.mRider.mHasPrev)
            {
                const LLVector2 a(st.mRider.mPrevPos.mV[VX], st.mRider.mPrevPos.mV[VY]);
                const LLVector2 b(ride_pos.mV[VX], ride_pos.mV[VY]);
                const F32 moved = (b - a).length();
                if (moved > 0.08f)
                {
                    F32 w_m = 1.05f;
                    F32 ratio = 0.24f;
                    F32 str = 0.92f * cover_str;
                    if (ride_kind == 1)      { w_m = 1.10f * carve_scale; ratio = 0.24f; str = 0.94f * cover_str; }
                    else if (ride_kind == 2) { w_m = 0.95f * carve_scale; ratio = 0.34f * carve_scale; str = 0.95f * cover_str; }
                    else if (ride_kind == 3) { w_m = 1.00f; ratio = 0.30f; str = 0.92f * cover_str; }
                    else                     { w_m = 1.25f; ratio = 0.40f; str = 0.88f * cover_str; }
                    pending.push_back({ true, ride_kind, a, b, w_m, 0.24f, str, ratio });
                }
            }
            if (st.mRider.mWasAir && !airborne && open_sky)
            {
                const LLVector3 fwd = LLVector3::x_axis * av->getRotationRegion();
                pending.push_back({ false, ride_kind, LLVector2(ride_pos.mV[VX], ride_pos.mV[VY]),
                                    LLVector2(fwd.mV[VX], fwd.mV[VY]), 1.35f, 1.15f, 1.0f * cover_str, 0.34f });
            }
            st.mRider.mPrevPos = ride_pos;
            st.mRider.mHasPrev = true;
            st.mRider.mWasAir = airborne;
            st.mLeft.mHasPrev = false;
            st.mRight.mHasPrev = false;
            continue;
        }
        st.mRider.mHasPrev = false;

        if (av->isSitting())
        {
            st.mLeft.mHasPrev = false;
            st.mRight.mHasPrev = false;

            LLViewerObject* seat = static_cast<LLViewerObject*>(av->getParent());
            while (seat && seat->getParent())
            {
                seat = static_cast<LLViewerObject*>(seat->getParent());
            }
            if (!seat || seat->isDead() || seat->isAvatar() || isExcludedSnowVehicle(seat)) continue;
            if (!stamped_vehicles.insert(seat->getID()).second) continue;

            VehicleTrackState& vs = mVehicles[seat->getID()];
            vs.mSeenAt = now;
            const LLVector3 veh_pos = seat->getPositionRegion();
            if (vs.mHasPrev)
            {
                const LLVector2 a(vs.mPrevPos.mV[VX], vs.mPrevPos.mV[VY]);
                const LLVector2 b(veh_pos.mV[VX], veh_pos.mV[VY]);
                const LLVector2 delta = b - a;
                const F32 moved = delta.length();
                if (moved > 12.f)
                {
                    vs.mPrevPos = veh_pos;
                    vs.mWasAir = false;
                    continue;
                }
                const LLVector2 move_dir = (moved > 0.08f) ? (delta / moved) : LLVector2(0.f, 1.f);
                const LLVector2 right_dir(move_dir.mV[VY], -move_dir.mV[VX]);
                F32 veh_zlo = veh_pos.mV[VZ];
                F32 veh_w = 1.5f;
                vehicleBoundsAndWidth(seat, right_dir, veh_zlo, veh_w);
                const F32 ground_z = resolveSurfaceHeightRegion(regionp, av, veh_pos, veh_zlo, true,
                                                                vs.mPrimSupportZ, vs.mLastRayXY, vs.mLastRayAt, now);
                const bool on_ground = (ground_z > water_z + 0.05f)
                                    && (veh_zlo <= ground_z + 0.75f)
                                    && (veh_zlo >= ground_z - 1.5f);
                const LLVector3 open_probe(origin_agent.mV[VX] + veh_pos.mV[VX],
                                           origin_agent.mV[VY] + veh_pos.mV[VY],
                                           origin_agent.mV[VZ] + ground_z);
                const bool open_sky = on_ground && WolfWeather::instance().isSnowOpenAtAgent(open_probe);
                if (open_sky && moved > 0.08f)
                {
                    veh_w = llclamp(veh_w, 0.45f, 4.5f);
                    if (veh_w < 1.05f)
                    {
                        pending.push_back({ true, 2, a, b, llclamp(veh_w * 0.75f, 0.45f, 0.85f), 0.24f, 0.94f * cover_str, 0.32f });
                    }
                    else
                    {
                        pending.push_back({ true, 1, a, b, llclamp(veh_w * 1.55f, 1.4f, 5.2f), 0.24f, 0.95f * cover_str, 0.48f });
                    }
                }
                vs.mPrevPos = veh_pos;
                vs.mWasAir = !on_ground;
            }
            else
            {
                vs.mPrevPos = veh_pos;
                vs.mHasPrev = true;
            }
            continue;
        }

        {
            const LLVector3 body_fwd = LLVector3::x_axis * av->getRotationRegion();
            LLVector2 body_dir(body_fwd.mV[VX], body_fwd.mV[VY]);
            if (body_dir.lengthSquared() < 1e-5f) body_dir.set(0.f, 1.f);
            else body_dir.normVec();
            const LLVector2 body_right(body_dir.mV[VY], -body_dir.mV[VX]);
            const F32 av_base_reg_z = (av->getRenderPosition().mV[VZ] - origin_agent.mV[VZ]) - av->getPelvisToFoot();

            const bool has_left = av->mFootLeftp != nullptr;
            const bool has_right = av->mFootRightp != nullptr;
            LLVector3 left_reg = has_left ? (av->mFootLeftp->getWorldPosition() - origin_agent) : LLVector3::zero;
            LLVector3 right_reg = has_right ? (av->mFootRightp->getWorldPosition() - origin_agent) : LLVector3::zero;

            LLVector2 stance_offset_l(0.f, 0.f);
            LLVector2 stance_offset_r(0.f, 0.f);
            if (has_left && has_right)
            {
                const LLVector2 left_xy(left_reg.mV[VX], left_reg.mV[VY]);
                const LLVector2 right_xy(right_reg.mV[VX], right_reg.mV[VY]);
                if (fabsf((left_xy - right_xy) * body_right) < 0.14f)
                {
                    stance_offset_l = body_right * -0.08f;
                    stance_offset_r = body_right *  0.08f;
                }
            }

            const LLVector3 body_probe(av_region.mV[VX], av_region.mV[VY], av_base_reg_z);
            const F32 body_gz = resolveSurfaceHeightRegion(regionp, av, body_probe, av_base_reg_z, true,
                                                             st.mPrimSupportZ, st.mLastRayXY, st.mLastRayAt, now);
            const F32 min_foot_reg_z = (has_left && has_right) ? llmin(left_reg.mV[VZ], right_reg.mV[VZ])
                                     : (has_left ? left_reg.mV[VZ] : (has_right ? right_reg.mV[VZ] : body_gz));
            F32 rig_offset = 0.f;
            if (!av->mInAir && fabsf(av_base_reg_z - body_gz) <= 0.55f && min_foot_reg_z > body_gz)
            {
                rig_offset = llclamp(min_foot_reg_z - body_gz, 0.f, 0.85f);
            }

            auto processFoot = [&](const LLVector3& raw_f_reg, const LLVector2& stance_offset, FootState& fs)
            {
                LLVector3 f_reg = raw_f_reg;
                f_reg.mV[VZ] -= rig_offset;
                const F32 gz = resolveSurfaceHeightRegion(regionp, av, f_reg, av_base_reg_z, false,
                                                          st.mPrimSupportZ, st.mLastRayXY, st.mLastRayAt, now);
                const LLVector2 xy(f_reg.mV[VX] + stance_offset.mV[VX], f_reg.mV[VY] + stance_offset.mV[VY]);
                const LLVector3 open_probe(origin_agent.mV[VX] + xy.mV[VX],
                                           origin_agent.mV[VY] + xy.mV[VY],
                                           origin_agent.mV[VZ] + gz);
                const bool on_ground = (gz > water_z + 0.05f)
                                    && ((f_reg.mV[VZ] - gz) <= FOOT_GROUND_TOL_M)
                                    && WolfWeather::instance().isSnowOpenAtAgent(open_probe);
                if (on_ground)
                {
                    const bool landed = fs.mWasAir;
                    const bool stepped = !fs.mHasPrev || (xy - fs.mLastPos).length() >= STEP_DIST_M;
                    if (landed || stepped)
                    {
                        LLVector2 dir = body_dir;
                        if (fs.mHasPrev && (xy - fs.mLastPos).lengthSquared() > 1e-4f)
                        {
                            dir = xy - fs.mLastPos;
                            dir.normVec();
                        }
                        if (dir.lengthSquared() < 1e-5f) dir.set(0.f, 1.f);
                        pending.push_back({ false, 0, xy, dir, 0.48f, 0.68f, (landed ? 1.f : 0.95f) * cover_str, 0.4f });
                        fs.mLastPos = xy;
                        fs.mHasPrev = true;
                    }
                }
                fs.mWasAir = !on_ground;
            };
            if (has_left) processFoot(left_reg, stance_offset_l, st.mLeft);
            if (has_right) processFoot(right_reg, stance_offset_r, st.mRight);
        }
    }

    for (auto it = mAvatars.begin(); it != mAvatars.end();)
    {
        if (now - it->second.mSeenAt > 15.0) it = mAvatars.erase(it);
        else ++it;
    }
    for (auto it = mVehicles.begin(); it != mVehicles.end();)
    {
        if (now - it->second.mSeenAt > 15.0) it = mVehicles.erase(it);
        else ++it;
    }

    const bool snowing = WolfWeather::instance().activeProfile().mKind == WolfWeatherProfile::SNOW;
    const F32 half_life = snowing ? HALF_LIFE_SNOWING_S : HALF_LIFE_CLEAR_S;
    if (pending.empty())
    {
        mIdleSecs += dt;
        if (!mAnyStampsEver || mIdleSecs > half_life * 4.5f)
        {
            mShiftU = mShiftV = 0.f;
            return;
        }
    }

    LLGLDepthTest depth(GL_FALSE, GL_FALSE);
    LLGLDisable cull(GL_CULL_FACE);
    gGL.setColorMask(true, true);

    {
        LLGLDisable blend(GL_BLEND);
        static LLStaticHashedString s_uRutDecay("uRutDecay");
        static LLStaticHashedString s_uBermDecay("uBermDecay");
        static LLStaticHashedString s_uGlazeDecay("uGlazeDecay");
        static LLStaticHashedString s_uTexel("uTexel");
        static LLStaticHashedString s_uFillRate("uFillRate");
        static LLStaticHashedString s_uShift("uShift");

        LLGLSLShader& sh = gWolfSnowTrackDecayProgram;
        LLRenderTarget& dst = mRT[1 - mCur];
        dst.bindTarget();
        sh.bind();
        sh.bindTexture(LLShaderMgr::WOLF_FFT_PREV, &mRT[mCur], false, LLTexUnit::TFO_BILINEAR, 0);
        const F32 decay = powf(0.5f, dt / half_life);
        sh.uniform1f(s_uRutDecay, decay);
        sh.uniform1f(s_uBermDecay, powf(0.5f, dt / (half_life * 0.85f)));
        sh.uniform1f(s_uGlazeDecay, decay);
        sh.uniform1f(s_uTexel, 1.f / (F32)RES);
        sh.uniform1f(s_uFillRate, snowing ? 0.0022f : 0.0012f);
        sh.uniform2f(s_uShift, mShiftU, mShiftV);
        mShiftU = mShiftV = 0.f;
        gPipeline.mScreenTriangleVB->setBuffer();
        gPipeline.mScreenTriangleVB->drawArrays(LLRender::TRIANGLES, 0, 3);
        sh.unbind();
        dst.flush();
        mCur = 1 - mCur;
    }

    if (!pending.empty())
    {
        LLGLEnable blend(GL_BLEND);
        // BF_ONE additive with saturate preserves bright displaced rims and deep ruts cleanly across GL & Vulkan.
        gGL.blendFunc(LLRender::BF_ONE, LLRender::BF_ONE);
        for (const PendingStamp& s : pending)
        {
            if (s.mSegment)
            {
                stampSegment(s.mKind, s.mA, s.mB, s.mWidth, s.mLength, s.mStrength, s.mWidthRatio);
            }
            else
            {
                stampQuad(s.mKind, s.mA, s.mB, s.mWidth, s.mLength, s.mStrength, s.mWidthRatio);
            }
        }
        gGL.setSceneBlendType(LLRender::BT_ALPHA);
    }

    mReady = true;
}

void WolfSnowTracks::bind(LLGLSLShader* shader, LLViewerRegion* regionp)
{
    if (!shader) return;
    static LLStaticHashedString s_rect("wolf_snow_track_rect");
    const bool active = supported() && isReady() && regionp && regionp == gAgent.getRegion()
                        && WolfWeather::instanceExists() && WolfWeather::instance().snowCover() > 0.03f;
    const S32 unit = shader->enableTexture(LLShaderMgr::WOLF_SNOW_TRACK_MAP);
    if (!active)
    {
        shader->uniform4f(s_rect, 0.f, 0.f, 1.f / FIELD_M, 0.f);
        if (unit > -1 && LLViewerFetchedTexture::sBlackImagep.notNull())
        {
            gGL.getTexUnit(unit)->bind(LLViewerFetchedTexture::sBlackImagep.get());
        }
        return;
    }
    if (unit > -1)
    {
        gGL.getTexUnit(unit)->bind(&mRT[mCur], false);
        gGL.getTexUnit(unit)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
        gGL.getTexUnit(unit)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    }
    shader->uniform4f(s_rect, mFieldOX, mFieldOY, 1.f / FIELD_M, 1.f);
}

void WolfSnowTracks::unbind(LLGLSLShader* shader)
{
    if (!shader) return;
    static LLStaticHashedString s_rect("wolf_snow_track_rect");
    shader->uniform4f(s_rect, 0.f, 0.f, 1.f / FIELD_M, 0.f);
    const S32 unit = shader->getTextureChannel(LLShaderMgr::WOLF_SNOW_TRACK_MAP);
    if (unit > -1)
    {
        gGL.getTexUnit(unit)->unbind(LLTexUnit::TT_TEXTURE);
    }
    shader->disableTexture(LLShaderMgr::WOLF_SNOW_TRACK_MAP);
}
