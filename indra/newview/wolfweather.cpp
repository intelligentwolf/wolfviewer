/**
 * @file wolfweather.cpp
 * @brief WolfViewer: weather — rain and snow, from the menu or from "wolfrain" / "wolfsnow" prims.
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

#include <algorithm>
#include <cstddef>

#include "vk/wolfcoreloader.h"

#include "wolfstarfold.h"   // [STARFOLD 2026-11-25] no rain or snow above the clouds' cap under a Starfold line
#include "wolfweather.h"
#include "llenvironment.h"   // <WolfViewer 2026-09-18/> auroraAmount(): the sun
#include "wolfaurora.h"   // <WolfViewer 2026-10-12/> [WOLF AURORA] auroraAmount()
#include "llvovolume.h"      // <WolfViewer 2026-09-20/> sWolfRoofProbe

#include <cmath>           // cosf / sinf for the wind direction
#include <glm/gtc/type_ptr.hpp>

#include "llagent.h"
#include "lldate.h"         // [HURRICANE 2026-10-29/] the storm's wall clock
#include "lldir.h"          // <WolfViewer 2026-12-08/> #1258 user_settings surface cache
#include "llfile.h"         // <WolfViewer 2026-12-08/> #1258 atomic file save
#include "llsdserialize.h"  // <WolfViewer 2026-12-08/> #1258 XML surface cache
#include "wolfframegovernor.h"   // [HURRICANE 2026-10-30/] the frame budget
#include "llframetimer.h"
#include "llimagegl.h"       // <WolfViewer 2026-09-18/> the roof grid texture
#include "llglslshader.h"
#include "llshadermgr.h"     // <WolfViewer 2026-09-18/> WOLF_SHELTER_MAP
#include "llrender.h"
#include "llviewernetwork.h"
#include "llviewerregion.h"
#include "llvector4a.h"
#include "llworld.h"
#include "pipeline.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerobjectlist.h"
#include "llviewerparcelmgr.h"
#include "llparcel.h"          // [FAR DRAW PERF 2026-11-14/] the agent parcel's local id (parcelKey)
#include "llviewerpartsim.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include "llimage.h"
#include "llvoavatar.h"        // LLViewerPartSource holds an LLPointer<LLVOAvatar>: the destructor needs the complete type
#include "llvoavatarself.h"    // <WolfViewer> #1378 isAvatarUnderRoof()
#include "wolfgrid.h"            // <WolfViewer 2026-09-26/> snow cover region settle
#include "wolfboatrock.h"        // <WolfViewer 2026-12-14/> #1357 isDynamicSnowObject
#include "lldrawable.h"
#include "wolffloatertunnels.h"
#include "wolfobjectprops.h"
#include "wolfregionweather.h"
#include "wolfweathersound.h"
#include "wolflightning.h"      // [LIGHTNING 2026-09-13]

const std::string WolfWeather::KEYWORD_RAIN("wolfrain");
const std::string WolfWeather::KEYWORD_SNOW("wolfsnow");
const std::string WolfWeather::KEYWORD_DUST("wolfdust");
const std::string WolfWeather::KEYWORD_SANDSTORM("wolfsandstorm");
const std::string WolfWeather::KEYWORD_CLEAR("wolfclear");

namespace
{
    // Source: wolfstorm environment_manager.js createRainSystem / createSnowSystem — the same
    // shapes, scaled to what the viewer's particle cap (RenderMaxPartCount, default 16384)
    // can carry: precipitation alive around the camera shares the scene's particle budget.
    // Four levels (Paul: "create 4 levels of rain and 4 levels of snow"): spawn rate per
    // second and fall speed, index 1..4 = light, moderate (default), heavy, torrential / blizzard.
    constexpr F32 RAIN_RATE_BY_LEVEL[5]  = { 0.f, 400.f, 900.f, 1600.f, 2700.f };
    constexpr F32 RAIN_SPEED_BY_LEVEL[5] = { 0.f, 11.f, 14.f, 17.f, 20.f };
    constexpr F32 SNOW_RATE_BY_LEVEL[5]  = { 0.f, 140.f, 320.f, 640.f, 3200.f };
    constexpr F32 SNOW_SPEED_BY_LEVEL[5] = { 0.f, 1.1f, 1.6f, 2.1f, 3.0f };
    constexpr F32 DUST_RATE_BY_LEVEL[5]  = { 0.f, 200.f, 470.f, 940.f, 1900.f };
    constexpr F32 DUST_WIND_BY_LEVEL[5]  = { 0.f, 4.0f, 7.0f, 11.0f, 16.0f };
    constexpr F32 RAIN_RATE_PER_S   = 900.f;   // (kept for reference; the tables above are used)
    constexpr F32 RAIN_BOX_XY_M     = 40.f;    // half-width of the box round the camera
    // <WolfViewer 2026-09-20> how far above the camera a roof probe starts: any building or
    // sky platform up to this height over your head is a roof. wolfstorm environment_manager.js same.
    constexpr F32 ROOF_PROBE_ABOVE_M = 300.f;
    constexpr F32 RAIN_TOP_M        = 20.f;    // spawn height above the camera
    constexpr F32 RAIN_BOTTOM_M     = -24.f;
    constexpr F32 RAIN_SPEED_MPS    = 16.f;
    constexpr F32 RAIN_AGE_S        = 2.6f;    // ~36-44 m of fall in open air

    constexpr F32 SNOW_RATE_PER_S   = 320.f;
    constexpr F32 SNOW_BOX_XY_M     = 36.f;
    constexpr F32 SNOW_TOP_M        = 18.f;
    constexpr F32 SNOW_BOTTOM_M     = -26.f;
    constexpr F32 SNOW_SPEED_MPS    = 1.6f;
    constexpr F32 SNOW_AGE_S        = 16.f;

    constexpr F32 DUST_BOX_XY_M     = 36.f;
    constexpr F32 DUST_TOP_M        = 16.f;
    constexpr F32 DUST_BOTTOM_M     = -22.f;
    constexpr F32 DUST_AGE_S        = 5.5f;

    // Both keyword tests take the store's already lower-cased description
    // (WolfObjectProps::Props::mDescriptionLower); no per-prim copy per sweep.
    bool matches(const std::string& description_lower, const std::string& keyword)
    {
        if (description_lower.empty()) return false;
        return description_lower.find(keyword) != std::string::npos;
    }

    // [t1231 2026-12-08] Effective mountain snow-line in agent Z (0 = disabled).
    F32 effectiveSnowLineAgentZ()
    {
        static LLCachedControl<F32> user_line(gSavedSettings, "WolfTerrainSnowLine", 0.f);
        F32 temp_c = 0.f;
        bool has_temp = false;
        F32 water_h = 20.f;
        F32 origin_z = 0.f;
        if (WolfRegionWeather::instanceExists())
        {
            has_temp = WolfRegionWeather::instance().effectiveTempC(temp_c);
        }
        if (LLViewerRegion* rgn = gAgent.getRegion())
        {
            water_h = rgn->getWaterHeight();
            origin_z = rgn->getOriginAgent().mV[VZ];
        }
        const F32 line_reg = wolfEffectiveSnowLineRegionM(llmax(0.f, (F32)user_line), has_temp, temp_c, water_h);
        return line_reg > 0.f ? (origin_z + line_reg) : 0.f;
    }

    F32 smoothstepf(F32 e0, F32 e1, F32 x)
    {
        const F32 t = llclamp((x - e0) / llmax(e1 - e0, 1e-5f), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    }

    F32 aaStroke(F32 dist, F32 half_w, F32 aa = 0.042f)
    {
        return 1.f - smoothstepf(half_w - aa, half_w + aa, dist);
    }

    // Distance to a 60-deg side branch off a primary hexagonal spine (u, v).
    F32 snowBranchDist(F32 u, F32 v, F32 u0, F32 len, F32 dir_u = 0.5f, F32 dir_v = 0.8660254f)
    {
        const F32 du = u - u0;
        const F32 proj = du * dir_u + v * dir_v;
        const F32 clamped = llclamp(proj, 0.f, len);
        const F32 px = u0 + dir_u * clamped;
        const F32 py = dir_v * clamped;
        return sqrtf((u - px) * (u - px) + (v - py) * (v - py));
    }

    // [t1294] Synthesize one shared 256x128 (4x2 cells of 64x64) RGBA atlas with
    // 8 distinct natural hexagonal snowflake morphologies so falling snow has real
    // crystalline variety in a single batched texture draw.
    LLPointer<LLViewerTexture> buildSnowflakeAtlasTexture()
    {
        constexpr S32 CELL = 64;
        constexpr S32 COLS = 4;
        constexpr S32 ROWS = 2;
        constexpr S32 W = CELL * COLS;
        constexpr S32 H = CELL * ROWS;
        constexpr F32 R_MAX = 23.5f; // Leaves >= 8.5 px transparent margin around each 64x64 cell

        LLPointer<LLImageRaw> raw = new LLImageRaw(W, H, 4);
        U8* data = raw->getData();
        if (!data)
        {
            return nullptr;
        }

        for (S32 cell = 0; cell < COLS * ROWS; ++cell)
        {
            const S32 cx = cell % COLS;
            const S32 cy = cell / COLS;
            for (S32 ly = 0; ly < CELL; ++ly)
            {
                const S32 gy = cy * CELL + ly;
                for (S32 lx = 0; lx < CELL; ++lx)
                {
                    const S32 gx = cx * CELL + lx;
                    const F32 dx = (F32)lx + 0.5f - (F32)CELL * 0.5f;
                    const F32 dy = (F32)ly + 0.5f - (F32)CELL * 0.5f;
                    const F32 r = sqrtf(dx * dx + dy * dy) / R_MAX;
                    const F32 ang = atan2f(dy, dx);
                    const F32 a = fabsf(fmodf(ang + F_TWO_PI, F_PI / 3.f) - F_PI / 6.f);
                    const F32 u = r * cosf(a);
                    const F32 v = r * sinf(a);
                    const F32 hex_r = u + 0.57735027f * v;

                    F32 crystal = 0.f;
                    switch (cell)
                    {
                    case 0: // Classic 6-arm fern dendrite
                    {
                        if (u >= -0.02f && u <= 0.96f)
                        {
                            crystal = llmax(crystal, aaStroke(v, 0.036f));
                        }
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.24f, 0.28f), 0.028f));
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.44f, 0.32f), 0.026f));
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.64f, 0.22f), 0.024f));
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.80f, 0.11f), 0.020f));
                        crystal = llmax(crystal, aaStroke(hex_r, 0.14f) * 0.85f);
                        break;
                    }
                    case 1: // Faceted stellar hexagonal plate with inner crystal rings
                    {
                        crystal = llmax(crystal, aaStroke(hex_r, 0.54f) * 0.62f);
                        crystal = llmax(crystal, aaStroke(fabsf(hex_r - 0.54f), 0.035f));
                        crystal = llmax(crystal, aaStroke(fabsf(hex_r - 0.30f), 0.028f));
                        if (u >= 0.f && u <= 0.94f)
                        {
                            crystal = llmax(crystal, aaStroke(v, 0.042f));
                        }
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.62f, 0.20f), 0.030f));
                        break;
                    }
                    case 2: // Bold broad-arm branched star
                    {
                        if (u >= 0.f && u <= 0.95f)
                        {
                            const F32 w = 0.055f - 0.025f * llclamp(u, 0.f, 1.f);
                            crystal = llmax(crystal, aaStroke(v, w));
                        }
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.34f, 0.34f), 0.034f));
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.58f, 0.22f), 0.030f));
                        crystal = llmax(crystal, aaStroke(hex_r, 0.22f));
                        break;
                    }
                    case 3: // Sectored hexagonal flower plate
                    {
                        crystal = llmax(crystal, aaStroke(hex_r, 0.82f) * (0.40f + 0.55f * aaStroke(v, 0.22f)));
                        crystal = llmax(crystal, aaStroke(fabsf(hex_r - 0.78f), 0.040f));
                        crystal = llmax(crystal, aaStroke(fabsf(hex_r - 0.44f), 0.032f));
                        if (u >= 0.f && u <= 0.96f)
                        {
                            crystal = llmax(crystal, aaStroke(v, 0.038f));
                        }
                        break;
                    }
                    case 4: // 12-rayed double dendritic crystal
                    {
                        if (u >= 0.f && u <= 0.95f)
                        {
                            crystal = llmax(crystal, aaStroke(v, 0.034f));
                        }
                        // Secondary arms tilted 30 deg relative to primary axes
                        const F32 a2 = F_PI / 6.f - a;
                        const F32 u2 = r * cosf(a2);
                        const F32 v2 = r * sinf(a2);
                        if (u2 >= 0.f && u2 <= 0.76f)
                        {
                            crystal = llmax(crystal, aaStroke(fabsf(v2), 0.030f));
                        }
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.48f, 0.24f), 0.024f));
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.72f, 0.14f), 0.022f));
                        crystal = llmax(crystal, aaStroke(r, 0.16f));
                        break;
                    }
                    case 5: // Fluffy rimed powder / graupel crystal tuft
                    {
                        const F32 core = expf(-r * r * 5.2f);
                        const F32 spokes = (u >= 0.f && u <= 0.88f) ? aaStroke(v, 0.065f) * (1.f - smoothstepf(0.55f, 0.92f, u)) : 0.f;
                        const F32 tuft = aaStroke(r, 0.56f, 0.20f) * 0.65f;
                        crystal = llmax(core * 0.90f, llmax(spokes * 0.85f, tuft));
                        break;
                    }
                    case 6: // Hollow-ring crystal needle star
                    {
                        crystal = llmax(crystal, aaStroke(fabsf(hex_r - 0.28f), 0.042f));
                        if (u >= 0.18f && u <= 0.96f)
                        {
                            crystal = llmax(crystal, aaStroke(v, 0.036f));
                        }
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.54f, 0.26f), 0.026f));
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.74f, 0.16f), 0.024f));
                        break;
                    }
                    default: // Cell 7: Crown-tip stellar dendrite
                    {
                        crystal = llmax(crystal, aaStroke(hex_r, 0.18f));
                        if (u >= 0.f && u <= 0.94f)
                        {
                            crystal = llmax(crystal, aaStroke(v, 0.038f));
                        }
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.30f, 0.26f), 0.028f));
                        crystal = llmax(crystal, aaStroke(snowBranchDist(u, v, 0.68f, 0.20f, 0.65f, 0.76f), 0.032f));
                        crystal = llmax(crystal, aaStroke(fabsf(r - 0.82f), 0.03f) * aaStroke(v, 0.14f));
                        break;
                    }
                    }

                    // Keep edge outside crystal radius strictly 0 so adjacent atlas cells never bleed.
                    const F32 edge_mask = 1.f - smoothstepf(0.92f, 1.02f, r);
                    const F32 soft_halo = (cell == 5) ? 0.f : (0.14f * expf(-r * r * 4.5f) * edge_mask);
                    const F32 alpha = llclamp((crystal * edge_mask) + soft_halo, 0.f, 1.f);

                    const size_t idx = ((size_t)gy * W + gx) * 4;
                    data[idx + 0] = 255;
                    data[idx + 1] = 255;
                    data[idx + 2] = 255;
                    data[idx + 3] = (U8)ll_round(alpha * 255.f);
                }
            }
        }

        LLPointer<LLViewerTexture> tex = LLViewerTextureManager::getLocalTexture(raw.get(), true);
        if (tex.notNull())
        {
            tex->setAddressMode(LLTexUnit::TAM_CLAMP);
        }
        return tex;
    }

    // [TICKET #1426 2026-12-22] Synthesize a 256x128 (4x2 cells of 64x64) RGBA atlas of soft
    // irregular sand puffs and fine mineral grain wisps for desert dust / sandstorms.
    LLPointer<LLViewerTexture> buildDustAtlasTexture()
    {
        constexpr S32 CELL = 64;
        constexpr S32 COLS = 4;
        constexpr S32 ROWS = 2;
        constexpr S32 W = CELL * COLS;
        constexpr S32 H = CELL * ROWS;

        LLPointer<LLImageRaw> raw = new LLImageRaw(W, H, 4);
        U8* data = raw->getData();
        if (!data)
        {
            return nullptr;
        }

        for (S32 cell = 0; cell < COLS * ROWS; ++cell)
        {
            const S32 cx = cell % COLS;
            const S32 cy = cell / COLS;
            const F32 seed = (F32)cell * 1.73f;
            const F32 stretch_x = (cell % 2 == 0) ? 1.15f : 0.90f;
            const F32 stretch_y = (cell % 2 == 0) ? 0.85f : 1.10f;
            for (S32 ly = 0; ly < CELL; ++ly)
            {
                const S32 gy = cy * CELL + ly;
                const F32 ny = ((F32)ly + 0.5f - (F32)CELL * 0.5f) / 26.f;
                for (S32 lx = 0; lx < CELL; ++lx)
                {
                    const S32 gx = cx * CELL + lx;
                    const F32 nx = ((F32)lx + 0.5f - (F32)CELL * 0.5f) / 26.f;
                    const F32 ex = nx / stretch_x;
                    const F32 ey = ny / stretch_y;
                    const F32 r = sqrtf(ex * ex + ey * ey);
                    const F32 puff = expf(-r * r * (cell < 4 ? 2.8f : 4.2f));
                    const F32 grain = 0.5f + 0.5f * sinf(nx * 9.5f + seed) * cosf(ny * 10.3f - seed * 0.7f);
                    const F32 edge_mask = 1.f - smoothstepf(0.78f, 1.0f, sqrtf(nx * nx + ny * ny));
                    const F32 alpha = llclamp(puff * (0.62f + 0.38f * grain) * edge_mask, 0.f, 1.f);

                    const size_t idx = ((size_t)gy * W + gx) * 4;
                    data[idx + 0] = 255;
                    data[idx + 1] = 255;
                    data[idx + 2] = 255;
                    data[idx + 3] = (U8)ll_round(alpha * 255.f);
                }
            }
        }

        LLPointer<LLViewerTexture> tex = LLViewerTextureManager::getLocalTexture(raw.get(), true);
        if (tex.notNull())
        {
            tex->setAddressMode(LLTexUnit::TAM_CLAMP);
        }
        return tex;
    }
}

// ═══════════════════════════════════════════════════════════════════════════════════════
// WolfWeatherPartSource
// ═══════════════════════════════════════════════════════════════════════════════════════

// LL_PART_SOURCE_NULL: the simulation only reads a source's type nowhere and its owner for
// mute checks against a source OBJECT this source does not have (llviewerpartsim.cpp:770).
WolfWeatherPartSource::WolfWeatherPartSource() : LLViewerPartSource(LL_PART_SOURCE_NULL) {}

// Source: LLViewerPartSourceSpiral::update for the emitter shape (image fallback, the
// shouldAddPart() cap, LLViewerPart::init, addPart). The simulation integrates mVelocity and
// mAccel itself (llviewerpartsim.cpp:350-352) and applies the region wind to LL_PART_WIND_MASK
// particles (:317-318), so snow needs no callback.
// THE ROOF TEST (Paul: "rain and snow must not go inside houses or buildings"). The roof grid
// (WolfRoofGrid, below) over the weather box round the camera: a particle is only spawned above
// its cell's landing height, and lives only until its own path meets a roof or the ground
// (pathLife), so nothing falls through a roof and the room under it stays dry. A few rays per
// frame so a full refresh takes well under a second and no frame pays for all of it.
// Source: wolfstorm environment_manager.js _updateLanding / _landingZ.

// ── WolfRoofGrid ─────────────────────────────────────────────────────────────────────────

void WolfRoofGrid::configure(S32 n, F32 half_m)
{
    if (n == mN && half_m == mHalf) return;
    if (n <= 0)
    {
        mN = 0;
        mHalf = half_m;
        mCell = 0.f;
        mRadialOrder.clear();
        clear();
        return;
    }
    mN = n;
    mHalf = half_m;
    mCell = (2.f * half_m) / (F32)n;
    mRadialOrder.resize((size_t)n * n);
    const S32 c = n / 2;
    for (S32 k = 0; k < n * n; ++k)
    {
        mRadialOrder[k] = k;
    }
    std::sort(mRadialOrder.begin(), mRadialOrder.end(), [n, c](S32 a, S32 b) {
        const S32 ax = (a % n) - c, ay = (a / n) - c;
        const S32 bx = (b % n) - c, by = (b / n) - c;
        const S32 da = ax * ax + ay * ay;
        const S32 db = bx * bx + by * by;
        return da != db ? da < db : a < b;
    });
    clear();
}

void WolfRoofGrid::clear()
{
    mLand.assign((size_t)mN * mN, UNKNOWN);
    mGround.assign((size_t)mN * mN, NOTHING);
    mSubRoof.assign((size_t)mN * mN, NOTHING);
    mAnchored = false;
    mNext = 0;
    mCameraCell = -1;
    mStillValid = false;   // [W114 2026-11-26/] a cleared grid sweeps at once
    mStillRays = 0;
    mRestUntil = 0.0;
    ++mRevision;
}

LLVector3 WolfRoofGrid::originAgent() const
{
    const LLVector3d g(mOriginX, mOriginY, 0.0);
    LLVector3 a = gAgent.getPosAgentFromGlobal(g);
    a.mV[VZ] = 0.f;
    return a;
}

// The corner in agent space as of the last update(): landingAt runs per step of every drop's
// path (a blizzard is thousands a frame), so it must not convert from global each call. The agent
// frame only moves on a region change, and update() runs first in every frame that emits.

F32 WolfRoofGrid::landingAt(F32 x_agent, F32 y_agent) const
{
    if (!ready()) return UNKNOWN;
    const S32 cx = (S32)floorf((x_agent - mOriginAgent.mV[VX]) / mCell);
    const S32 cy = (S32)floorf((y_agent - mOriginAgent.mV[VY]) / mCell);
    if (cx < 0 || cy < 0 || cx >= mN || cy >= mN) return UNKNOWN;
    return mLand[cy * mN + cx];
}

void WolfRoofGrid::update(const LLVector3& cam, S32 rays)
{
    if (mN <= 0 || !gAgent.getRegion()) return;
    // Snap the south-west corner to whole cells in GLOBAL metres, and slide what is stored when
    // that corner moves: a cell keeps meaning the same patch of ground for as long as it is in
    // the grid. Source of the bug this replaces: see the class comment in wolfweather.h.
    const LLVector3d cam_g = gAgent.getPosGlobalFromAgent(cam);
    const F64 cell = (F64)mCell;
    const F64 ox = floor((cam_g.mdV[VX] - (F64)mHalf) / cell) * cell;
    const F64 oy = floor((cam_g.mdV[VY] - (F64)mHalf) / cell) * cell;
    if (!mAnchored)
    {
        mOriginX = ox; mOriginY = oy;
        mAnchored = true;
    }
    else if (ox != mOriginX || oy != mOriginY)
    {
        const S32 dx = (S32)floor((ox - mOriginX) / cell + 0.5);
        const S32 dy = (S32)floor((oy - mOriginY) / cell + 0.5);
        std::vector<F32> land((size_t)mN * mN, UNKNOWN), ground((size_t)mN * mN, NOTHING), sub_roof((size_t)mN * mN, NOTHING);
        for (S32 y = 0; y < mN; ++y)
        {
            const S32 sy = y + dy;
            if (sy < 0 || sy >= mN) continue;
            for (S32 x = 0; x < mN; ++x)
            {
                const S32 sx = x + dx;
                if (sx < 0 || sx >= mN) continue;
                land[y * mN + x] = mLand[sy * mN + sx];
                ground[y * mN + x] = mGround[sy * mN + sx];
                sub_roof[y * mN + x] = mSubRoof[sy * mN + sx];
            }
        }
        mLand.swap(land);
        mGround.swap(ground);
        mSubRoof.swap(sub_roof);
        mOriginX = ox; mOriginY = oy;
        ++mRevision;
    }
    // The camera's own cell every frame, before the round-robin and in addition to it, so what is
    // above your head is never more than a frame old: step under a roof and the weather on you
    // stops at once (2026-09-13, environment_manager.js _updateLanding cameraCell).
    mOriginAgent = originAgent();
    const LLVector3& o = mOriginAgent;
    const S32 ccx = (S32)floorf((cam.mV[VX] - o.mV[VX]) / mCell);
    const S32 ccy = (S32)floorf((cam.mV[VY] - o.mV[VY]) / mCell);
    mCameraCell = (ccx >= 0 && ccy >= 0 && ccx < mN && ccy < mN) ? ccy * mN + ccx : -1;
    // [W114 FRAME RATE 2026-11-26] (the Aurora review, 26 Nov: the indoors ray every frame on every grid, and 24 + 1 roof rays a
    // frame in rain, whether or not anything had moved.) While the camera stands still (within STILL_M, global metres, height
    // too: every ray starts from the camera's height) the grid rays until it has swept every cell once since it stopped, then
    // rests REST_SECS (no rays at all, the camera's cell included), then sweeps again. The sweep is counted in round-robin rays
    // only: the camera's own cell ray and the rays to unanswered (UNKNOWN) cells do not count, so `cells` round-robin rays have
    // visited every cell. Unanswered cells are rayed before any round-robin ray of the same frame, so none is left when a rest
    // begins; new ones appear only from a slide (the camera moved, which ends the stillness) or configure()/clear() (which
    // reset it). A grid with no round-robin (rays == 0: the one-cell indoors grid) rays only the camera's cell, so that one ray
    // is its whole sweep. When update() has not run for longer than REST_SECS (the weather was dry and now rains, a teleport,
    // a grid that was not needed) the answers may be stale, so the stillness starts again and the grid sweeps at once.
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (now - mLastUpdate > REST_SECS)
    {
        mStillValid = false;
    }
    mLastUpdate = now;
    const S32 cells = mN * mN;
    const S32 sweep_rays = rays > 0 ? cells : 1;
    if (!mStillValid || (cam_g - mStillAt).lengthSquared() > (F64)(STILL_M * STILL_M))
    {
        mStillAt = cam_g;
        mStillValid = true;
        mStillRays = 0;
        mRestUntil = 0.0;
    }
    else if (mStillRays >= sweep_rays)
    {
        if (mRestUntil <= 0.0)
        {
            mRestUntil = now + REST_SECS;
        }
        if (now < mRestUntil)
        {
            return;   // the answers stand: nothing has moved since every cell was last rayed
        }
        mStillRays = 0;
        mRestUntil = 0.0;
    }
    if (mCameraCell >= 0)
    {
        rayCell(mCameraCell, cam.mV[VZ]);
        if (rays <= 0) ++mStillRays;   // the one-cell grid's whole sweep (see above)
    }
    // Unanswered cells nearest the camera first (a slide just exposed a strip of them),
    // then the oldest answers round-robin.
    S32 r = 0;
    for (S32 idx = 0; idx < cells && r < rays; ++idx)
    {
        const S32 k = mRadialOrder[idx];
        if (mLand[k] >= UNKNOWN) { rayCell(k, cam.mV[VZ]); ++r; }
    }
    for (; r < rays; ++r)
    {
        const S32 k = mNext;
        mNext = (mNext + 1) % cells;
        rayCell(k, cam.mV[VZ]);
        ++mStillRays;
    }
}

void WolfRoofGrid::sweepUnknown(const LLVector3& cam)
{
    if (mN <= 0 || !gAgent.getRegion()) return;
    update(cam, 0);
    const S32 cells = mN * mN;
    for (S32 k = 0; k < cells; ++k)
    {
        if (mLand[k] >= UNKNOWN)
        {
            rayCell(k, cam.mV[VZ]);
        }
    }
}

void WolfRoofGrid::rayCell(S32 k, F32 camera_z)
{
    const LLVector3& o = mOriginAgent;
    const S32 cx = k % mN, cy = k / mN;
    const F32 wx = o.mV[VX] + ((F32)cx + 0.5f) * mCell;
    const F32 wy = o.mV[VY] + ((F32)cy + 0.5f) * mCell;
    const LLVector3 probe(wx, wy, camera_z);
    const F32 raw_ground = LLWorld::getInstance()->resolveLandHeightAgent(probe);
    LLVector4a start, end, hit;
    // <WolfViewer 2026-09-20> The ray starts ROOF_PROBE_ABOVE_M above the camera: a mesh hall or
    // a sculpted tower roof higher than the weather box was never on a shorter ray (Paul: "snow is
    // falling inside buildings and rain if they have mesh or sculpty rooves"). pick_transparent
    // true: a transparent prim is most often a window, and rain must not fall THROUGH a roof that
    // carries alpha. pick_unselectable true: builds are often locked / no-select. sWolfRoofProbe:
    // "Ignore" prims and roofs the camera did not draw this frame count too (llvovolume.cpp,
    // llspatialpartition.cpp LLOctreeIntersect::check).
    // Extend downward to raw_ground - 4 m so elevated/zoomed-out cameras always catch roofs below them.
    const F32 probe_bottom_z = llmin(camera_z - 100.f, raw_ground - 4.f);
    const LLVector3 s3(wx, wy, camera_z + ROOF_PROBE_ABOVE_M), e3(wx, wy, probe_bottom_z);
    start.load3(s3.mV);
    end.load3(e3.mV);
    LLVOVolume::sWolfRoofProbe = true;
    LLVOVolume::sWolfRoofProbeStaticOnly = mIgnoreActiveObjects;
    const bool roof_hit = gPipeline.lineSegmentIntersectInWorld(start, end, true, false, true, false, NULL, NULL, NULL, &hit, NULL, NULL, NULL);
    LLVOVolume::sWolfRoofProbeStaticOnly = false;
    LLVOVolume::sWolfRoofProbe = false;
    const F32 hz = roof_hit ? hit.getF32ptr()[2] : NOTHING;

    F32 tun_bot = 0.f, tun_top = 0.f;
    bool has_tunnel = false;
    if (LLViewerRegion* rgn = gAgent.getRegion())
    {
        const LLVector3 reg = rgn->getPosRegionFromAgent(probe);
        if (WolfTunnels::boundsAt(reg.mV[VX], reg.mV[VY], tun_bot, tun_top, 0.5f * mCell))
        {
            const F32 oz = rgn->getOriginAgent().mV[VZ];
            tun_bot += oz;
            tun_top += oz;
            has_tunnel = true;
        }
    }

    F32 ground = raw_ground;
    F32 land = (roof_hit && hz > raw_ground) ? hz : raw_ground;
    F32 sub_roof = NOTHING;
    if (has_tunnel)
    {
        if (tun_top >= raw_ground - 0.35f && tun_bot < raw_ground)
        {
            ground = tun_bot;
            land = (roof_hit && hz > tun_bot + WolfWeather::SHELTER_HEADROOM_M) ? hz : tun_bot;
        }
        else if (tun_top < raw_ground - 0.35f)
        {
            // Keep intact hillside terrain open to weather while sheltering underground tunnel/cavern interiors
            sub_roof = llmin(raw_ground, tun_top + 1.4f);
        }
    }
    else if (roof_hit && hz < raw_ground - WolfWeather::SHELTER_HEADROOM_M)
    {
        sub_roof = llmin(raw_ground, hz + 1.4f);
    }

    mLand[k] = land;
    mGround[k] = ground;
    mSubRoof[k] = sub_roof;
    ++mRevision;
}

// ── the falling weather ──────────────────────────────────────────────────────────────────

F32 WolfWeatherPartSource::pathLife(const LLVector3& pos, const LLVector3& vel, F32 max_age) const
{
    if (max_age <= 0.f || !mRoofs.ready()) return 0.f;
    // Steps no longer than half a cell sideways, so the path cannot hop a wall-sized cell; at
    // least 8 so a near-vertical fall is still checked against its own column on the way down.
    const F32 h_speed = sqrtf(vel.mV[VX] * vel.mV[VX] + vel.mV[VY] * vel.mV[VY]);
    F32 dt = max_age / 8.f;
    if (h_speed > 0.f) dt = llmin(dt, 0.5f * mRoofs.cell() / h_speed);
    dt = llmax(dt, 0.005f);
    F32 prev_t = 0.f, prev_gap = 0.f;
    for (S32 i = 0; i <= 2048; ++i)
    {
        const F32 t = llmin((F32)i * dt, max_age);
        const LLVector3 p = pos + vel * t;
        F32 land = mRoofs.landingAt(p.mV[VX], p.mV[VY]);
        // Unknown ground, or out of the box: the drop ends here (at birth: not born at all).
        if (land >= WolfRoofGrid::UNKNOWN) return t;
        // [t613 2026-11-07] the water surface is a floor too: no drop goes on down through the sea (update(): mWaterFloor)
        land = llmax(land, mWaterFloor);
        const F32 gap = p.mV[VZ] - land;
        if (gap <= 0.f)
        {
            if (i == 0) return 0.f;
            // Between the last step above it and this one, where the fall met it.
            return prev_t + (t - prev_t) * (prev_gap / llmax(prev_gap - gap, 1.e-4f));
        }
        prev_t = t; prev_gap = gap;
        if (t >= max_age) break;
    }
    return max_age;
}

// [LIGHTNING 2026-09-13] The camera's cell is re-rayed every frame (WolfRoofGrid::update), so this
// is at most one frame stale. A landing height ABOVE the camera can only be a roof (or a bridge, a
// deck) over it.
bool WolfWeatherPartSource::cameraUnderRoof() const
{
    const S32 k = mRoofs.cameraCell();
    if (k < 0) return false;
    const LLVector3 cam = LLViewerCamera::getInstance()->getOrigin();
    const F32 land = mRoofs.landing(k);
    return land < WolfRoofGrid::UNKNOWN && land > cam.mV[VZ];
}

/**
 * [WEATHER 2026-09-12] The wind the weather leans on, in metres/second, from the profile's
 * movement speed (hundredths). The direction turns slowly — about a full turn every two
 * minutes — so rain does not fall in one fixed diagonal for the whole session.
 * Source: wolfstorm environment_manager.js _weatherWind().
 */
