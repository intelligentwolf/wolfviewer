/**
 * @file wolfterrainpaint.cpp
 * @brief WolfViewer: painted ground textures — roads and tracks drawn on the terrain (Build > Paint).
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
#include <array>
#include <cmath>

#include "wolfterrainpaint.h"

#include <boost/json.hpp>

#include "llagent.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llcombobox.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "llfloatertools.h"
#include "llframetimer.h"
#include "llgl.h"
#include "llglslshader.h"
#include "llhttpconstants.h"
#include "llimagegl.h"
#include "llnotificationsutil.h"
#include "llradiogroup.h"
#include "llrender.h"
#include "llsdjson.h"
#include "llsliderctrl.h"
#include "llspinctrl.h"
#include "llsurface.h"
#include "lltextbox.h"
#include "lltexturectrl.h"
#include "lltoolcomp.h"
#include "lltoolmgr.h"
#include "lluictrlfactory.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerparceloverlay.h"
#include "llviewerregion.h"
#include "llviewershadermgr.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include "llviewerwindow.h"
#include "llvlcomposition.h"
#include "llworld.h"
#include "llviewerobjectlist.h"
#include "roles_constants.h"
#include "llvowater.h"
#include "m3math.h"
#include "pipeline.h"
#include "wolfcave.h"   // [WOLF CAVE 2026-10-12]
#include "llfloaterreg.h"
#include "wolfgrid.h"
#include "wolfnearbyregions.h"

// Source: wolfstorm/js/world/terrain_paint.js TerrainPaint.API — one host owns the data for every viewer.
const char* WolfTerrainPaint::API_URL = "https://wolfstorm.app/php/terrain_paint.php";

static LLPanelInjector<WolfPanelTerrainPaint> t_wolf_panel_terrain_paint("wolf_panel_terrain_paint");

namespace
{
    constexpr F32 TAU = 6.2831853f;

    LLSD json_to_llsd(const LLSD::Binary& bytes)
    {
        std::string text(bytes.begin(), bytes.end());
        boost::system::error_code ec;
        boost::json::value v = boost::json::parse(text, ec);
        if (ec) return LLSD();
        return LlsdFromJson(v);
    }

    void notify(const std::string& msg)
    {
        LLNotificationsUtil::add("GenericAlertOK", LLSD().with("MESSAGE", msg));
    }

    F32 round2(F32 v) { return roundf(v * 100.f) / 100.f; }
}

// IEEE 754 binary16, round to nearest even — the same numbers THREE.DataUtils.toHalfFloat writes.
U16 WolfTerrainPaint::f32_to_f16(F32 v)
{
    U32 x; memcpy(&x, &v, 4);
    const U16 sign = (U16)((x >> 16) & 0x8000);
    S32 exp = (S32)((x >> 23) & 0xff);
    U32 mant = x & 0x7fffff;
    if (exp == 0xff) return (U16)(sign | 0x7c00 | (mant ? 0x200 : 0));
    S32 e = exp - 127 + 15;
    if (e >= 0x1f) return (U16)(sign | 0x7c00);
    if (e <= 0)
    {
        if (e < -10) return sign;
        mant |= 0x800000;
        const S32 shift = 14 - e;
        U32 hm = mant >> shift;
        if ((mant >> (shift - 1)) & 1) ++hm;
        return (U16)(sign | hm);
    }
    U32 hv = sign | ((U32)e << 10) | (mant >> 13);
    if (mant & 0x1000) ++hv;
    return (U16)hv;
}

F32 WolfTerrainPaint::f16_to_f32(U16 hv)
{
    const F32 sign = (hv & 0x8000) ? -1.f : 1.f;
    const S32 exp = (hv >> 10) & 0x1f;
    const S32 mant = hv & 0x3ff;
    if (exp == 0) return sign * (F32)mant * ldexpf(1.f, -24);
    if (exp == 0x1f) return mant ? NAN : sign * INFINITY;
    return sign * (1.f + (F32)mant / 1024.f) * ldexpf(1.f, exp - 15);
}

// ═══════════════════════════════════════════════════════════════════════════════════════
// WolfTerrainPaint — records, layers, the brush, save
// ═══════════════════════════════════════════════════════════════════════════════════════

WolfTerrainPaint::WolfTerrainPaint() {}
WolfTerrainPaint::~WolfTerrainPaint()
{
    for (auto& kv : mLayers) releaseLayer(kv.second);
}

F32 WolfTerrainPaint::clampWidth(F32 w)   { return std::isfinite(w) ? llclamp(w, MIN_WIDTH, MAX_WIDTH) : 4.f; }
F32 WolfTerrainPaint::clampOpacity(F32 o) { return std::isfinite(o) ? llclamp(o, 0.05f, 1.f) : 1.f; }
F32 WolfTerrainPaint::clampScale(F32 s)   { return std::isfinite(s) ? llclamp(s, MIN_SCALE, MAX_SCALE) : 4.f; }
S32 WolfTerrainPaint::clampGrassPreset(S32 p) { return llclamp(p, 0, GRASS_PRESETS - 1); }
F32 WolfTerrainPaint::clampGrassHeight(F32 h) { return std::isfinite(h) ? llclamp(h, GRASS_HEIGHT_MIN, GRASS_HEIGHT_MAX) : 0.42f; }
S32 WolfTerrainPaint::clampTreePreset(S32 p) { return llclamp(p, 0, TREE_PRESETS - 1); }
F32 WolfTerrainPaint::clampTreeHeight(F32 h) { return std::isfinite(h) ? llclamp(h, TREE_HEIGHT_MIN, TREE_HEIGHT_MAX) : 11.5f; }

const WolfTerrainPaint::GrassPresetDef& WolfTerrainPaint::grassPresetDef(S32 preset)
{
    static const GrassPresetDef DEFS[GRASS_PRESETS] = {
        { "Lawn",                   0.18f, 0.85f, { 0.26f, 0.54f, 0.20f } },
        { "Meadow",                 0.42f, 0.75f, { 0.34f, 0.56f, 0.22f } },
        { "Tall Wild",              0.85f, 0.70f, { 0.38f, 0.50f, 0.20f } },
        { "Wildflowers (Mixed)",    0.48f, 0.75f, { 0.42f, 0.58f, 0.25f } },
        { "Dry Reeds",              1.15f, 0.65f, { 0.62f, 0.54f, 0.28f } },
        { "Dandelions & Puffballs", 0.44f, 0.78f, { 0.85f, 0.71f, 0.15f } },
        { "Flame Gazanias",         0.46f, 0.80f, { 0.88f, 0.48f, 0.14f } },
        { "Periwinkle & Bluebells", 0.45f, 0.80f, { 0.42f, 0.50f, 0.90f } },
        { "Lavender & Heather",     0.56f, 0.82f, { 0.63f, 0.42f, 0.84f } },
        { "Poppies & Daisies",      0.54f, 0.76f, { 0.85f, 0.22f, 0.28f } },
        { "Roses & Garden Blooms",  0.60f, 0.80f, { 0.84f, 0.36f, 0.56f } },
        { "Spring Tulips & Lilies", 0.50f, 0.78f, { 0.88f, 0.40f, 0.40f } },
        { "Tall Sunflowers",        0.95f, 0.72f, { 0.90f, 0.72f, 0.18f } },
    };
    return DEFS[clampGrassPreset(preset)];
}

const WolfTerrainPaint::TreePresetDef& WolfTerrainPaint::treePresetDef(S32 preset)
{
    static const TreePresetDef DEFS[TREE_PRESETS] = {
        { "Mixed Woodland",          11.5f, 0.65f, { 0.25f, 0.48f, 0.22f } },
        { "Parkland Oak & Canopy",   13.5f, 0.55f, { 0.29f, 0.52f, 0.24f } },
        { "Birch & Light Grove",     10.5f, 0.70f, { 0.36f, 0.59f, 0.27f } },
        { "Alpine Fir Forest",       15.0f, 0.70f, { 0.18f, 0.36f, 0.24f } },
        { "Scots Pine Woodland",     16.0f, 0.65f, { 0.21f, 0.40f, 0.26f } },
        { "Cherry & Spring Blossom", 11.5f, 0.60f, { 0.88f, 0.61f, 0.71f } },
        { "Autumn Gold & Crimson",   12.5f, 0.65f, { 0.80f, 0.42f, 0.16f } },
        { "Young Saplings & Shrubs",  4.5f, 0.80f, { 0.33f, 0.56f, 0.27f } },
    };
    return DEFS[clampTreePreset(preset)];
}

std::string WolfTerrainPaint::normaliseTint(const std::string& hex)
{
    if (hex.size() != 7 || hex[0] != '#') return "";
    std::string out = "#";
    for (size_t i = 1; i < 7; ++i)
    {
        char c = hex[i];
        if (c >= '0' && c <= '9') out += c;
        else if (c >= 'a' && c <= 'f') out += c;
        else if (c >= 'A' && c <= 'F') out += (char)(c - 'A' + 'a');
        else return "";
    }
    return out;
}

// Source: terrain_paint.js TerrainPaint.strokeKey — the same rounding, so a stroke saved by one
// viewer is "the same stroke" to the other on a 409 merge.
std::string WolfTerrainPaint::strokeKey(const Stroke& s)
{
    std::string k = llformat("%d|%.2f|%.2f|", s.mSlot, round2(s.mWidth), round2(s.mOpacity));
    for (F32 v : s.mPoints) k += llformat("%.2f,", round2(v));
    // [ticket 355] a square stroke is not the same stroke as a round one along the same line; a round stroke's key is unchanged
    // (terrain_paint.js strokeKey and php/terrain_paint.php paint_stroke_key add the shape the same way)
    if (s.mSquare && s.mSlot != -2) k += "|b:square";
    if (s.mSlot == -2)
    {
        k += "|z:";
        for (F32 v : s.mZ) k += llformat("%.2f,", round2(v));
        k += llformat("|d:%.2f", round2(s.mDepth));
    }
    else if (s.mSlot == -3)
    {
        k += llformat("|g:%d|h:%.2f|c:%s", clampGrassPreset(s.mGrassPreset), round2(s.mGrassHeight), s.mGrassTint.c_str());
    }
    else if (s.mSlot == -4)
    {
        k += llformat("|k:%d|h:%.2f", clampTreePreset(s.mTreePreset), round2(s.mTreeHeight));
    }
    return k;
}

namespace
{
    F32 point_seg_d2(F32 x, F32 y, F32 sx, F32 sy, F32 ex, F32 ey)
    {
        const F32 vx = ex - sx, vy = ey - sy, l2 = vx * vx + vy * vy;
        F32 t = l2 > 1e-9f ? ((x - sx) * vx + (y - sy) * vy) / l2 : 0.f;
        t = llclamp(t, 0.f, 1.f);
        const F32 qx = x - (sx + t * vx), qy = y - (sy + t * vy);
        return qx * qx + qy * qy;
    }
    F32 cross2(F32 ox, F32 oy, F32 px, F32 py, F32 qx, F32 qy) { return (px - ox) * (qy - oy) - (py - oy) * (qx - ox); }
    /** Squared distance between segments a-b and c-d (0 when they cross). terrain_paint_water.js _segDist2. */
    F32 seg_seg_d2(F32 ax, F32 ay, F32 bx, F32 by, F32 cx, F32 cy, F32 dx, F32 dy)
    {
        const F32 d1 = cross2(cx, cy, dx, dy, ax, ay), d2 = cross2(cx, cy, dx, dy, bx, by);
        const F32 d3 = cross2(ax, ay, bx, by, cx, cy), d4 = cross2(ax, ay, bx, by, dx, dy);
        if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) return 0.f;
        return llmin(llmin(point_seg_d2(ax, ay, cx, cy, dx, dy), point_seg_d2(bx, by, cx, cy, dx, dy)),
                     llmin(point_seg_d2(cx, cy, ax, ay, bx, by), point_seg_d2(dx, dy, ax, ay, bx, by)));
    }
    /**
     * [2026-10-29 ticket 355] The square brush: how far (rx, ry) - metres from a segment's start - is from the segment (dx,
     * dy), measured as the larger of the east-west and north-south distances (so a pixel is under a square of half-side R
     * centred on the segment exactly when this is <= R: the square swept along the line). That distance to the point at t
     * along it is max(|rx - t dx|, |ry - t dy|), a convex broken line in t, so its least over t in 0..1 is at an end, where
     * one of the two is 0 (t = rx/dx, ry/dy), or where the two are equal (t = (rx - ry)/(dx - dy), (rx + ry)/(dx + dy)).
     * terrain_paint.js squareSegDist is the same - keep them in step.
     */
    F32 square_seg_dist(F32 rx, F32 ry, F32 dx, F32 dy)
    {
        auto at = [&](F32 t) { return llmax(fabsf(rx - t * dx), fabsf(ry - t * dy)); };
        F32 best = llmin(at(0.f), at(1.f));
        auto consider = [&](F32 num, F32 den)
        {
            if (fabsf(den) <= 1e-9f) return;
            const F32 t = num / den;
            if (t > 0.f && t < 1.f) best = llmin(best, at(t));
        };
        consider(rx, dx);
        consider(ry, dy);
        consider(rx - ry, dx - dy);
        consider(rx + ry, dx + dy);
        return best;
    }

    /** A polyline as segments; a single point is a zero-length segment. */
    void segments_of(const std::vector<F32>& p, std::vector<std::array<F32, 4>>& out)
    {
        out.clear();
        if (p.size() == 2) out.push_back({ p[0], p[1], p[0], p[1] });
        for (size_t k = 2; k + 1 < p.size(); k += 2) out.push_back({ p[k - 2], p[k - 1], p[k], p[k + 1] });
    }
}

// Any water SEGMENT within (we + ww)/2 of any erase segment. Source: terrain_paint_water.js intersects.
bool WolfTerrainPaint::waterIntersects(const Stroke& water, const Stroke& erase)
{
    const F32 r = (clampWidth(water.mWidth) + clampWidth(erase.mWidth)) * 0.5f;
    const F32 r2 = r * r;
    std::vector<std::array<F32, 4>> ws, es;
    segments_of(water.mPoints, ws);
    segments_of(erase.mPoints, es);
    for (const auto& a : ws)
        for (const auto& b : es)
            if (seg_seg_d2(a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]) <= r2) return true;
    return false;
}

namespace
{
    inline F32 safe_ground_z(const LLSurface& land, F32 fallback_z, F32 x, F32 y, F32 rsize)
    {
        const F32 cx = llclamp(x, 0.f, llmax(0.f, rsize - 0.01f));
        const F32 cy = llclamp(y, 0.f, llmax(0.f, rsize - 0.01f));
        const F32 h = land.resolveHeightRegion(cx, cy);
        return std::isfinite(h) ? h : fallback_z;
    }

    struct WaterCtrlPt
    {
        F32 x = 0.f, y = 0.f, z = 0.f, clear = 0.f;
    };

    struct WaterStation
    {
        LLVector3 pos;
        F32 tx = 1.f, ty = 0.f;
        F32 half_w = 1.f;
        F32 along = 0.f;
    };

    inline LLVector3 catmull_rom_centripetal(const WaterCtrlPt& p0, const WaterCtrlPt& p1,
                                             const WaterCtrlPt& p2, const WaterCtrlPt& p3, F32 f)
    {
        auto dt = [](const WaterCtrlPt& a, const WaterCtrlPt& b) -> F32
        {
            const F32 d = sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
            return llmax(powf(d, 0.5f), 1e-3f);
        };
        const F32 t0 = 0.f;
        const F32 t1 = t0 + dt(p0, p1);
        const F32 t2 = t1 + dt(p1, p2);
        const F32 t3 = t2 + dt(p2, p3);
        const F32 t = t1 + f * (t2 - t1);
        auto lerp3 = [](const LLVector3& a, const LLVector3& b, F32 u) -> LLVector3
        {
            return a + (b - a) * u;
        };
        const LLVector3 v0(p0.x, p0.y, p0.z);
        const LLVector3 v1(p1.x, p1.y, p1.z);
        const LLVector3 v2(p2.x, p2.y, p2.z);
        const LLVector3 v3(p3.x, p3.y, p3.z);
        const LLVector3 A1 = lerp3(v0, v1, (t - t0) / (t1 - t0));
        const LLVector3 A2 = lerp3(v1, v2, (t - t1) / (t2 - t1));
        const LLVector3 A3 = lerp3(v2, v3, (t - t2) / (t3 - t2));
        const LLVector3 B1 = lerp3(A1, A2, (t - t0) / (t2 - t0));
        const LLVector3 B2 = lerp3(A2, A3, (t - t1) / (t3 - t1));
        return lerp3(B1, B2, (t - t1) / (t2 - t1));
    }

