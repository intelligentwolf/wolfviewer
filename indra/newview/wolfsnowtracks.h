/**
 * @file wolfsnowtracks.h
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

#ifndef WOLF_SNOWTRACKS_H
#define WOLF_SNOWTRACKS_H

#include <map>

#include "llpointer.h"
#include "llrendertarget.h"
#include "llsingleton.h"
#include "lluuid.h"
#include "llvertexbuffer.h"
#include "v2math.h"
#include "v3math.h"

class LLGLSLShader;
class LLViewerRegion;

/**
 * Maintains a camera-following 1024 x 1024 RGBA8 ping-pong snow deformation map covering a
 * 96 m x 96 m square (9.375 cm/texel, integer-texel snapped to avoid resampling blur).
 *
 * Channels:
 *   R = rut / depression depth (0..1)
 *   G = raised displaced snow berm/rim (0..1)
 *   B = compacted runner ice glaze (0..1)
 *
 * Stamps:
 *   - All visible non-muted avatars' left/right feet while walking/running/landing on snowy ground
 *   - Skis (twin parallel tracks with berm + runner glaze), snowboards, sledges & snow discs
 *   - Ground vehicles driven/ridden by sitting avatars (single-track bikes and twin-track cars/trucks/carts)
 */
class WolfSnowTracks : public LLSingleton<WolfSnowTracks>
{
    LLSINGLETON(WolfSnowTracks);
    ~WolfSnowTracks();

public:
    static constexpr S32 RES = 1024;
    static constexpr F32 FIELD_M = 96.f;
    static constexpr F32 HALF_LIFE_CLEAR_S = 140.f;
    static constexpr F32 HALF_LIFE_SNOWING_S = 42.f;

    /** True only when GPU has > 16 texture image units (protects 16-unit Mac GL drivers). */
    static bool supported();

    void update(F32 dt);
    void bind(LLGLSLShader* shader, LLViewerRegion* regionp);
    void unbind(LLGLSLShader* shader);
    void clear();
    void release();

    bool isReady() const { return mReady && mAllocated; }

private:
    struct FootState
    {
        bool mHasPrev = false;
        LLVector2 mLastPos;
        bool mWasAir = false;
    };

    struct RiderState
    {
        bool mHasPrev = false;
        LLVector3 mPrevPos;
        bool mWasAir = false;
        F64 mLastSeen = 0.0;
    };

    struct AvatarTrackState
    {
        FootState mLeft;
        FootState mRight;
        RiderState mRider;
        F64 mSeenAt = 0.0;
        F32 mPrimSupportZ = -1.e9f;
        LLVector2 mLastRayXY;
        F64 mLastRayAt = -100.0;
    };

    struct VehicleTrackState
    {
        bool mHasPrev = false;
        LLVector3 mPrevPos;
        bool mWasAir = false;
        F64 mSeenAt = 0.0;
        F32 mPrimSupportZ = -1.e9f;
        LLVector2 mLastRayXY;
        F64 mLastRayAt = -100.0;
    };

    bool allocate();
    void stampQuad(S32 kind, const LLVector2& center_region, const LLVector2& dir,
                   F32 width_m, F32 length_m, F32 strength, F32 width_ratio);
    void stampSegment(S32 kind, const LLVector2& a, const LLVector2& b,
                      F32 width_m, F32 seg_overlap_m, F32 strength, F32 width_ratio);

    LLRenderTarget mRT[2];
    S32 mCur = 0;
    bool mAllocated = false;
    bool mFailed = false;
    bool mReady = false;
    LLPointer<LLVertexBuffer> mQuadVB;

    U64 mRegionHandle = 0;
    F32 mFieldOX = 0.f;
    F32 mFieldOY = 0.f;
    F32 mShiftU = 0.f;
    F32 mShiftV = 0.f;
    U32 mLastUpdateFrame = 0xFFFFFFFFu;
    F32 mIdleSecs = 0.f;
    bool mAnyStampsEver = false;

    std::map<LLUUID, AvatarTrackState> mAvatars;
    std::map<LLUUID, VehicleTrackState> mVehicles;
};

#endif // WOLF_SNOWTRACKS_H