LLVector3 WolfWeatherPartSource::wind() const
{
    const F32 mps = (F32)mProfile.mMoveSpeed / 100.f;
    const F32 a = mAge * 0.05f;
    return LLVector3(cosf(a) * mps, sinf(a) * mps, 0.f);
}

F32 WolfWeatherPartSource::prepareStateForCamera(const LLVector3& cam, F32& out_rate, F32& out_half_xy, F32& out_bottom_m, F32& out_top_m)
{
    if (!mImagep)
    {
        mImagep = LLViewerFetchedTexture::sDefaultParticleImagep;
    }
    out_half_xy  = (mMode == RAIN) ? RAIN_BOX_XY_M : (mMode == DUST ? DUST_BOX_XY_M : SNOW_BOX_XY_M);
    out_bottom_m = (mMode == RAIN) ? RAIN_BOTTOM_M : (mMode == DUST ? DUST_BOTTOM_M : SNOW_BOTTOM_M);
    out_top_m    = (mMode == RAIN) ? RAIN_TOP_M    : (mMode == DUST ? DUST_TOP_M    : SNOW_TOP_M);
    mPosAgent = cam;
    // <WolfViewer 2026-10-02/> the world-anchored roof grid over this mode's box (see WolfRoofGrid)
    mRoofs.configure(LANDING_N, out_half_xy);
    // [t613 2026-11-07] Jimmy: "when precipitation goes on in a SIM, one can't see it when underwater". The surface for this
    // frame's drops (pathLife), and none at all while the camera is under the water - the rule the underwater fog uses
    // (LLViewerCamera::cameraUnderWater). Drops already falling above the surface keep falling to it.
    F32 water = -1.e9f;
    mWaterFloor = LLViewerCamera::getInstance()->underwaterLevel(water) ? water : -1.e9f;
    mSnowLineAgentZ = (mMode == RAIN) ? effectiveSnowLineAgentZ() : 0.f;
    if ((mMode == SNOW || mSnowLineAgentZ > 0.f) && mSnowImagep.isNull())
    {
        mSnowImagep = buildSnowflakeAtlasTexture();
    }
    if (mMode == DUST && mDustImagep.isNull())
    {
        mDustImagep = buildDustAtlasTexture();
    }
    const F32 base_rate = (mMode == RAIN) ? RAIN_RATE_BY_LEVEL[mLevel]
                        : (mMode == DUST) ? DUST_RATE_BY_LEVEL[mLevel]
                                          : SNOW_RATE_BY_LEVEL[mLevel];
    // [HURRICANE 2026-10-30] x the frame budget (wolfframegovernor.h): fewer drops on slow frames, scaled by 1/sqrt(g).
    const F32 g = WolfFrameGovernor::budget();
    mBudgetSize = 1.f / sqrtf(llmax(g, WolfFrameGovernor::MIN_BUDGET));
    out_rate = base_rate * ((F32)mProfile.mDensity / 100.f) * g;
    return g;
}