    void build_water_meshes(LLViewerRegion* regionp, const WolfTerrainPaint::Stroke& s, size_t stroke_idx,
                            std::vector<std::shared_ptr<LLVOWater::ConformingMesh>>& out_meshes, F32& out_flow)
    {
        out_meshes.clear();
        out_flow = 0.18f;
        if (!regionp) return;
        const size_t n = s.mPoints.size() / 2;
        if (n == 0 || s.mZ.size() != n) return;

        const LLSurface& land = regionp->getLand();
        const F32 rsize = regionp->getWidth();
        const F32 water_fallback = regionp->getWaterHeight();
        const F32 mpg = llmax(0.25f, land.getMetersPerGrid());
        const F32 w = WolfTerrainPaint::clampWidth(s.mWidth);
        const F32 R = w * 0.5f;
        const F32 z_bias = (F32)(stroke_idx % 16) * 0.0015f;

        auto ground_at = [&](F32 x, F32 y) -> F32
        {
            return safe_ground_z(land, water_fallback, x, y, rsize);
        };
        auto coarse_z = [&](F32 x, F32 y, S32 stride) -> F32
        {
            const F32 step = mpg * (F32)stride;
            const F32 gx = x / step, gy = y / step;
            const F32 ix = floorf(gx), iy = floorf(gy);
            const F32 fx = gx - ix, fy = gy - iy;
            const F32 x0 = ix * step, y0 = iy * step;
            const F32 x1 = x0 + step, y1 = y0 + step;
            const F32 z00 = ground_at(x0, y0), z10 = ground_at(x1, y0);
            const F32 z01 = ground_at(x0, y1), z11 = ground_at(x1, y1);
            return (z00 + (z10 - z00) * fx) * (1.f - fy) + (z01 + (z11 - z01) * fx) * fy;
        };

        // 1. Control point cleanup & z-bias
        std::vector<WaterCtrlPt> ctrl;
        ctrl.reserve(n);
        for (size_t i = 0; i < n; ++i)
        {
            const F32 px = s.mPoints[i * 2];
            const F32 py = s.mPoints[i * 2 + 1];
            const F32 pz = s.mZ[i] + z_bias;
            if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz)) continue;
            const F32 clr = llclamp(s.mZ[i] - ground_at(px, py), 0.f, 10.f);
            if (!ctrl.empty())
            {
                const F32 dx = px - ctrl.back().x;
                const F32 dy = py - ctrl.back().y;
                if (dx * dx + dy * dy < 0.02f * 0.02f)
                {
                    if (i + 1 == n && ctrl.size() >= 2)
                    {
                        ctrl.back() = { px, py, pz, clr };
                    }
                    continue;
                }
            }
            ctrl.push_back({ px, py, pz, clr });
        }
        if (ctrl.empty()) return;

        F32 total_xy_arc = 0.f;
        for (size_t i = 1; i < ctrl.size(); ++i)
        {
            total_xy_arc += hypotf(ctrl[i].x - ctrl[i - 1].x, ctrl[i].y - ctrl[i - 1].y);
        }

        // 2. Smooth resampled centerline with semicircular round endcaps (or circular pond dab)
        constexpr S32 CAP_STEPS = 8;
        constexpr S32 W = 9;
        const F32 step_m = llclamp(w * 0.15f, 0.25f, 0.80f);
        std::vector<WaterStation> stations;
        bool is_pond = false;

        if (ctrl.size() == 1 || total_xy_arc < 0.05f)
        {
            is_pond = true;
            const WaterCtrlPt& P0 = ctrl[0];
            const S32 count = 2 * CAP_STEPS + 1;
            stations.reserve(count);
            for (S32 k = 0; k < count; ++k)
            {
                const F32 phi = -F_PI_BY_TWO + F_PI * ((F32)k / (F32)(2 * CAP_STEPS));
                const F32 sin_p = sinf(phi);
                const F32 cos_p = llmax(cosf(phi), 0.02f);
                WaterStation st;
                st.pos.setVec(P0.x + R * sin_p, P0.y, P0.z);
                st.tx = 1.f; st.ty = 0.f;
                st.half_w = R * cos_p;
                st.along = R * (1.f + sin_p);
                stations.push_back(st);
            }
            out_flow = 0.18f;
        }
        else
        {
            const size_t m = ctrl.size();
            const WaterCtrlPt ghost_start = {
                2.f * ctrl[0].x - ctrl[1].x,
                2.f * ctrl[0].y - ctrl[1].y,
                2.f * ctrl[0].z - ctrl[1].z,
                ctrl[0].clear
            };
            const WaterCtrlPt ghost_end = {
                2.f * ctrl[m - 1].x - ctrl[m - 2].x,
                2.f * ctrl[m - 1].y - ctrl[m - 2].y,
                2.f * ctrl[m - 1].z - ctrl[m - 2].z,
                ctrl[m - 1].clear
            };
            std::vector<LLVector3> body;
            body.push_back(LLVector3(ctrl[0].x, ctrl[0].y, ctrl[0].z));
            for (size_t i = 0; i + 1 < m; ++i)
            {
                const WaterCtrlPt& p0 = (i == 0) ? ghost_start : ctrl[i - 1];
                const WaterCtrlPt& p1 = ctrl[i];
                const WaterCtrlPt& p2 = ctrl[i + 1];
                const WaterCtrlPt& p3 = (i + 2 < m) ? ctrl[i + 2] : ghost_end;
                const F32 span_len = hypotf(p2.x - p1.x, p2.y - p1.y);
                const S32 sub = llmax(1, (S32)ceilf(span_len / step_m));
                const F32 zmin = llmin(p1.z, p2.z);
                const F32 zmax = llmax(p1.z, p2.z);
                for (S32 k = 1; k <= sub; ++k)
                {
                    const F32 f = (F32)k / (F32)sub;
                    LLVector3 pt = catmull_rom_centripetal(p0, p1, p2, p3, f);
                    const F32 z_sp = llclamp(pt.mV[VZ], zmin, zmax);
                    const F32 clr_i = p1.clear + (p2.clear - p1.clear) * f;
                    pt.mV[VZ] = llmax(z_sp, ground_at(pt.mV[VX], pt.mV[VY]) + clr_i * 0.85f + z_bias);
                    if (!body.empty())
                    {
                        const F32 d2 = (pt.mV[VX] - body.back().mV[VX]) * (pt.mV[VX] - body.back().mV[VX])
                                     + (pt.mV[VY] - body.back().mV[VY]) * (pt.mV[VY] - body.back().mV[VY]);
                        if (d2 < 1e-4f) continue;
                    }
                    body.push_back(pt);
                }
            }
            if (body.size() < 2)
            {
                body.push_back(LLVector3(ctrl.back().x, ctrl.back().y, ctrl.back().z));
            }
            const size_t nb = body.size();

            // 1 interior pass of [0.25, 0.5, 0.25] smoothing on body_z
            if (nb >= 3)
            {
                std::vector<F32> sz(nb);
                sz[0] = body[0].mV[VZ];
                sz[nb - 1] = body[nb - 1].mV[VZ];
                for (size_t i = 1; i + 1 < nb; ++i)
                {
                    sz[i] = 0.25f * body[i - 1].mV[VZ] + 0.5f * body[i].mV[VZ] + 0.25f * body[i + 1].mV[VZ];
                }
                for (size_t i = 0; i < nb; ++i) body[i].mV[VZ] = sz[i];
            }

            std::vector<F32> body_arc(nb, 0.f);
            for (size_t i = 1; i < nb; ++i)
            {
                body_arc[i] = body_arc[i - 1] + hypotf(body[i].mV[VX] - body[i - 1].mV[VX],
                                                       body[i].mV[VY] - body[i - 1].mV[VY]);
            }
            const F32 total_body_arc = body_arc.back();

            // Unit XY tangents via central differences + 2 interior smoothing passes
            std::vector<LLVector2> tang(nb, LLVector2(1.f, 0.f));
            for (size_t i = 0; i < nb; ++i)
            {
                const LLVector3& pa = body[i > 0 ? i - 1 : 0];
                const LLVector3& pb = body[i + 1 < nb ? i + 1 : nb - 1];
                F32 dx = pb.mV[VX] - pa.mV[VX];
                F32 dy = pb.mV[VY] - pa.mV[VY];
                const F32 len = hypotf(dx, dy);
                if (len > 1e-5f) { dx /= len; dy /= len; }
                else if (i > 0) { dx = tang[i - 1].mV[VX]; dy = tang[i - 1].mV[VY]; }
                else { dx = 1.f; dy = 0.f; }
                tang[i].setVec(dx, dy);
            }
            if (nb >= 3)
            {
                std::vector<LLVector2> tmp(nb);
                for (S32 pass = 0; pass < 2; ++pass)
                {
                    tmp[0] = tang[0];
                    tmp[nb - 1] = tang[nb - 1];
                    for (size_t i = 1; i + 1 < nb; ++i)
                    {
                        F32 dx = 0.25f * tang[i - 1].mV[VX] + 0.5f * tang[i].mV[VX] + 0.25f * tang[i + 1].mV[VX];
                        F32 dy = 0.25f * tang[i - 1].mV[VY] + 0.5f * tang[i].mV[VY] + 0.25f * tang[i + 1].mV[VY];
                        const F32 len = hypotf(dx, dy);
                        if (len > 1e-5f) tmp[i].setVec(dx / len, dy / len);
                        else tmp[i] = tang[i];
                    }
                    tang.swap(tmp);
                }
            }

            stations.reserve(CAP_STEPS + nb + CAP_STEPS);
            // Prepend semicircular start cap
            for (S32 k = 0; k < CAP_STEPS; ++k)
            {
                const F32 phi = F_PI_BY_TWO * (1.f - (F32)k / (F32)CAP_STEPS);
                const F32 sin_p = sinf(phi);
                const F32 cos_p = llmax(cosf(phi), 0.02f);
                WaterStation st;
                st.pos.setVec(body[0].mV[VX] - tang[0].mV[VX] * R * sin_p,
                              body[0].mV[VY] - tang[0].mV[VY] * R * sin_p,
                              body[0].mV[VZ]);
                st.tx = tang[0].mV[VX]; st.ty = tang[0].mV[VY];
                st.half_w = R * cos_p;
                st.along = R * (1.f - sin_p);
                stations.push_back(st);
            }
            // Body stations
            for (size_t i = 0; i < nb; ++i)
            {
                WaterStation st;
                st.pos = body[i];
                st.tx = tang[i].mV[VX]; st.ty = tang[i].mV[VY];
                st.half_w = R;
                st.along = R + body_arc[i];
                stations.push_back(st);
            }
            // Append semicircular end cap
            for (S32 k = 1; k <= CAP_STEPS; ++k)
            {
                const F32 phi = F_PI_BY_TWO * ((F32)k / (F32)CAP_STEPS);
                const F32 sin_p = sinf(phi);
                const F32 cos_p = llmax(cosf(phi), 0.02f);
                WaterStation st;
                st.pos.setVec(body[nb - 1].mV[VX] + tang[nb - 1].mV[VX] * R * sin_p,
                              body[nb - 1].mV[VY] + tang[nb - 1].mV[VY] * R * sin_p,
                              body[nb - 1].mV[VZ]);
                st.tx = tang[nb - 1].mV[VX]; st.ty = tang[nb - 1].mV[VY];
                st.half_w = R * cos_p;
                st.along = R + total_body_arc + R * sin_p;
                stations.push_back(st);
            }

            const F32 drop = llmax(0.f, ctrl.front().z - ctrl.back().z);
            const F32 mean_grade = total_body_arc > 0.1f ? (drop / total_body_arc) : 0.f;
            out_flow = llclamp(0.18f + 2.2f * sqrtf(mean_grade), 0.18f, 2.4f);
        }

        const S32 rows = (S32)stations.size();
        if (rows < 2) return;

        // 3. Uniform cross-section (W = 9) with clean water edges (cThin = 0: no opaque sand border on overlap)
        std::vector<LLVector3> all_verts((size_t)rows * W);
        std::vector<LLVector2> all_uvs((size_t)rows * W);
        std::vector<LLColor4U> all_cascade((size_t)rows * W);

        auto unit_u8 = [](F32 v) -> U8 { return (U8)llclamp(ll_round(v * 255.f), 0, 255); };

        F32 peak_z = stations[0].pos.mV[VZ];
        for (S32 i = 0; i < rows; ++i)
        {
            const WaterStation& st = stations[i];
            const F32 nx = st.ty, ny = -st.tx;   // right vector
            const F32 lx = st.pos.mV[VX] - nx * st.half_w;
            const F32 ly = st.pos.mV[VY] - ny * st.half_w;
            const F32 rx = st.pos.mV[VX] + nx * st.half_w;
            const F32 ry = st.pos.mV[VY] + ny * st.half_w;

            if (st.pos.mV[VZ] > peak_z) peak_z = st.pos.mV[VZ];
            const F32 drop_i = llmax(0.f, peak_z - st.pos.mV[VZ]);
            F32 grade_i = 0.f;
            if (!is_pond && i > 0)
            {
                const F32 ds = llmax(0.01f, st.along - stations[i - 1].along);
                const F32 dz = stations[i - 1].pos.mV[VZ] - st.pos.mV[VZ];
                if (dz > 0.f) grade_i = dz / ds;
            }
            const F32 c_white = grade_i > 0.35f ? llclamp((grade_i - 0.35f) * 0.6f, 0.f, 0.45f) : 0.f;
            const F32 c_aer = drop_i > 0.40f ? (1.f - expf(-drop_i / 3.0f)) * 0.65f : 0.f;

            for (S32 j = 0; j < W; ++j)
            {
                const F32 u = -1.f + 2.f * (F32)j / (F32)(W - 1);
                const F32 frac = 0.5f * (u + 1.f);
                const F32 vx = lx + (rx - lx) * frac;
                const F32 vy = ly + (ry - ly) * frac;
                const size_t idx = (size_t)i * W + (size_t)j;
                all_verts[idx].setVec(vx, vy, st.pos.mV[VZ]);
                all_uvs[idx].setVec(st.along, u * st.half_w);

                all_cascade[idx] = LLColor4U(0, unit_u8(c_white), unit_u8(c_aer), 255);
            }
        }

        // Slice to stay under LLFace U16 vertex ceiling (65535 / 9 = 7281 rows per mesh)
        constexpr S32 MAX_STATIONS = 65535 / W;
        for (S32 s0 = 0; s0 < rows - 1; s0 += MAX_STATIONS - 1)
        {
            const S32 s1 = llmin(rows, s0 + MAX_STATIONS);
            const S32 count = s1 - s0;
            if (count < 2) break;
            const size_t nverts = (size_t)count * W;

            auto mesh = std::make_shared<LLVOWater::ConformingMesh>();
            mesh->mVerts.resize(nverts);
            mesh->mNormals.resize(nverts);
            mesh->mUVs.resize(nverts);
            mesh->mLodLift.resize(nverts);
            mesh->mCascade.resize(nverts);
            mesh->mIndices.reserve((size_t)(count - 1) * (W - 1) * 6);
            mesh->mMin.setVec(1e9f, 1e9f, 1e9f);
            mesh->mMax.setVec(-1e9f, -1e9f, -1e9f);

            std::vector<U8> hidden(nverts, 0);
            for (S32 i = 0; i < count; ++i)
            {
                for (S32 j = 0; j < W; ++j)
                {
                    const size_t src = (size_t)(s0 + i) * W + (size_t)j;
                    const size_t dst = (size_t)i * W + (size_t)j;
                    const LLVector3& P = all_verts[src];
                    mesh->mVerts[dst] = P;
                    mesh->mUVs[dst] = all_uvs[src];
                    mesh->mCascade[dst] = all_cascade[src];
                    mesh->mMin.mV[VX] = llmin(mesh->mMin.mV[VX], P.mV[VX]);
                    mesh->mMin.mV[VY] = llmin(mesh->mMin.mV[VY], P.mV[VY]);
                    mesh->mMin.mV[VZ] = llmin(mesh->mMin.mV[VZ], P.mV[VZ]);
                    mesh->mMax.mV[VX] = llmax(mesh->mMax.mV[VX], P.mV[VX]);
                    mesh->mMax.mV[VY] = llmax(mesh->mMax.mV[VY], P.mV[VY]);
                    mesh->mMax.mV[VZ] = llmax(mesh->mMax.mV[VZ], P.mV[VZ]);

                    const F32 g1 = ground_at(P.mV[VX], P.mV[VY]);
                    if (P.mV[VZ] < g1 - 0.1f)
                    {
                        mesh->mLodLift[dst].setVec(0.f, 0.f);
                        hidden[dst] = 1;
                    }
                    else
                    {
                        mesh->mLodLift[dst].setVec(llmax(0.f, coarse_z(P.mV[VX], P.mV[VY], 4) + 0.03f - P.mV[VZ]),
                                                   llmax(0.f, coarse_z(P.mV[VX], P.mV[VY], 16) + 0.03f - P.mV[VZ]));
                    }
                }
            }

            // Monotonic LOD lift envelope (flat max for circular pond, non-increasing downstream for stream)
            if (is_pond)
            {
                LLVector2 flat(0.f, 0.f);
                for (size_t i = 0; i < nverts; ++i)
                {
                    if (hidden[i]) continue;
                    flat.mV[VX] = llmax(flat.mV[VX], mesh->mLodLift[i].mV[VX]);
                    flat.mV[VY] = llmax(flat.mV[VY], mesh->mLodLift[i].mV[VY]);
                }
                flat.mV[VY] = llmax(flat.mV[VY], flat.mV[VX]);
                for (size_t i = 0; i < nverts; ++i)
                {
                    if (!hidden[i]) mesh->mLodLift[i] = flat;
                }
            }
            else
            {
                for (S32 j = 0; j < W; ++j)
                {
                    F32 level4 = -1e30f, level16 = -1e30f;
                    for (S32 i = count - 1; i >= 0; --i)
                    {
                        const size_t dst = (size_t)i * W + (size_t)j;
                        if (hidden[dst]) continue;
                        const F32 zv = mesh->mVerts[dst].mV[VZ];
                        LLVector2& lift = mesh->mLodLift[dst];
                        const F32 l4 = llmax(zv + lift.mV[VX], level4);
                        const F32 l16 = llmax(llmax(zv + lift.mV[VY], level16), l4);
                        lift.setVec(l4 - zv, l16 - zv);
                        level4 = l4;
                        level16 = l16;
                    }
                }
            }

            // Central-difference normals: (r1 - r0) x (a1 - a0) points +Z for face-up ribbon
            for (S32 i = 0; i < count; ++i)
            {
                for (S32 j = 0; j < W; ++j)
                {
                    const LLVector3& r0 = mesh->mVerts[(size_t)i * W + (size_t)llmax(j - 1, 0)];
                    const LLVector3& r1 = mesh->mVerts[(size_t)i * W + (size_t)llmin(j + 1, W - 1)];
                    const LLVector3& a0 = mesh->mVerts[(size_t)llmax(i - 1, 0) * W + (size_t)j];
                    const LLVector3& a1 = mesh->mVerts[(size_t)llmin(i + 1, count - 1) * W + (size_t)j];
                    LLVector3 nrm = (r1 - r0) % (a1 - a0);
                    if (nrm.length() < 1e-6f || nrm.mV[VZ] < 0.f) nrm.setVec(0.f, 0.f, 1.f);
                    nrm.normalize();
                    mesh->mNormals[(size_t)i * W + (size_t)j] = nrm;
                }
            }

            auto tri_up = [&](U16 ia, U16 ib, U16 ic) -> bool
            {
                const LLVector3& a = mesh->mVerts[ia];
                const LLVector3& b = mesh->mVerts[ib];
                const LLVector3& c = mesh->mVerts[ic];
                return (b.mV[VX] - a.mV[VX]) * (c.mV[VY] - a.mV[VY])
                     - (b.mV[VY] - a.mV[VY]) * (c.mV[VX] - a.mV[VX]) > 1e-6f;
            };
            for (S32 i = 0; i < count - 1; ++i)
            {
                for (S32 j = 0; j < W - 1; ++j)
                {
                    const U16 i0 = (U16)(i * W + j);
                    const U16 i1 = (U16)(i0 + 1);
                    const U16 i2 = (U16)(i0 + W);
                    const U16 i3 = (U16)(i2 + 1);
                    if (tri_up(i0, i1, i2)) { mesh->mIndices.push_back(i0); mesh->mIndices.push_back(i1); mesh->mIndices.push_back(i2); }
                    if (tri_up(i1, i3, i2)) { mesh->mIndices.push_back(i1); mesh->mIndices.push_back(i3); mesh->mIndices.push_back(i2); }
                }
            }
            if (!mesh->mIndices.empty()) out_meshes.push_back(std::move(mesh));
        }
    }
}

void WolfTerrainPaint::simplifyWater(Stroke& s, F32 tol)
{
    const size_t n = s.mPoints.size() / 2;
    if (n <= 2 || s.mZ.size() != n) return;
    std::vector<U8> keep(n, 0);
    keep[0] = keep[n - 1] = 1;
    std::vector<std::pair<size_t, size_t>> stack;
    stack.push_back({ 0, n - 1 });
    const std::vector<F32>& p = s.mPoints;
    const std::vector<F32>& z = s.mZ;
    while (!stack.empty())
    {
        const auto ab = stack.back(); stack.pop_back();
        const size_t a = ab.first, b = ab.second;
        const F32 ax = p[a * 2], ay = p[a * 2 + 1], az = z[a];
        const F32 bx = p[b * 2], by = p[b * 2 + 1], bz = z[b];
        const F32 vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
        size_t worst = 0; bool found = false; F32 worst_d = tol * tol;
        for (size_t i = a + 1; i < b; ++i)
        {
            const F32 x = p[i * 2], y = p[i * 2 + 1], zi = z[i];
            F32 t = 0.f;
            if (l2 >= 1e-9f) t = llclamp(((x - ax) * vx + (y - ay) * vy) / l2, 0.f, 1.f);
            const F32 dx = x - (ax + t * vx);
            const F32 dy = y - (ay + t * vy);
            const F32 dz = zi - (az + t * (bz - az));
            const F32 d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > worst_d) { worst_d = d2; worst = i; found = true; }
        }
        if (found) { keep[worst] = 1; stack.push_back({ a, worst }); stack.push_back({ worst, b }); }
    }
    std::vector<F32> op, oz;
    for (size_t i = 0; i < n; ++i) if (keep[i]) { op.push_back(p[i * 2]); op.push_back(p[i * 2 + 1]); oz.push_back(z[i]); }
    s.mPoints = op;
    s.mZ = oz;
}

F64 WolfTerrainPaint::lastFetchAgeSecs() const
{
    return mLastFetchAt > 0.0 ? (F64)LLFrameTimer::getElapsedSeconds() - mLastFetchAt : 1e9;
}

// ── fetch ──────────────────────────────────────────────────────────────────────────────

std::vector<U64> WolfTerrainPaint::neighbourHandles() const
{
    // <WolfViewer 2026-09-23> The regions the viewer is actually connected to, the agent's own
    // first, nearest next - not a guessed ring of corner offsets, which missed any neighbour
    // not sitting on one of them (wolfnearbyregions.h). 24 = the service's own cap
    // (php/terrain_paint.php PAINT_MAX_HANDLES, "up to 24 regions by handle").
    return WolfNearbyRegions::handles(24);
}

void WolfTerrainPaint::refresh()
{
    // <WolfViewer 2026-09-22> GRID GATE AT THE CHOKE POINT, not only at idle().
    // idle() was gated, but WolfPanelTerrainPaint::refresh() reaches this directly with only a
    // gDisconnected check, so merely showing the paint panel on ANOTHER GRID sent that grid's
    // region handles to the Wolf Territories service. Region handles identify a specific
    // region on a specific grid; we have no business logging Second Life's. wolfwavezones.cpp
    // and wolfregionweather.cpp already gate their panel paths — this one did not.
    // [WOLF GRID GATE 2026-10-17] Confirmed: the lenient answer still says yes for a foreign region in the moments after
    // a hypergrid jump, and this request carries its handles and our session. idle() asks again until it is confirmed.
    // [WOLF VISITOR SEES 2026-10-18] the REGION's own word, whoever's viewer this is: a hypergrid visitor on a Wolf region
    // sees its paint too. The read is public (php/terrain_paint.php "READS are public"); fetchCoro adds our session only
    // for our own residents.
    if (!WolfGrid::isOnWolfRegionConfirmed()) return;
    if (mFetching) return;
    std::vector<U64> handles = neighbourHandles();
    if (handles.empty()) return;
    mFetching = true;
    mRequestedHandles = handles;
    mNextRefresh = LLFrameTimer::getElapsedSeconds() + REFRESH_SECS;
    LLCoros::instance().launch("WolfTerrainPaint fetch", [handles]() { WolfTerrainPaint::instance().fetchCoro(handles); });
}

WolfTerrainPaint::Stroke WolfTerrainPaint::parseStroke(const LLSD& s, bool& ok)
{
    Stroke st;
    ok = false;
    if (!s.isMap() || !s["p"].isArray()) return st;
    st.mSlot = llclamp(s["t"].asInteger(), -2, SLOTS - 1);
    st.mWidth = clampWidth(s.has("w") ? (F32)s["w"].asReal() : 4.f);
    st.mOpacity = clampOpacity(s.has("o") ? (F32)s["o"].asReal() : 1.f);
    const LLSD& p = s["p"];
    for (S32 i = 0; i + 1 < (S32)p.size(); i += 2)
    {
        const F32 x = (F32)p[i].asReal(), y = (F32)p[i + 1].asReal();
        if (!std::isfinite(x) || !std::isfinite(y)) continue;
        st.mPoints.push_back(x);
        st.mPoints.push_back(y);
    }
    ok = st.mPoints.size() >= 2;
    // [ticket 355] "b":"square" (absent in every older record: round). Water has no brush shape.
    st.mSquare = st.mSlot != -2 && s.has("b") && s["b"].asString() == "square";
    if (st.mSlot == -2)
    {
        // Water: a surface height per point, the last one repeated where the record is short.
        const LLSD& z = s["z"];
        for (size_t i = 0; i < st.mPoints.size() / 2; ++i)
        {
            F32 zv = (z.isArray() && i < (size_t)z.size()) ? (F32)z[(S32)i].asReal() : (st.mZ.empty() ? 20.f : st.mZ.back());
            if (!std::isfinite(zv)) zv = st.mZ.empty() ? 20.f : st.mZ.back();
            st.mZ.push_back(zv);
        }
        const F32 d = s.has("d") ? (F32)s["d"].asReal() : WATER_DEPTH_DEFAULT;
        st.mDepth = std::isfinite(d) ? llclamp(d, 0.05f, 20.f) : WATER_DEPTH_DEFAULT;
    }
    return st;
}

LLSD WolfTerrainPaint::strokeToLLSD(const Stroke& s)
{
    LLSD out;
    out["t"] = s.mSlot;
    out["w"] = (F64)round2(s.mWidth);
    out["o"] = (F64)round2(s.mOpacity);
    LLSD p = LLSD::emptyArray();
    for (F32 v : s.mPoints) p.append((F64)round2(v));
    out["p"] = p;
    if (s.mSquare && s.mSlot != -2) out["b"] = "square";   // [ticket 355] only when square: a round stroke is written as before
    if (s.mSlot == -2)
    {
        LLSD z = LLSD::emptyArray();
        for (F32 v : s.mZ) z.append((F64)round2(v));
        out["z"] = z;
        out["d"] = (F64)round2(s.mDepth);
    }
    return out;
}

