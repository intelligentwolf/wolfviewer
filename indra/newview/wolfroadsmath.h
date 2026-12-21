/**
 * @file wolfroadsmath.h
 * @brief WolfViewer: thin LGPL-2.1 adapter bridging road/bridge/tunnel planning to optional WolfCore.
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

#ifndef WOLF_ROADS_MATH_H
#define WOLF_ROADS_MATH_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "vk/wolfcore_api.h"

#ifdef WOLFCORE_STANDALONE_TEST
#include <dlfcn.h>
#else
#include "vk/wolfcoreloader.h"
#endif

namespace WolfRoadsMath
{
    inline const WolfCoreRoadsApi* api()
    {
#ifdef WOLFCORE_STANDALONE_TEST
        static const WolfCoreRoadsApi* sApi = []() -> const WolfCoreRoadsApi* {
            const char* p = std::getenv("WOLFCORE_TEST_LIB");
            if (!p || !*p) return nullptr;
            void* h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
            if (!h) return nullptr;
            auto entry = reinterpret_cast<PFN_wolfcore_get_api>(dlsym(h, "wolfcore_get_api"));
            if (!entry) return nullptr;
            const WolfCoreApi* wc = entry(WOLFCORE_ABI_VERSION);
            if (!wc || wc->struct_size < offsetof(WolfCoreApi, roads_api) + sizeof(wc->roads_api) || !wc->roads_api)
                return nullptr;
            const WolfCoreRoadsApi* rd = wc->roads_api();
            if (!rd || rd->abi_version != WOLFCORE_ROADS_ABI_VERSION || rd->struct_size < sizeof(WolfCoreRoadsApi))
                return nullptr;
            return rd;
        }();
        return sApi;
#else
        return WolfCoreLoader::roadsApi();
#endif
    }

    inline bool available() { return api() != nullptr; }

    struct Vec2
    {
        float x = 0.f, y = 0.f;
        Vec2() = default;
        Vec2(float x_, float y_) : x(x_), y(y_) {}
        Vec2 operator+(const Vec2& o) const { return { x + o.x, y + o.y }; }
        Vec2 operator-(const Vec2& o) const { return { x - o.x, y - o.y }; }
        Vec2 operator*(float s) const { return { x * s, y * s }; }
        float lenSq() const { return x * x + y * y; }
        float len() const { return std::sqrt(lenSq()); }
    };

    struct Vec3
    {
        float x = 0.f, y = 0.f, z = 0.f;
        Vec3() = default;
        Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
        Vec3 operator+(const Vec3& o) const { return { x + o.x, y + o.y, z + o.z }; }
        Vec3 operator-(const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
        Vec3 operator*(float s) const { return { x * s, y * s, z * s }; }
        float lenSq() const { return x * x + y * y + z * z; }
        float len() const { return std::sqrt(lenSq()); }
    };

    enum EMode { MODE_AUTO = 0, MODE_GROUND = 1, MODE_BRIDGE = 2, MODE_TUNNEL = 3 };
    enum EStyle { STYLE_ASPHALT = 0, STYLE_COBBLE = 1, STYLE_TIMBER = 2, STYLE_GRAVEL = 3, STYLE_FARM_TRACK = 4, STYLE_SPACE_ROAD = 5 };
    enum ESpanKind { SPAN_GROUND = 0, SPAN_BRIDGE = 1, SPAN_TUNNEL = 2 };
    enum EJunctionKind { JUNCTION_NONE = 0, JUNCTION_TEE = 1, JUNCTION_CROSS = 2, JUNCTION_CORNER = 3 };

    struct Params
    {
        EMode mode = MODE_AUTO;
        EStyle style = STYLE_ASPHALT;
        float widthM = 6.5f;
        float maxGrade = 0.16f;
        float airAltitudeM = 0.f;
        float bridgeWaterClearM = 2.0f;
        float bridgeValleyDropM = 2.6f;
        float tunnelHillRiseM = 11.5f;
        float tunnelHeightM = 4.6f;
        float lightSpacingM = 18.0f;
        float pierSpacingM = 14.0f;
        bool sidewalks = true;
        bool streetLights = true;
        bool terraformGround = true;
        float regionSizeM = 256.f;
    };

    struct Sample
    {
        Vec3 pos;
        float groundZ = 0.f;
        float waterZ = 20.f;
        float s = 0.f;
        Vec2 dir;
        ESpanKind kind = SPAN_GROUND;
        bool steep = false;
    };

    struct Segment
    {
        Vec3 a, b;
        float lengthM = 0.f;
        float padStartM = 0.25f;
        float padEndM = 0.25f;
        float yawRad = 0.f;
        float pitchRad = 0.f;
        float grade = 0.f;
        float midGroundZ = 0.f;
        ESpanKind kind = SPAN_GROUND;
        bool steep = false;
        bool needsPierEnd = false;
        bool floatingPod = false;
        float pierBottomZ = 0.f;
        bool needsLight = false;
        bool tunnelStartPortal = false;
        bool tunnelEndPortal = false;
        float maxDeckGroundZ = 0.f;
        float portalExtStartM = 2.10f;
        float portalExtEndM = 2.10f;
        bool needsCliffCut = false;
    };

    struct ExistingRoadSeg
    {
        Vec3 a, b;
        float widthM = 6.5f;
        ESpanKind kind = SPAN_GROUND;
    };

    struct Junction
    {
        EJunctionKind kind = JUNCTION_NONE;
        Vec3 pos;
        Vec3 edgePos;
        Vec2 cornerOrigin;
        Vec2 newDir;
        Vec2 crossDir;
        float newWidthM = 6.5f;
        float crossWidthM = 6.5f;
        float sAlongNew = 0.f;
        float sAlongSelfB = -1.f;
        float plateauHalfM = 4.0f;
        float crossSlope = 0.f;
        bool atStart = false;
        bool atEnd = false;
        bool fromSelf = false;
        bool hasBridge = false;
    };

    struct SubSpan { float startM = 0.f; float endM = 0.f; };

    struct Plan
    {
        bool valid = false;
        std::string error;
        std::vector<Sample> samples;
        std::vector<Segment> segments;
        std::vector<Junction> junctions;
        float totalLengthM = 0.f;
        float groundLengthM = 0.f;
        float bridgeLengthM = 0.f;
        float tunnelLengthM = 0.f;
        float maxObservedGrade = 0.f;
        int steepCount = 0;
        int bridgeSpanCount = 0;
        int tunnelSpanCount = 0;
        int teeJunctionCount = 0;
        int crossJunctionCount = 0;
        int estimatedPrims = 0;
    };

    using HeightQueryFn = std::function<bool(float x, float y, float& groundZ, float& waterZ)>;

    inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
    inline float dot2(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }
    inline float cross2(const Vec2& a, const Vec2& b) { return a.x * b.y - a.y * b.x; }
    inline Vec2 norm2D(const Vec2& v) { const float l = v.len(); return (l > 1e-5f) ? Vec2(v.x / l, v.y / l) : Vec2(1.f, 0.f); }

    inline Vec2 closestPointSeg2D(const Vec2& p, const Vec2& a, const Vec2& b, float& outT)
    {
        const Vec2 ab = b - a;
        const float l2 = ab.lenSq();
        outT = (l2 > 1e-6f) ? clampf(dot2(p - a, ab) / l2, 0.f, 1.f) : 0.f;
        return a + ab * outT;
    }

    inline WolfCoreRoadParams toCParams(const Params& p)
    {
        WolfCoreRoadParams cp{};
        cp.mode = static_cast<int32_t>(p.mode);
        cp.style = static_cast<int32_t>(p.style);
        cp.width_m = p.widthM;
        cp.max_grade = p.maxGrade;
        cp.air_altitude_m = p.airAltitudeM;
        cp.bridge_water_clear_m = p.bridgeWaterClearM;
        cp.bridge_valley_drop_m = p.bridgeValleyDropM;
        cp.tunnel_hill_rise_m = p.tunnelHillRiseM;
        cp.tunnel_height_m = p.tunnelHeightM;
        cp.light_spacing_m = p.lightSpacingM;
        cp.pier_spacing_m = p.pierSpacingM;
        cp.sidewalks = p.sidewalks ? 1u : 0u;
        cp.street_lights = p.streetLights ? 1u : 0u;
        cp.terraform_ground = p.terraformGround ? 1u : 0u;
        cp.region_size_m = p.regionSizeM;
        return cp;
    }

    inline WolfCoreRoadJunction toCJunction(const Junction& j)
    {
        WolfCoreRoadJunction cj{};
        cj.kind = static_cast<int32_t>(j.kind);
        cj.px = j.pos.x; cj.py = j.pos.y; cj.pz = j.pos.z;
        cj.ex = j.edgePos.x; cj.ey = j.edgePos.y; cj.ez = j.edgePos.z;
        cj.cx = j.cornerOrigin.x; cj.cy = j.cornerOrigin.y;
        cj.ndx = j.newDir.x; cj.ndy = j.newDir.y;
        cj.cdx = j.crossDir.x; cj.cdy = j.crossDir.y;
        cj.new_w = j.newWidthM; cj.cross_w = j.crossWidthM;
        cj.s_new = j.sAlongNew; cj.s_self_b = j.sAlongSelfB;
        cj.plateau_half_m = j.plateauHalfM; cj.cross_slope = j.crossSlope;
        cj.at_start = j.atStart ? 1u : 0u;
        cj.at_end = j.atEnd ? 1u : 0u;
        cj.from_self = j.fromSelf ? 1u : 0u;
        cj.has_bridge = j.hasBridge ? 1u : 0u;
        return cj;
    }

    inline Junction fromCJunction(const WolfCoreRoadJunction& cj)
    {
        Junction j;
        j.kind = static_cast<EJunctionKind>(cj.kind);
        j.pos = { cj.px, cj.py, cj.pz };
        j.edgePos = { cj.ex, cj.ey, cj.ez };
        j.cornerOrigin = { cj.cx, cj.cy };
        j.newDir = { cj.ndx, cj.ndy };
        j.crossDir = { cj.cdx, cj.cdy };
        j.newWidthM = cj.new_w; j.crossWidthM = cj.cross_w;
        j.sAlongNew = cj.s_new; j.sAlongSelfB = cj.s_self_b;
        j.plateauHalfM = cj.plateau_half_m; j.crossSlope = cj.cross_slope;
        j.atStart = cj.at_start != 0u;
        j.atEnd = cj.at_end != 0u;
        j.fromSelf = cj.from_self != 0u;
        j.hasBridge = cj.has_bridge != 0u;
        return j;
    }

    inline WolfCoreRoadSegment toCSegment(const Segment& s)
    {
        WolfCoreRoadSegment cs{};
        cs.ax = s.a.x; cs.ay = s.a.y; cs.az = s.a.z;
        cs.bx = s.b.x; cs.by = s.b.y; cs.bz = s.b.z;
        cs.length_m = s.lengthM; cs.pad_start_m = s.padStartM; cs.pad_end_m = s.padEndM;
        cs.yaw_rad = s.yawRad; cs.pitch_rad = s.pitchRad; cs.grade = s.grade;
        cs.mid_ground_z = s.midGroundZ; cs.kind = static_cast<int32_t>(s.kind);
        cs.steep = s.steep ? 1u : 0u;
        cs.needs_pier_end = s.needsPierEnd ? 1u : 0u;
        cs.floating_pod = s.floatingPod ? 1u : 0u;
        cs.needs_light = s.needsLight ? 1u : 0u;
        cs.tunnel_start_portal = s.tunnelStartPortal ? 1u : 0u;
        cs.tunnel_end_portal = s.tunnelEndPortal ? 1u : 0u;
        cs.needs_cliff_cut = s.needsCliffCut ? 1u : 0u;
        cs.pier_bottom_z = s.pierBottomZ; cs.max_deck_ground_z = s.maxDeckGroundZ;
        cs.portal_ext_start_m = s.portalExtStartM; cs.portal_ext_end_m = s.portalExtEndM;
        return cs;
    }

    inline Segment fromCSegment(const WolfCoreRoadSegment& cs)
    {
        Segment s;
        s.a = { cs.ax, cs.ay, cs.az };
        s.b = { cs.bx, cs.by, cs.bz };
        s.lengthM = cs.length_m; s.padStartM = cs.pad_start_m; s.padEndM = cs.pad_end_m;
        s.yawRad = cs.yaw_rad; s.pitchRad = cs.pitch_rad; s.grade = cs.grade;
        s.midGroundZ = cs.mid_ground_z; s.kind = static_cast<ESpanKind>(cs.kind);
        s.steep = cs.steep != 0u;
        s.needsPierEnd = cs.needs_pier_end != 0u;
        s.floatingPod = cs.floating_pod != 0u;
        s.needsLight = cs.needs_light != 0u;
        s.tunnelStartPortal = cs.tunnel_start_portal != 0u;
        s.tunnelEndPortal = cs.tunnel_end_portal != 0u;
        s.needsCliffCut = cs.needs_cliff_cut != 0u;
        s.pierBottomZ = cs.pier_bottom_z; s.maxDeckGroundZ = cs.max_deck_ground_z;
        s.portalExtStartM = cs.portal_ext_start_m; s.portalExtEndM = cs.portal_ext_end_m;
        return s;
    }

    inline std::vector<WolfCoreRoadJunction> toCJunctions(const std::vector<Junction>& js)
    {
        std::vector<WolfCoreRoadJunction> out(js.size());
        for (size_t i = 0; i < js.size(); ++i) out[i] = toCJunction(js[i]);
        return out;
    }

    inline std::vector<WolfCoreRoadExistingSeg> toCExisting(const std::vector<ExistingRoadSeg>& ex)
    {
        std::vector<WolfCoreRoadExistingSeg> out(ex.size());
        for (size_t i = 0; i < ex.size(); ++i)
            out[i] = { ex[i].a.x, ex[i].a.y, ex[i].a.z, ex[i].b.x, ex[i].b.y, ex[i].b.z, ex[i].widthM, static_cast<int32_t>(ex[i].kind) };
        return out;
    }

    inline Vec2 computeCornerOrigin(const Junction& j)
    {
        const auto* rd = api();
        if (!rd || !rd->compute_corner_origin) return { j.pos.x, j.pos.y };
        WolfCoreRoadJunction cj = toCJunction(j);
        float ox = j.pos.x, oy = j.pos.y;
        rd->compute_corner_origin(&cj, &ox, &oy);
        return { ox, oy };
    }

    inline std::vector<Vec2> resampleSpline(const std::vector<Vec2>& waypoints, float stepM, float regionSizeM)
    {
        std::vector<Vec2> out;
        const auto* rd = api();
        if (!rd || !rd->resample_spline || waypoints.empty()) return out;
        std::vector<float> in(waypoints.size() * 2u);
        for (size_t i = 0; i < waypoints.size(); ++i) { in[i * 2u] = waypoints[i].x; in[i * 2u + 1u] = waypoints[i].y; }
        const uint32_t needed = rd->resample_spline(in.data(), static_cast<uint32_t>(waypoints.size()), stepM, regionSizeM, nullptr, 0u);
        if (needed == 0u) return out;
        std::vector<float> buf(static_cast<size_t>(needed) * 2u);
        const uint32_t got = rd->resample_spline(in.data(), static_cast<uint32_t>(waypoints.size()), stepM, regionSizeM, buf.data(), needed);
        out.resize(got);
        for (uint32_t i = 0; i < got; ++i) out[i] = { buf[i * 2u], buf[i * 2u + 1u] };
        return out;
    }

    inline std::vector<SubSpan> trimIntervalAgainstJunctions(
        float totalLenM, const Vec2& segStart, const Vec2& segEnd,
        const std::vector<Junction>& junctions, float clearanceM = 0.25f,
        float minPieceM = 0.45f, float primHalfWidthM = 0.f)
    {
        std::vector<SubSpan> out;
        const auto* rd = api();
        if (!rd || !rd->trim_interval_against_junctions) return { { 0.f, totalLenM } };
        const auto cjs = toCJunctions(junctions);
        const uint32_t needed = rd->trim_interval_against_junctions(
            totalLenM, segStart.x, segStart.y, segEnd.x, segEnd.y,
            cjs.empty() ? nullptr : cjs.data(), static_cast<uint32_t>(cjs.size()),
            clearanceM, minPieceM, primHalfWidthM, nullptr, 0u);
        if (needed == 0u) return out;
        std::vector<WolfCoreRoadSubSpan> cs(needed);
        const uint32_t got = rd->trim_interval_against_junctions(
            totalLenM, segStart.x, segStart.y, segEnd.x, segEnd.y,
            cjs.empty() ? nullptr : cjs.data(), static_cast<uint32_t>(cjs.size()),
            clearanceM, minPieceM, primHalfWidthM, cs.data(), needed);
        out.resize(got);
        for (uint32_t i = 0; i < got; ++i) out[i] = { cs[i].start_m, cs[i].end_m };
        return out;
    }

    inline std::vector<SubSpan> trimKerbOuterEdgeAgainstJunctions(
        float totalLenM, const Vec2& outerStart, const Vec2& outerEnd,
        const Vec2& centerStart, const Vec2& centerEnd, float swWidthM,
        const std::vector<Junction>& junctions, bool connectCurvedCorners = false,
        float minPieceM = 0.18f)
    {
        std::vector<SubSpan> out;
        const auto* rd = api();
        if (!rd || !rd->trim_kerb_outer_edge_against_junctions) return { { 0.f, totalLenM } };
        const auto cjs = toCJunctions(junctions);
        const uint32_t needed = rd->trim_kerb_outer_edge_against_junctions(
            totalLenM, outerStart.x, outerStart.y, outerEnd.x, outerEnd.y,
            centerStart.x, centerStart.y, centerEnd.x, centerEnd.y, swWidthM,
            cjs.empty() ? nullptr : cjs.data(), static_cast<uint32_t>(cjs.size()),
            connectCurvedCorners ? 1u : 0u, minPieceM, nullptr, 0u);
        if (needed == 0u) return out;
        std::vector<WolfCoreRoadSubSpan> cs(needed);
        const uint32_t got = rd->trim_kerb_outer_edge_against_junctions(
            totalLenM, outerStart.x, outerStart.y, outerEnd.x, outerEnd.y,
            centerStart.x, centerStart.y, centerEnd.x, centerEnd.y, swWidthM,
            cjs.empty() ? nullptr : cjs.data(), static_cast<uint32_t>(cjs.size()),
            connectCurvedCorners ? 1u : 0u, minPieceM, cs.data(), needed);
        out.resize(got);
        for (uint32_t i = 0; i < got; ++i) out[i] = { cs[i].start_m, cs[i].end_m };
        return out;
    }

    inline std::vector<SubSpan> trimCurvedKerbSectorAgainstJunctions(
        float beginS, float endS, float rIn, float rOut,
        const Vec2& center, const Vec2& bx, const Vec2& by,
        const std::vector<Junction>& junctions, bool connectCurvedCorners = true)
    {
        std::vector<SubSpan> out;
        const auto* rd = api();
        if (!rd || !rd->trim_curved_kerb_sector_against_junctions) return { { beginS, endS } };
        const auto cjs = toCJunctions(junctions);
        const uint32_t needed = rd->trim_curved_kerb_sector_against_junctions(
            beginS, endS, rIn, rOut, center.x, center.y, bx.x, bx.y, by.x, by.y,
            cjs.empty() ? nullptr : cjs.data(), static_cast<uint32_t>(cjs.size()),
            connectCurvedCorners ? 1u : 0u, nullptr, 0u);
        if (needed == 0u) return out;
        std::vector<WolfCoreRoadSubSpan> cs(needed);
        const uint32_t got = rd->trim_curved_kerb_sector_against_junctions(
            beginS, endS, rIn, rOut, center.x, center.y, bx.x, bx.y, by.x, by.y,
            cjs.empty() ? nullptr : cjs.data(), static_cast<uint32_t>(cjs.size()),
            connectCurvedCorners ? 1u : 0u, cs.data(), needed);
        out.resize(got);
        for (uint32_t i = 0; i < got; ++i) out[i] = { cs[i].start_m, cs[i].end_m };
        return out;
    }

    inline bool isPointInSegmentsCarriageway(
        const Vec2& pt, float ptZ, float marginM,
        const std::vector<Segment>& segments,
        const std::vector<ExistingRoadSeg>& existingRoads = {})
    {
        for (const Segment& s : segments)
        {
            if (std::fabs(ptZ - 0.5f * (s.a.z + s.b.z)) > 3.0f) continue;
            const Vec2 sa(s.a.x, s.a.y), sb(s.b.x, s.b.y), dv = sb - sa;
            const float len = dv.len();
            if (len < 0.05f) continue;
            const Vec2 u = dv * (1.f / len), p(u.y, -u.x);
            const float along = dot2(pt - sa, u), lat = std::fabs(dot2(pt - sa, p));
            if (along >= -s.padStartM && along <= len + s.padEndM && lat <= marginM) return true;
        }
        for (const ExistingRoadSeg& e : existingRoads)
        {
            if (std::fabs(ptZ - 0.5f * (e.a.z + e.b.z)) > 3.0f) continue;
            const Vec2 sa(e.a.x, e.a.y), sb(e.b.x, e.b.y), dv = sb - sa;
            const float len = dv.len();
            if (len < 0.05f) continue;
            const Vec2 u = dv * (1.f / len), p(u.y, -u.x);
            const float along = dot2(pt - sa, u), lat = std::fabs(dot2(pt - sa, p));
            if (along >= -0.15f && along <= len + 0.15f && lat <= e.widthM * 0.5f + 0.35f) return true;
        }
        return false;
    }

    inline bool isPointInJunctionCorridor(const Vec2& pt, const std::vector<Junction>& junctions, float marginM = 1.6f)
    {
        for (const Junction& j : junctions)
        {
            const Vec2 jPos(j.pos.x, j.pos.y);
            if (j.kind == JUNCTION_CORNER)
            {
                const Vec2 arm0 = norm2D(j.atEnd ? (j.newDir * -1.f) : j.newDir);
                const Vec2 arm1 = norm2D(j.crossDir);
                const float rMax = std::max(j.newWidthM, j.crossWidthM) * 0.5f + marginM;
                if ((pt - jPos).len() <= rMax) return true;
                for (int a = 0; a < 2; ++a)
                {
                    const Vec2 d = (a == 0) ? arm0 : arm1;
                    const float hw = ((a == 0) ? j.newWidthM : j.crossWidthM) * 0.5f + marginM;
                    const Vec2 perp(d.y, -d.x);
                    if (dot2(pt - jPos, d) >= -marginM && dot2(pt - jPos, d) <= rMax * 2.0f && std::fabs(dot2(pt - jPos, perp)) <= hw) return true;
                }
                continue;
            }
            const Vec2 jEdge(j.edgePos.x, j.edgePos.y);
            const Vec2 cDir = norm2D(j.crossDir), cPerp(cDir.y, -cDir.x);
            const Vec2 nDir = norm2D(j.newDir), nPerp(nDir.y, -nDir.x);
            const float sinAng = std::max(0.22f, std::fabs(cross2(nDir, cDir)));
            const float cosAng = std::fabs(dot2(nDir, cDir));
            const float cHalfW = j.crossWidthM * 0.5f + marginM;
            const float nHalfW = j.newWidthM * 0.5f + marginM;
            if (std::fabs(dot2(pt - jPos, cPerp)) <= cHalfW && std::fabs(dot2(pt - jPos, cDir)) <= (nHalfW + cHalfW * cosAng) / sinAng + marginM) return true;
            if (j.kind == JUNCTION_TEE)
            {
                const Vec2 edgeDelta = jEdge - jPos;
                const Vec2 stemSide = (edgeDelta.len() > 0.10f) ? norm2D(edgeDelta) : (nDir * (j.atEnd ? -1.f : 1.f));
                if (dot2(pt - jEdge, stemSide) < -0.5f) continue;
            }
            if (std::fabs(dot2(pt - jEdge, nPerp)) <= nHalfW && std::fabs(dot2(pt - jEdge, nDir)) <= (cHalfW + nHalfW * cosAng) / sinAng + marginM) return true;
        }
        return false;
    }

    inline Plan buildPlan(const std::vector<Vec2>& rawWaypoints,
                          const Params& params,
                          const HeightQueryFn& query,
                          const std::vector<ExistingRoadSeg>& existingRoads = {})
    {
        Plan plan;
        const auto* rd = api();
        if (!rd || !rd->build_plan)
        {
            plan.error = "WolfCore road engine is not installed.";
            return plan;
        }
        if (rawWaypoints.empty())
        {
            plan.error = "Add at least two road waypoints.";
            return plan;
        }
        std::vector<float> wp(rawWaypoints.size() * 2u);
        for (size_t i = 0; i < rawWaypoints.size(); ++i) { wp[i * 2u] = rawWaypoints[i].x; wp[i * 2u + 1u] = rawWaypoints[i].y; }
        const WolfCoreRoadParams cp = toCParams(params);
        const auto cex = toCExisting(existingRoads);
        auto qcb = +[](float x, float y, float* gz, float* wz, void* user) -> uint8_t {
            const auto* fn = static_cast<const HeightQueryFn*>(user);
            float g = 0.f, w = 20.f;
            if (!(*fn)(x, y, g, w)) return 0u;
            if (gz) *gz = g;
            if (wz) *wz = w;
            return 1u;
        };
        auto sink = +[](const WolfCoreRoadPlanSummary* sum,
                        const WolfCoreRoadSample* sm, uint32_t smc,
                        const WolfCoreRoadSegment* sg, uint32_t sgc,
                        const WolfCoreRoadJunction* jc, uint32_t jcc,
                        void* user) {
            Plan* out = static_cast<Plan*>(user);
            out->valid = sum->valid != 0u;
            out->error = sum->error;
            out->totalLengthM = sum->total_len_m;
            out->groundLengthM = sum->ground_len_m;
            out->bridgeLengthM = sum->bridge_len_m;
            out->tunnelLengthM = sum->tunnel_len_m;
            out->maxObservedGrade = sum->max_grade;
            out->steepCount = sum->steep_count;
            out->bridgeSpanCount = sum->bridge_span_count;
            out->tunnelSpanCount = sum->tunnel_span_count;
            out->teeJunctionCount = sum->tee_count;
            out->crossJunctionCount = sum->cross_count;
            out->estimatedPrims = sum->est_prims;
            out->samples.resize(smc);
            for (uint32_t i = 0; i < smc; ++i)
            {
                out->samples[i] = { { sm[i].px, sm[i].py, sm[i].pz }, sm[i].ground_z, sm[i].water_z, sm[i].s,
                                    { sm[i].dx, sm[i].dy }, static_cast<ESpanKind>(sm[i].kind), sm[i].steep != 0u };
            }
            out->segments.resize(sgc);
            for (uint32_t i = 0; i < sgc; ++i) out->segments[i] = fromCSegment(sg[i]);
            out->junctions.resize(jcc);
            for (uint32_t i = 0; i < jcc; ++i) out->junctions[i] = fromCJunction(jc[i]);
        };
        rd->build_plan(wp.data(), static_cast<uint32_t>(rawWaypoints.size()), &cp,
                       qcb, const_cast<HeightQueryFn*>(&query),
                       cex.empty() ? nullptr : cex.data(), static_cast<uint32_t>(cex.size()),
                       sink, &plan);
        return plan;
    }
}

#endif // WOLF_ROADS_MATH_H