void WolfWeatherPartSource::prewarmForCamera(const LLVector3& cam, bool force_full)
{
    if (mMode == NONE || !gAgent.getRegion()) return;
    if (LLViewerCamera::getInstance()->cameraUnderWater()) return;
    const F32 cap = WolfStarfold::instance().cloudCapAboveSea();
    if (cap >= 0.f && WolfStarfold::cameraAboveSea() >= cap) return;

    F32 rate = 0.f, half_xy = 0.f, bottom_m = 0.f, top_m = 0.f;
    prepareStateForCamera(cam, rate, half_xy, bottom_m, top_m);
    mRoofs.sweepUnknown(cam);

    const S32 live_n = LLViewerPartSim::getInstance()->countSourcePartsInBox(this, cam, half_xy, bottom_m - 22.f, top_m + 4.f);
    const F32 span_s = (mMode == RAIN) ? 1.4f : (mMode == DUST ? 3.2f : 6.5f);
    const S32 target_n = llclamp((S32)(rate * span_s), 0, 2400);
    const S32 min_have = force_full ? (S32)(target_n * 0.75f) : (S32)(target_n * 0.35f);
    if (live_n >= min_have) return;

    const S32 to_spawn = target_n - live_n;
    for (S32 i = 0; i < to_spawn; ++i)
    {
        if (!LLViewerPartSim::getInstance()->shouldAddPart()) break;
        emit(cam, true);
    }
    mLastEmitCam = cam;
    mHasEmitCam = true;
}

void WolfWeatherPartSource::update(const F32 dt)
{
    if (mMode == NONE) return;
    mAge += dt;
    const LLVector3 cam = LLViewerCamera::getInstance()->getOrigin();
    F32 rate = 0.f, half_xy = 0.f, bottom_m = 0.f, top_m = 0.f;
    prepareStateForCamera(cam, rate, half_xy, bottom_m, top_m);
    mRoofs.update(cam, LANDING_RAYS_PER_FRAME);
    if (LLViewerCamera::getInstance()->cameraUnderWater())
    {
        mCarry = 0.f;
        return;
    }
    // [STARFOLD 2026-11-25] no rain or snow up in space: the drops come from the clouds, and no cloud reaches a Starfold line
    // (every layer's top held at Ls - 200, WolfStarfold::cloudCapAboveSea).
    const F32 cap = WolfStarfold::instance().cloudCapAboveSea();
    if (cap >= 0.f && WolfStarfold::cameraAboveSea() >= cap)
    {
        mCarry = 0.f;
        return;
    }
    // Immediately fill open air around the camera after Alt-zoom/flycam jumps instead of waiting 5-10 s.
    if (!mHasEmitCam || (cam - mLastEmitCam).lengthSquared() > 16.f * 16.f)
    {
        prewarmForCamera(cam, false);
    }
    mLastEmitCam = cam;
    mHasEmitCam = true;

    mCarry += rate * llclamp(dt, 0.f, 0.1f);
    S32 n = (S32)mCarry;
    mCarry -= (F32)n;
    // The clamped profile and time step bound work to at most 8960 attempts a frame (blizzard
    // 2240/s x density 4000 % x dt 0.1 s).
    for (S32 i = 0; i < n; ++i)
    {
        if (!LLViewerPartSim::getInstance()->shouldAddPart()) break;
        emit(cam, false);
    }
}

void WolfWeatherPartSource::emit(const LLVector3& cam, bool prewarm)
{
    const F32 size_k = (F32)mProfile.mSize / 100.f * mBudgetSize;   // [HURRICANE 2026-10-30/] x the frame budget's size (update())
    const F32 vel_k = (F32)mProfile.mVelocity / 100.f;
    // The profile's colour: the kind's neutral colour moved towards the chosen tint, scaled by
    // brightness. WolfWeatherProfile::drawColor is the one place that arithmetic lives, so the
    // tab's swatch and the falling rain cannot drift apart.
    const LLColor4 draw = mProfile.drawColor();
    const LLVector3 w = wind();

    auto apply_prewarm_state = [](LLViewerPart* p)
    {
        if (!p || p->mMaxAge <= 0.05f) return;
        const F32 elapsed = ll_frand(p->mMaxAge * 0.92f);
        const F32 frac = elapsed / p->mMaxAge;
        p->mPosAgent += p->mVelocity * elapsed;
        p->mLastUpdateTime = elapsed;
        p->mSpinAngle += p->mSpinRate * elapsed;
        if (p->mFlags & LLViewerPart::LL_PART_INTERP_COLOR_MASK)
        {
            p->mColor.setVec(p->mStartColor);
            p->mColor *= 1.f - frac;
            p->mColor %= 1.f - frac;
            p->mColor += frac % (frac * p->mEndColor);
        }
        if (p->mFlags & LLViewerPart::LL_PART_INTERP_SCALE_MASK)
        {
            p->mScale.setVec(p->mStartScale);
            p->mScale *= 1.f - frac;
            p->mScale += frac * p->mEndScale;
        }
    };

    if (mMode == DUST)
    {
        LLVector3 wdir = w;
        const F32 wlen = wdir.length();
        if (wlen > 0.01f)
        {
            wdir *= (1.f / wlen);
        }
        else
        {
            wdir.set(1.f, 0.f, 0.f);
        }
        const F32 hspeed = llmax(wlen, DUST_WIND_BY_LEVEL[mLevel] * vel_k * 0.7f) * (0.75f + ll_frand(0.55f));
        const F32 lateral = ll_frand(2.2f) - 1.1f;
        const LLVector3 perp(-wdir.mV[VY], wdir.mV[VX], 0.f);

        F32 sx, sy;
        if (!prewarm && ll_frand(1.f) < 0.75f)
        {
            const F32 edge = -DUST_BOX_XY_M + ll_frand(5.f);
            const F32 along = ll_frand(2.f * DUST_BOX_XY_M) - DUST_BOX_XY_M;
            if (fabsf(wdir.mV[VX]) >= fabsf(wdir.mV[VY]))
            {
                sx = (wdir.mV[VX] >= 0.f) ? edge : -edge;
                sy = along;
            }
            else
            {
                sx = along;
                sy = (wdir.mV[VY] >= 0.f) ? edge : -edge;
            }
        }
        else
        {
            sx = ll_frand(2.f * DUST_BOX_XY_M) - DUST_BOX_XY_M;
            sy = ll_frand(2.f * DUST_BOX_XY_M) - DUST_BOX_XY_M;
        }
        const F32 col_land = mRoofs.landingAt(cam.mV[VX] + sx, cam.mV[VY] + sy);
        if (col_land >= WolfRoofGrid::UNKNOWN) return;
        const F32 floor_z = llmax(col_land, mWaterFloor);
        const F32 bot_rel = llmax(DUST_BOTTOM_M, (floor_z - cam.mV[VZ]) + 0.35f);
        if (bot_rel >= DUST_TOP_M - 0.25f) return;
        const F32 sz = bot_rel + ll_frand(DUST_TOP_M - bot_rel);
        const LLVector3 spawn_pos = cam + LLVector3(sx, sy, sz);
        const LLVector3 vel = wdir * hspeed + perp * lateral + LLVector3(0.f, 0.f, -(0.30f + ll_frand(0.65f)) * vel_k);

        // Strictly roof-sheltered: terminate before any particle can cross into a roofed building.
        const F32 life = pathLife(spawn_pos, vel, DUST_AGE_S);
        if (life <= 0.f) return;

        LLViewerPart* part = new LLViewerPart();
        part->init(this, mImagep, NULL);
        part->mBlendFuncDest = LLRender::BF_ONE_MINUS_SOURCE_ALPHA;
        part->mBlendFuncSource = LLRender::BF_SOURCE_ALPHA;
        part->mStartGlow = 0.f;
        part->mEndGlow = 0.f;
        part->mGlow = LLColor4U(0, 0, 0, 0);
        part->mLastUpdateTime = 0.f;
        if (mDustImagep.isNull())
        {
            mDustImagep = buildDustAtlasTexture();
        }
        if (mDustImagep.notNull())
        {
            part->mImagep = mDustImagep;
        }
        part->mAtlasCols = 4;
        part->mAtlasRows = 2;
        part->mAtlasCell = (U8)ll_rand(8);
        part->mSpinAngle = ll_frand(F_TWO_PI);
        part->mSpinRate = ll_frand(1.8f) - 0.9f;
        part->mPosAgent = spawn_pos;
        part->mVelocity = vel;
        part->mAccel = LLVector3::zero;
        part->mMaxAge = life;
        const F32 puff0 = 0.24f * size_k * (0.75f + ll_frand(0.55f));
        const F32 puff1 = 0.42f * size_k * (0.75f + ll_frand(0.55f));
        part->mStartScale.set(puff0, puff0);
        part->mEndScale.set(puff1, puff1);
        part->mScale = part->mStartScale;
        part->mStartColor = LLColor4(llmin(draw.mV[VRED], 1.f), llmin(draw.mV[VGREEN], 1.f), llmin(draw.mV[VBLUE], 1.f), 0.38f);
        part->mEndColor = LLColor4(llmin(draw.mV[VRED], 1.f), llmin(draw.mV[VGREEN], 1.f), llmin(draw.mV[VBLUE], 1.f), 0.0f);
        part->mColor = part->mStartColor;
        part->mFlags = LLViewerPart::LL_PART_INTERP_COLOR_MASK | LLViewerPart::LL_PART_INTERP_SCALE_MASK;
        part->mParameter = 0.f;
        if (prewarm) apply_prewarm_state(part);
        LLViewerPartSim::getInstance()->addPart(part);
        return;
    }

    bool emit_rain = (mMode == RAIN);
    const F32 box_xy = emit_rain ? RAIN_BOX_XY_M : SNOW_BOX_XY_M;
    const F32 dx = ll_frand(2.f * box_xy) - box_xy;
    const F32 dy = ll_frand(2.f * box_xy) - box_xy;
    const F32 col_land = mRoofs.landingAt(cam.mV[VX] + dx, cam.mV[VY] + dy);
    if (col_land >= WolfRoofGrid::UNKNOWN) return;
    if (emit_rain && mSnowLineAgentZ > 0.f)
    {
        const F32 sample_z = llmax(cam.mV[VZ], col_land);
        const F32 thresh = mSnowLineAgentZ - 5.f + ll_frand(10.f);
        if (sample_z >= thresh)
        {
            emit_rain = false;
        }
    }
    const F32 floor_z = llmax(col_land, mWaterFloor);
    const F32 surf_rel = floor_z - cam.mV[VZ];
    const F32 mode_bot = emit_rain ? RAIN_BOTTOM_M : SNOW_BOTTOM_M;
    const F32 mode_top = emit_rain ? RAIN_TOP_M : SNOW_TOP_M;
    const F32 clearance = emit_rain ? 2.0f : 1.5f;
    const F32 bot_rel = llmax(mode_bot, surf_rel + clearance);
    if (bot_rel >= mode_top - 0.25f) return;
    const F32 sz = bot_rel + ll_frand(mode_top - bot_rel);
    const LLVector3 spawn_pos = cam + LLVector3(dx, dy, sz);

    LLVector3 vel;
    F32 max_age = 0.f;
    if (emit_rain)
    {
        const F32 speed = RAIN_SPEED_BY_LEVEL[mLevel] * vel_k * (0.85f + ll_frand(0.3f));
        vel.set(w.mV[VX] + ll_frand(1.6f) - 0.8f,
                w.mV[VY] + ll_frand(1.6f) - 0.8f,
                -speed);
        max_age = RAIN_AGE_S;
    }
    else
    {
        const F32 speed = SNOW_SPEED_BY_LEVEL[mLevel] * vel_k * (0.6f + ll_frand(0.8f));
        vel.set(w.mV[VX] + ll_frand(1.0f) - 0.5f,
                w.mV[VY] + ll_frand(1.0f) - 0.5f,
                -speed);
        max_age = SNOW_AGE_S;
    }
    // THE GOLDEN RULE (Paul: "rain and snow must never go into houses"). Nothing spawns
    // under a roof, and a drop lives exactly until its own path reaches a roof or the
    // ground — never through a wall on the wind (pathLife, 2026-10-02).
    const F32 life = pathLife(spawn_pos, vel, max_age);
    if (life <= 0.f) return;

    LLViewerPart* part = new LLViewerPart();
    part->init(this, mImagep, NULL);
    part->mBlendFuncDest = LLRender::BF_ONE_MINUS_SOURCE_ALPHA;
    part->mBlendFuncSource = LLRender::BF_SOURCE_ALPHA;
    part->mStartGlow = 0.f;
    part->mEndGlow = 0.f;
    part->mGlow = LLColor4U(0, 0, 0, 0);
    part->mLastUpdateTime = 0.f;
    part->mPosAgent = spawn_pos;
    part->mVelocity = vel;
    part->mAccel = LLVector3::zero;
    part->mMaxAge = life;
    if (emit_rain)
    {
        // Thin, light additive streaks that never darken what is behind them.
        part->mBlendFuncDest = LLRender::BF_ONE;
        part->mScale.set(0.07f * (F32)mProfile.mSize / 100.f, 0.8f * size_k);
        part->mStartScale = part->mScale;
        part->mEndScale = part->mScale;
        part->mStartColor = LLColor4(draw.mV[VRED], draw.mV[VGREEN], draw.mV[VBLUE], 0.45f);
        part->mEndColor = LLColor4(draw.mV[VRED], draw.mV[VGREEN], draw.mV[VBLUE], 0.3f);
        part->mColor = part->mStartColor;
        part->mFlags = LLViewerPart::LL_PART_INTERP_COLOR_MASK | LLViewerPart::LL_PART_FOLLOW_VELOCITY_MASK;
    }
    else
    {
        if (mSnowImagep.isNull())
        {
            mSnowImagep = buildSnowflakeAtlasTexture();
        }
        if (mSnowImagep.notNull())
        {
            part->mImagep = mSnowImagep;
        }
        part->mAtlasCols = 4;
        part->mAtlasRows = 2;
        part->mAtlasCell = (U8)ll_rand(8);
        part->mSpinAngle = ll_frand(F_TWO_PI);
        part->mSpinRate = ll_frand(2.2f) - 1.1f;

        const LLColor4 flake_draw = (mMode == RAIN)
            ? (WolfWeatherProfile::neutralColor(WolfWeatherProfile::SNOW) * ((F32)mProfile.mBrightness / 100.f))
            : draw;
        const F32 flake_d = 0.115f * size_k * (0.72f + ll_frand(0.62f));
        part->mScale.set(flake_d, flake_d);
        part->mStartScale = part->mScale;
        part->mEndScale = part->mScale;
        // [t1279 2026-12-09] Blend snow additively so flakes never darken snowbanks behind them.
        part->mBlendFuncDest = LLRender::BF_ONE;
        part->mStartColor = LLColor4(llmin(flake_draw.mV[VRED], 1.f), llmin(flake_draw.mV[VGREEN], 1.f), llmin(flake_draw.mV[VBLUE], 1.f), 0.70f);
        part->mEndColor = LLColor4(llmin(flake_draw.mV[VRED], 1.f), llmin(flake_draw.mV[VGREEN], 1.f), llmin(flake_draw.mV[VBLUE], 1.f), 0.55f);
        part->mColor = part->mStartColor;
        part->mFlags = LLViewerPart::LL_PART_INTERP_COLOR_MASK;
    }
    part->mParameter = 0.f;
    if (prewarm) apply_prewarm_state(part);
    LLViewerPartSim::getInstance()->addPart(part);
}