WolfTerrainPaint::Record WolfTerrainPaint::parseRecord(const LLSD& r)
{
    Record rec;
    rec.mUuid = r["region"].asString();
    rec.mName = r["name"].asString();
    rec.mHandle = std::strtoull(r["handle"].asString().c_str(), nullptr, 10);
    rec.mSizeX = llmax(256, r["sizeX"].asInteger());
    rec.mSizeY = llmax(256, r["sizeY"].asInteger());
    // [ticket 364] the region's own caps (php/terrain_paint.php paint_payload "limits"); a reply without them keeps the fallback
    if (r["limits"].isMap())
    {
        if (r["limits"]["strokes"].asInteger() > 0) rec.mMaxStrokes = r["limits"]["strokes"].asInteger();
        if (r["limits"]["points"].asInteger() > 0) rec.mMaxPoints = r["limits"]["points"].asInteger();
    }
    rec.mVersion = r["version"].asInteger();
    rec.mEnabled = r["enabled"].asBoolean();
    if (r["layout"].isMap())
    {
        rec.mStored = true;
        const LLSD& tex = r["layout"]["textures"];
        for (S32 i = 0; i < SLOTS; ++i)
        {
            if (tex.isArray() && i < (S32)tex.size() && tex[i].isMap() && tex[i].has("id"))
            {
                rec.mTextures[i].mId.set(tex[i]["id"].asString());
                rec.mTextures[i].mScale = clampScale(tex[i].has("scale") ? (F32)tex[i]["scale"].asReal() : 4.f);
                rec.mTextures[i].mWorld = !(tex[i].has("mode") && tex[i]["mode"].asString() == "road");
            }
        }
        for (const LLSD& s : llsd::inArray(r["layout"]["strokes"]))
        {
            bool ok = false;
            Stroke st = parseStroke(s, ok);
            if (ok) rec.mStrokes.push_back(st);
        }
        // [MESH GRASS 2026-12-10] & [PAINTED TREES 2026-12-21] Interleave sibling layout.grass and layout.trees
        // against the single base_n count of layout.strokes so `at` indices stay exact for both layers.
        if (r["layout"]["grass"].isArray() || r["layout"]["trees"].isArray())
        {
            const size_t base_n = rec.mStrokes.size();
            std::vector<std::vector<Stroke>> buckets(base_n + 1);
            bool any_extra = false;
            if (r["layout"]["grass"].isArray())
            {
                for (const LLSD& gs : llsd::inArray(r["layout"]["grass"]))
                {
                    if (!gs.isMap() || !gs["p"].isArray()) continue;
                    Stroke st;
                    st.mSlot = -3;
                    st.mWidth = clampWidth(gs.has("w") ? (F32)gs["w"].asReal() : 4.f);
                    st.mOpacity = clampOpacity(gs.has("o") ? (F32)gs["o"].asReal() : 0.75f);
                    const LLSD& gp = gs["p"];
                    for (S32 i = 0; i + 1 < (S32)gp.size(); i += 2)
                    {
                        const F32 x = (F32)gp[i].asReal(), y = (F32)gp[i + 1].asReal();
                        if (!std::isfinite(x) || !std::isfinite(y)) continue;
                        st.mPoints.push_back(x);
                        st.mPoints.push_back(y);
                    }
                    if (st.mPoints.size() < 2) continue;
                    st.mSquare = gs.has("b") && gs["b"].asString() == "square";
                    st.mGrassPreset = clampGrassPreset(gs.has("g") ? gs["g"].asInteger() : 1);
                    st.mGrassHeight = clampGrassHeight(gs.has("h") ? (F32)gs["h"].asReal() : grassPresetDef(st.mGrassPreset).mDefaultHeight);
                    if (gs.has("c")) st.mGrassTint = normaliseTint(gs["c"].asString());
                    const size_t at = (size_t)llclamp(gs.has("at") ? gs["at"].asInteger() : (S32)base_n, 0, (S32)base_n);
                    buckets[at].push_back(std::move(st));
                    any_extra = true;
                }
            }
            if (r["layout"]["trees"].isArray())
            {
                for (const LLSD& ts : llsd::inArray(r["layout"]["trees"]))
                {
                    if (!ts.isMap() || !ts["p"].isArray()) continue;
                    Stroke st;
                    st.mSlot = -4;
                    st.mWidth = clampWidth(ts.has("w") ? (F32)ts["w"].asReal() : 4.f);
                    st.mOpacity = clampOpacity(ts.has("o") ? (F32)ts["o"].asReal() : 0.65f);
                    const LLSD& tp = ts["p"];
                    for (S32 i = 0; i + 1 < (S32)tp.size(); i += 2)
                    {
                        const F32 x = (F32)tp[i].asReal(), y = (F32)tp[i + 1].asReal();
                        if (!std::isfinite(x) || !std::isfinite(y)) continue;
                        st.mPoints.push_back(x);
                        st.mPoints.push_back(y);
                    }
                    if (st.mPoints.size() < 2) continue;
                    st.mSquare = ts.has("b") && ts["b"].asString() == "square";
                    st.mTreePreset = clampTreePreset(ts.has("k") ? ts["k"].asInteger() : 0);
                    st.mTreeHeight = clampTreeHeight(ts.has("h") ? (F32)ts["h"].asReal() : treePresetDef(st.mTreePreset).mDefaultHeight);
                    const size_t at = (size_t)llclamp(ts.has("at") ? ts["at"].asInteger() : (S32)base_n, 0, (S32)base_n);
                    buckets[at].push_back(std::move(st));
                    any_extra = true;
                }
            }
            if (any_extra)
            {
                std::vector<Stroke> merged;
                merged.reserve(rec.mStrokes.size() + 16);
                for (size_t i = 0; i <= base_n; ++i)
                {
                    for (Stroke& extra : buckets[i]) merged.push_back(std::move(extra));
                    if (i < base_n) merged.push_back(std::move(rec.mStrokes[i]));
                }
                rec.mStrokes = std::move(merged);
            }
        }
        // [WOLF TERRAIN TEXTURES 2026-10-16] a stored value that does not parse is treated as
        // absent, as php/terrain_paint.php wolf_textures_stored does.
        if (r["layout"].has("wolfTextures"))
        {
            std::string err;
            bool has = false;
            if (WolfTerrainLayers::parse(r["layout"]["wolfTextures"], has, rec.mWolf, err)) rec.mHasWolf = has;
        }
    }
    return rec;
}

const WolfTerrainPaint::Record* WolfTerrainPaint::recordFor(U64 handle) const
{
    auto it = mByHandle.find(handle);
    return it == mByHandle.end() ? nullptr : &it->second;
}

void WolfTerrainPaint::acceptRecord(const LLSD& region_payload)
{
    Record rec = parseRecord(region_payload);
    if (rec.mHandle) mByHandle[rec.mHandle] = rec;
}

