/**
 * @file wolffarterrain.cpp
 * @brief WolfViewer: the grid's ground beyond the terrain the regions have sent, from coarse elevation tiles.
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

#include "wolffarterrain.h"

#include <algorithm>
#include <array>
#include <functional>
#include <set>

#include "llagent.h"
#include "llvoavatarself.h"
#include "llagentcamera.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "llfloaterreg.h"
#include "llimage.h"
#include "llrender.h"
#include "llvertexbuffer.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerregion.h"
#include "llviewershadermgr.h"
#include "llviewertexture.h"
#include "llvlcomposition.h"
#include "llworld.h"
#include "llworldmap.h"
#include "llworldmipmap.h"
#include "pipeline.h"
#include "wolfaltitudesky.h"
#include "wolffarground.h"
#include "wolfgrid.h"
#include "wolfmapglobe.h"
#include "noise.h"

namespace
{
    // Source: WolfSim WolfElevationModule / wolf-grid.com elev.php (the tile format and levels)
    constexpr S32 N = 33;                       // samples per tile side
    constexpr S32 Z_MIN = 4, Z_MAX = 8;
    constexpr S16 ELEV_NO_DATA = -32768;       // not NO_DATA: winsock.h #defines that (MSVC C2059, w62 CI)
    constexpr U32 CELL_M = 256;
    constexpr size_t TILE_BYTES = 8 + N * N * 2;
    const char* URL = "https://wolf-grid.com/elev.php?rx=%u&ry=%u&z=%d&x=%u&y=%u";

    constexpr F64 REFRESH_SECS = 1.0;
    constexpr F32 MIN_HEIGHT_M = 100.f;        // as WolfFarGround: flying, the camera this high over the sea
    constexpr F32 SPLIT = 1.5f;                // a tile closer than this many of its own sizes is split in four
    constexpr S32 MAX_FETCHING = 6;
    constexpr S32 MAX_BUILDS_PER_FRAME = 8;
    constexpr F64 RETRY_MISSING_SECS = 600.0;  // a tile the region has not baked yet (elev.php caches 404s as long)
    constexpr F64 RETRY_ERROR_SECS = 60.0;
    constexpr F64 DROP_MESH_SECS = 120.0;      // a piece not wanted this long gives its vertex buffer back
    constexpr F64 FORGET_SECS = 900.0;         // ... and is forgotten after this long
    constexpr F64 TEXTURE_FORGET_SECS = 60.0;
    // Under the real terrain: the samples are the lower envelope already; sunk a little more with distance so
    // the two never share a depth.
    constexpr F32 SINK_M = 1.0f, SINK_PER_M = 0.002f, SINK_MAX_M = 60.f;
    // Ground baked from the region's detail textures: texels per piece, the detail copies' size, how many texels one
    // detail texture spans (a pattern, as the near terrain's repeat would only alias at 16 m a texel and coarser)
    constexpr S32 GROUND_TEXELS = 128;
    constexpr S32 DETAIL_SIZE = 64;
    constexpr S32 DETAIL_REPEAT_TEXELS = 16;
    constexpr S32 MAX_BAKES_PER_FRAME = 2;
    constexpr F64 BAKE_RETRY_SECS = 5.0;

    // Source: llvlcomposition.cpp:55 bilinear() - copied as is, argument order included, so the far ground's layers
    // fall where LLVLComposition::generateHeights puts the near ground's
    F32 comp_bilinear(const F32 v00, const F32 v01, const F32 v10, const F32 v11, const F32 x_frac, const F32 y_frac)
    {
        const F32 inv_x_frac = 1.f - x_frac;
        const F32 inv_y_frac = 1.f - y_frac;
        return inv_x_frac * inv_y_frac * v00 + x_frac * inv_y_frac * v10 + inv_x_frac * y_frac * v01 + x_frac * y_frac * v11;
    }

    F32 tileMetres(S32 z) { return (F32)(CELL_M << (z - 1)); }

    bool landBuilderFloaterOpen()
    {
        return LLFloaterReg::instanceVisible("wolf_roads")
            || LLFloaterReg::instanceVisible("wolf_tunnels")
            || LLFloaterReg::instanceVisible("wolf_terraform")
            || LLFloaterReg::instanceVisible("wolf_track");
    }

    // [t1312 2026-12-11] Signature (and all-complete flag) of a connected region's already-received
    // 256 m terrain cells overlapping tile (z, tx, ty), so WolfFarTerrain never paints stale coarse
    // mountains over flat or lowered ground whose real LLSurface patches have already arrived.
    U64 tileGroundCompleteSig(LLViewerRegion* region, U32 rx, U32 ry, U32 rw, U32 rh, S32 z, U32 tx, U32 ty,
                              bool& out_all_complete)
    {
        out_all_complete = false;
        if (!region || !WolfFarGround::instanceExists())
        {
            return 0;
        }
        const U32 span = 1u << (z - 1);
        const U32 x0 = llmax(rx, tx), x1 = llmin(rx + rw, tx + span);
        const U32 y0 = llmax(ry, ty), y1 = llmin(ry + rh, ty + span);
        if (x0 >= x1 || y0 >= y1)
        {
            return 0;
        }
        // LLSurface terrain only streams within a few km (~16 cells radius), so any overlap wider
        // than 32 cells per axis cannot be 100% ground-complete; return early to stay O(1) at z=7/8.
        if ((x1 - x0) > 32 || (y1 - y0) > 32)
        {
            return 0;
        }
        WolfFarGround& fg = WolfFarGround::instance();
        U64 sig = 14695981039346656037ull;
        bool all_done = true;
        for (U32 cy = y0; cy < y1; ++cy)
        {
            for (U32 cx = x0; cx < x1; ++cx)
            {
                const bool done = fg.isCellGroundComplete(region, cx * CELL_M, cy * CELL_M);
                sig ^= (U64)(done ? 1u : 0u);
                sig *= 1099511628211ull;
                if (!done)
                {
                    all_done = false;
                }
            }
        }
        out_all_complete = all_done;
        return sig;
    }
}

bool WolfFarTerrain::enabled()
{
    static LLCachedControl<bool> on(gSavedSettings, "WolfViewerFarTerrain", true);
    return on && WolfGrid::showsWolfRegion();   // [WOLF VISITOR SEES 2026-10-18/] visitors on a Wolf region too; elev.php is read without a session
}

WolfFarTerrain::WolfFarTerrain()
{
}

WolfFarTerrain::~WolfFarTerrain()
{
}

bool WolfFarTerrain::coversCell(U32 x, U32 y) const
{
    return mCovered.count(to_region_handle(x, y)) > 0;
}

bool WolfFarTerrain::sampleHeightGlobal(F64 gx, F64 gy, F32& out_z) const
{
    S32 best_z = Z_MAX + 1;
    F32 best_height = 0.f;
    for (const auto& kv : mPieces)
    {
        const Piece& p = kv.second;
        if (p.mState != Piece::READY || p.mHeights.size() != (size_t)(N * N))
        {
            continue;
        }
        const F64 rx0 = (F64)p.mRegionX * CELL_M;
        const F64 ry0 = (F64)p.mRegionY * CELL_M;
        const F64 rx1 = (F64)(p.mRegionX + p.mRegionW) * CELL_M;
        const F64 ry1 = (F64)(p.mRegionY + p.mRegionH) * CELL_M;
        if (gx < rx0 || gx > rx1 || gy < ry0 || gy > ry1)
        {
            continue;
        }
        const S32 z = std::get<2>(kv.first);
        if (z >= best_z)
        {
            continue;
        }
        const F64 size = tileMetres(z);
        const F64 tx0 = (F64)std::get<3>(kv.first) * CELL_M;
        const F64 ty0 = (F64)std::get<4>(kv.first) * CELL_M;
        if (gx < tx0 || gx > tx0 + size || gy < ty0 || gy > ty0 + size)
        {
            continue;
        }
        const F32 fx = llclamp((F32)((gx - tx0) / size * (N - 1)), 0.f, (F32)(N - 1));
        const F32 fy = llclamp((F32)((gy - ty0) / size * (N - 1)), 0.f, (F32)(N - 1));
        const S32 i0 = llclamp((S32)floorf(fx), 0, N - 2);
        const S32 j0 = llclamp((S32)floorf(fy), 0, N - 2);
        const F32 u = llclamp(fx - (F32)i0, 0.f, 1.f);
        const F32 w = llclamp(fy - (F32)j0, 0.f, 1.f);
        const F32 wts[4] = { (1.f - u) * (1.f - w), u * (1.f - w), (1.f - u) * w, u * w };
        const S16 hs[4] = {
            p.mHeights[j0 * N + i0],
            p.mHeights[j0 * N + i0 + 1],
            p.mHeights[(j0 + 1) * N + i0],
            p.mHeights[(j0 + 1) * N + i0 + 1]
        };
        F32 hsum = 0.f;
        F32 wsum = 0.f;
        for (S32 k = 0; k < 4; ++k)
        {
            if (hs[k] != ELEV_NO_DATA)
            {
                hsum += wts[k] * ((F32)hs[k] * 0.25f);
                wsum += wts[k];
            }
        }
        if (wsum > 0.f)
        {
            const F32 h = hsum / wsum;
            if (std::isfinite(h))
            {
                best_z = z;
                best_height = h;
            }
        }
    }
    if (best_z <= Z_MAX)
    {
        out_z = best_height;
        return true;
    }
    return false;
}

void WolfFarTerrain::clearAll()
{
    mDraw.clear();
    mPrepare.clear();
    mCovered.clear();
}

void WolfFarTerrain::idle()
{
    LLTimer timer;
    idleBody();
    jerkProbe(timer.getElapsedTimeF32() * 1000.f);
}

// <WolfViewer 2026-10-08> flight smoothness log (Paul: "it keeps like jerking back", flying at 166 m/s). While seated,
// every 5 s: how the seat really moved frame to frame against where its velocity says it should be, the gaps in the
// sim's updates for it, and the worst frame spent in this class. It found the own-vehicle snap that
// LLViewerObject::processUpdateMessage now eases in, and is how a regression of that shows up in a log.
void WolfFarTerrain::jerkProbe(F32 idle_ms)
{
    static LLVector3d last_pos;
    static bool have_last = false;
    static S32 frames = 0, backwards = 0, big_dev = 0;
    static F32 max_dev = 0.f, max_back = 0.f, max_idle_ms = 0.f, max_frame_ms = 0.f, sum_idle_ms = 0.f;
    static F64 next_log = 0.0;
    if (!isAgentAvatarValid() || !gAgentAvatarp->isSitting())
    {
        have_last = false;
        return;
    }
    LLViewerObject* root = (LLViewerObject*)gAgentAvatarp->getParent();
    while (root && root->getParent())
    {
        root = (LLViewerObject*)root->getParent();
    }
    if (!root)
    {
        return;
    }
    const LLVector3d pos = root->getPositionGlobal();
    const LLVector3 vel = root->getVelocity();
    const F32 dt = gFrameIntervalSeconds;
    // the sim's updates for it: how many, how far apart, and the speed they show against the speed they report
    static F64 last_msg = 0.0, last_msg_at_pos_time = 0.0;
    static LLVector3d last_msg_pos;
    static S32 msgs = 0;
    static F32 max_gap = 0.f, sum_reported = 0.f, sum_actual = 0.f;
    const F64 msg = root->getLastMessageUpdateSecs().value();
    if (msg != last_msg)
    {
        if (last_msg > 0.0 && msg > last_msg)
        {
            const F32 gap = (F32)(msg - last_msg);
            max_gap = llmax(max_gap, gap);
            const F32 actual = (F32)(pos - last_msg_pos).magVec() / gap;
            sum_reported += vel.length();
            sum_actual += actual;
            ++msgs;
        }
        last_msg = msg;
        last_msg_pos = pos;
        last_msg_at_pos_time = msg;
    }
    if (have_last && dt > 0.f)
    {
        const LLVector3 moved((F32)(pos.mdV[VX] - last_pos.mdV[VX]), (F32)(pos.mdV[VY] - last_pos.mdV[VY]),
                              (F32)(pos.mdV[VZ] - last_pos.mdV[VZ]));
        const LLVector3 expected = vel * dt;
        const F32 dev = (moved - expected).length();
        const F32 speed = vel.length();
        const F32 along = speed > 1.f ? (moved * vel) / speed : 0.f;
        ++frames;
        max_dev = llmax(max_dev, dev);
        if (dev > 2.f) ++big_dev;
        if (along < -0.5f)
        {
            ++backwards;
            max_back = llmax(max_back, -along);
        }
        max_frame_ms = llmax(max_frame_ms, dt * 1000.f);
    }
    last_pos = pos;
    have_last = true;
    max_idle_ms = llmax(max_idle_ms, idle_ms);
    sum_idle_ms += idle_ms;
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (now >= next_log)
    {
        if (frames > 0)
        {
            LL_INFOS("WolfJerk") << "speed " << vel.length() << " frames " << frames << " backwards " << backwards
                                 << " (max " << max_back << " m) off-path >2m " << big_dev << " (max " << max_dev
                                 << " m) worst frame " << max_frame_ms << " ms | far terrain worst " << max_idle_ms
                                 << " ms avg " << sum_idle_ms / frames << " ms | sim updates " << msgs << " max gap "
                                 << max_gap << " s speed reported " << (msgs ? sum_reported / msgs : 0.f) << " flown "
                                 << (msgs ? sum_actual / msgs : 0.f) << " dilation "
                                 << (root->getRegion() ? root->getRegion()->getTimeDilation() : 0.f) << LL_ENDL;
            msgs = 0;
            max_gap = sum_reported = sum_actual = 0.f;
        }
        next_log = now + 5.0;
        frames = backwards = big_dev = 0;
        max_dev = max_back = max_idle_ms = max_frame_ms = sum_idle_ms = 0.f;
    }
}

void WolfFarTerrain::idleBody()
{
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (now >= mNextRefresh)
    {
        mNextRefresh = now + REFRESH_SECS;
        refresh();
    }
    if (mDraw.empty() && mPrepare.empty())   // <WolfViewer 2026-11-14/> pieces readied before they are drawn too
    {
        return;
    }
    // the map tiles drawn on the pieces: wanted at full size every frame, and their water cut away once loaded
    for (auto& kv : mTextures)
    {
        TileTex& t = kv.second;
        if (now - t.mLastWanted > REFRESH_SECS * 2 || t.mTexture.isNull())
        {
            continue;
        }
        t.mTexture->addTextureStats((F32)(LLWorldMipmap::MAP_TILE_SIZE * LLWorldMipmap::MAP_TILE_SIZE));
        if (t.mDraw.isNull() && t.mTexture->hasGLTexture())
        {
            t.mDraw = WolfMapGlobe::instance().keyedTile(t.mTexture.get(), std::get<0>(kv.first),
                                                        std::get<1>(kv.first), std::get<2>(kv.first));
        }
    }
    // meshes for pieces that arrived or whose frame moved (a few a frame)
    LLViewerRegion* region = gAgent.getRegion();
    if (!region)
    {
        return;
    }
    // the agent frame the vertices are in: a crossing moves it, and so does a huge-region rebase (LLAgent::rebaseOrigin),
    // which leaves the region's own origin where it was
    const LLVector3d origin = gAgent.getAgentOriginGlobal();
    // <WolfViewer 2026-11-14> the pieces drawn first (one built in an old agent frame is skipped until rebuilt), then
    // the wanted ones being readied, so the draw pass can switch to them without a gap (ticket 853)
    S32 builds = 0;
    for (const std::vector<PieceKey>* list : { &mDraw, &mPrepare })
    {
        for (const PieceKey& key : *list)
        {
            if (builds >= MAX_BUILDS_PER_FRAME)
            {
                break;
            }
            auto it = mPieces.find(key);
            if (it == mPieces.end())
            {
                continue;
            }
            Piece& p = it->second;
            LLViewerRegion* piece_region = LLWorld::getInstance()->getRegionFromHandle(
                to_region_handle(p.mRegionX * CELL_M, p.mRegionY * CELL_M));
            bool dummy_all = false;
            const U64 complete_sig = tileGroundCompleteSig(
                piece_region, p.mRegionX, p.mRegionY, p.mRegionW, p.mRegionH,
                std::get<2>(key), std::get<3>(key), std::get<4>(key), dummy_all);
            if (p.mState == Piece::READY
                && ((!p.mBuildFailed && (p.mVB.isNull() || p.mBuiltOrigin != origin)) || p.mBuiltCompleteSig != complete_sig))
            {
                buildMesh(key, p, piece_region, complete_sig);
                p.mBuildFailed = p.mVB.isNull();
                ++builds;
            }
        }
    }
    // the region's own ground on the pieces of connected regions, a couple a frame (the map tile stands in until then)
    S32 bakes = 0;
    const F64 now_bake = LLFrameTimer::getElapsedSeconds();
    for (const std::vector<PieceKey>* list : { &mDraw, &mPrepare })   // <WolfViewer 2026-11-14/> drawn first, then readied
    {
        for (const PieceKey& key : *list)
        {
            if (bakes >= MAX_BAKES_PER_FRAME)
            {
                break;
            }
            auto it = mPieces.find(key);
            if (it == mPieces.end())
            {
                continue;
            }
            Piece& p = it->second;
            if (p.mState != Piece::READY || p.mGround.notNull() || now_bake < p.mBakeRetryAt)
            {
                continue;
            }
            if (bakeGround(key, p))
            {
                ++bakes;
            }
            else
            {
                p.mBakeRetryAt = now_bake + BAKE_RETRY_SECS;
            }
        }
    }
}

void WolfFarTerrain::refresh()
{
    LLViewerRegion* agent_region = gAgent.getRegion();
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (!enabled() || !agent_region)
    {
        clearAll();
        return;
    }
    const bool builder_open = landBuilderFloaterOpen();
    const bool high_flight = WolfAltitudeSky::agentFlying() && WolfAltitudeSky::cameraAltitude() >= MIN_HEIGHT_M;
    const bool show_unconnected = builder_open || high_flight;

    const LLVector3d cam = gAgentCamera.getCameraPositionGlobal();
    const F32 far_clip = builder_open ? llmax(LLViewerCamera::getInstance()->getFar(), agent_region->getWidth() * 1.5f)
                                      : LLViewerCamera::getInstance()->getFar();
    const F32 height = llmax(0.f, (F32)cam.mdV[VZ] - agent_region->getWaterHeight());
    const F32 reach = high_flight ? sqrtf(llmax(0.f, far_clip * far_clip - height * height)) : far_clip;
    if (reach < (F32)CELL_M)
    {
        clearAll();
        return;
    }
    const F64 x0 = llmax(0.0, cam.mdV[VX] - reach), x1 = cam.mdV[VX] + reach;
    const F64 y0 = llmax(0.0, cam.mdV[VY] - reach), y1 = cam.mdV[VY] + reach;

    // the regions to draw: the connected ones at their own size, then (when flying >= 100 m or using land builders)
    // the rest of the map. Below 100 m on the ground, unconnected distant islands remain open sea as before, while
    // connected regions (such as 3072 m varregions still streaming their 36,864 terrain patches) keep their coarse 3D
    // hills under distant hilltop buildings until every cell in view has received its real LLSurface patches.
    struct FarRegion { U32 mX, mY, mW, mH; LLViewerRegion* mRegion = nullptr; };
    std::vector<FarRegion> regions;
    auto connected_region_incomplete = [&](LLViewerRegion* r, U32 rx, U32 ry, U32 rw, U32 rh) {
        if (!WolfFarGround::instanceExists())
        {
            return false;
        }
        const U32 cx0 = llmax(rx, (U32)(x0 / CELL_M));
        const U32 cx1 = llmin(rx + rw, (U32)(x1 / CELL_M) + 1u);
        const U32 cy0 = llmax(ry, (U32)(y0 / CELL_M));
        const U32 cy1 = llmin(ry + rh, (U32)(y1 / CELL_M) + 1u);
        if (cx0 >= cx1 || cy0 >= cy1)
        {
            return false;
        }
        if ((cx1 - cx0) > 32 || (cy1 - cy0) > 32)
        {
            return true;
        }
        WolfFarGround& fg = WolfFarGround::instance();
        for (U32 cy = cy0; cy < cy1; ++cy)
        {
            for (U32 cx = cx0; cx < cx1; ++cx)
            {
                if (!fg.isCellGroundComplete(r, cx * CELL_M, cy * CELL_M))
                {
                    return true;
                }
            }
        }
        return false;
    };
    auto add_region = [&](U32 ox, U32 oy, U32 w_cells, U32 h_cells, LLViewerRegion* rgn) {
        const FarRegion fr{ ox / CELL_M, oy / CELL_M, w_cells, h_cells, rgn };
        if ((F64)(fr.mX + fr.mW) * CELL_M <= x0 || (F64)fr.mX * CELL_M >= x1
            || (F64)(fr.mY + fr.mH) * CELL_M <= y0 || (F64)fr.mY * CELL_M >= y1)
        {
            return;
        }
        if (!show_unconnected && (!rgn || !connected_region_incomplete(rgn, fr.mX, fr.mY, fr.mW, fr.mH)))
        {
            return;
        }
        regions.push_back(fr);
    };
    for (LLViewerRegion* r : LLWorld::getInstance()->getRegionList())
    {
        U32 ox = 0, oy = 0;
        from_region_handle(r->getHandle(), &ox, &oy);
        const U32 cells = llmax((U32)r->getWidth(), CELL_M) / CELL_M;
        add_region(ox, oy, cells, cells, r);
    }
    if (show_unconnected)
    {
        LLWorldMap::getInstance()->updateRegions((S32)(x0 / CELL_M), (S32)(y0 / CELL_M), (S32)(x1 / CELL_M), (S32)(y1 / CELL_M));
        for (const auto& kv : LLWorldMap::getInstance()->getRegionMap())
        {
            const LLSimInfo* info = kv.second;
            if (!info || LLWorld::getInstance()->getRegionFromHandle(kv.first))
            {
                continue;
            }
            U32 ox = 0, oy = 0;
            from_region_handle(kv.first, &ox, &oy);
            add_region(ox, oy, llmax((U32)info->getSizeX(), CELL_M) / CELL_M, llmax((U32)info->getSizeY(), CELL_M) / CELL_M, nullptr);
        }
    }
    if (regions.empty())
    {
        clearAll();
        return;
    }

    // the quadtree: z8 tiles over the reach, split nearer the camera down to z4
    std::vector<std::tuple<S32, U32, U32>> leaves;
    std::vector<std::tuple<S32, U32, U32>> stack;
    {
        const U32 span8 = 1u << (Z_MAX - 1);   // cells
        const U32 cx0 = ((U32)(x0 / CELL_M) / span8) * span8, cx1 = (U32)(x1 / CELL_M);
        const U32 cy0 = ((U32)(y0 / CELL_M) / span8) * span8, cy1 = (U32)(y1 / CELL_M);
        for (U32 tx = cx0; tx <= cx1; tx += span8)
        {
            for (U32 ty = cy0; ty <= cy1; ty += span8)
            {
                stack.emplace_back(Z_MAX, tx, ty);
            }
        }
    }
    const std::vector<std::tuple<S32, U32, U32>> roots = stack;   // <WolfViewer 2026-11-14/> the z8 tiles, for the draw pass
    while (!stack.empty())
    {
        auto [z, tx, ty] = stack.back();
        stack.pop_back();
        const F64 size = tileMetres(z);
        const F64 rx0 = (F64)tx * CELL_M, ry0 = (F64)ty * CELL_M;
        const F64 dx = llmax(0.0, llmax(rx0 - cam.mdV[VX], cam.mdV[VX] - (rx0 + size)));
        const F64 dy = llmax(0.0, llmax(ry0 - cam.mdV[VY], cam.mdV[VY] - (ry0 + size)));
        const F64 d = sqrt(dx * dx + dy * dy);
        if (d > reach)
        {
            continue;
        }
        if (z > Z_MIN && d < SPLIT * size)
        {
            const U32 half = 1u << (z - 2);
            stack.emplace_back(z - 1, tx, ty);
            stack.emplace_back(z - 1, tx + half, ty);
            stack.emplace_back(z - 1, tx, ty + half);
            stack.emplace_back(z - 1, tx + half, ty + half);
            continue;
        }
        leaves.emplace_back(z, tx, ty);
    }
    // nearest first: the fetch budget (MAX_FETCHING) goes to the ground closest to the camera
    auto leaf_dist = [&](const std::tuple<S32, U32, U32>& l) {
        const F64 half = tileMetres(std::get<0>(l)) * 0.5;
        const F64 dx = (F64)std::get<1>(l) * CELL_M + half - cam.mdV[VX], dy = (F64)std::get<2>(l) * CELL_M + half - cam.mdV[VY];
        return dx * dx + dy * dy;
    };
    std::sort(leaves.begin(), leaves.end(), [&](const auto& a, const auto& b) { return leaf_dist(a) < leaf_dist(b); });

    // <WolfViewer 2026-11-14> ticket 853 (Benny Moonstone, flying slowly with a 4,096 m draw distance: blocky
    // map-coloured slabs before the land). The quadtree picks finer tiles as the camera comes nearer, and a piece was
    // drawn only once its OWN tile had arrived (MAX_FETCHING at a time) and been meshed - so each time a tile split in
    // four, or four merged into one, that ground went: a hole, or WolfFarGround's flat map tile (a slab, the skirts of
    // the pieces round it standing up as walls) until the new tiles came. Now:
    //  1. the wanted tiles (the leaves) are fetched, meshed and pictured BEFORE they are drawn (mPrepare);
    //  2. what is drawn falls back, region by region: a tile whose quarters cannot all be drawn keeps its own piece,
    //     and a leaf not ready itself shows the finer pieces that are ready below it. A tile's piece and any piece
    //     inside it are never drawn together (both lie on the same lower envelope and would fight for the same depth).
    mDraw.clear();
    mPrepare.clear();
    mCovered.clear();
    std::set<std::tuple<S32, U32, U32>> pictures;   // tiles whose map picture is kept loading
    auto overlaps = [](const FarRegion& fr, S32 z, U32 tx, U32 ty) {
        const U32 span = 1u << (z - 1);
        if (fr.mX + fr.mW <= tx || fr.mX >= tx + span || fr.mY + fr.mH <= ty || fr.mY >= ty + span)
        {
            return false;
        }
        if (fr.mRegion)
        {
            bool all_complete = false;
            tileGroundCompleteSig(fr.mRegion, fr.mX, fr.mY, fr.mW, fr.mH, z, tx, ty, all_complete);
            if (all_complete)
            {
                return false;
            }
        }
        return true;
    };
    auto tile_dist = [&](S32 z, U32 tx, U32 ty) {
        const F64 size = tileMetres(z);
        const F64 rx0 = (F64)tx * CELL_M, ry0 = (F64)ty * CELL_M;
        const F64 dx = llmax(0.0, llmax(rx0 - cam.mdV[VX], cam.mdV[VX] - (rx0 + size)));
        const F64 dy = llmax(0.0, llmax(ry0 - cam.mdV[VY], cam.mdV[VY] - (ry0 + size)));
        return sqrt(dx * dx + dy * dy);
    };

    // 1. the leaves, nearest first: fetched (the budget goes to the ground closest to the camera) and readied
    for (const auto& [z, tx, ty] : leaves)
    {
        for (const FarRegion& fr : regions)
        {
            if (!overlaps(fr, z, tx, ty))
            {
                continue;
            }
            const PieceKey key(fr.mX, fr.mY, z, tx, ty);
            Piece& p = mPieces[key];
            p.mLastWanted = now;
            p.mRegionX = fr.mX; p.mRegionY = fr.mY; p.mRegionW = fr.mW; p.mRegionH = fr.mH;
            if ((p.mState == Piece::NEW || (p.mState == Piece::MISSING && now >= p.mRetryAt)) && mFetching < MAX_FETCHING)
            {
                fetch(key);
            }
            if (p.mState == Piece::READY)
            {
                mPrepare.push_back(key);
                pictures.emplace(z, tx, ty);
            }
        }
    }

    // 2. what to draw: each region's pieces from the z8 tiles down, falling back where the wanted ones are not ready
    const LLVector3d agent_origin = gAgent.getAgentOriginGlobal();
    const U32 reach_cx0 = (U32)(x0 / CELL_M), reach_cx1 = (U32)(x1 / CELL_M);
    const U32 reach_cy0 = (U32)(y0 / CELL_M), reach_cy1 = (U32)(y1 / CELL_M);
    auto show = [&](const FarRegion& fr, const PieceKey& key) {
        mDraw.push_back(key);
        Piece& p = mPieces[key];
        p.mLastWanted = now;
        const S32 z = std::get<2>(key);
        const U32 tx = std::get<3>(key), ty = std::get<4>(key), tx1 = tx + (1u << (z - 1)), ty1 = ty + (1u << (z - 1));
        pictures.emplace(z, tx, ty);
        // its cells within the reach, for WolfFarGround to leave alone - only once this piece really draws in the
        // current agent frame (renderDeferred skips one built in an old frame until it is rebuilt)
        if (p.mBuiltOrigin != agent_origin)
        {
            return;
        }
        for (U32 cx = llmax(llmax(fr.mX, tx), reach_cx0); cx < llmin(llmin(fr.mX + fr.mW, tx1), reach_cx1 + 1); ++cx)
        {
            for (U32 cy = llmax(llmax(fr.mY, ty), reach_cy0); cy < llmin(llmin(fr.mY + fr.mH, ty1), reach_cy1 + 1); ++cy)
            {
                mCovered.insert(to_region_handle(cx * CELL_M, cy * CELL_M));
            }
        }
    };
    // the four quarters of a tile, as the split above makes them
    auto quarters = [](S32 z, U32 tx, U32 ty) {
        const U32 half = 1u << (z - 2);
        return std::array<std::pair<U32, U32>, 4>{ { { tx, ty }, { tx + half, ty }, { tx, ty + half }, { tx + half, ty + half } } };
    };
    // Below a leaf whose own piece is not ready (flying away, or a jump of more than one level): whatever finer pieces
    // are ready, at any depth. complete_below: they cover this tile's part of the region whole; show_below: draw them.
    std::function<bool(const FarRegion&, S32, U32, U32)> complete_below = [&](const FarRegion& fr, S32 z, U32 tx, U32 ty) -> bool {
        if (!overlaps(fr, z, tx, ty) || tile_dist(z, tx, ty) > reach || drawable(PieceKey(fr.mX, fr.mY, z, tx, ty)))
        {
            return true;
        }
        if (z <= Z_MIN)
        {
            return false;
        }
        for (const auto& [qx, qy] : quarters(z, tx, ty))
        {
            if (!complete_below(fr, z - 1, qx, qy))
            {
                return false;
            }
        }
        return true;
    };
    std::function<void(const FarRegion&, S32, U32, U32)> show_below = [&](const FarRegion& fr, S32 z, U32 tx, U32 ty) {
        if (!overlaps(fr, z, tx, ty) || tile_dist(z, tx, ty) > reach)
        {
            return;
        }
        const PieceKey key(fr.mX, fr.mY, z, tx, ty);
        if (drawable(key))
        {
            show(fr, key);
            return;
        }
        if (z <= Z_MIN)
        {
            return;
        }
        for (const auto& [qx, qy] : quarters(z, tx, ty))
        {
            show_below(fr, z - 1, qx, qy);
        }
    };
    // can this tile's part of the region be drawn whole (by the same rules as visit below)?
    std::function<bool(const FarRegion&, S32, U32, U32)> complete = [&](const FarRegion& fr, S32 z, U32 tx, U32 ty) -> bool {
        if (!overlaps(fr, z, tx, ty))
        {
            return true;
        }
        const F64 d = tile_dist(z, tx, ty);
        if (d > reach)
        {
            return true;
        }
        if (drawable(PieceKey(fr.mX, fr.mY, z, tx, ty)))
        {
            return true;
        }
        if (z <= Z_MIN)
        {
            return false;
        }
        const bool split = d < SPLIT * tileMetres(z);
        for (const auto& [qx, qy] : quarters(z, tx, ty))
        {
            if (split ? !complete(fr, z - 1, qx, qy) : !complete_below(fr, z - 1, qx, qy))
            {
                return false;
            }
        }
        return true;
    };
    std::function<void(const FarRegion&, S32, U32, U32)> visit = [&](const FarRegion& fr, S32 z, U32 tx, U32 ty) {
        if (!overlaps(fr, z, tx, ty))
        {
            return;
        }
        const F64 d = tile_dist(z, tx, ty);
        if (d > reach)
        {
            return;
        }
        const PieceKey key(fr.mX, fr.mY, z, tx, ty);
        const bool split = z > Z_MIN && d < SPLIT * tileMetres(z);
        if (!split)
        {
            // a leaf: its own piece, else the finer pieces that are ready below it, at any depth (flying away: they
            // stay until the coarser one comes; where none is ready, WolfFarGround's tile shows as before)
            show_below(fr, z, tx, ty);
            return;
        }
        // finer wanted here: the quarters when every one of them can be drawn whole, else this tile's own piece
        // (flying nearer: the coarser piece stays until the finer ones come); with neither, whatever the quarters have
        bool quarters_whole = true;
        for (const auto& [qx, qy] : quarters(z, tx, ty))
        {
            if (!complete(fr, z - 1, qx, qy))
            {
                quarters_whole = false;
                break;
            }
        }
        if (!quarters_whole && drawable(key))
        {
            show(fr, key);
            return;
        }
        for (const auto& [qx, qy] : quarters(z, tx, ty))
        {
            visit(fr, z - 1, qx, qy);
        }
    };
    for (const FarRegion& fr : regions)
    {
        for (const auto& [rz, rtx, rty] : roots)
        {
            visit(fr, rz, rtx, rty);
        }
    }

    // the map pictures of every piece readied or drawn
    for (const auto& [z, tx, ty] : pictures)
    {
        TileTex& t = mTextures[std::make_tuple(z, tx, ty)];
        t.mLastWanted = now;
        if (t.mTexture.isNull())
        {
            t.mTexture = LLWorldMap::getInstance()->getObjectsTile(tx, ty, z, true);
            if (t.mTexture.notNull())
            {
                t.mTexture->setBoostLevel(LLGLTexture::BOOST_MAP);
            }
        }
    }
    // </WolfViewer>

    // forget what has not been wanted for a while
    for (auto it = mPieces.begin(); it != mPieces.end();)
    {
        Piece& p = it->second;
        if (p.mState != Piece::FETCHING && now - p.mLastWanted > FORGET_SECS)
        {
            it = mPieces.erase(it);
            continue;
        }
        if (p.mVB.notNull() && now - p.mLastWanted > DROP_MESH_SECS)
        {
            p.mVB = nullptr;
        }
        ++it;
    }
    for (auto it = mTextures.begin(); it != mTextures.end();)
    {
        it = (now - it->second.mLastWanted > TEXTURE_FORGET_SECS) ? mTextures.erase(it) : std::next(it);
    }
}

// <WolfViewer 2026-11-14> ticket 853: heights, a mesh (in any agent frame: idleBody rebuilds one from an old frame
// within frames, and renderDeferred skips it until then) and a picture - its baked ground or the map tile.
bool WolfFarTerrain::drawable(const PieceKey& key) const
{
    auto it = mPieces.find(key);
    if (it == mPieces.end())
    {
        return false;
    }
    const Piece& p = it->second;
    if (p.mState != Piece::READY || p.mBuildFailed || p.mVB.isNull() || p.mIndices == 0)
    {
        return false;
    }
    if (p.mGround.notNull())
    {
        return true;
    }
    auto t = mTextures.find(std::make_tuple(std::get<2>(key), std::get<3>(key), std::get<4>(key)));
    return t != mTextures.end() && t->second.mDraw.notNull();
}

void WolfFarTerrain::fetch(const PieceKey& key)
{
    Piece& p = mPieces[key];
    p.mState = Piece::FETCHING;
    ++mFetching;
    const std::string url = llformat(URL, std::get<0>(key), std::get<1>(key), std::get<2>(key), std::get<3>(key), std::get<4>(key));
    LLCoros::instance().launch("WolfFarTerrain", [key, url]() { fetchCoro(key, url); });
}

// static
void WolfFarTerrain::fetchCoro(PieceKey key, std::string url)
{
    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
        std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfFarTerrain", LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
    LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
    options->setTimeout(15);
    LLSD result = adapter->getRawAndSuspend(request, url, options);
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(
        result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);

    if (!WolfFarTerrain::instanceExists())
    {
        return;
    }
    WolfFarTerrain& self = WolfFarTerrain::instance();
    self.mFetching = llmax(0, self.mFetching - 1);
    auto it = self.mPieces.find(key);
    if (it == self.mPieces.end())
    {
        return;
    }
    Piece& p = it->second;
    const F64 now = LLFrameTimer::getElapsedSeconds();
    const LLSD::Binary* body = result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW)
        ? &result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary() : nullptr;
    if (status && body && body->size() == TILE_BYTES && (*body)[0] == 'W' && (*body)[1] == 'E' && (*body)[2] == 'L'
        && (*body)[3] == 'V' && (*body)[4] == 1 && (S32)(*body)[5] == std::get<2>(key) && (*body)[6] == N && (*body)[7] == 0)
    {
        p.mHeights.resize(N * N);
        for (S32 i = 0; i < N * N; ++i)
        {
            p.mHeights[i] = (S16)((U16)(*body)[8 + i * 2] | ((U16)(*body)[9 + i * 2] << 8));   // little-endian
        }
        p.mState = Piece::READY;
        p.mVB = nullptr;
        p.mBuildFailed = false;
        self.mNextRefresh = 0.0;
        return;
    }
    // not baked yet (404), or the service or the region having a moment
    p.mState = Piece::MISSING;
    p.mRetryAt = now + (status.getType() == HTTP_NOT_FOUND ? RETRY_MISSING_SECS : RETRY_ERROR_SECS);
}

void WolfFarTerrain::buildMesh(const PieceKey& key, Piece& p, LLViewerRegion* piece_region, U64 complete_sig)
{
    p.mVB = nullptr;
    p.mIndices = 0;
    LLViewerRegion* region = gAgent.getRegion();
    if (!region || p.mHeights.size() != (size_t)(N * N))
    {
        return;
    }
    const S32 z = std::get<2>(key);
    const U32 tx = std::get<3>(key), ty = std::get<4>(key);
    const F64 size = tileMetres(z);
    const F64 step = size / (N - 1);
    const F64 gx0 = (F64)tx * CELL_M, gy0 = (F64)ty * CELL_M;
    const LLVector3d cam = gAgentCamera.getCameraPositionGlobal();
    auto valid = [&](S32 i, S32 j) { return p.mHeights[j * N + i] != ELEV_NO_DATA; };
    auto hgt = [&](S32 i, S32 j) { return (F32)p.mHeights[j * N + i] * 0.25f; };
    WolfFarGround* fg = (piece_region && WolfFarGround::instanceExists()) ? &WolfFarGround::instance() : nullptr;
    const U32 reg_cx0 = p.mRegionX, reg_cy0 = p.mRegionY;
    const U32 reg_cx1 = p.mRegionX + p.mRegionW, reg_cy1 = p.mRegionY + p.mRegionH;
    auto quad_covered = [&](S32 i, S32 j) {
        if (!fg)
        {
            return false;
        }
        const F64 qx0 = gx0 + i * step, qx1 = gx0 + (i + 1) * step - 1e-3;
        const F64 qy0 = gy0 + j * step, qy1 = gy0 + (j + 1) * step - 1e-3;
        if (qx1 < 0.0 || qy1 < 0.0)
        {
            return false;
        }
        const U32 cx0 = llmax(reg_cx0, (U32)(llmax(0.0, qx0) / CELL_M));
        const U32 cx1 = llmin(reg_cx1, (U32)(llmax(0.0, qx1) / CELL_M) + 1u);
        const U32 cy0 = llmax(reg_cy0, (U32)(llmax(0.0, qy0) / CELL_M));
        const U32 cy1 = llmin(reg_cy1, (U32)(llmax(0.0, qy1) / CELL_M) + 1u);
        if (cx0 >= cx1 || cy0 >= cy1 || (cx1 - cx0) > 32 || (cy1 - cy0) > 32)
        {
            return false;
        }
        for (U32 cy = cy0; cy < cy1; ++cy)
        {
            for (U32 cx = cx0; cx < cx1; ++cx)
            {
                if (!fg->isCellGroundComplete(piece_region, cx * CELL_M, cy * CELL_M))
                {
                    return false;
                }
            }
        }
        return true;
    };
    auto edge_covered = [&](S32 i0, S32 j0, S32 i1, S32 j1) {
        if (i0 == i1 && j0 == j1)
        {
            return true;
        }
        const S32 qi = (i0 == i1) ? ((i0 == 0) ? 0 : (N - 2)) : llclamp(llmin(i0, i1), 0, N - 2);
        const S32 qj = (j0 == j1) ? ((j0 == 0) ? 0 : (N - 2)) : llclamp(llmin(j0, j1), 0, N - 2);
        return quad_covered(qi, qj);
    };

    // vertices: every sample with data; then skirts down from the tile's edges (they hide the cracks between levels)
    std::vector<S32> vindex(N * N, -1);
    U32 verts = 0;
    for (S32 j = 0; j < N; ++j)
    {
        for (S32 i = 0; i < N; ++i)
        {
            if (valid(i, j))
            {
                vindex[j * N + i] = (S32)verts++;
            }
        }
    }
    U32 quads = 0;
    for (S32 j = 0; j < N - 1; ++j)
    {
        for (S32 i = 0; i < N - 1; ++i)
        {
            if (valid(i, j) && valid(i + 1, j) && valid(i, j + 1) && valid(i + 1, j + 1) && !quad_covered(i, j))
            {
                ++quads;
            }
        }
    }
    // the four edges, walked as (i, j) pairs along them
    std::vector<std::pair<S32, S32>> edge_pts;
    for (S32 k = 0; k < N; ++k) edge_pts.emplace_back(k, 0);
    for (S32 k = 0; k < N; ++k) edge_pts.emplace_back(N - 1, k);
    for (S32 k = 0; k < N; ++k) edge_pts.emplace_back(N - 1 - k, N - 1);
    for (S32 k = 0; k < N; ++k) edge_pts.emplace_back(0, N - 1 - k);
    U32 skirt_quads = 0;
    for (size_t e = 0; e + 1 < edge_pts.size(); ++e)
    {
        if (valid(edge_pts[e].first, edge_pts[e].second) && valid(edge_pts[e + 1].first, edge_pts[e + 1].second)
            && !edge_covered(edge_pts[e].first, edge_pts[e].second, edge_pts[e + 1].first, edge_pts[e + 1].second))
        {
            ++skirt_quads;
        }
    }
    if (quads == 0)
    {
        return;
    }
    const U32 total_verts = verts + skirt_quads * 4;
    const U32 total_idx = quads * 6 + skirt_quads * 12;   // skirts both ways round
    LLPointer<LLVertexBuffer> vb = new LLVertexBuffer(LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_NORMAL
                                                      | LLVertexBuffer::MAP_TEXCOORD0 | LLVertexBuffer::MAP_COLOR
                                                      | LLVertexBuffer::MAP_TEXTURE_INDEX);
    if (total_verts > 65535 || !vb->allocateBuffer(total_verts, total_idx))
    {
        LL_WARNS("WolfFarTerrain") << "could not allocate a far terrain piece of " << total_verts << " vertices" << LL_ENDL;
        return;
    }
    LLStrider<LLVector4a> pos;
    LLStrider<LLVector3> norm;
    LLStrider<LLVector2> uv;
    LLStrider<LLColor4U> col;
    LLStrider<U16> idx;
    if (!vb->getVertexStrider(pos) || !vb->getNormalStrider(norm) || !vb->getTexCoord0Strider(uv)
        || !vb->getColorStrider(col) || !vb->getIndexStrider(idx))
    {
        return;
    }
    auto world = [&](S32 i, S32 j, F32 drop) {
        const F64 gx = gx0 + i * step, gy = gy0 + j * step;
        const F64 ddx = gx - cam.mdV[VX], ddy = gy - cam.mdV[VY];
        const F32 sink = llmin(SINK_MAX_M, SINK_M + (F32)sqrt(ddx * ddx + ddy * ddy) * SINK_PER_M);
        return gAgent.getPosAgentFromGlobal(LLVector3d(gx, gy, (F64)(hgt(i, j) - sink - drop)));
    };
    auto put = [&](const LLVector3& v, const LLVector3& n, F32 u, F32 w) {
        (*pos++).set(v.mV[VX], v.mV[VY], v.mV[VZ], 0.f);   // w = texture index 0
        *norm++ = n;
        *uv++ = LLVector2(u, w);                          // map tiles: v = 0 is the south edge (llworldmapview.cpp)
        // opaque: diffuseAlphaMaskF.glsl multiplies the texture by this colour and discards below minimum_alpha
        *col++ = LLColor4U(255, 255, 255, 255);
    };
    for (S32 j = 0; j < N; ++j)
    {
        for (S32 i = 0; i < N; ++i)
        {
            if (!valid(i, j))
            {
                continue;
            }
            // the normal from the neighbours that have data
            const F32 hl = valid(i > 0 ? i - 1 : i, j) ? hgt(i > 0 ? i - 1 : i, j) : hgt(i, j);
            const F32 hr = valid(i < N - 1 ? i + 1 : i, j) ? hgt(i < N - 1 ? i + 1 : i, j) : hgt(i, j);
            const F32 hd = valid(i, j > 0 ? j - 1 : j) ? hgt(i, j > 0 ? j - 1 : j) : hgt(i, j);
            const F32 hu = valid(i, j < N - 1 ? j + 1 : j) ? hgt(i, j < N - 1 ? j + 1 : j) : hgt(i, j);
            LLVector3 n(hl - hr, hd - hu, 2.f * (F32)step);
            n.normVec();
            put(world(i, j, 0.f), n, (F32)i / (N - 1), (F32)j / (N - 1));
        }
    }
    U32 count = 0;
    for (S32 j = 0; j < N - 1; ++j)
    {
        for (S32 i = 0; i < N - 1; ++i)
        {
            if (!(valid(i, j) && valid(i + 1, j) && valid(i, j + 1) && valid(i + 1, j + 1)) || quad_covered(i, j))
            {
                continue;
            }
            const U16 a = (U16)vindex[j * N + i], b = (U16)vindex[j * N + i + 1];
            const U16 c = (U16)vindex[(j + 1) * N + i + 1], d = (U16)vindex[(j + 1) * N + i];
            // counter-clockwise seen from above, so the culled side is underneath
            *idx++ = a; *idx++ = b; *idx++ = c;
            *idx++ = a; *idx++ = c; *idx++ = d;
            count += 6;
        }
    }
    const F32 drop = 20.f + (F32)step * 0.5f;
    U32 v = verts;
    for (size_t e = 0; e + 1 < edge_pts.size(); ++e)
    {
        const auto [i0, j0] = edge_pts[e];
        const auto [i1, j1] = edge_pts[e + 1];
        if (!(valid(i0, j0) && valid(i1, j1)) || edge_covered(i0, j0, i1, j1))
        {
            continue;
        }
        const F32 u0 = (F32)i0 / (N - 1), w0 = (F32)j0 / (N - 1), u1 = (F32)i1 / (N - 1), w1 = (F32)j1 / (N - 1);
        put(world(i0, j0, 0.f), LLVector3::z_axis, u0, w0);
        put(world(i1, j1, 0.f), LLVector3::z_axis, u1, w1);
        put(world(i1, j1, drop), LLVector3::z_axis, u1, w1);
        put(world(i0, j0, drop), LLVector3::z_axis, u0, w0);
        *idx++ = (U16)v; *idx++ = (U16)(v + 1); *idx++ = (U16)(v + 2);
        *idx++ = (U16)v; *idx++ = (U16)(v + 2); *idx++ = (U16)(v + 3);
        *idx++ = (U16)v; *idx++ = (U16)(v + 2); *idx++ = (U16)(v + 1);
        *idx++ = (U16)v; *idx++ = (U16)(v + 3); *idx++ = (U16)(v + 2);
        v += 4;
        count += 12;
    }
    vb->unmapBuffer();
    p.mVB = vb;
    p.mIndices = count;
    p.mBuiltOrigin = gAgent.getAgentOriginGlobal();
    p.mBuiltCompleteSig = complete_sig;
}

void WolfFarTerrain::renderDeferred()
{
    if (mDraw.empty() || !enabled())
    {
        return;
    }
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLGLDisable blend(GL_BLEND);
    // the alpha-cut diffuse program WolfFarGround draws with: the map tiles' water is cut away
    LLGLSLShader& shader = gDeferredNonIndexedDiffuseAlphaMaskProgram;
    shader.bind();
    shader.setMinimumAlpha(0.5f);
    gGLLastMatrix = nullptr;
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.loadMatrix(gGLModelView);
    const LLVector3d origin = gAgent.getAgentOriginGlobal();
    for (const PieceKey& key : mDraw)
    {
        auto it = mPieces.find(key);
        // a piece built in an agent frame that has since moved (crossing, huge-region rebase) waits for its rebuild
        // rather than being drawn out of place
        if (it == mPieces.end() || it->second.mVB.isNull() || it->second.mIndices == 0 || it->second.mBuiltOrigin != origin)
        {
            continue;
        }
        LLViewerTexture* tex = it->second.mGround.get();
        if (!tex)
        {
            auto t = mTextures.find(std::make_tuple(std::get<2>(key), std::get<3>(key), std::get<4>(key)));
            if (t == mTextures.end() || t->second.mDraw.isNull())
            {
                continue;
            }
            tex = t->second.mDraw.get();
        }
        gGL.getTexUnit(0)->bindFast(tex);
        it->second.mVB->setBuffer();
        it->second.mVB->drawRange(LLRender::TRIANGLES, 0, it->second.mVB->getNumVerts() - 1, it->second.mIndices, 0);
    }
    shader.unbind();
}

LLImageRaw* WolfFarTerrain::detailSample(LLViewerFetchedTexture* tex)
{
    auto found = mDetail.find(tex->getID());
    if (found != mDetail.end())
    {
        return found->second.get();
    }
    const F64 now = LLFrameTimer::getElapsedSeconds();
    auto retry = mDetailRetryAt.find(tex->getID());
    if (retry != mDetailRetryAt.end() && now < retry->second)
    {
        return nullptr;
    }
    // loaded far enough to be worth copying (the near terrain is drawing with it)
    if (!tex->hasGLTexture() || tex->getDiscardLevel() < 0 || (tex->getFullWidth() >> tex->getDiscardLevel()) < DETAIL_SIZE)
    {
        return nullptr;
    }
    mDetailRetryAt[tex->getID()] = now + 10.0;
    // Source: gltfscenemanager.cpp:155-167 - the decoded pixels if kept, else the saved copy, else read back from the GPU
    LLImageRaw* raw = tex->getRawImage();
    if (!raw)
    {
        raw = tex->getSavedRawImage();
    }
    if (!raw)
    {
        tex->readbackRawImage();
        raw = tex->getRawImage();
    }
    if (!raw)
    {
        return nullptr;
    }
    LLPointer<LLImageRaw> small;
    {
        LLImageDataSharedLock lock(raw);
        if (!raw->getData() || raw->getWidth() <= 0 || raw->getHeight() <= 0)
        {
            return nullptr;
        }
        small = new LLImageRaw(raw->getData(), (U16)raw->getWidth(), (U16)raw->getHeight(), raw->getComponents());
    }
    if (!small->scale(DETAIL_SIZE, DETAIL_SIZE) || small->getWidth() != DETAIL_SIZE || small->getHeight() != DETAIL_SIZE
        || !small->getData())
    {
        return nullptr;   // bakeGround indexes it as DETAIL_SIZE square
    }
    mDetail[tex->getID()] = small;
    return small.get();
}

bool WolfFarTerrain::bakeGround(const PieceKey& key, Piece& p)
{
    const U32 rx = std::get<0>(key), ry = std::get<1>(key);
    LLViewerRegion* region = LLWorld::getInstance()->getRegionFromHandle(to_region_handle(rx * CELL_M, ry * CELL_M));
    if (!region || p.mHeights.size() != (size_t)(N * N))
    {
        return false;
    }
    LLVLComposition* comp = region->getComposition();
    if (!comp || !comp->getParamsReady() || comp->getMaterialType() != LLTerrainMaterials::Type::TEXTURE)
    {
        return false;   // a PBR-material estate keeps the map tile
    }
    LLImageRaw* detail[LLTerrainMaterials::ASSET_COUNT];
    for (S32 k = 0; k < LLTerrainMaterials::ASSET_COUNT; ++k)
    {
        if (comp->mDetailTextures[k].isNull() || !(detail[k] = detailSample(comp->mDetailTextures[k].get())))
        {
            return false;
        }
    }
    const S32 z = std::get<2>(key);
    const F64 size = tileMetres(z);
    const F64 gx0 = (F64)std::get<3>(key) * CELL_M, gy0 = (F64)std::get<4>(key) * CELL_M;
    const LLVector3d origin = region->getOriginGlobal();
    const F32 width = region->getWidth();
    const F32 start[4] = { comp->getStartHeight(LLVLComposition::SOUTHWEST), comp->getStartHeight(LLVLComposition::SOUTHEAST),
                           comp->getStartHeight(LLVLComposition::NORTHWEST), comp->getStartHeight(LLVLComposition::NORTHEAST) };
    const F32 range[4] = { comp->getHeightRange(LLVLComposition::SOUTHWEST), comp->getHeightRange(LLVLComposition::SOUTHEAST),
                           comp->getHeightRange(LLVLComposition::NORTHWEST), comp->getHeightRange(LLVLComposition::NORTHEAST) };
    // Source: llvlcomposition.cpp:494-500 LLVLComposition::generateHeights() - the noise that bends the layer lines
    const F32 slope_squared = 1.5f * 1.5f;
    const F32 xyScaleInv = 1.f / 4.9215f;
    const F32 zScaleInv = 1.f / 4.f;
    const F32 noise_magnitude = 2.f;

    LLPointer<LLImageRaw> out = new LLImageRaw((U16)GROUND_TEXELS, (U16)GROUND_TEXELS, 3);
    U8* o = out->getData();
    if (!o)
    {
        return false;
    }
    for (S32 b = 0; b < GROUND_TEXELS; ++b)
    {
        for (S32 a = 0; a < GROUND_TEXELS; ++a, o += 3)
        {
            // the height here, from the samples that have data
            const F32 fx = ((F32)a + 0.5f) / GROUND_TEXELS * (N - 1), fy = ((F32)b + 0.5f) / GROUND_TEXELS * (N - 1);
            const S32 i0 = llmin((S32)fx, N - 2), j0 = llmin((S32)fy, N - 2);
            const F32 u = fx - i0, w = fy - j0;
            F32 hsum = 0.f, wsum = 0.f;
            const F32 wts[4] = { (1.f - u) * (1.f - w), u * (1.f - w), (1.f - u) * w, u * w };
            const S16 hs[4] = { p.mHeights[j0 * N + i0], p.mHeights[j0 * N + i0 + 1], p.mHeights[(j0 + 1) * N + i0],
                                p.mHeights[(j0 + 1) * N + i0 + 1] };
            for (S32 k = 0; k < 4; ++k)
            {
                if (hs[k] != ELEV_NO_DATA)
                {
                    hsum += wts[k] * (F32)hs[k] * 0.25f;
                    wsum += wts[k];
                }
            }
            if (wsum <= 0.f)
            {
                o[0] = o[1] = o[2] = 128;   // outside the region: never drawn (no triangle reaches it)
                continue;
            }
            const F32 height = hsum / wsum;
            const F64 gx = gx0 + ((F64)a + 0.5) / GROUND_TEXELS * size, gy = gy0 + ((F64)b + 0.5) / GROUND_TEXELS * size;
            const F32 xf = llclamp((F32)((gx - origin.mdV[VX]) / width), 0.f, 1.f);
            const F32 yf = llclamp((F32)((gy - origin.mdV[VY]) / width), 0.f, 1.f);
            // Source: llvlcomposition.cpp:526-559 LLVLComposition::generateHeights() - layer from height + noise
            const F32 start_height = comp_bilinear(start[0], start[1], start[2], start[3], xf, yf);
            const F32 height_range = comp_bilinear(range[0], range[1], range[2], range[3], xf, yf);
            F32 vec[3] = { (F32)(gx * xyScaleInv), (F32)(gy * xyScaleInv), height * zScaleInv };
            F32 vec1[3] = { vec[0] * 0.2222222222f, vec[1] * 0.2222222222f, vec[2] * 0.2222222222f };
            F32 twiddle = noise2(vec1) * 6.5f;
            twiddle += turbulence2(vec, 2) * slope_squared;
            twiddle *= noise_magnitude;
            F32 layer = (height + twiddle - start_height) * F32(LLTerrainMaterials::ASSET_COUNT) / llmax(height_range, 0.001f);
            layer = llclamp(layer, 0.f, 3.f);
            const S32 lo = llmin((S32)layer, 2);
            const F32 f = layer - lo;
            // the two layers' pixels, the detail textures repeated every DETAIL_REPEAT_TEXELS
            const S32 sx = (a % DETAIL_REPEAT_TEXELS) * DETAIL_SIZE / DETAIL_REPEAT_TEXELS;
            const S32 sy = (b % DETAIL_REPEAT_TEXELS) * DETAIL_SIZE / DETAIL_REPEAT_TEXELS;
            for (S32 c = 0; c < 3; ++c)
            {
                F32 v[2];
                for (S32 k = 0; k < 2; ++k)
                {
                    const LLImageRaw* d = detail[lo + k];
                    const S32 dc = d->getComponents();
                    v[k] = (F32)d->getData()[(sy * d->getWidth() + sx) * dc + (dc >= 3 ? c : 0)];
                }
                o[c] = (U8)ll_round(v[0] + (v[1] - v[0]) * f);
            }
        }
    }
    p.mGround = LLViewerTextureManager::getLocalTexture(out.get(), true);
    return p.mGround.notNull();
}