// ═══════════════════════════════════════════════════════════════════════════════════════
// WolfWeather
// ═══════════════════════════════════════════════════════════════════════════════════════

WolfWeather::WolfWeather() {}
WolfWeather::~WolfWeather()
{
    if (mCoverRegion != 0 && mSeededRegion == mCoverRegion && gDirUtilp)
    {
        saveSurfaceCache(mCoverRegion, mSnowCover, mRainWetness, true);
    }
    if (WolfObjectSweep::instanceExists())
    {
        WolfObjectSweep::instance().cancel(this);   // [FAR DRAW PERF 2026-11-14/]
    }
}

void WolfWeather::toggle(Mode m)
{
    mUser = (mUser == m) ? Mode::NONE : m;
    apply();
}

void WolfWeather::setLevel(Mode m, S32 level)
{
    level = llclamp(level, 1, 4);
    if (m == Mode::RAIN) mUserRainLevel = level;
    else if (m == Mode::DUST) mUserDustLevel = level;
    else if (m == Mode::SNOW) mUserSnowLevel = level;
    mUser = m;
    apply();
}

// <WolfViewer 2026-09-18> Source: wolfweather.js setUserFog - World > Weather > Fog, the
// resident's own fog (0..100); like the rain and snow choice it applies only when nothing else
// is deciding the weather.
void WolfWeather::setUserFog(S32 percent)
{
    mUserFog = llclamp(percent, WolfWeatherProfile::FOG_MIN, WolfWeatherProfile::FOG_MAX);
    apply();
}

// <WolfViewer 2026-09-18> Source: wolfweather.js setUserAurora.
void WolfWeather::setUserAurora(S32 percent)
{
    mUserAurora = llclamp(percent, WolfWeatherProfile::AURORA_MIN, WolfWeatherProfile::AURORA_MAX);
    apply();
}

// <WolfViewer 2026-10-12> [WOLF AURORA] the aurora's gate - the night (the sun from 1 to 4 degrees below
// the horizon) times what the fog lets through, 0 when there is no aurora - is now WolfAurora's, which
// works out the whole aurora once a frame (wolfaurora.cpp; Source: wolf_aurora.js state()). The old
// fade (sun from +0.05 to -0.12 in sine) and (1 - fog)^2 live on there, the fog unchanged.
F32 WolfWeather::auroraAmount()
{
    return WolfAurora::gate();
}

S32 WolfWeather::auroraColorMode()
{
    if (!instanceExists()) return 0;
    return WolfWeatherProfile::auroraColorMode(instance().mActive.mAuroraColor);
}

// Source: render_manager.js _applyWeatherFog - the fog in the air right now as an extinction
// coefficient, 1/metre, 0 for none. exp(-sigma * visibility) = 0.05, so sigma = ln(20) /
// visibility. Read every frame by LLSettingsVOSky::applyToUniforms; mActive is already the
// outcome of the whole precedence rule AND the Weather switch (off -> a default profile, fog 0),
// so every way the weather ends is also how the fog ends.
F32 WolfWeather::fogExtinction()
{
    if (!instanceExists()) return 0.f;
    const S32 fog = instance().mActive.mFog;
    // <WolfViewer 2026-10-04/> under a roof the fog fades out (updateIndoors).
    return fog > 0 ? 2.9957f / WolfWeatherProfile::fogVisibility(fog) * (1.f - instance().mIndoors) : 0.f;
}

void WolfWeather::clear()
{
    mUser = Mode::NONE;
    mUserAurora = 0;
    mUserFog = 0;   // Source: menu_handler.js clearWeather - "Clear Weather" clears the air as well as the sky
    apply();
}

/**
 * THE ONE PLACE THAT DECIDES WHAT THE SKY DOES. [WEATHER 2026-09-12]
 *
 * Most specific first:
 *   0. an unsaved edit in About Land > Weather (setPreview) — not weather, the EDITOR showing
 *      its own author what they are about to save, and seen by nobody else
 *   1. a parcel prim's description (wolfrain / wolfsnow) — a script beats everything real
 *   2. the REGION setting from About Land > Weather (wolfregionweather.cpp)
 *   3. the resident's own Weather menu choice
 *
 * A region row of kind "clear" is a deliberate "no weather here" and outranks the menu; a
 * region with NO ROW at all has no opinion and the menu still applies. Those are different
 * things, and conflating them would make "turn the rain off for everyone" impossible.
 *
 * THE REGION'S LOOK is the house style even when the region is not forcing the weather:
 * brightness, colour, movement speed, density/velocity/size and the sound layers are the estate
 * owner's art direction for this place, and a resident who turns their own rain on in it should
 * get that rain. Only WHETHER it rains and HOW HARD come from the precedence above.
 *
 * One particle source for the session, made when first needed; setDead() when nothing falls so
 * the simulation drops it, and a fresh one when the weather comes back.
 */
// static
bool WolfWeather::enabled()
{
    if (LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        return false;
    }
    static LLCachedControl<bool> on(gSavedSettings, "WolfWeatherEnabled", true);
    return on;
}

void WolfWeather::toggleEnabled()
{
    gSavedSettings.setBOOL("WolfWeatherEnabled", !enabled());
    apply();
}

void WolfWeather::apply()
{
    // <WolfViewer 2026-10-04> Recorded before any early return, so idle() does not re-apply
    // every frame while the switch is off and the resident is not using the shared environment.
    mSharedEnv = usingSharedEnvironment();
    mStormRainKey = stormRainKey();   // [HURRICANE 2026-10-29/] what this apply() saw (idle() compares), switch on or off
    // THE SWITCH FIRST. Off is off: no region weather, no parcel weather, no menu choice, and
    // no preview — see WolfWeather::enabled().
    if (!enabled())
    {
        mActive = WolfWeatherProfile();
        mActiveSource = "off";
        if (mSource.notNull())
        {
            mSource->setMode(WolfWeatherPartSource::NONE);
            mSource->setDead();
            mSource = nullptr;
        }
        WolfWeatherSound::instance().apply(mActive);
        return;
    }

    WolfRegionWeather& rw = WolfRegionWeather::instance();
    const bool on_grid = rw.onGrid();
    WolfWeatherProfile prof = on_grid ? rw.stored() : WolfWeatherProfile();

    const WolfWeatherProfile* preview = mPreviews.active();
    WolfWeatherProfile parcel;
    WolfWeatherProfile region;
    const bool parcel_forces = rw.parcelForcedProfile(parcel);
    const bool personal = menuChoice() || !mSharedEnv;   // <WolfViewer 2026-10-04/>
    const WolfWeatherSource selected = wolfWeatherSource(preview != nullptr, mForcedFound,
                                                         parcel_forces, rw.forcedProfile(region),
                                                         personal);
    if (selected == WolfWeatherSource::PREVIEW)
    {
        prof = *preview;
        mActiveSource = "preview";
    }
    else
    {
        if (selected == WolfWeatherSource::PRIM)
        {
            // A parcel prim's description carries the WHOLE profile, so its look and sound come
            // with it rather than being taken from the region underneath.
            prof = mForcedProfile;
            mActiveSource = "parcel";
        }
        else if (selected == WolfWeatherSource::PARCEL)
        {
            // Source: php/weather.php parcel_payload(): `applies` already combines the estate
            // switch, row existence and enabled. Explicit clear is still a forcing profile.
            prof = parcel;
            mActiveSource = "parcel";
        }
        else if (selected == WolfWeatherSource::REGION)
        {
            prof.mKind  = region.mKind;
            prof.mLevel = region.mLevel;
            prof.mAurora = region.mAurora;   // Source: wolfweather.js _applyPrecedence
            prof.mFog   = region.mFog;   // Source: wolfweather.js _applyPrecedence - the region decides, so its fog
            mActiveSource = "region";
        }
        else
        {
            prof.mKind  = (mUser == Mode::RAIN) ? WolfWeatherProfile::RAIN
                        : (mUser == Mode::SNOW) ? WolfWeatherProfile::SNOW
                        : (mUser == Mode::DUST) ? WolfWeatherProfile::DUST
                                                : WolfWeatherProfile::CLEAR;
            prof.mLevel = (mUser == Mode::RAIN) ? mUserRainLevel
                        : (mUser == Mode::DUST) ? mUserDustLevel
                                                : mUserSnowLevel;
            // Source: wolfweather.js _applyPrecedence - the menu decides, so the MENU's fog.
            // Never the stored region row's: `prof` began as rw.stored(), the region's LOOK,
            // which is used even when that row is switched off, and its fog would seep into a
            // resident's own rain.
            prof.mFog   = mUserFog;
            prof.mAurora = mUserAurora;   // same rule as the fog
            mActiveSource = "menu";
        }
        // [HURRICANE 2026-10-29] ticket #367. The storm is the REGION's weather, so it rains where the region's weather
        // does: the region's own setting, or the land's "no opinion" (the menu with nothing chosen). The precedence above
        // is untouched - a preview, a parcel prim's keyword, the parcel's own setting and a resident's personal choice (their
        // menu weather, or their own sky) all still win, and the Weather switch (enabled() above) still turns it all off.
        // Source: region-terrain-work/hurricane-2026-10-29/README.md "Rain at a point": "viewers: where w = C env(r) >= 0.5
        // the storm's level replaces the region's; below that the larger of the two" (level 0 = none: the eye is dry).
        S32 storm_level = 0;
        bool storm_replaces = false;
        if ((selected == WolfWeatherSource::REGION || (selected == WolfWeatherSource::MENU && !personal))
            && stormRainAtCamera(storm_level, storm_replaces))
        {
            const S32 land_level = (prof.mKind == WolfWeatherProfile::CLEAR) ? 0 : prof.mLevel;
            if (storm_replaces || storm_level > land_level)
            {
                // the storm's rain; a storm level of 0 where it replaces the region's leaves nothing falling
                prof.mKind = storm_level > 0 ? WolfWeatherProfile::RAIN : WolfWeatherProfile::CLEAR;
                if (storm_level > 0) prof.mLevel = storm_level;
                mActiveSource = "hurricane";
            }
        }
        prof.mEnabled = true;
        // Source: parcel-weather-work/plan.md whole-profile precedence. Prim and parcel profiles
        // carry their own art direction. Only region/menu fallback borrows region art direction,
        // so only those sources normalize a tint chosen for another precipitation kind.
        if (wolfWeatherUsesRegionArtDirection(selected)
            && (!on_grid || rw.stored().mKind != prof.mKind))
        {
            prof.mTint = WolfWeatherProfile::neutralColor(prof.mKind);
        }
    }
    prof.clampAll();
    mActive = prof;

    const Mode want = modeOf(prof.mKind);
    if (want == Mode::NONE)
    {
        if (mSource.notNull())
        {
            mSource->setMode(WolfWeatherPartSource::NONE);
            mSource->setDead();
            mSource = nullptr;
        }
        WolfWeatherSound::instance().apply(prof);
        return;
    }
    if (mSource.isNull() || mSource->isDead())
    {
        mSource = new WolfWeatherPartSource();
        LLViewerPartSim::getInstance()->addPartSource(mSource);
    }
    mSource->setMode(want);
    mSource->setLevel(prof.mLevel);
    mSource->setProfile(prof);
    WolfWeatherSound::instance().apply(prof);
}

// static  [HURRICANE 2026-10-29] Source: region-terrain-work/hurricane-2026-10-29/README.md "Rain at a point" (viewers: at the
// camera). The storm's positions are region metres of the agent's region (WolfRegionWeather::hurricane); its clock is the
// wall clock in unix seconds UTC (LLDate::now, as WolfRegionWeather::autoEnvSkyTime reads it, without that sky's preview or
// grid-time shift: the storm's start is a UTC instant).
bool WolfWeather::stormRainAtCamera(S32& level, bool& replaces)
{
    level = 0;
    replaces = false;
    if (!WolfRegionWeather::instanceExists()) return false;
    const WolfHurricane* hu = WolfRegionWeather::instance().hurricane();
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!hu || !rgn) return false;
    const F64 now = LLDate::now().secondsSinceEpoch();
    const WolfHurricane::Time T = hu->timeAt(now);
    if (!T.active()) return false;
    F64 cx = 0.0, cy = 0.0;
    hu->centre(now, cx, cy);
    // Source: llviewerregion.h:340 getPosRegionFromAgent - the camera in this region's metres (outside 0..size when it looks
    // in from a neighbour, which the model's plane takes as it is)
    const LLVector3 cam = rgn->getPosRegionFromAgent(LLViewerCamera::getInstance()->getOrigin());
    const WolfHurricane::Point p = hu->geometry((F64)cam.mV[VX], (F64)cam.mV[VY], cx, cy, T);
    level = WolfHurricane::rainLevel(hu->rainQ(p, T));
    replaces = WolfHurricane::share(p, T) >= 0.5;
    return true;
}

// static
S32 WolfWeather::stormRainKey()
{
    S32 level = 0;
    bool replaces = false;
    if (!stormRainAtCamera(level, replaces)) return -1;
    return level * 2 + (replaces ? 1 : 0);
}

std::string WolfWeather::overriddenBy() const
{
    if (mForcedFound) return "parcel";
    WolfWeatherProfile ignored;
    if (WolfRegionWeather::instance().parcelForcedProfile(ignored)) return "parcel";
    if (WolfRegionWeather::instance().forcedProfile(ignored)) return "region";
    return std::string();
}

void WolfWeather::onRegionWeatherChanged()
{
    apply();
}

WolfWeather::preview_owner_t WolfWeather::acquirePreviewOwner()
{
    return ++mNextPreviewOwner;
}

void WolfWeather::setPreview(preview_owner_t owner, const WolfWeatherProfile* p)
{
    // Source: parcel-weather-work/plan.md: simultaneous Region and About Land editors own
    // independent previews; closing one must leave the other's active preview intact.
    if (p) mPreviews.set(owner, *p);
    else   mPreviews.clear(owner);
    apply();
}