// Source: wolfwavezones.cpp fetchCoro — the same adapter shape (getRawAndSuspend, JSON body).
void WolfTerrainPaint::fetchCoro(std::vector<U64> handles)
{
    // <WolfViewer 2026-09-22/> belt and braces: nothing reaches the service off-grid
    if (!WolfGrid::isOnWolfRegionConfirmed()) return;   // [WOLF GRID GATE 2026-10-17/] as refresh() [WOLF VISITOR SEES 2026-10-18/]
    std::string url = std::string(API_URL) + "?handles=";
    for (size_t i = 0; i < handles.size(); ++i)
    {
        if (i) url += ",";
        url += std::to_string(handles[i]);
    }
    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
        std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfTerrainPaint", LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
    // <WolfViewer 2026-09-27> verify the host name too: this request carries the session id.
    LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
    options->setTimeout(20);
    LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
    headers->append(HTTP_OUT_HEADER_ACCEPT, "application/json");
    // <WolfViewer 2026-09-22> Identify ourselves on READS too, not only on writes.
    // wt_authenticate() already validates this pair against the grid presence service
    // (METHOD getagent), so a session from any other grid cannot satisfy it. Reads have
    // always been anonymous, which let anyone pull Wolf Territories' saved layouts.
    // Sending them now costs nothing -- the service ignores headers it does not require
    // -- and is what lets the service START requiring them once enough viewers carry
    // them. Enforcing before then would break every older viewer ON our own grid.
    // [WOLF VISITOR SEES 2026-10-18] Only for our own residents: a hypergrid visitor's session belongs to another grid and is
    // not ours to send anywhere; the read is anonymous for them (as WolfRegionWeather::fetchCoro).
    if (WolfGrid::isOnWolfTerritoriesConfirmed())
    {
        headers->append("X-Wolf-Agent", gAgentID.asString());
        headers->append("X-Wolf-Session", gAgentSessionID.asString());
    }

    LLSD result = adapter->getRawAndSuspend(request, url, options, headers);
    LLSD httpResults = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(httpResults);
    mFetching = false;
    {
        LLViewerRegion* rgn_now = gAgent.getRegion();
        mFetchedForHandle = rgn_now ? rgn_now->getHandle() : 0;
    }
    if (!status)
    {
        mLastError = status.toString();
        LL_WARNS("WolfTerrainPaint") << "fetch failed: " << mLastError << LL_ENDL;
        return;
    }
    LLSD reply;
    if (result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
    {
        reply = json_to_llsd(result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary());
    }
    if (!reply.isMap() || !reply["success"].asBoolean() || !reply["regions"].isArray())
    {
        mLastError = "bad reply";
        LL_WARNS("WolfTerrainPaint") << "fetch: unexpected reply" << LL_ENDL;
        return;
    }
    mByHandle.clear();
    for (const LLSD& r : llsd::inArray(reply["regions"]))
    {
        Record rec = parseRecord(r);
        if (rec.mHandle) mByHandle[rec.mHandle] = rec;
    }
    // A clean working copy must not shadow the newer record; one from a region we have left
    // cannot be saved anywhere (terrain_paint.js refresh, same rule).
    if (mEdit && ((!mEdit->mDirty && !mLiveStroke) || mEdit->mHandle != mFetchedForHandle))
    {
        if (mEdit->mDirty) LL_WARNS("WolfTerrainPaint") << "unsaved ground paint for " << mEdit->mName << " dropped: the region changed" << LL_ENDL;
        mLiveStroke = false;
        mEdit.reset();
    }
    WolfTerrainLayers::instance().onRecordsFetched(mFetchedForHandle);   // [WOLF TERRAIN TEXTURES 2026-10-16]
    mLastError.clear();
    mLastFetchAt = LLFrameTimer::getElapsedSeconds();
    LL_INFOS("WolfTerrainPaint") << "paint records for " << mByHandle.size() << " regions" << LL_ENDL;
}

// [WOLF VISITOR SEES 2026-10-18] The records are keyed by region HANDLE, and a foreign grid's region can have the same
// handle: in the moment after a hypergrid jump, before the new region's features say whose it is, the lenient grid gates
// (wolfgrid.h showsWolfRegion) still answer for the region left behind. A record counts only for the live region it was
// read for (its UUID), so a Wolf layout is never drawn on another grid's region.
static bool wolf_record_is_live_region(const std::string& uuid, U64 handle)
{
    const LLViewerRegion* region = LLWorld::getInstance()->getRegionFromHandle(handle);
    return region && LLUUID(uuid) == region->getRegionID();
}

const WolfTerrainPaint::Record* WolfTerrainPaint::current() const
{
    // [WOLF GRID GATE 2026-10-17] records are keyed by region HANDLE, which a foreign grid's region can share: none off Wolf
    // [WOLF VISITOR SEES 2026-10-18/] off a Wolf REGION (wolfgrid.h showsWolfRegion): a visitor on one sees its paint
    if (!WolfGrid::showsWolfRegion()) return nullptr;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return nullptr;
    auto it = mByHandle.find(rgn->getHandle());
    if (it == mByHandle.end() || !wolf_record_is_live_region(it->second.mUuid, it->first)) return nullptr;   // [WOLF VISITOR SEES 2026-10-18/]
    return &it->second;
}

// ── layers ─────────────────────────────────────────────────────────────────────────────

bool WolfTerrainPaint::layoutFor(U64 handle, const Slot*& textures, const std::vector<Stroke>*& strokes, std::string& key) const
{
    if (mEdit && mEdit->mHandle == handle)
    {
        key = llformat("edit:%u:%d", mEdit->mRev, mEdit->mEnabled ? 1 : 0);
        if (!mEdit->mEnabled) return false;
        textures = mEdit->mTextures;
        strokes = &mEdit->mStrokes;
        return true;
    }
    auto it = mByHandle.find(handle);
    // [WOLF VISITOR SEES 2026-10-18/] a record only for the live region it was read for (wolf_record_is_live_region)
    if (it == mByHandle.end() || !wolf_record_is_live_region(it->second.mUuid, handle)) { key = "none"; return false; }
    const Record& r = it->second;
    key = llformat("v:%d:%d", r.mVersion, r.mEnabled ? 1 : 0);
    if (!r.mStored || !r.mEnabled || r.mStrokes.empty()) return false;
    textures = r.mTextures;
    strokes = &r.mStrokes;
    return true;
}

WolfTerrainPaint::Layer& WolfTerrainPaint::layerFor(LLViewerRegion* regionp)
{
    Layer& L = mLayers[regionp->getHandle()];
    L.mHandle = regionp->getHandle();
    return L;
}

// Source: terrain_paint.js TerrainPaint.cameraIn — the camera in the region's own metres.
bool WolfTerrainPaint::cameraIn(LLViewerRegion* regionp, F32& cx, F32& cy)
{
    if (!regionp) return false;
    const LLVector3 c = LLViewerCamera::getInstance()->getOrigin() - regionp->getOriginAgent();
    if (!c.isFinite()) return false;
    cx = c.mV[VX]; cy = c.mV[VY];
    return true;
}

// Source: terrain_paint.js windowOriginFor — snapped to an eighth of the window so a recentre
// lands on stable texel positions, and held inside the region.
void WolfTerrainPaint::windowOriginFor(const Layer& L, F32 cx, F32 cy, F32& ox, F32& oy)
{
    const F32 gx = L.mWinW / 8.f, gy = L.mWinH / 8.f;
    ox = llclamp(roundf((cx - L.mWinW * 0.5f) / gx) * gx, 0.f, (F32)L.mSizeX - L.mWinW);
    oy = llclamp(roundf((cy - L.mWinH * 0.5f) / gy) * gy, 0.f, (F32)L.mSizeY - L.mWinH);
}

// Source: terrain_paint.js recentre — the camera may roam the inner half before the window
// moves, so a recentre is rare and never oscillates. True = moved, re-bake.
bool WolfTerrainPaint::recentre(Layer& L, F32 cx, F32 cy)
{
    if (!L.mWindowed || L.mMap.empty()) return false;
    const F32 mx = L.mWinX + L.mWinW * 0.5f, my = L.mWinY + L.mWinH * 0.5f;
    if (fabsf(cx - mx) <= L.mWinW * 0.25f && fabsf(cy - my) <= L.mWinH * 0.25f) return false;
    F32 ox, oy;
    windowOriginFor(L, cx, cy, ox, oy);
    if (ox == L.mWinX && oy == L.mWinY) return false;   // pinned against the region edge
    L.mWinX = ox; L.mWinY = oy;
    return true;
}

// Source: terrain_paint.js _fadeWindowEdge — coverage eased to nothing over the outer
// WINDOW_FADE_PX texels, but NOT on a side that is the region's own edge, where a road has to
// meet the neighbour's at full strength. Once per bake; the shader needs no extra uniform.
void WolfTerrainPaint::fadeWindowEdge(Layer& L)
{
    if (!L.mWindowed) return;
    const S32 W = L.mW, H = L.mH, F = WINDOW_FADE_PX;
    const bool west = L.mWinX > 0.f, south = L.mWinY > 0.f;
    const bool east = L.mWinX + L.mWinW < (F32)L.mSizeX, north = L.mWinY + L.mWinH < (F32)L.mSizeY;
    // Captureless on purpose: WINDOW_FADE_PX is a static constant, and Apple clang rejects a
    // capture it does not need (-Werror,-Wunused-lambda-capture) - that failed the w38 mac build.
    auto ease = [](S32 d) { const F32 t = (F32)d / (F32)WINDOW_FADE_PX; return t * t * (3.f - 2.f * t); };
    for (S32 j = 0; j < H; ++j)
    {
        F32 fy = 1.f;
        if (south && j < F) fy = ease(j);
        if (north && H - 1 - j < F) fy = llmin(fy, ease(H - 1 - j));
        const bool in_band_y = fy < 1.f;
        for (S32 i = 0; i < W; ++i)
        {
            // Only the border band is touched: skip the interior of interior rows in one step.
            if (!in_band_y && i == F && W > 2 * F) { i = W - F - 1; continue; }
            F32 f = fy;
            if (west && i < F) f = llmin(f, ease(i));
            if (east && W - 1 - i < F) f = llmin(f, ease(W - 1 - i));
            if (f >= 1.f) continue;
            // [SMOOTH EDGES 2026-10-27] every slot's weight (sections: wolfterrainpaint.h RENDERING)
            for (S32 k = 0; k < SLOTS; ++k)
            {
                U16& a = L.mMap[weightIndex(L, (size_t)j * W + i, k)];
                if (a != 0) a = f32_to_f16(f16_to_f32(a) * f);
            }
        }
    }
    L.mDirtyGL = true;
}

/**
 * Source: terrain_paint.js TerrainPaintLayer.dims + ensureBuffers.
 * <WolfViewer 2026-09-18> One map over the whole region stops working long before a region stops
 * growing: halving px/m to fit 2048 px gives 1 px/m at 2048 m and 1/32 px/m at 51200 m (Wolf
 * Nation), where a 10 m road is a third of a texel - saved, and invisible. Below
 * MAP_MIN_PX_PER_M the map instead becomes a WINDOW at MAP_WINDOW_PX_PER_M that follows the
 * camera (idle -> recentre) and is re-baked from the strokes when the camera nears its edge. A
 * region that fits keeps the whole-region map exactly as before.
 */
void WolfTerrainPaint::ensureBuffers(Layer& L, LLViewerRegion* regionp)
{
    const S32 sx = (S32)regionp->getWidth(), sy = (S32)regionp->getWidth();
    const bool is_main = regionp == gAgent.getRegion();
    const S32 max_side = is_main ? MAP_MAX_PX : MAP_MAX_PX_NEIGHBOUR;
    F32 ppm = MAP_PX_PER_M;
    while ((F32)llmax(sx, sy) * ppm > (F32)max_side) ppm *= 0.5f;
    const bool windowed = ppm < MAP_MIN_PX_PER_M;
    F32 win_w = (F32)sx, win_h = (F32)sy;
    if (windowed)
    {
        ppm = MAP_WINDOW_PX_PER_M;
        win_w = llmin((F32)sx, (F32)max_side / ppm);
        win_h = llmin((F32)sy, (F32)max_side / ppm);
    }
    const S32 w = llmax(1, ll_round(win_w * ppm)), h = llmax(1, ll_round(win_h * ppm));
    if (!L.mMap.empty() && L.mW == w && L.mH == h && L.mSizeX == sx && L.mSizeY == sy) return;
    if (L.mTex) { LLImageGL::deleteTextures(1, &L.mTex); L.mTex = 0; }
    L.mW = w; L.mH = h; L.mPpm = ppm; L.mSizeX = sx; L.mSizeY = sy;
    L.mWindowed = windowed; L.mWinW = win_w; L.mWinH = win_h;
    L.mWinX = 0.f; L.mWinY = 0.f;
    F32 cx, cy;
    if (windowed && cameraIn(regionp, cx, cy)) windowOriginFor(L, cx, cy, L.mWinX, L.mWinY);
    L.mMap.assign((size_t)w * h * 8, 0);   // two RGBA sections (wolfterrainpaint.h RENDERING)
    L.mSDist.clear(); L.mSAlong.clear(); L.mSLat.clear();
    L.mSBoxSet = false;
    L.mLive = false;
    L.mDirtyGL = true;
}

void WolfTerrainPaint::ensureScratch(Layer& L)
{
    const size_t n = (size_t)L.mW * L.mH;
    if (L.mSDist.size() == n) return;
    L.mSDist.assign(n, std::numeric_limits<F32>::infinity());
    L.mSAlong.assign(n, 0.f);
    L.mSLat.assign(n, 0.f);
    L.mSBoxSet = false;
}

void WolfTerrainPaint::clearScratch(Layer& L)
{
    if (!L.mSBoxSet || L.mSDist.empty()) { L.mSBoxSet = false; return; }
    const Box& b = L.mSBox;
    for (S32 j = b.y0; j < b.y1; ++j)
    {
        std::fill(L.mSDist.begin() + (size_t)j * L.mW + b.x0, L.mSDist.begin() + (size_t)j * L.mW + b.x1, std::numeric_limits<F32>::infinity());
    }
    L.mSBoxSet = false;
}

// [SWIM BUBBLES 2026-11-02]
void WolfTerrainPaint::appendWaterPlanes(std::vector<LLVOWater*>& out) const
{
    for (const auto& kv : mLayers)
    {
        for (const LLPointer<LLVOWater>& w : kv.second.mWater)
        {
            if (w.notNull() && !w->isDead()) out.push_back(w.get());
        }
    }
}

bool WolfTerrainPaint::waterAt(const LLVector3& pos_agent, F32& out_surface_agent_z, bool depth_test) const
{
    for (const auto& kv : mLayers)
    {
        const Layer& L = kv.second;
        if (L.mWaterStrokes.empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(kv.first);
        if (!rgn) continue;
        const LLVector3 origin = rgn->getOriginAgent();
        const F32 px = pos_agent.mV[VX] - origin.mV[VX];
        const F32 py = pos_agent.mV[VY] - origin.mV[VY];
        const F32 pz = pos_agent.mV[VZ] - origin.mV[VZ];
        for (const Stroke& s : L.mWaterStrokes)
        {
            const size_t n = s.mPoints.size() / 2;
            if (n == 0 || s.mZ.size() != n) continue;
            const F32 half = clampWidth(s.mWidth) * 0.5f;
            const F32 half2 = half * half;
            const F32 depth = llclamp(s.mDepth, 0.05f, 20.f);
            if (n == 1)
            {
                const F32 dx = px - s.mPoints[0], dy = py - s.mPoints[1];
                if (dx * dx + dy * dy > half2) continue;
                const F32 surf = s.mZ[0];
                if (!depth_test || (pz <= surf && pz >= surf - depth))
                {
                    out_surface_agent_z = origin.mV[VZ] + surf;
                    return true;
                }
                continue;
            }
            for (size_t i = 1; i < n; ++i)
            {
                const F32 ax = s.mPoints[(i - 1) * 2], ay = s.mPoints[(i - 1) * 2 + 1];
                const F32 bx = s.mPoints[i * 2], by = s.mPoints[i * 2 + 1];
                const F32 dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
                const F32 t = l2 > 1e-8f ? llclamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.f, 1.f) : 0.f;
                const F32 qx = ax + dx * t - px, qy = ay + dy * t - py;
                if (qx * qx + qy * qy > half2) continue;
                const F32 surf = s.mZ[i - 1] + (s.mZ[i] - s.mZ[i - 1]) * t;
                if (!depth_test || (pz <= surf && pz >= surf - depth))
                {
                    out_surface_agent_z = origin.mV[VZ] + surf;
                    return true;
                }
            }
        }
    }
    return false;
}

F32 WolfTerrainPaint::waterDistance(const LLVector3& pos_agent, bool& out_inside) const
{
    out_inside = false;
    F32 best = 1e9f;
    for (const auto& kv : mLayers)
    {
        const Layer& L = kv.second;
        if (L.mWaterStrokes.empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(kv.first);
        if (!rgn) continue;
        const LLVector3 origin = rgn->getOriginAgent();
        const F32 px = pos_agent.mV[VX] - origin.mV[VX];
        const F32 py = pos_agent.mV[VY] - origin.mV[VY];
        const F32 pz = pos_agent.mV[VZ] - origin.mV[VZ];
        for (const Stroke& s : L.mWaterStrokes)
        {
            const size_t n = s.mPoints.size() / 2;
            if (n == 0 || s.mZ.size() != n) continue;
            const F32 half = clampWidth(s.mWidth) * 0.5f;
            const F32 depth = llclamp(s.mDepth, 0.05f, 20.f);
            if (n == 1)
            {
                const F32 dxy = llmax(0.f, hypotf(s.mPoints[0] - px, s.mPoints[1] - py) - half);
                const F32 surf = s.mZ[0];
                if (dxy == 0.f && pz <= surf && pz >= surf - depth)
                {
                    out_inside = true;
                    return 0.f;
                }
                const F32 dz = llmax(0.f, pz - surf);
                best = llmin(best, hypotf(dxy, dz));
                continue;
            }
            for (size_t i = 1; i < n; ++i)
            {
                const F32 ax = s.mPoints[(i - 1) * 2], ay = s.mPoints[(i - 1) * 2 + 1];
                const F32 bx = s.mPoints[i * 2], by = s.mPoints[i * 2 + 1];
                const F32 dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
                const F32 t = l2 > 1e-8f ? llclamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.f, 1.f) : 0.f;
                const F32 dxy = llmax(0.f, hypotf(ax + dx * t - px, ay + dy * t - py) - half);
                const F32 surf = s.mZ[i - 1] + (s.mZ[i] - s.mZ[i - 1]) * t;
                if (dxy == 0.f && pz <= surf && pz >= surf - depth)
                {
                    out_inside = true;
                    return 0.f;
                }
                const F32 dz = llmax(0.f, pz - surf);
                best = llmin(best, hypotf(dxy, dz));
            }
        }
    }
    return best;
}

void WolfTerrainPaint::killWater(Layer& L)
{
    for (LLPointer<LLVOWater>& w : L.mWater)
    {
        if (w.notNull() && !w->isDead()) gObjectList.killObject(w);
    }
    L.mWater.clear();
    L.mWaterStrokes.clear();
    L.mWaterKey.clear();
    if (L.mLiveWaterObj.notNull() && !L.mLiveWaterObj->isDead()) gObjectList.killObject(L.mLiveWaterObj);
    L.mLiveWaterObj = nullptr;
    L.mLiveWaterSig.clear();
}

/**
 * The water strokes that survive the erase strokes (and any live erase drag), in order,
 * built as smooth round-capped terrain-conforming LLVOWater ribbon/pond meshes.
 */
void WolfTerrainPaint::rebuildWater(Layer& L, LLViewerRegion* regionp, const std::vector<Stroke>& strokes)
{
    for (LLPointer<LLVOWater>& w : L.mWater)
    {
        if (w.notNull() && !w->isDead()) gObjectList.killObject(w);
    }
    L.mWater.clear();
    L.mWaterStrokes.clear();
    L.mWaterKey.clear();

    std::vector<const Stroke*> water;
    for (const Stroke& s : strokes)
    {
        if (s.mSlot == -2) { water.push_back(&s); continue; }
        if (s.mSlot == -1)
        {
            for (S32 i = (S32)water.size() - 1; i >= 0; --i)
            {
                if (waterIntersects(*water[i], s)) water.erase(water.begin() + i);
            }
        }
    }
    if (L.mLive && L.mLiveStroke.mSlot == -1)
    {
        for (S32 i = (S32)water.size() - 1; i >= 0; --i)
        {
            if (waterIntersects(*water[i], L.mLiveStroke)) water.erase(water.begin() + i);
        }
    }

    size_t stroke_idx = 0;
    for (const Stroke* sp : water)
    {
        const Stroke& s = *sp;
        std::vector<std::shared_ptr<LLVOWater::ConformingMesh>> meshes;
        F32 flow = 0.18f;
        build_water_meshes(regionp, s, stroke_idx++, meshes, flow);
        if (meshes.empty()) continue;
        L.mWaterStrokes.push_back(s);
        for (const auto& mesh : meshes)
        {
            if ((S32)L.mWater.size() >= MAX_WATER_PLANES)
            {
                LL_WARNS("WolfTerrainPaint") << "water: " << MAX_WATER_PLANES << " meshes reached in region " << L.mHandle << " — the remaining water strokes are not drawn" << LL_ENDL;
                return;
            }
            LLVOWater* waterp = (LLVOWater*)gObjectList.createObjectViewer(LLViewerObject::LL_VO_WATER, regionp);
            if (!waterp) return;
            waterp->setConformingMesh(mesh, flow);
            waterp->setBoundedWaterDepth(llclamp(s.mDepth, 0.05f, 20.f));
            waterp->mbCanSelect = false;
            gPipeline.createObject(waterp);
            gObjectList.updateActive(waterp);
            L.mWater.push_back(waterp);
        }
    }
}

void WolfTerrainPaint::updateLiveWater(Layer& L, LLViewerRegion* regionp)
{
    LLViewerRegion* agent_rgn = gAgent.getRegion();
    if (!mLiveStroke || !mLiveIsWater || !regionp || regionp != agent_rgn)
    {
        if (L.mLiveWaterObj.notNull() && !L.mLiveWaterObj->isDead()) gObjectList.killObject(L.mLiveWaterObj);
        L.mLiveWaterObj = nullptr;
        L.mLiveWaterSig.clear();
        return;
    }
    const size_t n = mLiveWater.mPoints.size() / 2;
    if (n == 0 || mLiveWater.mZ.size() != n) return;
    const F32 lx = mLiveWater.mPoints[(n - 1) * 2];
    const F32 ly = mLiveWater.mPoints[(n - 1) * 2 + 1];
    const F32 lz = mLiveWater.mZ[n - 1];
    const std::string sig = llformat("%d:%.2f:%.2f:%.2f:%.2f:%.2f:%.2f",
                                     (S32)n, lx, ly, lz, mLiveWater.mWidth, mLiveWater.mDepth, mLiveWater.mLevel);
    if (sig == L.mLiveWaterSig && L.mLiveWaterObj.notNull() && !L.mLiveWaterObj->isDead()) return;
    L.mLiveWaterSig = sig;

    std::vector<std::shared_ptr<LLVOWater::ConformingMesh>> meshes;
    F32 flow = 0.18f;
    build_water_meshes(regionp, mLiveWater, L.mWaterStrokes.size(), meshes, flow);
    if (meshes.empty()) return;
    if (L.mLiveWaterObj.isNull() || L.mLiveWaterObj->isDead())
    {
        LLVOWater* waterp = (LLVOWater*)gObjectList.createObjectViewer(LLViewerObject::LL_VO_WATER, regionp);
        if (!waterp) return;
        waterp->setConformingMesh(meshes[0], flow);
        waterp->setBoundedWaterDepth(llclamp(mLiveWater.mDepth, 0.05f, 20.f));
        waterp->mbCanSelect = false;
        gPipeline.createObject(waterp);
        gObjectList.updateActive(waterp);
        L.mLiveWaterObj = waterp;
    }
    else
    {
        L.mLiveWaterObj->setConformingMesh(meshes[0], flow);
        L.mLiveWaterObj->setBoundedWaterDepth(llclamp(mLiveWater.mDepth, 0.05f, 20.f));
        gObjectList.updateActive(L.mLiveWaterObj);
    }
}

std::string WolfTerrainPaint::texSig(const std::string& key, const Slot* textures, const std::vector<Stroke>& strokes)
{
    S32 n = 0; size_t pts = 0;
    for (const Stroke& s : strokes) if (s.mSlot >= -1) { ++n; pts += s.mPoints.size(); }
    // The edit REVISION is dropped: it moves on every water/grass stroke, undo and toggle, none of
    // which should rebake the map (the counts and tiles catch the ones that should). terrain_paint.js same.
    std::string base = key;
    if (key.rfind("edit:", 0) == 0) base = "edit:" + key.substr(key.find_last_of(':') + 1);
    std::string sig = base + llformat("|%d|%d|", n, (S32)pts);
    for (S32 i = 0; i < SLOTS; ++i) sig += textures[i].mId.isNull() ? "0," : llformat("%.3f%c,", clampScale(textures[i].mScale), textures[i].mWorld ? 'w' : 'r');
    return sig;
}

void WolfTerrainPaint::releaseLayer(Layer& L)
{
    killWater(L);
    L.mTexSig.clear();
    if (L.mTex) { LLImageGL::deleteTextures(1, &L.mTex); L.mTex = 0; }
    L.mMap.clear();
    L.mSDist.clear(); L.mSAlong.clear(); L.mSLat.clear();
    L.mSBoxSet = false;
    L.mHasPaint = false;
    L.mBaking = false;
    L.mPending.clear();
    L.mLive = false;
    L.mDirtyGL = false;
    for (S32 i = 0; i < SLOTS; ++i) { L.mUsed[i] = false; L.mPalette[i] = nullptr; }
    L.mW = L.mH = 0;
}

void WolfTerrainPaint::setPalette(Layer& L, const Slot* textures, bool& bakeChanged)
{
    bakeChanged = false;
    for (S32 i = 0; i < SLOTS; ++i)
    {
        const Slot& s = textures[i];
        const F32 scale = s.mId.isNull() ? 4.f : clampScale(s.mScale);
        const bool world = s.mId.isNull() ? true : s.mWorld;
        if (scale != L.mScales[i]) { L.mScales[i] = scale; if (L.mUsed[i]) bakeChanged = true; }
        if (world != L.mWorld[i]) { L.mWorld[i] = world; if (L.mUsed[i]) bakeChanged = true; }
        if (s.mId.isNull())
        {
            L.mPalette[i] = nullptr;
            continue;
        }
        if (L.mPalette[i].notNull() && L.mPalette[i]->getID() == s.mId) continue;
        // Source: llvlcomposition.cpp:75 — a terrain texture is fetched at BOOST_TERRAIN so it
        // arrives at full detail and stays resident.
        LLPointer<LLViewerFetchedTexture> tex = LLViewerTextureManager::getFetchedTexture(s.mId, FTT_DEFAULT, true, LLGLTexture::BOOST_TERRAIN);
        if (tex.notNull())
        {
            tex->setBoostLevel(LLGLTexture::BOOST_TERRAIN);
            tex->setAddressMode(LLTexUnit::TAM_WRAP);
        }
        L.mPalette[i] = tex;
    }
}

void WolfTerrainPaint::startBake(Layer& L, const std::vector<Stroke>& strokes)
{
    L.mLive = false;
    std::fill(L.mMap.begin(), L.mMap.end(), 0);
    for (S32 i = 0; i < SLOTS; ++i) L.mUsed[i] = false;
    for (const Stroke& s : strokes) if (s.mSlot >= 0 && s.mSlot < SLOTS) L.mUsed[s.mSlot] = true;
    L.mPending.clear();
    for (const Stroke& s : strokes) if (s.mSlot >= -1) L.mPending.push_back(s);
    L.mHasPaint = !L.mPending.empty();
    L.mPendingIndex = 0;
    L.mBaking = !L.mPending.empty();
    L.mDirtyGL = true;
}

// Source: terrain_paint.js rebake — chunked so a long list does not stall the frame.
void WolfTerrainPaint::bakeSlice(Layer& L, F64 budget_secs)
{
    if (!L.mBaking) return;
    ensureScratch(L);
    const F64 t0 = LLFrameTimer::getElapsedSeconds();
    while (L.mPendingIndex < L.mPending.size() && (F64)LLFrameTimer::getElapsedSeconds() - t0 < budget_secs)
    {
        rasterStroke(L, L.mPending[L.mPendingIndex]);
        ++L.mPendingIndex;
    }
    L.mDirtyGL = true;
    if (L.mPendingIndex >= L.mPending.size())
    {
        L.mBaking = false;
        L.mPending.clear();
        fadeWindowEdge(L);   // <WolfViewer 2026-09-18/> Source: terrain_paint.js rebake
        ++mBakes;
        if (L.mHandle != (gAgent.getRegion() ? gAgent.getRegion()->getHandle() : 0))
        {
            // A neighbour is not painted on: its scratch (12 bytes a texel) can go.
            L.mSDist.clear(); L.mSAlong.clear(); L.mSLat.clear();
            L.mSBoxSet = false;
        }
    }
}

WolfTerrainPaint::Box WolfTerrainPaint::bbox(const Layer& L, const F32* pts, size_t n, F32 w) const
{
    Box b;
    F32 minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    for (size_t k = 0; k + 1 < n; k += 2)
    {
        const F32 x = (pts[k] - L.mWinX) * L.mPpm, y = (pts[k + 1] - L.mWinY) * L.mPpm;
        minX = llmin(minX, x); maxX = llmax(maxX, x);
        minY = llmin(minY, y); maxY = llmax(maxY, y);
    }
    if (minX > maxX) return b;
    const F32 pad = w * L.mPpm * 0.5f + 2.f;
    b.x0 = llmax(0, (S32)floorf(minX - pad));
    b.y0 = llmax(0, (S32)floorf(minY - pad));
    b.x1 = llmin(L.mW, (S32)ceilf(maxX + pad));
    b.y1 = llmin(L.mH, (S32)ceilf(maxY + pad));
    return b;
}

void WolfTerrainPaint::unionBox(Box& a, bool& a_set, const Box& b)
{
    if (b.empty()) return;
    if (!a_set) { a = b; a_set = true; return; }
    a.x0 = llmin(a.x0, b.x0); a.y0 = llmin(a.y0, b.y0);
    a.x1 = llmax(a.x1, b.x1); a.y1 = llmax(a.y1, b.y1);
}

/**
 * Source: terrain_paint.js _rasterSegment — every pixel within the round-capped band records the
 * segment it is NEAREST to (distance, metres along the stroke = cum + the projection, and the
 * across-fraction: 0 at the left edge of travel, 1 at the right). Keep in step.
 * [2026-10-29 ticket 355] `square`: the band is a square brush on the region's grid swept along
 * the segment, and the distance is square_seg_dist (the larger of the east-west and north-south
 * distances), so composite()'s feather follows the square's sides. The bounding box needs no
 * change: the square reaches R along each axis, as the round brush does. Along and across are
 * still taken from the line itself (a "road" texture runs along the stroke either way).
 */
bool WolfTerrainPaint::rasterSegment(Layer& L, F32 x0, F32 y0, F32 x1, F32 y1, F32 w, F32 cum, bool square, Box& out)
{
    const F32 seg[4] = { x0, y0, x1, y1 };
    out = bbox(L, seg, 4, w);
    if (out.empty()) return false;
    const F32 ppm = L.mPpm;
    const S32 W = L.mW;
    const F32 dx = x1 - x0, dy = y1 - y0;
    const F32 len2 = dx * dx + dy * dy;
    const F32 len = sqrtf(len2);
    const F32 px = 1.f / ppm;
    const F32 R = w * 0.5f;
    // Narrow strokes: ensure at least a half-texel effective radius plus a half-texel outer AA border so any stroke hits texel centres cleanly.
    const F32 R_eff = llmax(R, 0.5f * px);
    const F32 R_out = R_eff + 0.5f * px;
    for (S32 j = out.y0; j < out.y1; ++j)
    {
        const F32 py = ((F32)j + 0.5f) / ppm + L.mWinY;
        const F32 ry = py - y0;
        for (S32 i = out.x0; i < out.x1; ++i)
        {
            const F32 px_m = ((F32)i + 0.5f) / ppm + L.mWinX;
            const F32 rx = px_m - x0;
            F32 t = 0.f, nx = rx, ny = ry, lateral;
            if (len2 > 1e-9f)
            {
                t = llclamp((rx * dx + ry * dy) / len2, 0.f, 1.f);
                nx = rx - t * dx; ny = ry - t * dy;
                lateral = (dx * ry - dy * rx) / len;   // signed: left of travel positive
            }
            else
            {
                lateral = ry;                           // a dab: no direction, face north
            }
            const F32 dist = square ? square_seg_dist(rx, ry, dx, dy) : sqrtf(nx * nx + ny * ny);
            if (dist >= R_out) continue;
            const size_t p = (size_t)j * W + i;
            // Ties stay with the segment processed first (the earlier one along the stroke).
            if (dist >= L.mSDist[p]) continue;
            L.mSDist[p] = dist;
            L.mSAlong[p] = cum + t * len;
            L.mSLat[p] = lateral;
        }
    }
    unionBox(L.mSBox, L.mSBoxSet, out);
    return true;
}

/**
 * Source: terrain_paint.js _composite — coverage feathers over the outer FEATHER_FRAC of the
 * half-width (at least FEATHER_MIN_PX map texels).
 *
 * [SMOOTH EDGES 2026-10-27, ticket 262] Every texel keeps a WEIGHT per slot instead of one owner.
 * A stroke of slot s with geometric coverage f (1 in the body, eased to 0 over the feather) and
 * opacity o lays itself over what is there: every other slot's weight is scaled by (1 - f) and
 * slot s becomes w_s · (1 - f) + f · o. In the body (f = 1) that is exactly the rule since
 * 2026-09-11 — the brush decides ownership, opacity only how much ground shows through (a 70%
 * road over grass is 70% road and 30% ground) — and across the feather the old paint and the new
 * now cross-fade, where the single owner per texel used to switch in 0.25 m steps along every
 * seam between two textures (the jagged edge of ticket 262). An erase stroke scales every weight
 * by (1 - f · o), as it scaled the coverage. The weights never add up to more than 1.
 *
 * Section 0 (along-phase, across) belongs to the last "road" stroke over the texel; a world-grid
 * stroke and an erase leave it as it is, so a road keeps its texture coordinates under them.
 */
void WolfTerrainPaint::composite(Layer& L, const Box& bb, const Stroke& s, const std::vector<U16>& src, std::vector<U16>& dst)
{
    const S32 W = L.mW;
    const F32 w = clampWidth(s.mWidth);
    const F32 o = clampOpacity(s.mOpacity);
    const F32 px = 1.f / L.mPpm;
    const F32 R = w * 0.5f;
    const F32 R_eff = llmax(R, 0.5f * px);
    const F32 R_out = R_eff + 0.5f * px;
    // Clamp the feather against R_out - 0.5*px so narrow strokes keep a full-opacity core on the centreline.
    const F32 fe = llmin(llmax(FEATHER_MIN_PX * px, R_eff * FEATHER_FRAC + 0.5f * px), R_out - 0.5f * px);
    const bool erase = s.mSlot < 0;
    const F32 tile = erase ? 4.f : L.mScales[s.mSlot];
    const bool world = !erase && L.mWorld[s.mSlot];
    const bool same = &src == &dst;
    const size_t sec1 = (size_t)W * L.mH * 4;   // section 1 starts here
    for (S32 j = bb.y0; j < bb.y1; ++j)
    {
        for (S32 i = bb.x0; i < bb.x1; ++i)
        {
            const size_t p = (size_t)j * W + i, d0 = p * 4, d1 = sec1 + p * 4;
            if (!same)
            {
                for (S32 c4 = 0; c4 < 4; ++c4) { dst[d0 + c4] = src[d0 + c4]; dst[d1 + c4] = src[d1 + c4]; }
            }
            const F32 dist = L.mSDist[p];
            F32 f = 0.f;                        // geometric coverage: 1 in the body, feathered at the edge
            if (dist < R_out)
            {
                f = llmin((R_out - dist) / fe, 1.f);
                f = f * f * (3.f - 2.f * f);    // smoothstep
            }
            const F32 c = f * o;                // what this stroke lays down
            if (c <= 0.002f) continue;
            const F32 keep = erase ? 1.f - c : 1.f - f;   // what is left of the paint already there
            for (S32 k = 0; k < SLOTS; ++k)
            {
                const size_t wi = weightIndex(L, p, k);
                F32 wk = f16_to_f32(src[wi]) * keep;
                if (k == s.mSlot) wk += c;
                dst[wi] = f32_to_f16(llclamp(wk, 0.f, 1.f));
            }
            if (!erase && !world)
            {
                const F32 along = L.mSAlong[p] / tile;
                dst[d0]     = f32_to_f16(along - floorf(along));   // fract: the shader unwraps it
                dst[d0 + 1] = f32_to_f16((R_eff - L.mSLat[p]) / tile); // left edge of travel 0, right edge w/tile
            }
        }
    }
}

bool WolfTerrainPaint::rasterPolyline(Layer& L, const std::vector<F32>& p, F32 w, bool square, Box& out)
{
    bool set = false; Box seg; out = Box();
    F32 cum = 0.f;
    if (p.size() == 2)
    {
        if (rasterSegment(L, p[0], p[1], p[0], p[1], w, 0.f, square, seg)) unionBox(out, set, seg);
        return set;
    }
    for (size_t k = 2; k + 1 < p.size(); k += 2)
    {
        if (rasterSegment(L, p[k - 2], p[k - 1], p[k], p[k + 1], w, cum, square, seg)) unionBox(out, set, seg);
        cum += sqrtf((p[k] - p[k - 2]) * (p[k] - p[k - 2]) + (p[k + 1] - p[k - 1]) * (p[k + 1] - p[k - 1]));
    }
    return set;
}

void WolfTerrainPaint::rasterStroke(Layer& L, const Stroke& s)
{
    if (s.mPoints.size() < 2) return;
    ensureScratch(L);
    clearScratch(L);
    Box box;
    if (rasterPolyline(L, s.mPoints, clampWidth(s.mWidth), s.mSquare, box)) composite(L, box, s, L.mMap, L.mMap);
}

bool WolfTerrainPaint::layerReady(const Layer& L, LLViewerRegion* regionp) const
{
    // A bake in progress still shows (the map fills in stroke by stroke, as terrain_paint.js
    // uploads its live copy every 150 ms); only the palette and the ground gate it.
    if (!L.mHasPaint || L.mMap.empty()) return false;
    for (S32 i = 0; i < SLOTS; ++i)
    {
        if (!L.mUsed[i]) continue;
        if (L.mPalette[i].isNull() || L.mPalette[i]->isMissingAsset() || !L.mPalette[i]->hasGLTexture()) return false;
    }
    // "Drawn after the normal terrain textures have rezzed": the region's own detail textures
    // must be in (lldrawpoolterrain.cpp binds compp->mDetailTextures[i]).
    LLVLComposition* compp = regionp->getComposition();
    if (compp)
    {
        for (S32 i = 0; i < LLVLComposition::ASSET_COUNT; ++i)
        {
            LLViewerFetchedTexture* d = compp->mDetailTextures[i];
            if (d && !d->hasGLTexture()) return false;
        }
    }
    return true;
}

// Source: wolfwaterfield.cpp upload — a raw GL texture through LLImageGL::setManualImage; RGBA16F
// half floats here, no mips (the texels carry a wrapped phase and a coordinate a mip would
// average). [SMOOTH EDGES 2026-10-27] The two sections are stacked: mW x 2·mH. The shader reads
// it with texelFetch only and does its own bilinear blend inside one section, so the filter
// set here never mixes the sections.
void WolfTerrainPaint::upload(Layer& L)
{
    if (L.mMap.empty()) return;
    // [VK S6 2026-11-26] in Vulkan-owned memory when the Vulkan renderer runs (LLImageGL::wolfVkManualImage2D), else as before
    LLImageGL::wolfVkManualImage2D(L.mTex, GL_RGBA16F, L.mW, L.mH * 2, GL_RGBA, GL_HALF_FLOAT, L.mMap.data());
    gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
    gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    L.mDirtyGL = false;
    L.mLastUpload = LLFrameTimer::getElapsedSeconds();
}

void WolfTerrainPaint::bind(LLGLSLShader* shader, LLViewerRegion* regionp)
{
    static LLStaticHashedString s_on("wolf_paint_on");
    static LLStaticHashedString s_size("wolf_paint_size");
    static LLStaticHashedString s_origin("wolf_paint_origin");
    if (!shader || !regionp) return;
    auto it = mLayers.find(regionp->getHandle());
    Layer* L = it == mLayers.end() ? nullptr : &it->second;
    // [WOLF GRID GATE 2026-10-17] a layer is keyed by region HANDLE, which a foreign grid's region can share: off Wolf no
    // paint is drawn (as wolfterrainlayers.cpp bind), whatever is still cached
    if (!L || !WolfGrid::showsWolfRegion() || !layerReady(*L, regionp))   // [WOLF VISITOR SEES 2026-10-18/] visitors too
    {
        shader->uniform1f(s_on, 0.f);
        return;
    }
    // Upload when dirty; while a bake is still running, at most every 150 ms (a 2048² map is 16 MB).
    if (!L->mTex || (L->mDirtyGL && (!L->mBaking || (F64)LLFrameTimer::getElapsedSeconds() - L->mLastUpload > 0.15))) upload(*L);
    S32 unit = shader->enableTexture(LLShaderMgr::WOLF_PAINT_MAP);
    if (unit > -1) gGL.getTexUnit(unit)->bindManual(LLTexUnit::TT_TEXTURE, L->mTex);
    for (S32 i = 0; i < SLOTS; ++i)
    {
        S32 u = shader->enableTexture((S32)LLShaderMgr::WOLF_PAINT_TEX0 + i);
        if (u < 0) continue;
        LLViewerTexture* tex = (L->mPalette[i].notNull() && L->mPalette[i]->hasGLTexture())
            ? (LLViewerTexture*)L->mPalette[i].get() : (LLViewerTexture*)LLViewerFetchedTexture::sDefaultDiffuseImagep.get();
        gGL.getTexUnit(u)->bind(tex);
        gGL.getTexUnit(u)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    }
    shader->uniform1f(s_on, 1.f);
    // <WolfViewer 2026-09-18> Source: terrain_manager.js _refreshPaintUniforms — the map covers
    // the layer's WINDOW, which is the whole region (origin 0,0) unless the region is too big
    // for one map. World-grid slots tile from region_xy itself here, so they need no correction.
    shader->uniform2f(s_origin, L->mWinX, L->mWinY);
    shader->uniform2f(s_size, L->mWinW, L->mWinH);
    // World-grid slots: tile size and the region-origin phase of each tile so the texture
    // continues across a region border (lldrawpoolterrain.cpp:262-263, as the detail offset).
    static LLStaticHashedString s_mode("wolf_paint_mode");
    static LLStaticHashedString s_tile("wolf_paint_tile");
    static LLStaticHashedString s_offx("wolf_paint_offx");
    static LLStaticHashedString s_offy("wolf_paint_offy");
    const LLVector3d origin = regionp->getOriginGlobal();
    F32 mode[SLOTS], tile[SLOTS], offx[SLOTS], offy[SLOTS];
    for (S32 i = 0; i < SLOTS; ++i)
    {
        const F32 t = llmax(L->mScales[i], 0.01f);
        mode[i] = L->mWorld[i] ? 1.f : 0.f;
        tile[i] = t;
        offx[i] = (F32)fmod(origin.mdV[VX], (F64)t);
        offy[i] = (F32)fmod(origin.mdV[VY], (F64)t);
    }
    shader->uniform1fv(s_mode, SLOTS, mode);
    shader->uniform1fv(s_tile, SLOTS, tile);
    shader->uniform1fv(s_offx, SLOTS, offx);
    shader->uniform1fv(s_offy, SLOTS, offy);
}

void WolfTerrainPaint::unbind(LLGLSLShader* shader)
{
    if (!shader) return;
    shader->disableTexture(LLShaderMgr::WOLF_PAINT_MAP);
    for (S32 i = 0; i < SLOTS; ++i) shader->disableTexture((S32)LLShaderMgr::WOLF_PAINT_TEX0 + i);
}

void WolfTerrainPaint::idle()
{
    if (!WolfGrid::showsWolfRegion())   // [WOLF VISITOR SEES 2026-10-18/] the region underfoot: visitors on a Wolf region too
    {
        // [WOLF GRID GATE 2026-10-17] leaving Wolf lets the baked layers go (their GL buffers too); the records and any
        // unsaved draft are kept for the way back, where the loop below rebuilds the layers.
        for (auto& kv : mLayers) releaseLayer(kv.second);
        mLayers.clear();
        return;
    }
    LLViewerRegion* agent_rgn = gAgent.getRegion();
    if (!agent_rgn) return;
    const F64 now = LLFrameTimer::getElapsedSeconds();
    // <WolfViewer 2026-09-23> ...or when a neighbour connects or drops (wolfwavezones.cpp idle, same
    // rule). The neighbour set is sorted from the whole region list, so it is compared once a second.
    bool neighbours_changed = false;
    if (now >= mNextNeighbourCheck)
    {
        mNextNeighbourCheck = now + 1.0;
        // An empty set (no region yet) makes refresh() return before recording it.
        const std::vector<U64> handles = neighbourHandles();
        neighbours_changed = !handles.empty() && handles != mRequestedHandles;
    }
    if (agent_rgn->getHandle() != mFetchedForHandle || now >= mNextRefresh || neighbours_changed) refresh();
    const bool check_windows = now >= mNextWindowCheck;
    if (check_windows) mNextWindowCheck = now + WINDOW_CHECK_SECS;

    // Every region in the world with a record gets a layer. The paint MAP rebakes (a slice per
    // frame) only when a texture stroke or a tile changed (texSig); the water planes rebuild
    // when anything changed (key); regions that left the world lose theirs.
    std::set<U64> alive;
    for (LLViewerRegion* rgn : LLWorld::getInstance()->getRegionList())
    {
        if (!rgn || !rgn->isAlive()) continue;
        alive.insert(rgn->getHandle());
        const Slot* textures = nullptr;
        const std::vector<Stroke>* strokes = nullptr;
        std::string key;
        const bool has = layoutFor(rgn->getHandle(), textures, strokes, key);
        if (!has)
        {
            auto it = mLayers.find(rgn->getHandle());
            if (it != mLayers.end() && it->second.mKey != key) { releaseLayer(it->second); it->second.mKey = key; }
            continue;
        }
        Layer& L = layerFor(rgn);
        L.mKey = key;
        // <WolfViewer 2026-10-02> A stored record is replaced only whole, from the service, with a
        // new version (fetch / save: mByHandle[...] = parseRecord), so its key names its content
        // and the signature is reused until the key changes. The working copy changes under one
        // key while it is painted, so it is still signed every frame.
        const bool editing = key.rfind("edit:", 0) == 0;
        const std::string sig = (editing || L.mTexSig.empty() || L.mSigKey != key)
                              ? texSig(key, textures, *strokes) : L.mTexSig;
        L.mSigKey = key;
        // <WolfViewer 2026-09-18> Source: terrain_paint.js TerrainPaint.tick — keep a windowed
        // map under the camera; looked at twice a second, never while a brush drag is writing
        // into it. Same strokes, new window: clearing the signature forces the re-bake below.
        F32 cam_x, cam_y;
        if (check_windows && L.mWindowed && !L.mLive && cameraIn(rgn, cam_x, cam_y) && recentre(L, cam_x, cam_y))
        {
            L.mTexSig.clear();
        }
        if (L.mTexSig != sig)
        {
            L.mTexSig = sig;
            ensureBuffers(L, rgn);
            bool scale_changed = false;
            setPalette(L, textures, scale_changed);
            startBake(L, *strokes);
        }
        std::string water_key = key;
        if (L.mLive && L.mLiveStroke.mSlot == -1)
        {
            std::string erase_mask = "|le:";
            for (const Stroke& s : *strokes)
            {
                if (s.mSlot == -2) erase_mask.push_back(waterIntersects(s, L.mLiveStroke) ? '1' : '0');
            }
            water_key += erase_mask;
        }
        if (L.mWaterKey != water_key)
        {
            rebuildWater(L, rgn, *strokes);
            L.mWaterKey = water_key;
        }
        updateLiveWater(L, rgn);
        if (L.mBaking) bakeSlice(L, 0.006);
        // Keep the palette wanted at full detail while it is on the ground.
        for (S32 i = 0; i < SLOTS; ++i)
        {
            if (L.mUsed[i] && L.mPalette[i].notNull()) L.mPalette[i]->addTextureStats(1024.f * 1024.f);
        }
    }
    for (auto it = mLayers.begin(); it != mLayers.end();)
    {
        if (alive.count(it->first) == 0) { releaseLayer(it->second); it = mLayers.erase(it); }
        else ++it;
    }
}

// ── rights (courtesy copy of the service's rule) ───────────────────────────────────────

bool WolfTerrainPaint::canEditAll() const
{
    // Source: llviewerregion.cpp canManageEstate — godlike || estate manager || region owner.
    return gAgent.canManageEstate();
}

// Source: php/terrain_paint.php paint_brush_on_own_land — every land tile the square of half-side w/2
// around the point touches must be the agent's own. [2026-10-12] was nine sample points (centre, axis
// points, corners): a brush is up to 64 m across, so those stepped over whole 4 m tiles inside it.
// [ticket 1021] Group land counts too when the agent's role in one of its groups has "Edit terrain"
// (GP_LAND_ALLOW_EDIT_LAND) - the simulator's own terraform rule (OpenSim PermissionsModule.cs:2062-2064
// CanTerraformLand) and Firestorm's (lltoolbrush.cpp:687 isParcelOwnedByAgent(parcel, GP_LAND_ALLOW_EDIT_LAND)),
// as php/grid_rights.php wt_owned_tiles now applies it. The overlay marks a tile PARCEL_GROUP for any group the
// agent is in (LandManagementModule.cs:1497) without saying which, so "any of my groups" is the courtesy test
// here and the service decides exactly.
static bool wolf_paint_group_power_any()
{
    for (const LLGroupData& g : gAgent.mGroups)
    {
        if ((g.mPowers & GP_LAND_ALLOW_EDIT_LAND) != 0) return true;   // llagent.cpp hasPowerInGroup's test
    }
    return false;
}

bool WolfTerrainPaint::canPaintAt(F32 x, F32 y, F32 w) const
{
    if (canEditAll()) return true;
    LLViewerRegion* rgn = gAgent.getRegion();
    LLViewerParcelOverlay* overlay = rgn ? rgn->getParcelOverlay() : nullptr;
    if (!overlay) return false;
    const bool group_ok = wolf_paint_group_power_any();
    const F32 h = clampWidth(w) * 0.5f;
    const F32 U = 4.f;   // php/grid_rights.php WT_LAND_UNIT_M (OpenSim Constants.LandUnit)
    const S32 tx0 = (S32)floorf((x - h) / U), tx1 = (S32)floorf((x + h) / U);
    const S32 ty0 = (S32)floorf((y - h) / U), ty1 = (S32)floorf((y + h) / U);
    for (S32 ty = ty0; ty <= ty1; ++ty)
    {
        for (S32 tx = tx0; tx <= tx1; ++tx)
        {
            const F32 cx = ((F32)tx + 0.5f) * U, cy = ((F32)ty + 0.5f) * U;   // the tile's centre
            if (cx < 0.f || cy < 0.f || cx >= rgn->getWidth() || cy >= rgn->getWidth()) return false;
            const LLVector3 tile(cx, cy, 0.f);
            if (!overlay->isOwnedSelf(tile) && !(group_ok && overlay->isOwnedGroup(tile))) return false;
        }
    }
    return true;
}

bool WolfTerrainPaint::canPaintSegment(F32 x0, F32 y0, F32 x1, F32 y1, F32 w) const
{
    if (canEditAll()) return true;
    const F32 len = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
    const S32 steps = llmax(1, (S32)ceilf(len / 2.f));   // half a land tile, as the service walks it
    for (S32 i = 1; i <= steps; ++i)
    {
        const F32 f = (F32)i / (F32)steps;
        if (!canPaintAt(x0 + (x1 - x0) * f, y0 + (y1 - y0) * f, w)) return false;
    }
    return true;
}

// ── editing ────────────────────────────────────────────────────────────────────────────

WolfTerrainPaint::Edit* WolfTerrainPaint::beginEdit()
{
    if (mEdit) return mEdit.get();
    const Record* r = current();
    if (!r) return nullptr;
    std::unique_ptr<Edit> ed(new Edit());
    ed->mHandle = r->mHandle;
    ed->mUuid = r->mUuid;
    ed->mName = r->mName;
    ed->mBaseVersion = r->mVersion;
    for (S32 i = 0; i < SLOTS; ++i) ed->mTextures[i] = r->mTextures[i];
    ed->mStrokes = r->mStrokes;
    for (const Stroke& s : r->mStrokes) ed->mBaseKeys.insert(strokeKey(s));
    ed->mEnabled = r->mEnabled;
    mEdit = std::move(ed);
    return mEdit.get();
}

void WolfTerrainPaint::endEdit()
{
    mLiveStroke = false;
    mEdit.reset();   // idle() sees the key change and rebakes from the stored record
}

void WolfTerrainPaint::editChanged()
{
    if (!mEdit) return;
    mEdit->mDirty = true;
    ++mEdit->mRev;
}

void WolfTerrainPaint::editPaletteChanged()
{
    if (!mEdit) return;
    mEdit->mDirty = true;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return;
    Layer& L = layerFor(rgn);
    bool scale_changed = false;
    setPalette(L, mEdit->mTextures, scale_changed);
    // The along-phase is baked with the tile: a tile change shows up in texSig (idle rebakes).
    ++mEdit->mRev;
}

bool WolfTerrainPaint::activeStrokesFor(U64 handle, std::vector<Stroke>& out_strokes, std::string& out_sig, bool& out_enabled) const
{
    out_strokes.clear();
    out_sig.clear();
    out_enabled = false;
    if (!WolfGrid::showsWolfRegion()) return false;
    if (mEdit && mEdit->mHandle == handle)
    {
        out_enabled = mEdit->mEnabled;
        out_strokes = mEdit->mStrokes;
        std::string live_sig;
        LLViewerRegion* agent_rgn = gAgent.getRegion();
        if (mLiveStroke && agent_rgn && agent_rgn->getHandle() == handle)
        {
            if (mLiveIsGrass)
            {
                out_strokes.push_back(mLiveGrass);
                live_sig = llformat("|lg:%d:%.2f:%.2f:%d:%.2f", (S32)mLiveGrass.mPoints.size(),
                                    mLiveGrass.mWidth, mLiveGrass.mOpacity, mLiveGrass.mGrassPreset, mLiveGrass.mGrassHeight);
                if (!mLiveGrass.mPoints.empty())
                {
                    live_sig += llformat(":%.2f,%.2f", mLiveGrass.mPoints[mLiveGrass.mPoints.size() - 2],
                                         mLiveGrass.mPoints[mLiveGrass.mPoints.size() - 1]);
                }
            }
            else if (mLiveIsTree)
            {
                out_strokes.push_back(mLiveTree);
                live_sig = llformat("|lt:%d:%.2f:%.2f:%d:%.2f", (S32)mLiveTree.mPoints.size(),
                                    mLiveTree.mWidth, mLiveTree.mOpacity, mLiveTree.mTreePreset, mLiveTree.mTreeHeight);
                if (!mLiveTree.mPoints.empty())
                {
                    live_sig += llformat(":%.2f,%.2f", mLiveTree.mPoints[mLiveTree.mPoints.size() - 2],
                                         mLiveTree.mPoints[mLiveTree.mPoints.size() - 1]);
                }
            }
            else if (!mLiveIsWater)
            {
                auto it = mLayers.find(handle);
                if (it != mLayers.end() && it->second.mLive)
                {
                    out_strokes.push_back(it->second.mLiveStroke);
                    live_sig = llformat("|ll:%d:%d", it->second.mLiveStroke.mSlot, (S32)it->second.mLiveStroke.mPoints.size());
                    if (!it->second.mLiveStroke.mPoints.empty())
                    {
                        live_sig += llformat(":%.2f,%.2f",
                                             it->second.mLiveStroke.mPoints[it->second.mLiveStroke.mPoints.size() - 2],
                                             it->second.mLiveStroke.mPoints[it->second.mLiveStroke.mPoints.size() - 1]);
                    }
                }
            }
        }
        out_sig = llformat("edit:%u:%d:%d", mEdit->mRev, out_enabled ? 1 : 0, (S32)out_strokes.size()) + live_sig;
        return true;
    }
    auto it = mByHandle.find(handle);
    if (it == mByHandle.end() || !wolf_record_is_live_region(it->second.mUuid, handle)) return false;
    const Record& r = it->second;
    out_enabled = r.mStored && r.mEnabled;
    out_strokes = r.mStrokes;
    out_sig = llformat("v:%d:%d:%d", r.mVersion, out_enabled ? 1 : 0, (S32)out_strokes.size());
    return true;
}

bool WolfTerrainPaint::beginStroke(S32 slot, F32 w, F32 o, F32 x, F32 y, F32 level, F32 depth, bool square,
                                   S32 grass_preset, F32 grass_height, const std::string& grass_tint,
                                   S32 tree_preset, F32 tree_height)
{
    Edit* ed = beginEdit();
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!ed || !rgn || !ed->mEnabled) return false;
    if (slot >= 0 && ed->mTextures[slot].mId.isNull()) return false;
    if (slot == -2)
    {
        // Water: collect the points with the ground height + level; live preview updates as you drag.
        mLiveWater = Stroke();
        mLiveWater.mSlot = -2;
        mLiveWater.mWidth = clampWidth(w);
        mLiveWater.mOpacity = 1.f;
        mLiveWater.mLevel = llclamp(level, 0.f, 10.f);
        mLiveWater.mDepth = llclamp(depth, 0.05f, 20.f);
        const F32 wx0 = round2(x), wy0 = round2(y);
        const F32 wz0 = round2(safe_ground_z(rgn->getLand(), rgn->getWaterHeight(), x, y, rgn->getWidth()) + mLiveWater.mLevel);
        mLiveWater.mPoints = { wx0, wy0 };
        mLiveWater.mZ = { wz0 };
        mBandAnchors = { wx0, wy0 };
        mBandAnchorZ = { wz0 };
        mBandRaw.clear();
        mBandRawZ.clear();
        mBandHasCursor = false;
        mBandCursorZ = wz0;
        mBandTol = llclamp(clampWidth(w) * 0.04f, 0.18f, 0.55f);
        mLiveIsWater = true;
        mLiveIsGrass = false;
        mLiveIsTree = false;
        mLiveStroke = true;
        return true;
    }
    if (slot == -3)
    {
        // Mesh grass & flowers: rubber-band polyline with preset, height, density, optional colour tint, and brush shape.
        mLiveGrass = Stroke();
        mLiveGrass.mSlot = -3;
        mLiveGrass.mWidth = clampWidth(w);
        mLiveGrass.mOpacity = clampOpacity(o);
        mLiveGrass.mSquare = square;
        mLiveGrass.mGrassPreset = clampGrassPreset(grass_preset);
        mLiveGrass.mGrassHeight = clampGrassHeight(grass_height);
        mLiveGrass.mGrassTint = normaliseTint(grass_tint);
        mLiveGrass.mPoints = { round2(x), round2(y) };
        mBandAnchors = { round2(x), round2(y) };
        mBandRaw.clear();
        mBandHasCursor = false;
        mBandTol = llmax(0.3f, clampWidth(w) * 0.12f);
        mLiveIsWater = false;
        mLiveIsGrass = true;
        mLiveIsTree = false;
        mLiveStroke = true;
        return true;
    }
    if (slot == -4)
    {
        // Painted 3D trees: click to plant one hero tree or drag to scatter woodland.
        mLiveTree = Stroke();
        mLiveTree.mSlot = -4;
        mLiveTree.mWidth = clampWidth(w);
        mLiveTree.mOpacity = clampOpacity(o);
        mLiveTree.mSquare = square;
        mLiveTree.mTreePreset = clampTreePreset(tree_preset);
        mLiveTree.mTreeHeight = clampTreeHeight(tree_height);
        mLiveTree.mPoints = { round2(x), round2(y) };
        mBandAnchors = { round2(x), round2(y) };
        mBandRaw.clear();
        mBandHasCursor = false;
        mBandTol = llmax(0.3f, clampWidth(w) * 0.12f);
        mLiveIsWater = false;
        mLiveIsGrass = false;
        mLiveIsTree = true;
        mLiveStroke = true;
        return true;
    }
    mLiveIsWater = false;
    mLiveIsGrass = false;
    mLiveIsTree = false;
    mBandAnchors = { round2(x), round2(y) };
    mBandRaw.clear();
    mBandHasCursor = false;
    mBandTol = llmax(0.3f, clampWidth(w) * 0.12f);
    Layer& L = layerFor(rgn);
    ensureBuffers(L, rgn);
    // A bake still in progress: the drag would composite onto a half-built picture, and
    // finishing it here would stall the mouse-down for seconds on a heavily painted region.
    // The tool reports "still loading" (agentLayerBaking) and the user tries again.
    if (L.mBaking) return false;
    bool scale_changed = false;
    setPalette(L, ed->mTextures, scale_changed);
    L.mHasPaint = true;
    if (slot >= 0) L.mUsed[slot] = true;
    ensureScratch(L);
    clearScratch(L);
    L.mLive = true;
    L.mLiveStroke = Stroke();
    L.mLiveStroke.mSlot = slot;
    L.mLiveStroke.mWidth = clampWidth(w);
    L.mLiveStroke.mOpacity = clampOpacity(o);
    L.mLiveStroke.mSquare = square;   // [ticket 355] (water returned above: never square)
    L.mLiveStroke.mPoints = { round2(x), round2(y) };
    L.mLiveBoxSet = false;
    // Two buffers, as terrain_paint.js: mLiveBase is the committed picture under the drag; the
    // whole stroke is re-rasterised over it on every update (the rubber-band segments move
    // until a corner is fixed), and an erase never erases twice.
    L.mLiveBase = L.mMap;
    updateLiveStroke(L);
    mLiveStroke = true;
    return true;
}