void WolfWeather::idle()
{
    WolfFrameGovernor::update();   // [HURRICANE 2026-10-30/] once a frame: the measured frame time and the budget
    if (LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        WolfObjectSweep::instance().cancel(this);
        mIndoors = 0.f;
        mSnowCover = 0.f;
        mRainWetness = 0.f;
        mAvatarSnow = 0.f;
        if (mSource.notNull() || mActiveSource != "off")
        {
            apply();
        }
        return;
    }
    const F64 now = LLFrameTimer::getElapsedSeconds();
    // [FAR DRAW PERF 2026-11-14] the parcel sweep is a shared object pass now (wolfobjectsweep.h): asked for when the interval
    // has run and the last one has finished; endPass() does what the old sweep() did after its loop and counts it
    if (now >= mNextSweep && !WolfObjectSweep::instance().busy(this))
    {
        mNextSweep = now + SWEEP_INTERVAL_SECS;
        if (!gAgent.getRegion())
        {
            ++mSweepCount;   // the old sweep() returned at once without a region, and was still counted
        }
        else if (mSpoiledRun >= 2)
        {
            // [review 2] twice spoiled by a parcel or region change: the old one-frame sweep now (one frame cannot change
            // the parcel, so this one is never spoiled)
            WolfObjectSweep::instance().walkNow(this);
        }
        else
        {
            WolfObjectSweep::instance().request(this);
        }
    }
    // [WEATHER 2026-09-12] The region's own answer, and the sound that goes with the sky.
    WolfRegionWeather::instance().idle();
    WolfWeatherSound::instance().idle();
    // [LIGHTNING 2026-09-13] Forks during a thunderstorm; the thunder is timed from them.
    WolfLightning::instance().idle();
    updateSnowCover(now);   // <WolfViewer 2026-09-18/> what the snow leaves on the ground
    updateIndoors(now);     // <WolfViewer 2026-10-04/> no fog, and a little light, inside buildings
    // <WolfViewer 2026-10-04> EEP switched off or back on: the land's weather leaves or returns.
    if (usingSharedEnvironment() != mSharedEnv) apply();
    // [HURRICANE 2026-10-29] the storm's rain at the camera moves with the storm's clock and the camera; apply() again only
    // when its level, or whether it replaces the region's, changed (stormRainKey: a handful of exp / log, no allocation)
    else if (stormRainKey() != mStormRainKey) apply();
}

void WolfWeather::prepareForSnapshot()
{
    if (LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        return;
    }
    if (!enabled() || mSource.isNull() || mSource->isDead())
    {
        return;
    }
    mSource->prewarmForCamera(LLViewerCamera::getInstance()->getOrigin(), true);
}

// <WolfViewer 2026-10-04> Is the resident looking at the region's environment? Not when their
// own fixed sky or day cycle is in ENV_LOCAL — the EEP switch off (llviewermenu.cpp wolf_is_eep)
// or a personal environment. Jimmy's Weather's Preview time puts the REGION's own cycle in
// ENV_LOCAL (WolfRegionWeather::setAutoEnvPreview), so that still counts as the region's.
bool WolfWeather::usingSharedEnvironment()
{
    if (!LLEnvironment::instanceExists()) return true;   // LLSimpleton: before startup / after shutdown
    if (WolfRegionWeather::instance().autoEnvPreviewOn()) return true;
    LLEnvironment& env = LLEnvironment::instance();
    return !env.getEnvironmentFixedSky(LLEnvironment::ENV_LOCAL) && !env.getEnvironmentDay(LLEnvironment::ENV_LOCAL);
}

// <WolfViewer 2026-10-04> Is there a roof over the camera? The same test the rain uses
// (WolfWeatherPartSource::cameraUnderRoof): the first thing a ray from above meets in the
// camera's cell is above the camera. One ray a frame. A cell no ray has answered yet counts as
// outdoors; the camera's cell is rayed every frame, so it is answered on the first frame anyway.
void WolfWeather::updateIndoors(F64 now)
{
    if (LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        mIndoors = 0.f;
        return;
    }
    const F32 dt = (mIndoorLast > 0.0) ? (F32)llclamp(now - mIndoorLast, 0.0, 0.5) : 0.f;
    mIndoorLast = now;
    if (!gAgent.getRegion())
    {
        mIndoors = 0.f;
        return;
    }
    mIndoorRoof.configure(1, INDOOR_ROOF_HALF_M);
    const LLVector3 cam = LLViewerCamera::getInstance()->getOrigin();
    mIndoorRoof.update(cam, 0);
    const S32 k = mIndoorRoof.cameraCell();
    const F32 land = k >= 0 ? mIndoorRoof.landing(k) : WolfRoofGrid::UNKNOWN;
    const F32 target = (land < WolfRoofGrid::UNKNOWN && land > cam.mV[VZ]) ? 1.f : 0.f;
    const F32 step = dt / INDOOR_FADE_SECS;
    mIndoors = target > mIndoors ? llmin(target, mIndoors + step) : llmax(target, mIndoors - step);
}

F32 WolfWeather::indoors()
{
    return instanceExists() ? instance().mIndoors : 0.f;
}

bool WolfWeather::isAvatarUnderRoof()
{
    if (LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        return false;
    }
    if (!gAgent.getRegion() || !isAgentAvatarValid())
    {
        return false;
    }
    const LLVector3 av = gAgentAvatarp->getPositionAgent();
    const F32 head_z = gAgentAvatarp->mHeadp
                     ? gAgentAvatarp->mHeadp->getWorldPosition().mV[VZ]
                     : (av.mV[VZ] + 0.6f);
    const LLVector3 s3(av.mV[VX], av.mV[VY], head_z + ROOF_PROBE_ABOVE_M);
    const LLVector3 e3(av.mV[VX], av.mV[VY], head_z);
    LLVector4a start, end, hit;
    start.load3(s3.mV);
    end.load3(e3.mV);
    LLVOVolume::sWolfRoofProbe = true;
    const bool roof_hit = gPipeline.lineSegmentIntersectInWorld(start, end, true, false, true, false,
                                                                nullptr, nullptr, nullptr, &hit, nullptr, nullptr, nullptr);
    LLVOVolume::sWolfRoofProbe = false;
    return roof_hit && hit.getF32ptr()[2] > head_z;
}

LLColor3 WolfWeather::indoorAmbient(const LLColor3& ambient)
{
    const F32 in = indoors();
    if (in <= 0.f) return ambient;
    LLColor3 out = ambient;
    for (S32 i = 0; i < 3; ++i)
    {
        if (out.mV[i] < INDOOR_AMBIENT_FLOOR) out.mV[i] += (INDOOR_AMBIENT_FLOOR - out.mV[i]) * in;
    }
    return out;
}

// <WolfViewer 2026-09-18> ─── snow on the ground ─────────────────────────────────────────────
// Source: wolfstorm environment_manager.js SNOW_COVER_SECS / SNOW_MELT_SECS / snowCoverStep.
// <WolfViewer 2026-12-02> #1078 Cold-temp hold when region temperature or feelsLike <= +0.5 C.
F32 WolfWeather::snowCoverStep(F32 cover, bool snowing, S32 level, F32 dt, bool hold_cold, F32 melt_scale)
{
    if (const WolfCoreApi* wc = WolfCoreLoader::api())
    {
        if (wc->struct_size >= offsetof(WolfCoreApi, eval_snow_cover_step) + sizeof(wc->eval_snow_cover_step) &&
            wc->eval_snow_cover_step)
        {
            return wc->eval_snow_cover_step(cover, snowing ? 1u : 0u, level, dt, 0.f, 0u,
                                            hold_cold ? 1u : 0u, llmax(0.f, melt_scale), nullptr);
        }
    }
    // Open-source LGPL fallback when optional WolfCore is absent
    if (snowing) return llmin(1.f, cover + dt / 300.f);
    if (hold_cold) return cover;
    return llmax(0.f, cover - dt / 480.f);
}

// Source: environment_manager.js sheltered - the first thing above the ground is well above it.
bool WolfWeather::sheltered(F32 landing_z, F32 ground_z)
{
    return landing_z > -1e8f && landing_z > ground_z + SHELTER_HEADROOM_M;
}

bool WolfWeather::isSnowOpenAtAgent(const LLVector3& pos_agent) const
{
    if (!mShelterInit || !mShelter.ready() || mShelter.cell() <= 0.f)
    {
        return indoors() < 0.5f;
    }
    const LLVector3 orig = mShelter.originAgent();
    const S32 n = mShelter.size();
    const F32 c = mShelter.cell();
    const S32 cx = (S32)floorf((pos_agent.mV[VX] - orig.mV[VX]) / c);
    const S32 cy = (S32)floorf((pos_agent.mV[VY] - orig.mV[VY]) / c);
    if (cx < 0 || cy < 0 || cx >= n || cy >= n)
    {
        return indoors() < 0.5f;
    }
    const S32 k = cy * n + cx;
    const F32 landing = mShelter.landing(k);
    if (landing >= WolfRoofGrid::UNKNOWN)
    {
        // Unrayed cell right after teleport: do not block outdoor tracks during initial sweep.
        return indoors() < 0.5f;
    }
    const F32 roof_z = sheltered(landing, mShelter.ground(k)) ? landing : mShelter.subRoof(k);
    if (roof_z > -1.e8f && pos_agent.mV[VZ] < roof_z - 1.35f)
    {
        return false;
    }
    return true;
}

void WolfWeather::loadSurfaceCache()
{
    if (mSurfaceCacheLoaded) return;
    mSurfaceCacheLoaded = true;
    if (!gDirUtilp) return;

    const std::string path = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "wolf_surface_weather.xml");
    llifstream file(path.c_str(), std::ios::in | std::ios::binary);
    if (!file.is_open()) return;

    LLSD data;
    if (LLSDParser::PARSE_FAILURE == LLSDSerialize::fromXML(data, file, false) || !data.isMap()) return;

    for (LLSD::map_const_iterator it = data.beginMap(); it != data.endMap(); ++it)
    {
        const U64 handle = std::strtoull(it->first.c_str(), nullptr, 10);
        if (handle == 0 || !it->second.isMap()) continue;
        SavedSurfaceState st;
        st.mSnowCover = llclamp((F32)it->second["snow_cover"].asReal(), 0.f, 1.f);
        st.mRainWetness = llclamp((F32)it->second["rain_wetness"].asReal(), 0.f, 1.f);
        st.mSavedEpoch = it->second["saved_at"].asReal();
        if (std::isfinite(st.mSavedEpoch) && st.mSavedEpoch > 0.0)
        {
            mSavedSurfaces[handle] = st;
        }
    }
}

void WolfWeather::saveSurfaceCache(U64 handle, F32 snow_cover, F32 rain_wetness, bool flush_disk)
{
    loadSurfaceCache();
    if (handle != 0)
    {
        SavedSurfaceState& st = mSavedSurfaces[handle];
        st.mSnowCover = llclamp(snow_cover, 0.f, 1.f);
        st.mRainWetness = llclamp(rain_wetness, 0.f, 1.f);
        st.mSavedEpoch = LLDate::now().secondsSinceEpoch();

        constexpr size_t MAX_SAVED_REGIONS = 32;
        while (mSavedSurfaces.size() > MAX_SAVED_REGIONS)
        {
            auto oldest = mSavedSurfaces.begin();
            for (auto it = mSavedSurfaces.begin(); it != mSavedSurfaces.end(); ++it)
            {
                if (it->second.mSavedEpoch < oldest->second.mSavedEpoch)
                {
                    oldest = it;
                }
            }
            if (oldest->first == handle && mSavedSurfaces.size() > 1)
            {
                // Avoid evicting the handle just saved; pick next oldest if needed
                auto alt = oldest;
                for (auto it = mSavedSurfaces.begin(); it != mSavedSurfaces.end(); ++it)
                {
                    if (it->first != handle && (alt->first == handle || it->second.mSavedEpoch < alt->second.mSavedEpoch))
                    {
                        alt = it;
                    }
                }
                oldest = alt;
            }
            mSavedSurfaces.erase(oldest);
        }
    }

    if (!flush_disk || !gDirUtilp) return;

    LLSD out = LLSD::emptyMap();
    for (const auto& kv : mSavedSurfaces)
    {
        LLSD entry = LLSD::emptyMap();
        entry["snow_cover"] = (F64)kv.second.mSnowCover;
        entry["rain_wetness"] = (F64)kv.second.mRainWetness;
        entry["saved_at"] = kv.second.mSavedEpoch;
        out[llformat("%llu", (unsigned long long)kv.first)] = entry;
    }

    const std::string path = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "wolf_surface_weather.xml");
    const std::string tmp = path + ".tmp";
    {
        llofstream ofs(tmp.c_str(), std::ios::out | std::ios::binary);
        if (!ofs.is_open()) return;
        LLSDSerialize::toPrettyXML(out, ofs);
        if (!ofs.good())
        {
            ofs.close();
            LLFile::remove(tmp, ENOENT);
            return;
        }
    }
    LLFile::remove(path, ENOENT);
    if (LLFile::rename(tmp, path) != 0)
    {
        LLFile::remove(tmp, ENOENT);
        return;
    }

    mLastFlushedSnow = llclamp(snow_cover, 0.f, 1.f);
    mLastFlushedWet = llclamp(rain_wetness, 0.f, 1.f);
    mNextSurfaceFlush = LLFrameTimer::getElapsedSeconds() + 15.0;
}