/** Re-rasterise the live stroke over the committed picture; pixels it no longer reaches go back. */
void WolfTerrainPaint::updateLiveStroke(Layer& L)
{
    if (!L.mLive) return;
    ensureScratch(L);
    clearScratch(L);
    Box box; bool set = false;
    const bool has = rasterPolyline(L, L.mLiveStroke.mPoints, clampWidth(L.mLiveStroke.mWidth), L.mLiveStroke.mSquare, box);
    Box redo; bool redo_set = false;
    if (has) unionBox(redo, redo_set, box);
    if (L.mLiveBoxSet) unionBox(redo, redo_set, L.mLiveBox);
    if (redo_set) composite(L, redo, L.mLiveStroke, L.mLiveBase, L.mMap);
    L.mLiveBox = box; L.mLiveBoxSet = has; (void)set;
    L.mDirtyGL = true;
}

bool WolfTerrainPaint::agentLayerBaking() const
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return false;
    auto it = mLayers.find(rgn->getHandle());
    return it != mLayers.end() && it->second.mBaking;
}

// [FIX 2026-09-11] The working copy lives only in memory: a quit with strokes not yet saved
// loses them silently (Paul: painted a road over the grass, logged back in, "only the grass and
// a tiny piece of road" — the record on the service had never received the road).
// LLAppViewer::userQuit asks before the ordinary quit confirmation. Same guard as
// terrain_paint.js beforeunload in WolfStorm. mDirty: endStroke/editChanged; a drag in
// progress counts too.
bool WolfTerrainPaint::hasUnsavedPaint(std::string& region_name) const
{
    if (!mEdit || !(mEdit->mDirty || mLiveStroke)) return false;
    region_name = mEdit->mName;
    return true;
}

/**
 * The hand moved to (x, y). The stroke stays a straight line from its last corner to the
 * cursor; a corner is fixed at the previous cursor position when the hand's path since the
 * last corner has left that line by more than the tolerance — straight, even segments, not
 * the jitter of the mouse. Source: terrain_paint.js extendStroke — keep in step.
 */
void WolfTerrainPaint::extendStroke(F32 x, F32 y)
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || !mLiveStroke) return;
    const F32 cx = round2(x), cy = round2(y);
    const F32 cz = mLiveIsWater
        ? round2(safe_ground_z(rgn->getLand(), rgn->getWaterHeight(), x, y, rgn->getWidth()) + mLiveWater.mLevel)
        : 0.f;
    std::vector<F32>& a = mBandAnchors;
    if (a.size() < 2) return;
    const F32 ax = a[a.size() - 2], ay = a[a.size() - 1];
    const F32 az = (!mBandAnchorZ.empty()) ? mBandAnchorZ.back() : cz;
    F32 max_d = 0.f;
    if (mLiveIsWater && mBandRawZ.size() == mBandRaw.size() / 2)
    {
        const F32 vx = cx - ax, vy = cy - ay, vz = cz - az;
        const F32 l2 = vx * vx + vy * vy + vz * vz;
        for (size_t i = 0; i < mBandRawZ.size(); ++i)
        {
            const F32 rx = mBandRaw[i * 2], ry = mBandRaw[i * 2 + 1], rz = mBandRawZ[i];
            const F32 t = l2 > 1e-9f ? llclamp(((rx - ax) * vx + (ry - ay) * vy + (rz - az) * vz) / l2, 0.f, 1.f) : 0.f;
            const F32 dx = rx - (ax + t * vx), dy = ry - (ay + t * vy), dz = rz - (az + t * vz);
            max_d = llmax(max_d, sqrtf(dx * dx + dy * dy + dz * dz));
        }
    }
    else
    {
        for (size_t k = 0; k + 1 < mBandRaw.size(); k += 2)
        {
            max_d = llmax(max_d, sqrtf(point_seg_d2(mBandRaw[k], mBandRaw[k + 1], ax, ay, cx, cy)));
        }
    }
    if (max_d > mBandTol && mBandHasCursor)
    {
        a.push_back(mBandCursor[0]);
        a.push_back(mBandCursor[1]);
        if (mLiveIsWater) mBandAnchorZ.push_back(mBandCursorZ);
        mBandRaw.clear();
        mBandRawZ.clear();
    }
    mBandRaw.push_back(cx); mBandRaw.push_back(cy);
    if (mLiveIsWater) mBandRawZ.push_back(cz);
    mBandCursor[0] = cx; mBandCursor[1] = cy; mBandCursorZ = cz; mBandHasCursor = true;
    std::vector<F32> pts(a);
    pts.push_back(cx); pts.push_back(cy);
    if (mLiveIsWater)
    {
        mLiveWater.mPoints = pts;
        mLiveWater.mZ = mBandAnchorZ;
        mLiveWater.mZ.push_back(cz);
        return;
    }
    if (mLiveIsGrass)
    {
        mLiveGrass.mPoints = pts;
        return;
    }
    if (mLiveIsTree)
    {
        mLiveTree.mPoints = pts;
        return;
    }
    auto it = mLayers.find(rgn->getHandle());
    if (it == mLayers.end() || !it->second.mLive) return;
    Layer& L = it->second;
    L.mLiveStroke.mPoints = pts;
    updateLiveStroke(L);
}

const WolfTerrainPaint::Stroke* WolfTerrainPaint::endStroke()
{
    const bool was_live = mLiveStroke;
    mLiveStroke = false;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || !mEdit) return nullptr;
    if (mLiveIsWater)
    {
        mLiveIsWater = false;
        if (!was_live) return nullptr;
        simplifyWater(mLiveWater, WATER_SIMPLIFY_M);
        mEdit->mStrokes.push_back(mLiveWater);
        editChanged();   // idle rebuilds the water planes; the paint map's texSig is unchanged
        return &mEdit->mStrokes.back();
    }
    if (mLiveIsGrass)
    {
        mLiveIsGrass = false;
        if (!was_live) return nullptr;
        mEdit->mStrokes.push_back(mLiveGrass);
        editChanged();
        return &mEdit->mStrokes.back();
    }
    if (mLiveIsTree)
    {
        mLiveIsTree = false;
        if (!was_live) return nullptr;
        mEdit->mStrokes.push_back(mLiveTree);
        editChanged();
        return &mEdit->mStrokes.back();
    }
    auto it = mLayers.find(rgn->getHandle());
    if (it == mLayers.end() || !it->second.mLive) return nullptr;
    Layer& L = it->second;
    // Final, clean rasterisation of the stroke as it stands over the committed picture.
    updateLiveStroke(L);
    L.mLive = false;
    L.mLiveBase.clear();
    L.mLiveBase.shrink_to_fit();
    if (L.mLiveStroke.mSlot == -1 && !canEditAll())
    {
        // An erase removes every water stroke it crosses (rebuildWater): a parcel owner may
        // only do that to water wholly on their own land — the service refuses otherwise.
        std::vector<const Stroke*> water;
        for (const Stroke& s : mEdit->mStrokes)
        {
            if (s.mSlot == -2) { water.push_back(&s); continue; }
            if (s.mSlot == -1)
                for (S32 i = (S32)water.size() - 1; i >= 0; --i) if (waterIntersects(*water[i], s)) water.erase(water.begin() + i);
        }
        for (const Stroke* ws : water)
        {
            if (!waterIntersects(*ws, L.mLiveStroke)) continue;
            bool own = canPaintAt(ws->mPoints[0], ws->mPoints[1], ws->mWidth);
            for (size_t k = 2; own && k + 1 < ws->mPoints.size(); k += 2)
                own = canPaintSegment(ws->mPoints[k - 2], ws->mPoints[k - 1], ws->mPoints[k], ws->mPoints[k + 1], ws->mWidth);
            if (!own)
            {
                mLastRefusal = "That erase would remove water on land you do not own — nothing erased.";
                editChanged();   // rebake from the strokes as they are: the drag's pixels go
                return nullptr;
            }
        }
    }
    mEdit->mStrokes.push_back(L.mLiveStroke);
    mEdit->mDirty = true;
    // The layer already holds this stroke: advance the revision and stamp the layer with it
    // so idle() does not rebake the lot.
    ++mEdit->mRev;
    L.mKey = llformat("edit:%u:%d", mEdit->mRev, mEdit->mEnabled ? 1 : 0);
    L.mTexSig = texSig(L.mKey, mEdit->mTextures, mEdit->mStrokes);
    L.mDirtyGL = true;
    // idle() still rebuilds the water planes for the new key (an erase may have crossed one).
    return &mEdit->mStrokes.back();
}

// ── save ───────────────────────────────────────────────────────────────────────────────

void WolfTerrainPaint::save()
{
    // [WOLF GRID GATE 2026-10-17] the save posts this login's session to Wolf's paint service: only from a region that has
    // said it is Wolf (the panel is open off Wolf to say why it is empty)
    if (!WolfGrid::isOnWolfTerritoriesConfirmed()) { notify("Sorry, this function is only available on Wolf Territories Grid."); return; }
    if (!mEdit) { notify("Nothing to save."); return; }
    const Record* r = current();
    if (!r || r->mHandle != mEdit->mHandle) { notify("You have left the region this paint belongs to."); return; }
    if (mSaving) return;
    // [ticket 364] this region's caps from the service (r is the record of the region being edited, checked above)
    if ((S32)mEdit->mStrokes.size() > r->mMaxStrokes) { notify(llformat("Too many strokes (%d max in this region) — undo or clear some.", r->mMaxStrokes)); return; }
    size_t points = 0;
    for (const Stroke& s : mEdit->mStrokes) points += s.mPoints.size() / 2;
    if ((S32)points > r->mMaxPoints) { notify(llformat("Too much paint (%d points max in this region) — undo or clear some.", r->mMaxPoints)); return; }
    const LLSD layout = editLayoutLLSD();
    mSaving = true;
    const std::string uuid = mEdit->mUuid;
    const bool enabled = mEdit->mEnabled;
    const S32 version = mEdit->mBaseVersion;
    LLCoros::instance().launch("WolfTerrainPaint save", [uuid, layout, enabled, version]()
    {
        WolfTerrainPaint::instance().saveCoro(uuid, layout, enabled, version, false);
    });
}

LLSD WolfTerrainPaint::editLayoutLLSD() const
{
    LLSD layout;
    LLSD tex = LLSD::emptyArray();
    LLSD strokes = LLSD::emptyArray();
    LLSD grass = LLSD::emptyArray();
    LLSD trees = LLSD::emptyArray();
    if (mEdit)
    {
        for (S32 i = 0; i < SLOTS; ++i)
        {
            if (mEdit->mTextures[i].mId.isNull()) tex.append(LLSD());
            else tex.append(LLSD().with("id", mEdit->mTextures[i].mId.asString()).with("scale", (F64)mEdit->mTextures[i].mScale).with("mode", mEdit->mTextures[i].mWorld ? "world" : "road"));
        }
        S32 base_stroke_count = 0;
        for (const Stroke& s : mEdit->mStrokes)
        {
            if (s.mSlot == -3)
            {
                LLSD g;
                g["w"] = (F64)round2(s.mWidth);
                g["o"] = (F64)round2(s.mOpacity);
                LLSD p = LLSD::emptyArray();
                for (F32 v : s.mPoints) p.append((F64)round2(v));
                g["p"] = p;
                if (s.mSquare) g["b"] = "square";
                g["g"] = clampGrassPreset(s.mGrassPreset);
                g["h"] = (F64)round2(s.mGrassHeight);
                if (!s.mGrassTint.empty()) g["c"] = s.mGrassTint;
                g["at"] = base_stroke_count;
                grass.append(g);
            }
            else if (s.mSlot == -4)
            {
                LLSD t;
                t["w"] = (F64)round2(s.mWidth);
                t["o"] = (F64)round2(s.mOpacity);
                LLSD p = LLSD::emptyArray();
                for (F32 v : s.mPoints) p.append((F64)round2(v));
                t["p"] = p;
                if (s.mSquare) t["b"] = "square";
                t["k"] = clampTreePreset(s.mTreePreset);
                t["h"] = (F64)round2(s.mTreeHeight);
                t["at"] = base_stroke_count;
                trees.append(t);
            }
            else
            {
                strokes.append(strokeToLLSD(s));
                ++base_stroke_count;
            }
        }
    }
    layout["textures"] = tex;
    layout["strokes"] = strokes;
    layout["grass"] = grass;
    layout["trees"] = trees;
    // [ticket 355] this viewer writes every stroke's shape: the service takes a stroke without "b" as round. Without this flag
    // (an older viewer) it keeps the shape of a stored square stroke posted back unchanged, which that viewer cannot write.
    layout["shapes"] = 1;
    return layout;
}

// Source: wolfwavezones.cpp saveCoro — agent + session ids the service verifies against the
// grid's presence service; no secret is carried by this (public) viewer.
void WolfTerrainPaint::saveCoro(std::string region_uuid, LLSD layout, bool enabled, S32 version, bool retried)
{
    LLSD body;
    body["region"] = region_uuid;
    body["layout"] = layout;
    body["enabled"] = enabled;
    body["version"] = version;
    const std::string text = boost::json::serialize(LlsdToJson(body));

    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
        std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfTerrainPaint", LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
    // <WolfViewer 2026-09-27> verify the host name too: this request carries the session id.
    LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
    options->setTimeout(30);
    LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
    headers->append(HTTP_OUT_HEADER_CONTENT_TYPE, "application/json");
    headers->append("X-Wolf-Agent", gAgentID.asString());
    headers->append("X-Wolf-Session", gAgentSessionID.asString());
    LLCore::BufferArray::ptr_t raw(new LLCore::BufferArray());
    raw->append(text.data(), text.size());

    LLSD result = adapter->postRawAndSuspend(request, API_URL, raw, options, headers);
    LLSD httpResults = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(httpResults);
    LLSD reply;
    if (result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
    {
        reply = json_to_llsd(result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary());
    }
    // 409: someone saved first. Take their record, put THIS session's added strokes on top of
    // it (mergeOnto, the terrain_paint.js rule) and try once more.
    if (!retried && status.isHttpStatus() && status.getType() == 409 && mEdit)
    {
        LL_INFOS("WolfTerrainPaint") << "save: version conflict, refetching, merging and retrying once" << LL_ENDL;
        mFetching = true;
        // fetchCoro drops a non-dirty edit; ours is dirty (it has changes) so it survives.
        fetchCoro(neighbourHandles());
        const Record* r = current();
        if (r && r->mUuid == region_uuid && mEdit)
        {
            mergeOnto(*r);
            // ONE retry, with retried = true: going through save() would start again at
            // retried = false and two editors saving at once could loop for ever.
            saveCoro(region_uuid, editLayoutLLSD(), mEdit->mEnabled, mEdit->mBaseVersion, true);
            return;
        }
    }
    mSaving = false;
    if (!status || !reply.isMap() || !reply["success"].asBoolean())
    {
        std::string msg = reply.isMap() && reply.has("error") ? reply["error"].asString()
                                                              : (status ? std::string("unexpected reply") : status.toString());
        if (reply.isMap() && reply.has("refusedCount"))
        {
            msg += " (" + std::to_string(reply["refusedCount"].asInteger()) + " refused)";
        }
        mLastError = msg;
        notify("Could not save the ground paint: " + msg);
        return;
    }
    mLastError.clear();
    const LLSD& r = reply["region"];
    Record rec = parseRecord(r);
    if (rec.mHandle) mByHandle[rec.mHandle] = rec;
    mLiveStroke = false;
    mEdit.reset();   // idle() rebakes from the stored record
    notify("Ground paint saved for " + rec.mName + " — everyone in the region now sees it.");
}

// Source: terrain_paint.js _mergeOnto — theirs + our additions − our removals; their palette
// where they set a slot, ours where they left it empty.
void WolfTerrainPaint::mergeOnto(const Record& theirs)
{
    if (!mEdit) return;
    Edit& ed = *mEdit;
    std::set<std::string> our_keys;
    for (const Stroke& s : ed.mStrokes) our_keys.insert(strokeKey(s));
    std::set<std::string> removed_by_us;
    for (const std::string& k : ed.mBaseKeys) if (!our_keys.count(k)) removed_by_us.insert(k);
    std::vector<Stroke> added;
    for (const Stroke& s : ed.mStrokes) if (!ed.mBaseKeys.count(strokeKey(s))) added.push_back(s);
    std::vector<Stroke> merged;
    for (const Stroke& s : theirs.mStrokes) if (!removed_by_us.count(strokeKey(s))) merged.push_back(s);
    for (S32 i = 0; i < SLOTS; ++i)
    {
        if (theirs.mTextures[i].mId.notNull()) ed.mTextures[i] = theirs.mTextures[i];
    }
    const size_t before = merged.size() + added.size();
    for (const Stroke& s : added) merged.push_back(s);
    merged.erase(std::remove_if(merged.begin(), merged.end(), [&](const Stroke& s) { return s.mSlot >= 0 && ed.mTextures[s.mSlot].mId.isNull(); }), merged.end());
    ed.mDropped = (S32)(before - merged.size());
    ed.mStrokes = merged;
    ed.mBaseVersion = theirs.mVersion;
    ed.mBaseKeys.clear();
    for (const Stroke& s : theirs.mStrokes) ed.mBaseKeys.insert(strokeKey(s));
    editChanged();
}

// ═══════════════════════════════════════════════════════════════════════════════════════
// WolfToolTerrainPaint — the brush over the 3-D view
// ═══════════════════════════════════════════════════════════════════════════════════════

WolfToolTerrainPaint::WolfToolTerrainPaint() : LLTool(std::string("TerrainPaint")) {}

F32 WolfToolTerrainPaint::brushWidth() const
{
    static LLCachedControl<F32> width(gSavedSettings, "WolfTerrainPaintBrushWidth", 4.f);
    return WolfTerrainPaint::clampWidth((F32)width);
}

F32 WolfToolTerrainPaint::brushOpacity() const
{
    // The panel's slider is TRANSPARENCY (Paul: "add transparency level"); the stroke stores opacity.
    static LLCachedControl<F32> transparency(gSavedSettings, "WolfTerrainPaintBrushTransparency", 0.f);
    return WolfTerrainPaint::clampOpacity(1.f - llclamp((F32)transparency, 0.f, 90.f) / 100.f);
}

bool WolfToolTerrainPaint::brushSquare() const
{
    static LLCachedControl<std::string> shape(gSavedSettings, "WolfTerrainPaintBrushShape", "round");
    return std::string(shape) == "square";
}

// The ground under the pointer, in the AGENT region's metres (a stroke belongs to one region).
bool WolfToolTerrainPaint::hit(S32 x, S32 y, F32& rx, F32& ry, F32& rz) const
{
    LLVector3d spot;
    if (!gViewerWindow->mousePointOnLandGlobal(x, y, &spot)) return false;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return false;
    const LLVector3 pos = rgn->getPosRegionFromGlobal(spot);
    if (pos.mV[VX] < 0.f || pos.mV[VY] < 0.f || pos.mV[VX] >= rgn->getWidth() || pos.mV[VY] >= rgn->getWidth()) return false;
    rx = pos.mV[VX]; ry = pos.mV[VY]; rz = pos.mV[VZ];
    return true;
}

bool WolfToolTerrainPaint::handleMouseDown(S32 x, S32 y, MASK mask)
{
    F32 rx, ry, rz;
    if (!hit(x, y, rx, ry, rz)) return false;
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    const F32 w = brushWidth();
    if (!tp.canPaintAt(rx, ry, w))
    {
        mMessage = "You can only paint on land you own, or group land where your group role has \"Always allow Edit Terrain\".";
        return true;
    }
    const S32 slot = mErase ? -1 : mSlot;
    static LLCachedControl<F32> water_level(gSavedSettings, "WolfTerrainPaintWaterLevel", WolfTerrainPaint::WATER_LEVEL_DEFAULT);
    static LLCachedControl<F32> water_depth(gSavedSettings, "WolfTerrainPaintWaterDepth", WolfTerrainPaint::WATER_DEPTH_DEFAULT);
    static LLCachedControl<S32> grass_preset(gSavedSettings, "WolfTerrainPaintGrassPreset", 1);
    static LLCachedControl<F32> grass_height(gSavedSettings, "WolfTerrainPaintGrassHeight", 0.42f);
    static LLCachedControl<F32> grass_density(gSavedSettings, "WolfTerrainPaintGrassDensity", 0.75f);
    static LLCachedControl<S32> tree_preset(gSavedSettings, "WolfTerrainPaintTreePreset", 0);
    static LLCachedControl<F32> tree_height(gSavedSettings, "WolfTerrainPaintTreeHeight", 11.5f);
    static LLCachedControl<F32> tree_density(gSavedSettings, "WolfTerrainPaintTreeDensity", 0.65f);
    const F32 opacity = (slot == -1) ? 1.f
                      : ((slot == -3) ? WolfTerrainPaint::clampOpacity((F32)grass_density)
                      : ((slot == -4) ? WolfTerrainPaint::clampOpacity((F32)tree_density) : brushOpacity()));
    if (!tp.beginStroke(slot, w, opacity, rx, ry, (F32)water_level, (F32)water_depth, slot != -2 && brushSquare(),
                        (S32)grass_preset, (F32)grass_height, std::string(), (S32)tree_preset, (F32)tree_height))
    {
        WolfTerrainPaint::Edit* ed = tp.edit();
        if (tp.agentLayerBaking()) mMessage = "The region's paint is still loading — try again in a moment.";
        else if (ed && !ed->mEnabled) mMessage = "Tick \"Use this paint\" before painting.";
        else if (slot >= 0 && ed && ed->mTextures[slot].mId.isNull()) mMessage = llformat("Choose a texture for slot %d first.", slot + 1);
        else mMessage = "Could not start the stroke — the region record is not ready.";
        return true;
    }
    mDragging = true;
    mStoppedOnce = false;
    mLastX = rx; mLastY = ry;
    mMouseX = x; mMouseY = y;
    setMouseCapture(true);
    return true;
}

bool WolfToolTerrainPaint::handleHover(S32 x, S32 y, MASK mask)
{
    mMouseX = x; mMouseY = y;
    mGotHover = true;
    gViewerWindow->setCursor(UI_CURSOR_TOOLLAND);
    if (!mDragging || !hasMouseCapture()) return true;
    F32 rx, ry, rz;
    if (!hit(x, y, rx, ry, rz)) return true;
    const F32 w = brushWidth();
    // Sample the drag no closer than a fraction of the brush (tighter for smooth water streams).
    const F32 step = (!mErase && mSlot == -2) ? llclamp(w * 0.06f, 0.20f, 0.65f) : llmax(0.25f, w * 0.15f);
    if (sqrtf((rx - mLastX) * (rx - mLastX) + (ry - mLastY) * (ry - mLastY)) < step) return true;
    if (!WolfTerrainPaint::instance().canPaintSegment(mLastX, mLastY, rx, ry, w))
    {
        // The brush stops at the edge of the caller's land: end the stroke here.
        if (!mStoppedOnce) { mStoppedOnce = true; mMessage = "The stroke stopped at land you do not own."; }
        finishStroke();
        return true;
    }
    mLastX = rx; mLastY = ry;
    WolfTerrainPaint::instance().extendStroke(rx, ry);
    return true;
}

void WolfToolTerrainPaint::finishStroke()
{
    if (!mDragging) return;
    mDragging = false;
    const WolfTerrainPaint::Stroke* s = WolfTerrainPaint::instance().endStroke();
    if (!s)
    {
        const std::string refusal = WolfTerrainPaint::instance().takeRefusal();
        if (!refusal.empty()) mMessage = refusal;
    }
    if (s)
    {
        const WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().edit();
        const char* what = s->mSlot == -2 ? "Water" : (s->mSlot == -3 ? "Grass/flowers" : (s->mSlot == -4 ? "Trees" : "Stroke"));
        mMessage = llformat("%s of %d point%s laid — %d in all. Save to keep it.", what,
                            (S32)(s->mPoints.size() / 2), s->mPoints.size() == 2 ? "" : "s", ed ? (S32)ed->mStrokes.size() : 0);
    }
    if (hasMouseCapture()) setMouseCapture(false);
}

bool WolfToolTerrainPaint::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (!hasMouseCapture()) return false;
    finishStroke();
    return true;
}