void WolfWeather::updateSnowCover(F64 now)
{
    loadSurfaceCache();
    const F32 dt = mCoverLast > 0.0 ? (F32)llclamp(now - mCoverLast, 0.0, 0.5) : 0.f;
    mCoverLast = now;
    const bool snowing = mActive.mKind == WolfWeatherProfile::SNOW && mSource.notNull() && !mSource->isDead();
    const bool raining = mActive.mKind == WolfWeatherProfile::RAIN && mSource.notNull() && !mSource->isDead();
    const F32 snow_line_z = raining ? effectiveSnowLineAgentZ() : 0.f;
    const bool above_snow_line = raining && snow_line_z > 0.f && LLViewerCamera::getInstance()->getOrigin().mV[VZ] >= snow_line_z;
    const S32 rain_lvl = llclamp(mActive.mLevel, 1, 4);
    static constexpr F32 RAIN_INT_BY_LEVEL[5] = { 0.f, 0.30f, 0.56f, 0.80f, 1.00f };
    static constexpr F32 MAX_WET_BY_LEVEL[5]  = { 0.f, 0.42f, 0.68f, 0.86f, 1.00f };
    if (snowing || above_snow_line)
    {
        mRainIntensity = 0.f;
    }
    else
    {
        const F32 dens_k = llclamp(0.92f + 0.08f * ((F32)mActive.mDensity / 100.f - 1.f), 0.85f, 1.08f);
        const F32 target_rain_int = raining ? llclamp(RAIN_INT_BY_LEVEL[rain_lvl] * dens_k, 0.22f, 1.0f) : 0.f;
        mRainIntensity += (target_rain_int - mRainIntensity) * (dt > 0.f ? (1.f - expf(-dt / 1.5f)) : 1.f);
        if (!raining && mRainIntensity < 0.002f) mRainIntensity = 0.f;
    }

    const WolfRegionWeather& rw = WolfRegionWeather::instance();
    F32 eff_temp_c = 0.f;
    const bool has_temp = rw.effectiveTempC(eff_temp_c);
    const bool allow_cold_hold = !raining || above_snow_line;
    uint8_t hold_cold_u8 = (allow_cold_hold && rw.snowPersist()) ? 1u : 0u;
    const bool hold_cold = allow_cold_hold && (rw.snowPersist() || (has_temp && eff_temp_c <= 0.5f));
    const F32 step_temp_c = (raining && !above_snow_line) ? llmax(eff_temp_c, 6.0f) : eff_temp_c;
    F32 next_cover = 0.f;
    if (const WolfCoreApi* wc = WolfCoreLoader::api())
    {
        if (wc->struct_size >= offsetof(WolfCoreApi, eval_snow_cover_step) + sizeof(wc->eval_snow_cover_step) &&
            wc->eval_snow_cover_step)
        {
            next_cover = wc->eval_snow_cover_step(mSnowCover, snowing ? 1u : 0u, mActive.mLevel, dt,
                                                  step_temp_c, has_temp ? 1u : 0u,
                                                  (allow_cold_hold && rw.snowPersist()) ? 1u : 0u, -1.0f, &hold_cold_u8);
        }
        else
        {
            next_cover = snowCoverStep(mSnowCover, snowing, mActive.mLevel, dt, hold_cold, 1.f);
        }
    }
    else
    {
        next_cover = snowCoverStep(mSnowCover, snowing, mActive.mLevel, dt, hold_cold, 1.f);
    }
    if (raining && !above_snow_line && next_cover > 0.f)
    {
        next_cover = llmin(next_cover, llmax(0.f, mSnowCover - dt / 20.f));
    }

    F32 next_wetness = mRainWetness;
    if (raining && !above_snow_line)
    {
        const F32 max_wet = MAX_WET_BY_LEVEL[rain_lvl];
        if (mRainWetness < max_wet)
        {
            const F32 wet_secs = 18.f / (0.65f + 0.35f * (F32)rain_lvl);
            next_wetness = llmin(max_wet, mRainWetness + dt / wet_secs);
        }
        else
        {
            next_wetness = llmax(max_wet, mRainWetness - dt / 35.f);
        }
    }
    else
    {
        const F32 dry_secs = (snowing || above_snow_line) ? 2.5f : ((has_temp && eff_temp_c > 20.f) ? 120.f : 200.f);
        next_wetness = llmax(0.f, mRainWetness - dt / dry_secs);
    }

    const bool outdoor_snow = (snowing || above_snow_line) && (mIndoors < 0.5f);
    F32 next_avatar_snow = mAvatarSnow;
    if (outdoor_snow)
    {
        const F32 build_s = 55.f / (0.65f + 0.35f * (F32)llclamp(mActive.mLevel, 1, 4));
        next_avatar_snow = llmin(1.f, mAvatarSnow + dt / build_s);
    }
    else
    {
        const F32 melt_s = (mIndoors >= 0.5f) ? 18.f : 45.f;
        next_avatar_snow = llmax(0.f, mAvatarSnow - dt / melt_s);
    }

    // <WolfViewer 2026-09-26> Region change: hold the cover/wetness until the destination's weather is
    // known, then keep it (snowing/raining there too) or clear it (not). See mCoverRegion in the header.
    LLViewerRegion* regionp = gAgent.getRegion();
    const U64 handle = regionp ? regionp->getHandle() : 0;
    if (handle != mCoverRegion)
    {
        if (mCoverRegion != 0 && mSeededRegion == mCoverRegion)
        {
            saveSurfaceCache(mCoverRegion, mSnowCover, mRainWetness, true);
        }
        if (mSnowCover <= 0.f && mRainWetness <= 0.f && mAvatarSnow <= 0.f)
        {
            mCoverRegion = handle;   // nothing on the ground to carry or clear
            mCoverPending = false;
        }
        else if (!mCoverPending)
        {
            mCoverPending = true;
            mCoverPendingSince = now;
            mCoverPendingSweep = mSweepCount;
        }
    }
    if (mCoverPending)
    {
        const bool answered = !WolfGrid::showsWolfRegionWeather()   // <WolfViewer 2026-10-08/>
                           || rw.answeredThisVisit();
        const bool swept = mSweepCount > mCoverPendingSweep;   // the parcel prims were looked at
        if (!(answered && swept) && now - mCoverPendingSince < COVER_SETTLE_MAX_SECS)
        {
            return;   // held: not building, not melting
        }
        mCoverPending = false;
        mCoverRegion = handle;
        if (!snowing && !hold_cold && mSnowCover > 0.f)
        {
            LL_INFOS("WolfWeather") << "snow cover cleared: it does not snow in the region we moved to ("
                                    << (S32)(mSnowCover * 100.f) << "% left behind)" << LL_ENDL;
            mSnowCover = 0.f;
        }
        if (!raining)
        {
            mRainWetness = 0.f;
            mRainIntensity = 0.f;
        }
        if (!snowing)
        {
            mAvatarSnow = 0.f;
        }
        if (mSnowCover <= 0.f && mRainWetness <= 0.f) return;
        LL_INFOS("WolfWeather") << "surface weather kept after region change" << LL_ENDL;
    }

    // <WolfViewer 2026-12-08> #1258 Restore or seed region snow/wetness after login/teleport once weather.php & sweep settle.
    if (handle == 0)
    {
        mSeededRegion = 0;
        mSeedWaitingRegion = 0;
    }
    else if (handle != mSeededRegion)
    {
        if (mSeedWaitingRegion != handle)
        {
            mSeedWaitingRegion = handle;
            mSeedWaitSince = now;
            mSeedWaitSweep = mSweepCount;
        }
        const bool answered = !WolfGrid::showsWolfRegionWeather() || rw.answeredThisVisit();
        const bool swept = mSweepCount > mSeedWaitSweep;
        if ((answered && swept) || (now - mSeedWaitSince >= COVER_SETTLE_MAX_SECS))
        {
            mSeededRegion = handle;
            F32 seeded_snow = 0.f;
            F32 seeded_wet = 0.f;
            F32 srv_snow = 0.f;
            const bool has_server_snow = usingSharedEnvironment() && rw.serverSnowCover(srv_snow);
            if (has_server_snow)
            {
                seeded_snow = srv_snow;
            }
            if (auto it = mSavedSurfaces.find(handle); it != mSavedSurfaces.end())
            {
                const F64 elapsed = llmax(0.0, LLDate::now().secondsSinceEpoch() - it->second.mSavedEpoch);
                if (!has_server_snow && elapsed <= 86400.0)
                {
                    const F32 sim_dt = (F32)llmin(elapsed, 7200.0);
                    if (raining && !above_snow_line)
                    {
                        seeded_snow = llmax(0.f, it->second.mSnowCover - sim_dt / 20.f);
                    }
                    else if (snowing)
                    {
                        seeded_snow = snowCoverStep(it->second.mSnowCover, true, mActive.mLevel, sim_dt, hold_cold, 1.f);
                    }
                    else if (hold_cold)
                    {
                        seeded_snow = it->second.mSnowCover;
                    }
                    else
                    {
                        seeded_snow = snowCoverStep(it->second.mSnowCover, false, mActive.mLevel, sim_dt, false, 1.f);
                    }
                }
                if (elapsed <= 3600.0)
                {
                    seeded_wet = (raining && !above_snow_line)
                                 ? it->second.mRainWetness
                                 : llmax(0.f, it->second.mRainWetness - (F32)elapsed / 200.f);
                }
            }
            else if (!has_server_snow && snowing && rw.autoEnvWeather() && usingSharedEnvironment())
            {
                seeded_snow = 1.0f;
            }

            if (has_server_snow)
            {
                mSnowCover = seeded_snow;
                next_cover = seeded_snow;
            }
            else if (seeded_snow > mSnowCover)
            {
                mSnowCover = seeded_snow;
                next_cover = llmax(next_cover, seeded_snow);
            }
            if (seeded_wet > mRainWetness)
            {
                mRainWetness = seeded_wet;
                next_wetness = llmax(next_wetness, seeded_wet);
            }
            LL_INFOS("WolfWeather") << "seeded region snow cover " << (S32)(mSnowCover * 100.f)
                                    << "% for handle " << handle << LL_ENDL;
        }
    }
    // </WolfViewer>

    const F32 before = mSnowCover;
    mSnowCover = next_cover;
    mRainWetness = next_wetness;
    mAvatarSnow = next_avatar_snow;
    if (mCoverRegion != 0 && mSeededRegion == mCoverRegion && now >= mNextSurfaceFlush)
    {
        const bool changed = fabsf(mSnowCover - mLastFlushedSnow) >= 0.02f
                          || fabsf(mRainWetness - mLastFlushedWet) >= 0.02f
                          || ((mSnowCover <= 0.001f || mSnowCover >= 0.999f)
                              && fabsf(mSnowCover - mLastFlushedSnow) > 1e-4f);
        if (changed)
        {
            saveSurfaceCache(mCoverRegion, mSnowCover, mRainWetness, true);
        }
    }
    if ((mSnowCover > 0.f || mRainWetness > 0.f) && gAgent.getRegion()) updateShelter();
    if ((S32)(mSnowCover * 10.f) != (S32)(before * 10.f))
    {
        S32 sheltered_cells = 0;
        for (size_t k = 0; k + 1 < mShelterData.size(); k += 4)
        {
            if (!(mShelterData[k] == 255 && mShelterData[k + 1] == 255)) ++sheltered_cells;
        }
        LL_INFOS("WolfWeather") << "snow cover " << (S32)(mSnowCover * 100.f) << "% (" << (snowing ? "snowing" : (hold_cold ? "cold hold" : "melting"))
                                << " level " << mActive.mLevel << "), " << sheltered_cells << " of " << (mShelterData.size() / 4)
                                << " roof cells sheltered" << LL_ENDL;
    }
}

void WolfWeather::updateShelter()
{
    LLViewerRegion* regionp = gAgent.getRegion();
    const F32 origin_z = regionp ? regionp->getOriginAgent().mV[VZ] : 0.f;
    if (!mShelterInit)
    {
        mShelter.configure(SHELTER_N, SHELTER_HALF_M);
        mShelter.setIgnoreActiveObjects(true);
        mShelterData.assign((size_t)SHELTER_N * SHELTER_N * 4, 0);
        mShelterRaw = new LLImageRaw(SHELTER_ATLAS_DIM, SHELTER_ATLAS_DIM, 4);
        U8* init_raw = mShelterRaw->getData();
        for (S32 y = 0; y < SHELTER_ATLAS_DIM; ++y)
        {
            for (S32 x = 0; x < SHELTER_ATLAS_DIM; ++x)
            {
                const size_t idx = ((size_t)y * SHELTER_ATLAS_DIM + x) * 4;
                const bool is_static_tile = (x < SHELTER_N && y < SHELTER_N);
                init_raw[idx + 0] = is_static_tile ? 0 : 255;
                init_raw[idx + 1] = is_static_tile ? 0 : 255;
                init_raw[idx + 2] = 0;
                init_raw[idx + 3] = 255;
            }
        }
        mShelterInit = true;
        mLastShelterRev = 0;
    }
    // Reclaim dead or newly-stationary dynamic slots before sweeping tile 0 so static roofs update immediately
    for (S32 slot_idx = 0; slot_idx < DYN_SHELTER_SLOTS; ++slot_idx)
    {
        DynShelterSlot& slot = mDynShelterSlots[slot_idx];
        if (slot.mRootId.isNull()) continue;
        LLViewerObject* root_obj = gObjectList.findObject(slot.mRootId);
        if (!root_obj || root_obj->isDead() || root_obj->mDrawable.isNull()
            || !isDynamicSnowObject(root_obj, root_obj->mDrawable))
        {
            slot.mRootId.setNull();
            slot.mGeomSig = 0;
            slot.mNeedsTile = false;
            slot.mBaked = false;
            slot.mHasTileData = false;
            slot.mBakeNeedsTile = false;
            slot.mNextRow = 0;
            mShelter.wake();
        }
    }
    mShelterRegionOriginZ = origin_z;
    mShelter.update(LLViewerCamera::getInstance()->getOrigin(), SHELTER_RAYS_PER_FRAME);
    U8* raw = mShelterRaw->getData();
    // Unrayed cells after a fast camera slide keep matching the outdoor shader outside the 140m box
    // (open outdoors so terrain snow does not flash bare green; sheltered indoors so snow stays outside).
    const bool fallback_open = (mIndoors < 0.5f);
    if (mShelter.revision() != mLastShelterRev
        || origin_z != mLastShelterOriginZ
        || fallback_open != mLastShelterFallbackOpen)
    {
        mLastShelterRev = mShelter.revision();
        mLastShelterOriginZ = origin_z;
        mLastShelterFallbackOpen = fallback_open;
        for (S32 k = 0; k < SHELTER_N * SHELTER_N; ++k)
        {
            const F32 landing = mShelter.landing(k);
            U16 enc = fallback_open ? 65535 : 0;
            if (landing < WolfRoofGrid::UNKNOWN)
            {
                const F32 roof_z = sheltered(landing, mShelter.ground(k)) ? landing : mShelter.subRoof(k);
                if (roof_z > -1.e8f)
                {
                    const S32 scaled = ll_round((roof_z - origin_z + 256.f) * 8.f);
                    enc = (U16)llclamp(scaled, 1, 65534);
                }
                else
                {
                    enc = 65535;
                }
            }
            const U8 lo = (U8)(enc & 0xFF);
            const U8 hi = (U8)((enc >> 8) & 0xFF);
            const size_t sidx = (size_t)k * 4;
            const S32 tx = k % SHELTER_N;
            const S32 ty = k / SHELTER_N;
            const size_t aidx = ((size_t)ty * SHELTER_ATLAS_DIM + tx) * 4;
            if (mShelterData[sidx] != lo || mShelterData[sidx + 1] != hi || mShelterData[sidx + 3] != 255)
            {
                mShelterData[sidx + 0] = lo;
                mShelterData[sidx + 1] = hi;
                mShelterData[sidx + 2] = 0;
                mShelterData[sidx + 3] = 255;
                mShelterDirty = true;
            }
            raw[aidx + 0] = mShelterData[sidx + 0];
            raw[aidx + 1] = mShelterData[sidx + 1];
            raw[aidx + 2] = 0;
            raw[aidx + 3] = 255;
        }
    }

    // Bake local roof heightmaps for any active moving linksets queued by applyObjectSnow()
    S32 ray_budget = DYN_SHELTER_RAYS_PER_FRAME;
    for (S32 slot_idx = 0; slot_idx < DYN_SHELTER_SLOTS && ray_budget > 0; ++slot_idx)
    {
        DynShelterSlot& slot = mDynShelterSlots[slot_idx];
        if (slot.mRootId.isNull() || !slot.mBakeNeedsTile || slot.mBaked) continue;
        LLViewerObject* root_obj = gObjectList.findObject(slot.mRootId);
        if (!root_obj || root_obj->isDead() || root_obj->mDrawable.isNull())
        {
            slot.mRootId.setNull();
            slot.mGeomSig = 0;
            slot.mNeedsTile = false;
            slot.mHasTileData = false;
            slot.mBakeNeedsTile = false;
            slot.mNextRow = 0;
            continue;
        }
        LLDrawable* root_draw = root_obj->mDrawable;
        const LLMatrix4& root_mat_ll = root_draw->isActive() ? root_draw->getRenderMatrix() : root_draw->getWorldMatrix();
        const glm::mat4 root_mat = glm::make_mat4((const F32*)root_mat_ll.mMatrix);
        const glm::mat4 inv_root = glm::inverse(root_mat);

        struct RayPrim
        {
            LLVOVolume* vp;
            F32 u0, u1, v0, v1;
        };
        std::vector<RayPrim> prims;
        auto add_prim = [&](LLViewerObject* obj)
        {
            if (!obj || obj->isDead() || obj->isAvatar() || obj->isAttachment()) return;
            LLVOVolume* vp = dynamic_cast<LLVOVolume*>(obj);
            if (!vp) return;
            LLVolume* vol = vp->getVolume();
            if (!vol || vol->getNumVolumeFaces() <= 0) return;

            const LLVector3 ppos = vp->getRenderPosition();
            const LLQuaternion prot = vp->getRenderRotation();
            const LLVector3 pscale = vp->getScale();
            F32 pu0 = 1e9f, pu1 = -1e9f, pv0 = 1e9f, pv1 = -1e9f;
            bool any = false;
            const glm::vec3 lu(slot.mBakeLocalU.mV[VX], slot.mBakeLocalU.mV[VY], slot.mBakeLocalU.mV[VZ]);
            const glm::vec3 lv(slot.mBakeLocalV.mV[VX], slot.mBakeLocalV.mV[VY], slot.mBakeLocalV.mV[VZ]);
            for (S32 f = 0; f < vol->getNumVolumeFaces(); ++f)
            {
                const LLVolumeFace& face = vol->getVolumeFace(f);
                if (face.mNumVertices < 3) continue;
                const F32* b0 = face.mExtents[0].getF32ptr();
                const F32* b1 = face.mExtents[1].getF32ptr();
                for (S32 c = 0; c < 8; ++c)
                {
                    LLVector3 corner((c & 1) ? b1[0] : b0[0], (c & 2) ? b1[1] : b0[1], (c & 4) ? b1[2] : b0[2]);
                    corner.scaleVec(pscale);
                    const LLVector3 ag = corner * prot + ppos;
                    const glm::vec3 rl = glm::vec3(inv_root * glm::vec4(ag.mV[VX], ag.mV[VY], ag.mV[VZ], 1.f));
                    const F32 u = glm::dot(rl, lu);
                    const F32 v = glm::dot(rl, lv);
                    pu0 = llmin(pu0, u); pu1 = llmax(pu1, u);
                    pv0 = llmin(pv0, v); pv1 = llmax(pv1, v);
                    any = true;
                }
            }
            if (!any) return;
            // Filter thin vertical poles, railings, masts, and antennas so they never block open deck snow
            if ((pu1 - pu0) < 0.45f && (pv1 - pv0) < 0.45f) return;
            prims.push_back({ vp, pu0 - 0.1f, pu1 + 0.1f, pv0 - 0.1f, pv1 + 0.1f });
        };
        add_prim(root_obj);
        for (LLViewerObject* childp : root_obj->getChildren())
        {
            add_prim(childp);
        }

        if ((S32)slot.mHeights.size() != SHELTER_N * SHELTER_N)
        {
            slot.mHeights.assign((size_t)SHELTER_N * SHELTER_N, WolfRoofGrid::NOTHING);
        }
        const F32 span_u = slot.mBakeMaxU - slot.mBakeMinU;
        const F32 span_v = slot.mBakeMaxV - slot.mBakeMinV;
        const F32 cell_u = span_u / (F32)SHELTER_N;
        const F32 cell_v = span_v / (F32)SHELTER_N;
        const glm::vec3 lu(slot.mBakeLocalU.mV[VX], slot.mBakeLocalU.mV[VY], slot.mBakeLocalU.mV[VZ]);
        const glm::vec3 lv(slot.mBakeLocalV.mV[VX], slot.mBakeLocalV.mV[VY], slot.mBakeLocalV.mV[VZ]);
        const glm::vec3 lup(slot.mBakeLocalUp.mV[VX], slot.mBakeLocalUp.mV[VY], slot.mBakeLocalUp.mV[VZ]);
        const F32 ray_h0 = slot.mBakeMaxH + 1.0f;
        const F32 ray_h1 = slot.mBakeMinH - 1.0f;

        LLVOVolume::sWolfRoofProbe = true;
        while (slot.mNextRow < SHELTER_N && ray_budget >= SHELTER_N)
        {
            const S32 row = slot.mNextRow++;
            ray_budget -= SHELTER_N;
            const F32 v = slot.mBakeMinV + ((F32)row + 0.5f) * cell_v;
            for (S32 col = 0; col < SHELTER_N; ++col)
            {
                const F32 u = slot.mBakeMinU + ((F32)col + 0.5f) * cell_u;
                const glm::vec3 r_top = lu * u + lv * v + lup * ray_h0;
                const glm::vec3 r_bot = lu * u + lv * v + lup * ray_h1;
                const glm::vec3 a_top = glm::vec3(root_mat * glm::vec4(r_top, 1.f));
                const glm::vec3 a_bot = glm::vec3(root_mat * glm::vec4(r_bot, 1.f));
                LLVector4a s4, e4, hit4;
                s4.load3(glm::value_ptr(a_top));
                e4.load3(glm::value_ptr(a_bot));
                F32 best_h = WolfRoofGrid::NOTHING;
                for (const RayPrim& rp : prims)
                {
                    if (u < rp.u0 || u > rp.u1 || v < rp.v0 || v > rp.v1) continue;
                    if (rp.vp->lineSegmentIntersect(s4, e4, -1, true, false, true, NULL, &hit4, NULL, NULL, NULL))
                    {
                        const F32* hp = hit4.getF32ptr();
                        const glm::vec3 hr = glm::vec3(inv_root * glm::vec4(hp[0], hp[1], hp[2], 1.f));
                        const F32 h = glm::dot(hr, lup);
                        if (h > best_h)
                        {
                            best_h = h;
                            e4 = hit4; // shorten segment to find only higher hits
                        }
                    }
                }
                slot.mHeights[(size_t)row * SHELTER_N + col] = best_h;
            }
        }
        LLVOVolume::sWolfRoofProbe = false;

        if (slot.mNextRow >= SHELTER_N)
        {
            // Despike 1-texel masts/antennas inside single-mesh hulls against lower neighbors
            std::vector<F32> clean = slot.mHeights;
            for (S32 r = 0; r < SHELTER_N; ++r)
            {
                for (S32 c = 0; c < SHELTER_N; ++c)
                {
                    const F32 hc = slot.mHeights[(size_t)r * SHELTER_N + c];
                    if (hc <= WolfRoofGrid::NOTHING * 0.5f) continue;
                    S32 same_or_higher = 0;
                    F32 lower_max = WolfRoofGrid::NOTHING;
                    for (S32 dy = -1; dy <= 1; ++dy)
                    {
                        for (S32 dx = -1; dx <= 1; ++dx)
                        {
                            if (dx == 0 && dy == 0) continue;
                            const S32 nr = r + dy, nc = c + dx;
                            if (nr < 0 || nr >= SHELTER_N || nc < 0 || nc >= SHELTER_N) continue;
                            const F32 hn = slot.mHeights[(size_t)nr * SHELTER_N + nc];
                            if (hn >= hc - 1.0f) ++same_or_higher;
                            else if (hn > lower_max) lower_max = hn;
                        }
                    }
                    if (same_or_higher < 3)
                    {
                        clean[(size_t)r * SHELTER_N + c] = lower_max;
                    }
                }
            }
            const S32 tile = slot_idx + 1;
            const S32 bx = (tile & 3) * SHELTER_N;
            const S32 by = (tile >> 2) * SHELTER_N;
            for (S32 r = 0; r < SHELTER_N; ++r)
            {
                for (S32 c = 0; c < SHELTER_N; ++c)
                {
                    const F32 h = clean[(size_t)r * SHELTER_N + c];
                    U16 enc = 65535;
                    if (h > WolfRoofGrid::NOTHING * 0.5f)
                    {
                        const S32 scaled = ll_round((h + 512.f) * 32.f);
                        enc = (U16)llclamp(scaled, 1, 65534);
                    }
                    const size_t aidx = ((size_t)(by + r) * SHELTER_ATLAS_DIM + (bx + c)) * 4;
                    raw[aidx + 0] = (U8)(enc & 0xFF);
                    raw[aidx + 1] = (U8)((enc >> 8) & 0xFF);
                    raw[aidx + 2] = 0;
                    raw[aidx + 3] = 255;
                }
            }
            slot.mLocalU = slot.mBakeLocalU;
            slot.mLocalV = slot.mBakeLocalV;
            slot.mLocalUp = slot.mBakeLocalUp;
            slot.mMinU = slot.mBakeMinU; slot.mMaxU = slot.mBakeMaxU;
            slot.mMinV = slot.mBakeMinV; slot.mMaxV = slot.mBakeMaxV;
            slot.mMinH = slot.mBakeMinH; slot.mMaxH = slot.mBakeMaxH;
            slot.mInvSpanU = slot.mBakeInvSpanU;
            slot.mInvSpanV = slot.mBakeInvSpanV;
            slot.mNeedsTile = slot.mBakeNeedsTile;
            mShelterDirty = true;
            slot.mBaked = true;
            slot.mHasTileData = true;
        }
    }
}

void WolfWeather::applyObjectSnow(LLGLSLShader* shader, U8 mode, const LLUUID& root_id, const LLMatrix4* model_matrix)
{
    if (!shader || !shader->isComplete()) return;
    static LLCachedControl<bool> snow_on_avatars(gSavedSettings, "WolfSnowOnAvatars", true);
    static LLStaticHashedString s_u("wolf_obj_snow_u");
    static LLStaticHashedString s_v("wolf_obj_snow_v");
    static LLStaticHashedString s_up("wolf_obj_snow_up");
    static LLStaticHashedString s_cfg("wolf_obj_snow_cfg");

    const bool active_av_snow = snow_on_avatars && (mAvatarSnow > 0.f);
    const bool surface_active = (mSnowCover > 0.f || mRainWetness > 0.f || active_av_snow);
    // Keep avatar attachment tag (mode 2 -> cfg.x = 3) active even in dry weather
    // so closed-source Auto-PBR never adds architectural gloss to hair/fur/clothing.
    const U8 eff_mode = (mode == 2) ? 2 : (surface_active ? mode : 0);

    if (shader == mLastObjSnowShader && eff_mode == mLastObjSnowMode
        && (eff_mode != 1 || (root_id == mLastObjSnowRootId && model_matrix == mLastObjSnowMatrix)))
    {
        return;
    }

    if (shader->getUniformLocation(s_cfg) < 0)
    {
        mLastObjSnowShader = shader;
        mLastObjSnowMode = eff_mode;
        mLastObjSnowRootId = root_id;
        mLastObjSnowMatrix = model_matrix;
        return;
    }

    if (eff_mode == 0)
    {
        shader->uniform4f(s_cfg, 0.f, 0.f, 0.f, 0.f);
        mLastObjSnowShader = shader;
        mLastObjSnowMode = 0;
        mLastObjSnowRootId.setNull();
        mLastObjSnowMatrix = nullptr;
        return;
    }

    if (eff_mode == 2)
    {
        if (!surface_active)
        {
            shader->uniform4f(s_cfg, 3.f, 0.f, 0.f, 0.f);
            mLastObjSnowShader = shader;
            mLastObjSnowMode = 2;
            mLastObjSnowRootId.setNull();
            mLastObjSnowMatrix = model_matrix;
            return;
        }
        glm::vec3 up(0.f, 0.f, 1.f);
        if (model_matrix)
        {
            const F32* mm = &model_matrix->mMatrix[0][0];
            glm::vec3 cand(mm[2], mm[6], mm[10]);
            const F32 len = glm::length(cand);
            if (len > 1e-4f) up = cand / len;
        }
        const glm::vec3 axis = (fabsf(up.x) < 0.8f) ? glm::vec3(1.f, 0.f, 0.f) : glm::vec3(0.f, 1.f, 0.f);
        const glm::vec3 u = glm::normalize(axis - up * glm::dot(axis, up));
        const glm::vec3 v = glm::cross(up, u);
        const F32 av_snow = active_av_snow ? (mAvatarSnow * llclamp(1.f - mIndoors, 0.f, 1.f)) : 0.f;
        shader->uniform4f(s_u, u.x, u.y, u.z, 0.f);
        shader->uniform4f(s_v, v.x, v.y, v.z, 0.f);
        shader->uniform4f(s_up, up.x, up.y, up.z, 0.f);
        shader->uniform4f(s_cfg, 3.f, av_snow, 0.f, 0.f);
        mLastObjSnowShader = shader;
        mLastObjSnowMode = 2;
        mLastObjSnowRootId.setNull();
        mLastObjSnowMatrix = model_matrix;
        return;
    }

    // eff_mode == 1: moving world object/linkset
    LLViewerObject* root_obj = root_id.isNull() ? nullptr : gObjectList.findObject(root_id);
    if (!root_obj || root_obj->isDead() || root_obj->mDrawable.isNull())
    {
        shader->uniform4f(s_cfg, 0.f, 0.f, 0.f, 0.f);
        mLastObjSnowShader = shader;
        mLastObjSnowMode = 0;
        return;
    }

    LLDrawable* root_draw = root_obj->mDrawable;
    if (!isDynamicSnowObject(root_obj, root_draw))
    {
        shader->uniform4f(s_cfg, 0.f, 0.f, 0.f, 0.f);
        mLastObjSnowShader = shader;
        mLastObjSnowMode = 0;
        return;
    }

    const LLMatrix4& root_mat_ll = root_draw->isActive() ? root_draw->getRenderMatrix() : root_draw->getWorldMatrix();
    const glm::mat4 root_mat = glm::make_mat4((const F32*)root_mat_ll.mMatrix);
    glm::vec3 cur_up(root_mat[0][2], root_mat[1][2], root_mat[2][2]);
    const F32 ulen = glm::length(cur_up);
    cur_up = (ulen > 1e-4f) ? (cur_up / ulen) : glm::vec3(0.f, 0.f, 1.f);

    // Geometry signature: tracks child prim count (ignores LOD face-count swaps that otherwise force re-bakes on camera turns)
    const U64 geom_sig = (U64)root_obj->numChildren() + 1ull;

    const F64 now = LLFrameTimer::getElapsedSeconds();
    S32 slot_idx = -1;
    S32 free_idx = -1;
    S32 lru_idx = 0;
    F64 lru_time = 1e30;
    for (S32 i = 0; i < DYN_SHELTER_SLOTS; ++i)
    {
        if (mDynShelterSlots[i].mRootId == root_id) { slot_idx = i; break; }
        if (mDynShelterSlots[i].mRootId.isNull() && free_idx < 0) free_idx = i;
        if (mDynShelterSlots[i].mLastUsed < lru_time) { lru_time = mDynShelterSlots[i].mLastUsed; lru_idx = i; }
    }
    if (slot_idx < 0) slot_idx = (free_idx >= 0) ? free_idx : lru_idx;
    DynShelterSlot& slot = mDynShelterSlots[slot_idx];
    slot.mLastUsed = now;

    const bool same_root = (slot.mRootId == root_id);
    const glm::vec3 cur_cmp_up = (same_root && !slot.mBaked)
                               ? glm::vec3(slot.mBakeLocalUp.mV[VX], slot.mBakeLocalUp.mV[VY], slot.mBakeLocalUp.mV[VZ])
                               : glm::vec3(slot.mLocalUp.mV[VX], slot.mLocalUp.mV[VY], slot.mLocalUp.mV[VZ]);
    const bool reset_slot = !same_root
                         || (slot.mGeomSig != geom_sig)
                         || (glm::dot(cur_up, cur_cmp_up) < 0.90f);
    if (reset_slot)
    {
        slot.mRootId = root_id;
        slot.mGeomSig = geom_sig;
        const glm::vec3 axis = (fabsf(cur_up.x) < 0.8f) ? glm::vec3(1.f, 0.f, 0.f) : glm::vec3(0.f, 1.f, 0.f);
        const glm::vec3 u = glm::normalize(axis - cur_up * glm::dot(axis, cur_up));
        const glm::vec3 v = glm::cross(cur_up, u);
        slot.mBakeLocalU.set(u.x, u.y, u.z);
        slot.mBakeLocalV.set(v.x, v.y, v.z);
        slot.mBakeLocalUp.set(cur_up.x, cur_up.y, cur_up.z);

        const glm::mat4 inv_root = glm::inverse(root_mat);
        F32 mn_u = 1e9f, mx_u = -1e9f, mn_v = 1e9f, mx_v = -1e9f, mn_h = 1e9f, mx_h = -1e9f;
        bool any_vol = false;
        auto bounds_add = [&](LLViewerObject* obj)
        {
            if (!obj || obj->isDead() || obj->isAvatar() || obj->isAttachment()) return;
            LLVOVolume* vp = dynamic_cast<LLVOVolume*>(obj);
            if (!vp) return;
            LLVolume* vol = vp->getVolume();
            if (!vol || vol->getNumVolumeFaces() <= 0) return;
            const LLVector3 ppos = vp->getRenderPosition();
            const LLQuaternion prot = vp->getRenderRotation();
            const LLVector3 pscale = vp->getScale();
            for (S32 f = 0; f < vol->getNumVolumeFaces(); ++f)
            {
                const LLVolumeFace& face = vol->getVolumeFace(f);
                if (face.mNumVertices < 3) continue;
                const F32* b0 = face.mExtents[0].getF32ptr();
                const F32* b1 = face.mExtents[1].getF32ptr();
                for (S32 c = 0; c < 8; ++c)
                {
                    LLVector3 corner((c & 1) ? b1[0] : b0[0], (c & 2) ? b1[1] : b0[1], (c & 4) ? b1[2] : b0[2]);
                    corner.scaleVec(pscale);
                    const LLVector3 ag = corner * prot + ppos;
                    const glm::vec3 rl = glm::vec3(inv_root * glm::vec4(ag.mV[VX], ag.mV[VY], ag.mV[VZ], 1.f));
                    const F32 pu = glm::dot(rl, u), pv = glm::dot(rl, v), ph = glm::dot(rl, cur_up);
                    mn_u = llmin(mn_u, pu); mx_u = llmax(mx_u, pu);
                    mn_v = llmin(mn_v, pv); mx_v = llmax(mx_v, pv);
                    mn_h = llmin(mn_h, ph); mx_h = llmax(mx_h, ph);
                    any_vol = true;
                }
            }
        };
        bounds_add(root_obj);
        for (LLViewerObject* childp : root_obj->getChildren()) bounds_add(childp);
        if (!any_vol)
        {
            mn_u = mn_v = mn_h = -0.5f;
            mx_u = mx_v = mx_h = 0.5f;
        }
        slot.mBakeMinU = mn_u - 0.15f; slot.mBakeMaxU = mx_u + 0.15f;
        slot.mBakeMinV = mn_v - 0.15f; slot.mBakeMaxV = mx_v + 0.15f;
        slot.mBakeMinH = mn_h;         slot.mBakeMaxH = mx_h;
        slot.mBakeInvSpanU = 1.f / llmax(slot.mBakeMaxU - slot.mBakeMinU, 0.25f);
        slot.mBakeInvSpanV = 1.f / llmax(slot.mBakeMaxV - slot.mBakeMinV, 0.25f);
        slot.mBakeNeedsTile = any_vol && ((slot.mBakeMaxH - slot.mBakeMinH) > 1.15f);
        if (!same_root || !slot.mHasTileData || !slot.mBakeNeedsTile)
        {
            slot.mLocalU = slot.mBakeLocalU;
            slot.mLocalV = slot.mBakeLocalV;
            slot.mLocalUp = slot.mBakeLocalUp;
            slot.mMinU = slot.mBakeMinU; slot.mMaxU = slot.mBakeMaxU;
            slot.mMinV = slot.mBakeMinV; slot.mMaxV = slot.mBakeMaxV;
            slot.mMinH = slot.mBakeMinH; slot.mMaxH = slot.mBakeMaxH;
            slot.mInvSpanU = slot.mBakeInvSpanU;
            slot.mInvSpanV = slot.mBakeInvSpanV;
            slot.mNeedsTile = slot.mBakeNeedsTile;
            slot.mHasTileData = false;
        }
        slot.mBaked = false;
        slot.mNextRow = 0;
    }

    glm::vec3 u_out(slot.mLocalU.mV[VX], slot.mLocalU.mV[VY], slot.mLocalU.mV[VZ]);
    glm::vec3 v_out(slot.mLocalV.mV[VX], slot.mLocalV.mV[VY], slot.mLocalV.mV[VZ]);
    glm::vec3 up_out(slot.mLocalUp.mV[VX], slot.mLocalUp.mV[VY], slot.mLocalUp.mV[VZ]);
    F32 off_u = -slot.mMinU;
    F32 off_v = -slot.mMinV;
    F32 off_h = 0.f;

    if (model_matrix != &root_mat_ll)
    {
        // Support animated child prims (own matrix) and agent-space active prims (nullptr -> identity)
        const glm::mat4 child_mat = model_matrix ? glm::make_mat4((const F32*)model_matrix->mMatrix) : glm::mat4(1.f);
        const glm::mat4 rel = glm::inverse(root_mat) * child_mat;
        const glm::mat3 rel_t = glm::transpose(glm::mat3(rel));
        const glm::vec3 t_rel(rel[3]);
        off_u += glm::dot(t_rel, u_out);
        off_v += glm::dot(t_rel, v_out);
        off_h += glm::dot(t_rel, up_out);
        u_out  = rel_t * u_out;
        v_out  = rel_t * v_out;
        up_out = rel_t * up_out;
    }

    const F32 mode_val = (slot.mNeedsTile && (slot.mBaked || slot.mHasTileData)) ? 2.f : 1.f;
    const F32 tile_val = (F32)(slot_idx + 1);
    shader->uniform4f(s_u, u_out.x, u_out.y, u_out.z, off_u);
    shader->uniform4f(s_v, v_out.x, v_out.y, v_out.z, off_v);
    shader->uniform4f(s_up, up_out.x, up_out.y, up_out.z, off_h);
    shader->uniform4f(s_cfg, mode_val, tile_val, slot.mInvSpanU, slot.mInvSpanV);
    mLastObjSnowShader = shader;
    mLastObjSnowMode = 1;
    mLastObjSnowRootId = root_id;
    mLastObjSnowMatrix = model_matrix;
}