void WolfToolTerrainPaint::onMouseCaptureLost()
{
    mDragging = false;
    WolfTerrainPaint::instance().endStroke();
}

bool WolfToolTerrainPaint::handleKey(KEY key, MASK mask)
{
    if (key == KEY_ESCAPE)
    {
        finishStroke();
        LLToolset* ts = LLToolMgr::getInstance()->getCurrentToolset();
        if (ts) ts->selectTool(LLToolCompTranslate::getInstance());
        return true;
    }
    return LLTool::handleKey(key, mask);
}

void WolfToolTerrainPaint::handleSelect()
{
    if (gFloaterTools) gFloaterTools->setStatusText("paintland");
}

void WolfToolTerrainPaint::handleDeselect()
{
    finishStroke();
    mGotHover = false;
}

// A ring on the ground the width of the brush, in the paint colour (Source: lltoolbrush.cpp
// render/renderOverlay for the gGL line-drawing shape; no shader bind of its own).
// [ticket 355] A square on the region's grid for the square brush (water is always the ring: it
// is drawn along its line whatever the brush).
void WolfToolTerrainPaint::render()
{
    if (!mGotHover) return;
    mGotHover = false;
    F32 rx, ry, rz;
    if (!hit(mMouseX, mMouseY, rx, ry, rz)) return;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return;
    const LLSurface& land = rgn->getLand();
    const F32 r = brushWidth() * 0.5f;
    const bool square = brushSquare() && (mErase || mSlot != -2);
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    LLGLDepthTest depth(GL_TRUE);
    if (mErase) gGL.color4f(1.00f, 0.34f, 0.36f, mDragging ? 1.f : 0.88f);
    else if (mSlot == -2) gGL.color4f(0.32f, 0.78f, 1.00f, mDragging ? 1.f : 0.88f);
    else if (mSlot == -3)
    {
        const S32 gp = WolfTerrainPaint::clampGrassPreset(gSavedSettings.getS32("WolfTerrainPaintGrassPreset"));
        if (gp >= 5) gGL.color4f(0.96f, 0.46f, 0.78f, mDragging ? 1.f : 0.88f);
        else gGL.color4f(0.38f, 0.88f, 0.42f, mDragging ? 1.f : 0.88f);
    }
    else if (mSlot == -4) gGL.color4f(0.18f, 0.74f, 0.34f, mDragging ? 1.f : 0.88f);
    else gGL.color4f(1.f, 0.70f, 0.28f, mDragging ? 1.f : 0.85f);
    gGL.begin(LLRender::LINES);
    const S32 N = 48;
    for (S32 k = 0; k < N; ++k)
    {
        for (S32 e = 0; e < 2; ++e)
        {
            F32 ox, oy;
            if (square)
            {
                // round the square's edge in N equal steps (N / 4 a side), from its south-west corner anticlockwise, so it
                // follows the ground as the ring does
                const F32 u = (F32)(k + e) / (F32)N * 4.f;
                const S32 side = llmin((S32)u, 3);
                const F32 f = u - (F32)side;
                const F32 cx[5] = { -r, r, r, -r, -r }, cy[5] = { -r, -r, r, r, -r };
                ox = cx[side] + (cx[side + 1] - cx[side]) * f;
                oy = cy[side] + (cy[side + 1] - cy[side]) * f;
            }
            else
            {
                const F32 a = (F32)(k + e) / (F32)N * TAU;
                ox = r * cosf(a);
                oy = r * sinf(a);
            }
            const F32 px = llclamp(rx + ox, 0.f, rgn->getWidth() - 0.01f);
            const F32 py = llclamp(ry + oy, 0.f, rgn->getWidth() - 0.01f);
            const F32 pz = land.resolveHeightRegion(px, py) + 0.15f;
            const LLVector3 agent = rgn->getPosAgentFromRegion(LLVector3(px, py, pz));
            gGL.vertex3fv(agent.mV);
        }
    }
    gGL.end();
}

// ═══════════════════════════════════════════════════════════════════════════════════════
// WolfPanelTerrainPaint — Paint the Ground Studio (2026-12-21 Redesign)
// ═══════════════════════════════════════════════════════════════════════════════════════

namespace
{
    const char* const PAINT_MODE_NAMES[WolfPanelTerrainPaint::MODE_COUNT] = {
        "textures", "grass", "flowers", "trees", "water", "erase"
    };
}

WolfPanelTerrainPaint::WolfPanelTerrainPaint() : LLPanel() {}

bool WolfPanelTerrainPaint::postBuild()
{
    mRegionHdr = getChild<LLTextBox>("paint_region_hdr");
    mNote      = getChild<LLTextBox>("paint_note");
    mStatus    = getChild<LLTextBox>("paint_status");
    mCount     = getChild<LLTextBox>("paint_count");

    for (S32 m = 0; m < MODE_COUNT; ++m)
    {
        mModeBtn[m]   = getChild<LLButton>(llformat("mode_btn_%s", PAINT_MODE_NAMES[m]));
        mModeCnt[m]   = getChild<LLTextBox>(llformat("mode_cnt_%s", PAINT_MODE_NAMES[m]));
        mModePanel[m] = getChild<LLPanel>(llformat("panel_mode_%s", PAINT_MODE_NAMES[m]));
        if (mModeBtn[m])
        {
            mModeBtn[m]->setCommitCallback([this, m](LLUICtrl*, const LLSD&) { setMode((Mode)m, true); });
        }
    }

    // Textures mode (6 slot cards + selected slot tiling bar)
    for (S32 i = 0; i < WolfTerrainPaint::SLOTS; ++i)
    {
        mTex[i]       = getChild<LLTextureCtrl>(llformat("paint_tex_%d", i));
        mUse[i]       = getChild<LLButton>(llformat("paint_use_%d", i));
        mClearSlot[i] = getChild<LLButton>(llformat("paint_clear_%d", i));
        mSlotMeta[i]  = getChild<LLTextBox>(llformat("slot_meta_%d", i));
        mSlotUsed[i]  = getChild<LLTextBox>(llformat("slot_used_%d", i));
        if (mTex[i])
        {
            mTex[i]->setAllowNoTexture(true);
            mTex[i]->setCommitCallback(boost::bind(&WolfPanelTerrainPaint::onTexture, this, i));
        }
        if (mUse[i])       mUse[i]->setCommitCallback(boost::bind(&WolfPanelTerrainPaint::onSelectTexSlot, this, i));
        if (mClearSlot[i]) mClearSlot[i]->setCommitCallback(boost::bind(&WolfPanelTerrainPaint::onClearSlot, this, i));
    }
    mActiveSlotLbl  = getChild<LLTextBox>("active_slot_lbl");
    mActiveTexScale = getChild<LLSpinCtrl>("active_tex_scale");
    mTexModeGrid    = getChild<LLButton>("tex_mode_grid");
    mTexModePath    = getChild<LLButton>("tex_mode_path");
    if (mActiveTexScale) mActiveTexScale->setCommitCallback([this](LLUICtrl*, const LLSD&) { onActiveTexScale(); });
    if (mTexModeGrid)    mTexModeGrid->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTexMode(true); });
    if (mTexModePath)    mTexModePath->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTexMode(false); });

    // Grass mode (presets 0..4)
    const S32 saved_gp = WolfTerrainPaint::clampGrassPreset(gSavedSettings.getS32("WolfTerrainPaintGrassPreset"));
    if (saved_gp < 5) mLastGrassPreset = saved_gp;
    else mLastFlowerPreset = saved_gp;

    for (S32 g = 0; g < 5; ++g)
    {
        mGrassCard[g] = getChild<LLButton>(llformat("grass_card_%d", g));
        if (mGrassCard[g]) mGrassCard[g]->setCommitCallback([this, g](LLUICtrl*, const LLSD&) { onGrassPresetCard(g); });
    }
    mGrassHeight  = getChild<LLSpinCtrl>("paint_grass_height");
    mGrassDensity = getChild<LLSliderCtrl>("paint_grass_density");
    if (mGrassHeight)
    {
        mGrassHeight->set(WolfTerrainPaint::clampGrassHeight(gSavedSettings.getF32("WolfTerrainPaintGrassHeight")));
        mGrassHeight->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassParam(false); });
    }
    if (mGrassDensity)
    {
        mGrassDensity->setValue(WolfTerrainPaint::clampOpacity(gSavedSettings.getF32("WolfTerrainPaintGrassDensity")));
        mGrassDensity->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassParam(false); });
    }

    // Flowers mode (presets 5..12)
    for (S32 f = 0; f < 8; ++f)
    {
        const S32 preset = 5 + f;
        mFlowerCard[f] = getChild<LLButton>(llformat("flower_card_%d", preset));
        if (mFlowerCard[f]) mFlowerCard[f]->setCommitCallback([this, preset](LLUICtrl*, const LLSD&) { onGrassPresetCard(preset); });
    }
    mFlowerHeight  = getChild<LLSpinCtrl>("paint_flower_height");
    mFlowerDensity = getChild<LLSliderCtrl>("paint_flower_density");
    if (mFlowerHeight)
    {
        mFlowerHeight->set(WolfTerrainPaint::clampGrassHeight(gSavedSettings.getF32("WolfTerrainPaintGrassHeight")));
        mFlowerHeight->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassParam(true); });
    }
    if (mFlowerDensity)
    {
        mFlowerDensity->setValue(WolfTerrainPaint::clampOpacity(gSavedSettings.getF32("WolfTerrainPaintGrassDensity")));
        mFlowerDensity->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassParam(true); });
    }

    // Trees mode (presets 0..7)
    for (S32 t = 0; t < WolfTerrainPaint::TREE_PRESETS; ++t)
    {
        mTreeCard[t] = getChild<LLButton>(llformat("tree_card_%d", t));
        if (mTreeCard[t]) mTreeCard[t]->setCommitCallback([this, t](LLUICtrl*, const LLSD&) { onTreePresetCard(t); });
    }
    mTreeHeight  = getChild<LLSpinCtrl>("paint_tree_height");
    mTreeDensity = getChild<LLSliderCtrl>("paint_tree_density");
    if (mTreeHeight)
    {
        mTreeHeight->set(WolfTerrainPaint::clampTreeHeight(gSavedSettings.getF32("WolfTerrainPaintTreeHeight")));
        mTreeHeight->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeParam(); });
    }
    if (mTreeDensity)
    {
        mTreeDensity->setValue(WolfTerrainPaint::clampOpacity(gSavedSettings.getF32("WolfTerrainPaintTreeDensity")));
        mTreeDensity->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeParam(); });
    }

    // Water mode
    mWaterLevel = getChild<LLSpinCtrl>("paint_water_level");
    mWaterDepth = getChild<LLSpinCtrl>("paint_water_depth");
    if (mWaterLevel)
    {
        mWaterLevel->set(gSavedSettings.getF32("WolfTerrainPaintWaterLevel"));
        mWaterLevel->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterParam(); });
    }
    if (mWaterDepth)
    {
        mWaterDepth->set(gSavedSettings.getF32("WolfTerrainPaintWaterDepth"));
        mWaterDepth->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterParam(); });
    }
    getChild<LLButton>("water_preset_brook")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterPreset(0.2f, 0.4f, "Shallow Brook"); });
    getChild<LLButton>("water_preset_pond")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterPreset(0.3f, 1.2f, "Garden Pond"); });
    getChild<LLButton>("water_preset_river")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterPreset(0.6f, 3.0f, "Deep River"); });

    // Erase mode
    mEraseSummary = getChild<LLTextBox>("erase_summary_text");

    // Brush controls
    mWidth           = getChild<LLSliderCtrl>("paint_width");
    mShapeRound      = getChild<LLButton>("shape_btn_round");
    mShapeSquare     = getChild<LLButton>("shape_btn_square");
    mTransparencyLbl = getChild<LLTextBox>("paint_transparency_lbl");
    mTransparency    = getChild<LLSliderCtrl>("paint_transparency");
    mBrushContextTip = getChild<LLTextBox>("brush_context_tip");
    if (mWidth)
    {
        mWidth->setValue(gSavedSettings.getF32("WolfTerrainPaintBrushWidth"));
        mWidth->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidth(); });
    }
    getChild<LLButton>("width_chip_2")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(2.f); });
    getChild<LLButton>("width_chip_5")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(5.f); });
    getChild<LLButton>("width_chip_10")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(10.f); });
    getChild<LLButton>("width_chip_20")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(20.f); });
    if (mShapeRound)  mShapeRound->setCommitCallback([this](LLUICtrl*, const LLSD&) { onShapeBtn(false); });
    if (mShapeSquare) mShapeSquare->setCommitCallback([this](LLUICtrl*, const LLSD&) { onShapeBtn(true); });
    if (mTransparency)
    {
        mTransparency->setValue(gSavedSettings.getF32("WolfTerrainPaintBrushTransparency"));
        mTransparency->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTransparency(); });
    }

    // Actions & utility strip
    mArm     = getChild<LLButton>("paint_arm");
    mEnabled = getChild<LLCheckBoxCtrl>("paint_enabled");
    mUndo    = getChild<LLButton>("paint_undo");
    mClear   = getChild<LLButton>("paint_clear");
    mSave    = getChild<LLButton>("paint_save");
    mCaves   = getChild<LLButton>("paint_caves");
    if (mArm)     mArm->setCommitCallback([this](LLUICtrl*, const LLSD&) { onArm(); });
    if (mEnabled) mEnabled->setCommitCallback([this](LLUICtrl*, const LLSD&) { onEnabled(); });
    if (mUndo)    mUndo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onUndo(); });
    if (mClear)   mClear->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClear(); });
    getChild<LLButton>("paint_revert")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRevert(); });
    if (mSave)    mSave->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSave(); });
    if (mCaves)
    {
        mCaves->setCommitCallback([this](LLUICtrl*, const LLSD&)
        {
            if (!WolfCaves::onWolf()) { setStatus("Sorry, this function is only available on Wolf Territories Grid.", true); return; }
            if (armed())
            {
                LLToolset* ts = LLToolMgr::getInstance()->getCurrentToolset();
                if (ts) ts->selectTool(LLToolCompTranslate::getInstance());
            }
            LLFloaterReg::showInstance("wolf_caves");
        });
    }

    // Match the last-used flora preset if already selected, otherwise update cleanly on first rebuild()
    setMode(MODE_FLOWERS, false);
    return true;
}

bool WolfPanelTerrainPaint::armed() const
{
    return LLToolMgr::getInstance()->getCurrentTool() == WolfToolTerrainPaint::getInstance();
}

std::string WolfPanelTerrainPaint::activeBrushName() const
{
    switch (mMode)
    {
        case MODE_TEXTURES:
            return llformat("Texture Slot %d", mActiveTexSlot + 1);
        case MODE_GRASS:
            return WolfTerrainPaint::grassPresetDef(mLastGrassPreset).mName;
        case MODE_FLOWERS:
            return WolfTerrainPaint::grassPresetDef(mLastFlowerPreset).mName;
        case MODE_TREES:
        {
            const S32 tp = WolfTerrainPaint::clampTreePreset(gSavedSettings.getS32("WolfTerrainPaintTreePreset"));
            return WolfTerrainPaint::treePresetDef(tp).mName;
        }
        case MODE_WATER:
            return "Water";
        case MODE_ERASE:
            return "Eraser";
        default:
            return "Paint";
    }
}

void WolfPanelTerrainPaint::updateModeVisibility()
{
    for (S32 m = 0; m < MODE_COUNT; ++m)
    {
        if (mModeBtn[m])   mModeBtn[m]->setToggleState(m == (S32)mMode);
        if (mModePanel[m]) mModePanel[m]->setVisible(m == (S32)mMode);
    }
    const bool is_tex = (mMode == MODE_TEXTURES);
    if (mTransparencyLbl) mTransparencyLbl->setVisible(is_tex);
    if (mTransparency)    mTransparency->setVisible(is_tex);
    if (mBrushContextTip)
    {
        mBrushContextTip->setVisible(!is_tex);
        if (mMode == MODE_TREES)
            mBrushContextTip->setText(std::string("Click once to plant a hero tree. Drag to grow a woodland. Alt+drag orbits camera."));
        else if (mMode == MODE_ERASE)
            mBrushContextTip->setText(std::string("Eraser removes textures, grass, flowers, trees & water. Alt+drag orbits camera."));
        else
            mBrushContextTip->setText(std::string("Tip: Alt+drag orbits the camera while painting. Press Esc any time to stop."));
    }
}

void WolfPanelTerrainPaint::setMode(Mode mode, bool announce)
{
    mMode = mode;
    WolfToolTerrainPaint* tool = WolfToolTerrainPaint::getInstance();
    switch (mode)
    {
        case MODE_TEXTURES:
            tool->setErase(false);
            tool->setSlot(mActiveTexSlot);
            break;
        case MODE_GRASS:
            tool->setErase(false);
            tool->setSlot(-3);
            gSavedSettings.setS32("WolfTerrainPaintGrassPreset", WolfTerrainPaint::clampGrassPreset(mLastGrassPreset));
            break;
        case MODE_FLOWERS:
            tool->setErase(false);
            tool->setSlot(-3);
            gSavedSettings.setS32("WolfTerrainPaintGrassPreset", llclamp(mLastFlowerPreset, 5, WolfTerrainPaint::GRASS_PRESETS - 1));
            break;
        case MODE_TREES:
            tool->setErase(false);
            tool->setSlot(-4);
            break;
        case MODE_WATER:
            tool->setErase(false);
            tool->setSlot(-2);
            break;
        case MODE_ERASE:
            tool->setErase(true);
            break;
        default:
            break;
    }
    updateModeVisibility();
    if (mArm)
    {
        const bool is_armed = armed();
        if (mMode == MODE_ERASE)
            mArm->setLabel(is_armed ? "Eraser Active — Drag on Ground (Esc to Stop)" : "Start Erasing on Ground");
        else
            mArm->setLabel(is_armed ? llformat("Painting Active: %s (Esc to Stop)", activeBrushName().c_str())
                                    : llformat("Start Painting — %s", activeBrushName().c_str()));
    }
    if (announce)
    {
        if (mMode == MODE_TREES)
            setStatus(llformat("Ready: %s. Click once for a single tree, or drag for a woodland.", activeBrushName().c_str()), false);
        else if (mMode == MODE_ERASE)
            setStatus("Eraser ready — drag across the ground to remove paint inside your brush.", false);
        else
            setStatus(llformat("Tool selected: %s.", activeBrushName().c_str()), false);
    }
}

void WolfPanelTerrainPaint::setStatus(const std::string& msg, bool error)
{
    if (!mStatus) return;
    mStatus->setText(msg);
    mStatus->setColor(error ? LLColor4(1.f, 0.54f, 0.54f, 1.f) : LLColor4(0.80f, 0.84f, 0.90f, 1.f));
}

void WolfPanelTerrainPaint::draw()
{
    if (!mFitted) { mFitted = true; WolfGrid::fitFloaterToContents(this); }
    if (mCaves) mCaves->setVisible(WolfCaves::onWolf());
    if (!WolfGrid::isOnWolfTerritories())
    {
        setStatus("Sorry, this function is only available on Wolf Territories Grid.", true);
        LLPanel::draw();
        return;
    }
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (now >= mNextPoll)
    {
        mNextPoll = now + 0.25;
        WolfTerrainPaint& tp = WolfTerrainPaint::instance();
        WolfToolTerrainPaint* tool = WolfToolTerrainPaint::getInstance();
        const std::string msg = tool->takeMessage();
        if (!msg.empty())
        {
            if (msg.find("laid —") != std::string::npos) mClearedStrokes.clear();
            setStatus(msg, msg.find("Save to keep") == std::string::npos);
        }
        LLViewerRegion* rgn = gAgent.getRegion();
        const U64 handle = rgn ? rgn->getHandle() : 0;
        const WolfTerrainPaint::Record* r = tp.current();
        const WolfTerrainPaint::Edit* ed = tp.edit();
        const bool fetching = tp.fetching();
        const bool is_armed = armed();
        if ((mWasSaving && !tp.saving()) || (r && (handle != mShownHandle || r->mVersion != mShownVersion))
            || (!r && mShownHandle != 0) || fetching != mShownFetching || is_armed != mShownArmed
            || (ed && ed->mRev != mShownRev) || (!ed && mShownRev != 0xffffffff))
        {
            if (handle != mShownHandle) { mClearedStrokes.clear(); mModeInitialized = false; }
            mShownFetching = fetching;
            mShownArmed = is_armed;
            refresh();
        }
    }
    LLPanel::draw();
}