bool WolfWeather::isDynamicSnowObject(const LLViewerObject* vobj, const LLDrawable* drawable)
{
    if (!vobj || !drawable) return false;
    const bool is_att_or_av = vobj->isAttachment() || vobj->isAvatar();
    const bool anim_child = drawable->isState(LLDrawable::ANIMATED_CHILD);
    const bool child_vel = !vobj->isRoot()
                        && (!vobj->getVelocity().isExactlyZero() || !vobj->getAngularVelocity().isExactlyZero());
    const LLViewerObject* root = vobj->getRootEdit();
    if (!root) root = vobj;
    const bool root_phys = root->flagUsePhysics();
    const bool root_vel = !root->getVelocity().isExactlyZero() || !root->getAngularVelocity().isExactlyZero();
    const bool boat_rock = WolfBoatRock::instanceExists() && WolfBoatRock::instance().isRocking(root);
    const LLDrawable* root_draw = root->mDrawable;
    const bool root_active = root_draw && root_draw->isActive();
    F64 since_move = -1.0;
    if (root_draw && root_draw->wolfLastRootMove() >= 0.0)
    {
        since_move = LLFrameTimer::getElapsedSeconds() - root_draw->wolfLastRootMove();
    }
    return wolfIsDynamicSnowPrim(
        is_att_or_av, anim_child, child_vel,
        root_phys, root_vel, boat_rock,
        root_active, since_move);
}

void WolfWeather::bindSnowCover(LLGLSLShader* shader, LLViewerRegion* regionp)
{
    static LLStaticHashedString s_cover("wolf_snow_cover");
    static LLStaticHashedString s_origin("wolf_shelter_origin");
    static LLStaticHashedString s_size("wolf_shelter_size");
    static LLStaticHashedString s_level("wolf_water_level");
    static LLStaticHashedString s_region_origin("wolf_region_origin");
    static LLStaticHashedString s_inv_view("wolf_inv_view");
    static LLStaticHashedString s_rain_wet("wolf_rain_wetness");
    static LLStaticHashedString s_rain_int("wolf_rain_intensity");
    static LLStaticHashedString s_weather_time("wolf_weather_time");
    static LLStaticHashedString s_indoors("wolf_indoors");
    static LLStaticHashedString s_auto_pbr("wolf_auto_pbr");
    static LLStaticHashedString s_obj_cfg("wolf_obj_snow_cfg");
    static LLCachedControl<bool> auto_pbr(gSavedSettings, "WolfAutoPBR", true);
    if (!shader) return;
    shader->uniform1f(s_auto_pbr, auto_pbr ? 1.f : 0.f);
    mLastObjSnowShader = nullptr;
    mLastObjSnowMode = 255;
    mLastObjSnowRootId.setNull();
    mLastObjSnowMatrix = nullptr;
    if (shader->getUniformLocation(s_obj_cfg) > -1)
    {
        shader->uniform4f(s_obj_cfg, 0.f, 0.f, 0.f, 0.f);
    }
    {
        const glm::mat4 iview = glm::inverse(glm::make_mat4(gGLModelView));
        shader->uniformMatrix4fv(s_inv_view, 1, GL_FALSE, glm::value_ptr(iview));
    }
    if (regionp)
    {
        const LLVector3 origin = regionp->getOriginAgent();
        shader->uniform1f(s_level, regionp->getWaterHeight());
        shader->uniform3f(s_region_origin, origin.mV[VX], origin.mV[VY], origin.mV[VZ]);
    }
    const S32 unit = shader->enableTexture(LLShaderMgr::WOLF_SHELTER_MAP);
    const bool surface_active = (mSnowCover > 0.f || mRainWetness > 0.f) && regionp && mShelterInit && mShelter.ready();
    if (!surface_active)
    {
        shader->uniform1f(s_cover, 0.f);
        shader->uniform1f(s_rain_wet, 0.f);
        shader->uniform1f(s_rain_int, 0.f);
        shader->uniform1f(s_weather_time, 0.f);
        shader->uniform1f(s_indoors, llclamp(mIndoors, 0.f, 1.f));
        if (unit > -1 && LLViewerFetchedTexture::sWhiteImagep.notNull())
        {
            gGL.getTexUnit(unit)->bind(LLViewerFetchedTexture::sWhiteImagep.get());
        }
        return;
    }
    if (mShelterImage.isNull() && mShelterRaw.notNull())
    {
        mShelterImage = LLViewerTextureManager::getLocalTexture(mShelterRaw.get(), FALSE);
        mShelterImage->setFilteringOption(LLTexUnit::TFO_POINT);
        mShelterImage->setAddressMode(LLTexUnit::TAM_CLAMP);
        mShelterDirty = false;
    }
    else if (mShelterDirty && mShelterImage.notNull() && mShelterRaw.notNull())
    {
        mShelterImage->setSubImage(mShelterRaw.get(), 0, 0, SHELTER_ATLAS_DIM, SHELTER_ATLAS_DIM);
        mShelterDirty = false;
    }
    // The grid sits in agent space round the camera; the shaders work in REGION metres.
    const LLVector3 origin = regionp->getOriginAgent();
    const LLVector3 grid = mShelter.originAgent();   // <WolfViewer 2026-10-02/> the grid's own corner
    if (unit > -1)
    {
        if (mShelterImage.notNull())
        {
            gGL.getTexUnit(unit)->bind(mShelterImage.get());
            gGL.getTexUnit(unit)->setTextureFilteringOption(LLTexUnit::TFO_POINT);
            gGL.getTexUnit(unit)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
        }
        else if (LLViewerFetchedTexture::sWhiteImagep.notNull())
        {
            gGL.getTexUnit(unit)->bind(LLViewerFetchedTexture::sWhiteImagep.get());
        }
    }
    else LL_WARNS_ONCE("WolfWeather") << "snow cover: shader '" << shader->mName << "' has no wolfShelterMap sampler - the roof grid cannot be applied" << LL_ENDL;
    if (!mBindLogged)
    {
        mBindLogged = true;
        LL_INFOS("WolfWeather") << "weather surface bound to '" << shader->mName << "': sampler unit " << unit
                                << ", snow " << mSnowCover << ", rainWet " << mRainWetness
                                << ", origin " << (grid.mV[VX] - origin.mV[VX]) << "," << (grid.mV[VY] - origin.mV[VY]) << LL_ENDL;
    }
    const bool active_snow = (mActive.mKind == WolfWeatherProfile::SNOW && mSource.notNull() && !mSource->isDead());
    shader->uniform1f(s_cover, mSnowCover);
    shader->uniform1f(s_rain_wet, active_snow ? 0.f : mRainWetness);
    shader->uniform1f(s_rain_int, active_snow ? 0.f : mRainIntensity);
    shader->uniform1f(s_weather_time, (F32)fmod(LLFrameTimer::getElapsedSeconds(), 3600.0));
    shader->uniform1f(s_indoors, llclamp(mIndoors, 0.f, 1.f));
    shader->uniform2f(s_origin, grid.mV[VX] - origin.mV[VX], grid.mV[VY] - origin.mV[VY]);
    shader->uniform1f(s_size, 2.f * SHELTER_HALF_M);
}

void WolfWeather::bindAvatarWeather(LLGLSLShader* shader)
{
    if (!shader) return;
    static LLCachedControl<bool> snow_on_avatars(gSavedSettings, "WolfSnowOnAvatars", true);
    static LLStaticHashedString s_av_snow("wolf_avatar_snow"), s_av_wet("wolf_avatar_wet");
    const F32 outdoor = llclamp(1.f - mIndoors, 0.f, 1.f);
    const bool active_snow = (mActive.mKind == WolfWeatherProfile::SNOW && mSource.notNull() && !mSource->isDead());
    shader->uniform1f(s_av_snow, snow_on_avatars ? (mAvatarSnow * outdoor) : 0.f);
    shader->uniform1f(s_av_wet, active_snow ? 0.f : (mRainIntensity * outdoor));
}

void WolfWeather::unbindSnowCover(LLGLSLShader* shader)
{
    if (!shader) return;
    const S32 unit = shader->getTextureChannel(LLShaderMgr::WOLF_SHELTER_MAP);
    if (unit > -1)
    {
        gGL.getTexUnit(unit)->unbind(LLTexUnit::TT_TEXTURE);
    }
    shader->disableTexture(LLShaderMgr::WOLF_SHELTER_MAP);
}
// </WolfViewer>

// [FAR DRAW PERF 2026-11-14]
void WolfWeather::parcelKey(U64& region, S32& parcel)
{
    LLViewerRegion* regionp = gAgent.getRegion();
    region = regionp ? regionp->getHandle() : 0;
    const LLParcel* agent_parcel = LLViewerParcelMgr::getInstance()->getAgentParcel();
    parcel = agent_parcel ? agent_parcel->getLocalID() : 0;
}

namespace
{
    // The strongest keyword in the parcel wins (clear > rain > dust > snow — see WolfWeatherProfile::fromDescription).
    S32 weather_rank(WolfWeatherProfile::Kind k)
    {
        return k == WolfWeatherProfile::CLEAR ? 4
             : k == WolfWeatherProfile::RAIN  ? 3
             : k == WolfWeatherProfile::DUST  ? 2 : 1;
    }
}

// Source: fswolfwater.cpp sweep — every prim in draw distance is handed to the harvester,
// answered descriptions are tested for the keyword. Here the prim must also stand in the
// agent's parcel (LLViewerParcelMgr::inAgentParcel, the parcel bitmap test the sim gave us).
// [FAR DRAW PERF 2026-11-14] The old sweep() spread over the shared object pass: its locals are mPass*, the loop body is
// visit(), the tail endPass(). The shared pass already leaves out what the loop began by skipping (dead, avatars,
// attachments, HUD attachments, anything not LL_PCODE_VOLUME).
void WolfWeather::beginPass()
{
    // [WEATHER 2026-09-12] A prim in the parcel now carries a WHOLE profile, not just a level:
    //   wolfrain3 bright=60 col=#8fb4e6 move=180 dens=170 amb=thunder near=heavy vol=85
    // The strongest keyword in the parcel wins (clear over rain over snow — see
    // WolfWeatherProfile::fromDescription), and at equal kind the higher level wins, so a
    // builder can put a heavier prim in a corner without fighting the others.
    mPassFound = false;
    mPassProfile = WolfWeatherProfile();
    mPassInRange = 0;
    mPassKnown = 0;
    mPassSpoiled = false;
    parcelKey(mPassRegion, mPassParcel);
}

void WolfWeather::beginSlice()
{
    // inAgentParcel tests against the agent's parcel of the moment: a pass that would mix two parcels (or two regions) is
    // spoiled here, before this frame's visits, and not used (endPass asks for a fresh one at once)
    U64 region = 0;
    S32 parcel = 0;
    parcelKey(region, parcel);
    if (region == 0 || region != mPassRegion || parcel != mPassParcel)
    {
        mPassSpoiled = true;
    }
    static LLCachedControl<F32> draw_distance(gSavedSettings, "RenderFarClip", 128.f);
    mSliceRangeSq = (F32)draw_distance * (F32)draw_distance;
    mSliceCamera = LLViewerCamera::getInstance()->getOrigin();
    // [FAR DRAW PERF 2026-11-14/] LLSingleton::instance() takes a lock: looked up once a frame, not once an object
    mSliceProps = &WolfObjectProps::instance();
    mSliceParcels = LLViewerParcelMgr::getInstance();
}

void WolfWeather::visit(LLViewerObject* objectp)
{
    if (mPassSpoiled) return;
    if ((objectp->getPositionAgent() - mSliceCamera).lengthSquared() > mSliceRangeSq) return;
    // <WolfViewer 2026-10-02> The parcel test FIRST: only a prim in the agent's parcel can
    // set the weather, so only those are asked about — and kept fresh, because a weather
    // prim is typically scripted (llSetObjectDesc). Asking about every prim in draw
    // distance and filtering afterwards sent thousands of requests for nothing.
    if (!mSliceParcels->inAgentParcel(objectp->getPositionGlobal())) return;
    ++mPassInRange;
    WolfObjectProps& props = *mSliceProps;
    props.want(objectp, true);
    const WolfObjectProps::Props* known = props.get(objectp->getID());
    if (!known) return;
    ++mPassKnown;
    if (!matches(known->mDescriptionLower, KEYWORD_RAIN)
        && !matches(known->mDescriptionLower, KEYWORD_SNOW)
        && !matches(known->mDescriptionLower, KEYWORD_DUST)
        && !matches(known->mDescriptionLower, KEYWORD_SANDSTORM)
        && !matches(known->mDescriptionLower, KEYWORD_CLEAR)) return;
    WolfWeatherProfile candidate;
    if (!candidate.fromDescription(known->mDescriptionLower)) return;
    if (!mPassFound
        || weather_rank(candidate.mKind) > weather_rank(mPassProfile.mKind)
        || (candidate.mKind == mPassProfile.mKind && candidate.mLevel > mPassProfile.mLevel))
    {
        mPassProfile = candidate;
    }
    mPassFound = true;
}

void WolfWeather::endPass()
{
    if (mPassSpoiled)
    {
        // the agent's parcel or region changed during the pass: not counted (the snow cover's region settle waits for a
        // sweep that saw the new parcel throughout), asked for again at once
        mNextSweep = 0.0;
        ++mSpoiledRun;
        return;
    }
    mSpoiledRun = 0;
    const bool found = mPassFound;
    const WolfWeatherProfile& parcel_profile = mPassProfile;
    const S32 n_in_range = mPassInRange, n_known = mPassKnown;
    const Mode want = found ? modeOf(parcel_profile.mKind) : Mode::NONE;
    const S32 want_level = found ? parcel_profile.mLevel : 2;
    // A parcel prim's own look/sound settings travel with it, so re-applying on ANY change —
    // not just kind and level — is what makes "dens=200" in a description do anything.
    const bool changed = (want != mForced) || (want_level != mForcedLevel)
                       || (found && !(parcel_profile == mForcedProfile))
                       || (!found && mForcedFound);
    if (changed)
    {
        mForced = want;
        mForcedLevel = want_level;
        mForcedProfile = parcel_profile;
        mForcedFound = found;
        LL_INFOS("WolfWeather") << "parcel weather: "
                                << (want == Mode::RAIN ? "rain" : want == Mode::SNOW ? "snow" : want == Mode::DUST ? "dust" : "none")
                                << " (user choice "
                                << (mUser == Mode::RAIN ? "rain" : mUser == Mode::SNOW ? "snow" : mUser == Mode::DUST ? "dust" : "none")
                                << ")" << LL_ENDL;
        apply();
    }
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (effective() != Mode::NONE && now >= mNextStats)
    {
        mNextStats = now + STATS_INTERVAL_SECS;
        LL_INFOS("WolfWeather") << (effective() == Mode::RAIN ? "rain" : effective() == Mode::DUST ? "dust" : "snow")
                                << (mForced != Mode::NONE ? " (parcel)" : " (menu)")
                                << ", " << n_in_range << " prims in your parcel, " << n_known << " descriptions known" << LL_ENDL;
    }
    ++mSweepCount;   // <WolfViewer 2026-09-26/> snow cover region settle (after the sweep, as before)
}