void WolfPanelTerrainPaint::refresh()
{
    if (gDisconnected) return;
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    const WolfTerrainPaint::Record* r = tp.current();
    LLViewerRegion* rgn = gAgent.getRegion();
    const U64 handle = rgn ? rgn->getHandle() : 0;
    if (mWasSaving && !tp.saving())
    {
        mWasSaving = false;
        if (tp.lastError().empty())
        {
            mClearedStrokes.clear();
            setStatus(getString("str_saved"), false);
            mShownVersion = -1;
        }
        else setStatus(getString("str_save_failed") + " " + tp.lastError(), true);
    }
    const bool is_armed = armed();
    if (mArm)
    {
        mArm->setToggleState(is_armed);
        if (mMode == MODE_ERASE)
            mArm->setLabel(is_armed ? "Eraser Active — Drag on Ground (Esc to Stop)" : "Start Erasing on Ground");
        else
            mArm->setLabel(is_armed ? llformat("Painting Active: %s (Esc to Stop)", activeBrushName().c_str())
                                    : llformat("Start Painting — %s", activeBrushName().c_str()));
    }
    if (!r)
    {
        if (mRegionHdr) mRegionHdr->setText(std::string("Paint the Ground"));
        if (mNote) mNote->setText(getString(tp.fetching() ? "str_fetching" : "str_off_grid"));
        for (S32 m = 0; m < MODE_COUNT; ++m) if (mModeBtn[m]) mModeBtn[m]->setEnabled(false);
        for (S32 i = 0; i < WolfTerrainPaint::SLOTS; ++i)
        {
            if (mTex[i])       mTex[i]->setEnabled(false);
            if (mUse[i])       mUse[i]->setEnabled(false);
            if (mClearSlot[i]) mClearSlot[i]->setEnabled(false);
        }
        if (mArm)     mArm->setEnabled(false);
        if (mSave)    mSave->setEnabled(false);
        if (mUndo)    mUndo->setEnabled(false);
        if (mClear)   mClear->setEnabled(false);
        if (mEnabled) mEnabled->setEnabled(false);
        if (mCount)   mCount->setText(LLStringUtil::null);
        mShownHandle = 0; mShownVersion = -1; mShownRev = 0xffffffff;
        if (!tp.fetching() && tp.fetchedFor() != handle) tp.refresh();
        return;
    }
    if (handle != mShownHandle && !tp.fetching() && tp.lastFetchAgeSecs() > 10.0) tp.refresh();
    rebuild();
    mShownHandle = handle;
    mShownVersion = r->mVersion;
    mShownRev = tp.edit() ? tp.edit()->mRev : 0xffffffff;
}

void WolfPanelTerrainPaint::rebuild()
{
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    const WolfTerrainPaint::Record* r = tp.current();
    WolfTerrainPaint::Edit* ed = tp.beginEdit();
    if (!r || !ed) return;

    if (!mModeInitialized)
    {
        mModeInitialized = true;
        // Start on Textures if slot 1 already holds a texture; otherwise showcase Flowers cards
        setMode(ed->mTextures[0].mId.notNull() ? MODE_TEXTURES : MODE_FLOWERS, false);
    }

    const bool all = tp.canEditAll();
    LLViewerRegion* rgn = gAgent.getRegion();
    const bool overlay_known = rgn && rgn->getParcelOverlay();

    if (mRegionHdr) mRegionHdr->setText(r->mName);
    for (S32 m = 0; m < MODE_COUNT; ++m) if (mModeBtn[m]) mModeBtn[m]->setEnabled(true);

    S32 n_tex = 0, n_grass = 0, n_flowers = 0, n_trees = 0, n_water = 0, n_erase = 0;
    for (const WolfTerrainPaint::Stroke& st : ed->mStrokes)
    {
        if (st.mSlot >= 0) ++n_tex;
        else if (st.mSlot == -1) ++n_erase;
        else if (st.mSlot == -2) ++n_water;
        else if (st.mSlot == -3)
        {
            if (st.mGrassPreset >= 5) ++n_flowers;
            else ++n_grass;
        }
        else if (st.mSlot == -4) ++n_trees;
    }
    auto set_cnt = [](LLTextBox* tb, S32 n)
    {
        if (tb) tb->setText(n > 0 ? llformat("%d", n) : std::string());
    };
    set_cnt(mModeCnt[MODE_TEXTURES], n_tex);
    set_cnt(mModeCnt[MODE_GRASS], n_grass);
    set_cnt(mModeCnt[MODE_FLOWERS], n_flowers);
    set_cnt(mModeCnt[MODE_TREES], n_trees);
    set_cnt(mModeCnt[MODE_WATER], n_water);
    set_cnt(mModeCnt[MODE_ERASE], n_erase);

    // Texture slot cards
    for (S32 i = 0; i < WolfTerrainPaint::SLOTS; ++i)
    {
        const WolfTerrainPaint::Slot& s = ed->mTextures[i];
        const bool has_tex = s.mId.notNull();
        if (mTex[i]) { mTex[i]->setEnabled(true); mTex[i]->setImageAssetID(s.mId); }
        if (mUse[i]) { mUse[i]->setEnabled(true); mUse[i]->setToggleState(i == mActiveTexSlot); }
        if (mClearSlot[i]) mClearSlot[i]->setEnabled(has_tex);
        if (mSlotMeta[i])
        {
            mSlotMeta[i]->setText(has_tex ? llformat("%.1fm %s %s", s.mScale, "•", s.mWorld ? "Grid" : "Path") : "Empty");
        }
        if (mSlotUsed[i])
        {
            S32 used = 0;
            for (const WolfTerrainPaint::Stroke& st : ed->mStrokes) if (st.mSlot == i) ++used;
            mSlotUsed[i]->setText(used ? llformat("%d stroke%s", used, used == 1 ? "" : "s") : std::string());
        }
    }
    const WolfTerrainPaint::Slot& active_s = ed->mTextures[mActiveTexSlot];
    const bool active_has_tex = active_s.mId.notNull();
    if (mActiveSlotLbl)  mActiveSlotLbl->setText(llformat("Slot %d Tiling", mActiveTexSlot + 1));
    if (mActiveTexScale) { mActiveTexScale->setEnabled(active_has_tex); mActiveTexScale->set(active_has_tex ? active_s.mScale : 4.f); }
    if (mTexModeGrid)    { mTexModeGrid->setEnabled(active_has_tex); mTexModeGrid->setToggleState(active_has_tex && active_s.mWorld); }
    if (mTexModePath)    { mTexModePath->setEnabled(active_has_tex); mTexModePath->setToggleState(active_has_tex && !active_s.mWorld); }

    // Highlight active grass / flower / tree cards
    const S32 cur_gp = WolfTerrainPaint::clampGrassPreset(gSavedSettings.getS32("WolfTerrainPaintGrassPreset"));
    for (S32 g = 0; g < 5; ++g)
    {
        if (mGrassCard[g]) mGrassCard[g]->setToggleState(g == (mMode == MODE_GRASS ? cur_gp : mLastGrassPreset));
    }
    for (S32 f = 0; f < 8; ++f)
    {
        const S32 p = 5 + f;
        if (mFlowerCard[f]) mFlowerCard[f]->setToggleState(p == (mMode == MODE_FLOWERS ? cur_gp : mLastFlowerPreset));
    }
    const F32 gh = WolfTerrainPaint::clampGrassHeight(gSavedSettings.getF32("WolfTerrainPaintGrassHeight"));
    const F32 gd = WolfTerrainPaint::clampOpacity(gSavedSettings.getF32("WolfTerrainPaintGrassDensity"));
    if (mGrassHeight)   mGrassHeight->set(gh);
    if (mGrassDensity)  mGrassDensity->setValue(gd);
    if (mFlowerHeight)  mFlowerHeight->set(gh);
    if (mFlowerDensity) mFlowerDensity->setValue(gd);

    const S32 cur_tp = WolfTerrainPaint::clampTreePreset(gSavedSettings.getS32("WolfTerrainPaintTreePreset"));
    for (S32 t = 0; t < WolfTerrainPaint::TREE_PRESETS; ++t)
    {
        if (mTreeCard[t]) mTreeCard[t]->setToggleState(t == cur_tp);
    }

    // Brush shape buttons
    const bool sq = gSavedSettings.getString("WolfTerrainPaintBrushShape") == "square";
    if (mShapeRound)  mShapeRound->setToggleState(!sq);
    if (mShapeSquare) mShapeSquare->setToggleState(sq);

    // Erase mode summary
    if (mEraseSummary)
    {
        if (ed->mStrokes.empty())
            mEraseSummary->setText(std::string("Nothing is painted in this region yet. Pick Textures, Grass, Flowers, Trees or Water above to start."));
        else
            mEraseSummary->setText(llformat("Current paint on %s:\n  • %d texture stroke%s\n  • %d grass & %d flower bed%s\n  • %d tree stroke%s  •  %d water stream%s",
                                            r->mName.c_str(), n_tex, n_tex == 1 ? "" : "s",
                                            n_grass, n_flowers, n_flowers == 1 ? "" : "s",
                                            n_trees, n_trees == 1 ? "" : "s",
                                            n_water, n_water == 1 ? "" : "s"));
    }

    updateModeVisibility();
    if (mEnabled) { mEnabled->set(ed->mEnabled); mEnabled->setEnabled(all); }
    if (mArm)
    {
        const bool is_armed = armed();
        mArm->setEnabled(ed->mEnabled);
        mArm->setToggleState(is_armed);
        if (mMode == MODE_ERASE)
            mArm->setLabel(is_armed ? "Eraser Active — Drag on Ground (Esc to Stop)" : "Start Erasing on Ground");
        else
            mArm->setLabel(is_armed ? llformat("Painting Active: %s (Esc to Stop)", activeBrushName().c_str())
                                    : llformat("Start Painting — %s", activeBrushName().c_str()));
    }
    if (mUndo)  mUndo->setEnabled(!ed->mStrokes.empty() || !mClearedStrokes.empty());
    if (mClear) mClear->setEnabled(!ed->mStrokes.empty());
    if (mSave)
    {
        mSave->setEnabled(!tp.saving());
        mSave->setLabel(ed->mDirty ? "Save to Region *" : "Save to Region");
    }
    if (mCount)
    {
        mCount->setText(llformat("%d stroke%s%s", (S32)ed->mStrokes.size(), ed->mStrokes.size() == 1 ? "" : "s", ed->mDirty ? " • Unsaved" : ""));
    }
    LLStringUtil::format_map_t args;
    args["[REGION]"] = r->mName;
    args["[STATE]"] = r->mStored ? llformat("v%d", r->mVersion) : std::string("unsaved region");
    if (mNote) mNote->setText(getString(all ? "str_note_all" : (overlay_known ? "str_note_parcel" : "str_note_no_overlay"), args));
}

void WolfPanelTerrainPaint::onTexture(S32 slot)
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed) return;
    const LLUUID id = mTex[slot]->getImageAssetID();
    if (id.isNull()) { onClearSlot(slot); return; }
    ed->mTextures[slot].mId = id;
    if (ed->mTextures[slot].mScale <= 0.f) ed->mTextures[slot].mScale = 4.f;
    mActiveTexSlot = slot;
    WolfTerrainPaint::instance().editPaletteChanged();
    setMode(MODE_TEXTURES, false);
    setStatus(llformat("Texture Slot %d set — ready to paint.", slot + 1), false);
    rebuild();
}

void WolfPanelTerrainPaint::onActiveTexScale()
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed || !mActiveTexScale || ed->mTextures[mActiveTexSlot].mId.isNull()) return;
    ed->mTextures[mActiveTexSlot].mScale = WolfTerrainPaint::clampScale(mActiveTexScale->get());
    mActiveTexScale->set(ed->mTextures[mActiveTexSlot].mScale);
    WolfTerrainPaint::instance().editPaletteChanged();
    rebuild();
}

void WolfPanelTerrainPaint::onClearSlot(S32 slot)
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed) return;
    S32 used = 0;
    for (const WolfTerrainPaint::Stroke& st : ed->mStrokes) if (st.mSlot == slot) ++used;
    if (used)
    {
        setStatus(llformat("Slot %d is under %d stroke%s — erase or undo them first.", slot + 1, used, used == 1 ? "" : "s"), true);
        if (mTex[slot]) mTex[slot]->setImageAssetID(ed->mTextures[slot].mId);
        return;
    }
    ed->mTextures[slot] = WolfTerrainPaint::Slot();
    WolfTerrainPaint::instance().editPaletteChanged();
    rebuild();
}

void WolfPanelTerrainPaint::onTexMode(bool world)
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed || ed->mTextures[mActiveTexSlot].mId.isNull()) { rebuild(); return; }
    ed->mTextures[mActiveTexSlot].mWorld = world;
    WolfTerrainPaint::instance().editPaletteChanged();
    setStatus(llformat("Slot %d now tiles %s.", mActiveTexSlot + 1, world ? "on the World Grid" : "along the Path"), false);
    rebuild();
}

void WolfPanelTerrainPaint::onSelectTexSlot(S32 slot)
{
    mActiveTexSlot = llclamp(slot, 0, WolfTerrainPaint::SLOTS - 1);
    setMode(MODE_TEXTURES, false);
    rebuild();
}

void WolfPanelTerrainPaint::onWaterParam()
{
    if (mWaterLevel) gSavedSettings.setF32("WolfTerrainPaintWaterLevel", llclamp(mWaterLevel->get(), 0.f, 10.f));
    if (mWaterDepth) gSavedSettings.setF32("WolfTerrainPaintWaterDepth", llclamp(mWaterDepth->get(), 0.05f, 20.f));
}

void WolfPanelTerrainPaint::onWaterPreset(F32 level, F32 depth, const char* name)
{
    gSavedSettings.setF32("WolfTerrainPaintWaterLevel", level);
    gSavedSettings.setF32("WolfTerrainPaintWaterDepth", depth);
    if (mWaterLevel) mWaterLevel->set(level);
    if (mWaterDepth) mWaterDepth->set(depth);
    setMode(MODE_WATER, false);
    setStatus(llformat("Water preset: %s (height %.1f m, depth %.1f m).", name, level, depth), false);
}

void WolfPanelTerrainPaint::onGrassPresetCard(S32 preset)
{
    const S32 p = WolfTerrainPaint::clampGrassPreset(preset);
    const WolfTerrainPaint::GrassPresetDef& def = WolfTerrainPaint::grassPresetDef(p);
    if (p < 5) mLastGrassPreset = p;
    else mLastFlowerPreset = p;
    gSavedSettings.setS32("WolfTerrainPaintGrassPreset", p);
    gSavedSettings.setF32("WolfTerrainPaintGrassHeight", def.mDefaultHeight);
    gSavedSettings.setF32("WolfTerrainPaintGrassDensity", def.mDefaultDensity);
    if (mGrassHeight)   mGrassHeight->set(def.mDefaultHeight);
    if (mGrassDensity)  mGrassDensity->setValue(def.mDefaultDensity);
    if (mFlowerHeight)  mFlowerHeight->set(def.mDefaultHeight);
    if (mFlowerDensity) mFlowerDensity->setValue(def.mDefaultDensity);
    setMode(p < 5 ? MODE_GRASS : MODE_FLOWERS, false);
    rebuild();
    setStatus(llformat("%s selected (height %.2f m, density %d%%).", def.mName, def.mDefaultHeight, ll_round(def.mDefaultDensity * 100.f)), false);
}

void WolfPanelTerrainPaint::onGrassParam(bool from_flower)
{
    LLSpinCtrl* h = from_flower ? mFlowerHeight : mGrassHeight;
    LLSliderCtrl* d = from_flower ? mFlowerDensity : mGrassDensity;
    if (h)
    {
        const F32 hv = WolfTerrainPaint::clampGrassHeight(h->get());
        gSavedSettings.setF32("WolfTerrainPaintGrassHeight", hv);
        if (mGrassHeight)  mGrassHeight->set(hv);
        if (mFlowerHeight) mFlowerHeight->set(hv);
    }
    if (d)
    {
        const F32 dv = WolfTerrainPaint::clampOpacity(d->getValueF32());
        gSavedSettings.setF32("WolfTerrainPaintGrassDensity", dv);
        if (mGrassDensity)  mGrassDensity->setValue(dv);
        if (mFlowerDensity) mFlowerDensity->setValue(dv);
    }
}

void WolfPanelTerrainPaint::onTreePresetCard(S32 preset)
{
    const S32 p = WolfTerrainPaint::clampTreePreset(preset);
    const WolfTerrainPaint::TreePresetDef& def = WolfTerrainPaint::treePresetDef(p);
    gSavedSettings.setS32("WolfTerrainPaintTreePreset", p);
    gSavedSettings.setF32("WolfTerrainPaintTreeHeight", def.mDefaultHeight);
    gSavedSettings.setF32("WolfTerrainPaintTreeDensity", def.mDefaultDensity);
    if (mTreeHeight)  mTreeHeight->set(def.mDefaultHeight);
    if (mTreeDensity) mTreeDensity->setValue(def.mDefaultDensity);
    setMode(MODE_TREES, false);
    rebuild();
    setStatus(llformat("%s selected (height %.1f m, density %d%%). Click once for 1 tree, or drag for woodland.",
                       def.mName, def.mDefaultHeight, ll_round(def.mDefaultDensity * 100.f)), false);
}

void WolfPanelTerrainPaint::onTreeParam()
{
    if (mTreeHeight) gSavedSettings.setF32("WolfTerrainPaintTreeHeight", WolfTerrainPaint::clampTreeHeight(mTreeHeight->get()));
    if (mTreeDensity) gSavedSettings.setF32("WolfTerrainPaintTreeDensity", WolfTerrainPaint::clampOpacity(mTreeDensity->getValueF32()));
}

void WolfPanelTerrainPaint::onWidth()
{
    if (mWidth) gSavedSettings.setF32("WolfTerrainPaintBrushWidth", WolfTerrainPaint::clampWidth(mWidth->getValueF32()));
}

void WolfPanelTerrainPaint::onWidthChip(F32 w)
{
    const F32 cw = WolfTerrainPaint::clampWidth(w);
    gSavedSettings.setF32("WolfTerrainPaintBrushWidth", cw);
    if (mWidth) mWidth->setValue(cw);
    setStatus(llformat("Brush width set to %.0f m.", cw), false);
}

void WolfPanelTerrainPaint::onShapeBtn(bool square)
{
    gSavedSettings.setString("WolfTerrainPaintBrushShape", square ? "square" : "round");
    if (mShapeRound)  mShapeRound->setToggleState(!square);
    if (mShapeSquare) mShapeSquare->setToggleState(square);
    setStatus(square ? "Square brush: north-aligned square matching the region grid. Water still follows your line."
                     : "Round brush: smooth circle as wide as the brush.", false);
}

void WolfPanelTerrainPaint::onTransparency()
{
    if (mTransparency) gSavedSettings.setF32("WolfTerrainPaintBrushTransparency", llclamp(mTransparency->getValueF32(), 0.f, 90.f));
}

void WolfPanelTerrainPaint::onArm()
{
    LLToolset* ts = LLToolMgr::getInstance()->getCurrentToolset();
    if (!ts) return;
    if (armed())
    {
        ts->selectTool(LLToolCompTranslate::getInstance());
        setStatus("", false);
    }
    else
    {
        WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
        if (!ed) { setStatus(getString("str_off_grid"), true); return; }
        if (!ed->mEnabled) { setStatus("Tick \"Show ground paint in region\" before painting.", true); return; }
        ts->selectTool(WolfToolTerrainPaint::getInstance());
        setStatus(getString("str_armed"), false);
    }
    refresh();
}

void WolfPanelTerrainPaint::onEnabled()
{
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    WolfTerrainPaint::Edit* ed = tp.beginEdit();
    if (!ed) return;
    ed->mEnabled = mEnabled->get();
    if (!ed->mEnabled && armed()) onArm();
    tp.editChanged();
    setStatus(ed->mEnabled ? "Showing ground paint — Save to keep it." : "Ground paint hidden (kept, not shown) — Save to keep it.", false);
    rebuild();
}

void WolfPanelTerrainPaint::onUndo()
{
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    WolfTerrainPaint::Edit* ed = tp.edit();
    if (!ed) return;
    if (!ed->mStrokes.empty())
    {
        ed->mStrokes.pop_back();
        tp.editChanged();
        setStatus("Last stroke removed.", false);
        rebuild();
    }
    else if (!mClearedStrokes.empty())
    {
        const S32 n = (S32)mClearedStrokes.size();
        ed->mStrokes = std::move(mClearedStrokes);
        mClearedStrokes.clear();
        tp.editChanged();
        setStatus(llformat("Restored %d cleared stroke%s.", n, n == 1 ? "" : "s"), false);
        rebuild();
    }
}

void WolfPanelTerrainPaint::onClear()
{
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    WolfTerrainPaint::Edit* ed = tp.edit();
    if (!ed || ed->mStrokes.empty()) return;
    const S32 n = (S32)ed->mStrokes.size();
    mClearedStrokes = ed->mStrokes;
    ed->mStrokes.clear();
    tp.editChanged();
    setStatus(llformat("Cleared %d stroke%s — press Undo to bring them back, or Save to keep.", n, n == 1 ? "" : "s"), false);
    rebuild();
}

void WolfPanelTerrainPaint::onRevert()
{
    if (armed()) onArm();
    mClearedStrokes.clear();
    WolfTerrainPaint::instance().endEdit();
    mShownVersion = -1;
    refresh();
    setStatus("Reverted to the saved paint.", false);
}

void WolfPanelTerrainPaint::onSave()
{
    if (armed()) onArm();
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    setStatus(getString("str_saving"), false);
    mWasSaving = true;
    if (mSave) mSave->setEnabled(false);
    tp.save();
}
