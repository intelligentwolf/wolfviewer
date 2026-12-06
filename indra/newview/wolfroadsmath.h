/**
 * @file wolfroadsmath.h
 * @brief WolfViewer: pure geometry, spline sampling, span classification & layout planning for roads, bridges & tunnels.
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
#include <functional>
#include <string>
#include <vector>

namespace WolfRoadsMath
{
    struct Vec2
    {
        float x = 0.f;
        float y = 0.f;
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
        float x = 0.f;
        float y = 0.f;
        float z = 0.f;
        Vec3() = default;
        Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
        Vec3 operator+(const Vec3& o) const { return { x + o.x, y + o.y, z + o.z }; }
        Vec3 operator-(const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
        Vec3 operator*(float s) const { return { x * s, y * s, z * s }; }
        float lenSq() const { return x * x + y * y + z * z; }
        float len() const { return std::sqrt(lenSq()); }
    };

    enum EMode
    {
        MODE_AUTO = 0,
        MODE_GROUND = 1,
        MODE_BRIDGE = 2,
        MODE_TUNNEL = 3
    };

    enum EStyle
    {
        STYLE_ASPHALT = 0,
        STYLE_COBBLE = 1,
        STYLE_TIMBER = 2,
        STYLE_GRAVEL = 3
    };

    enum ESpanKind
    {
        SPAN_GROUND = 0,
        SPAN_BRIDGE = 1,
        SPAN_TUNNEL = 2
    };

    struct Params
    {
        EMode mode = MODE_AUTO;
        EStyle style = STYLE_ASPHALT;
        float widthM = 6.5f;         // carriageway width (m)
        float maxGrade = 0.16f;      // 16%
        float bridgeWaterClearM = 2.0f;
        float bridgeValleyDropM = 2.6f;
        float tunnelHillRiseM = 3.2f;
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
        Vec3 pos;           // planned road deck top surface
        float groundZ = 0.f;
        float waterZ = 20.f;
        float s = 0.f;      // cumulative arc length along polyline
        Vec2 dir;           // unit horizontal tangent
        ESpanKind kind = SPAN_GROUND;
        bool steep = false;
    };

    struct Segment
    {
        Vec3 a;
        Vec3 b;
        float lengthM = 0.f;
        float padStartM = 0.25f;
        float padEndM = 0.25f;
        float yawRad = 0.f;
        float pitchRad = 0.f; // nose up when b.z > a.z
        float grade = 0.f;
        float midGroundZ = 0.f;
        ESpanKind kind = SPAN_GROUND;
        bool steep = false;
        bool needsPierEnd = false;
        float pierBottomZ = 0.f;
        bool needsLight = false;
        bool tunnelStartPortal = false;
        bool tunnelEndPortal = false;
    };

    struct ExistingRoadSeg
    {
        Vec3 a;
        Vec3 b;
        float widthM = 6.5f;
        ESpanKind kind = SPAN_GROUND;
    };

    enum EJunctionKind
    {
        JUNCTION_NONE = 0,
        JUNCTION_TEE = 1,
        JUNCTION_CROSS = 2
    };

    struct Junction
    {
        EJunctionKind kind = JUNCTION_NONE;
        Vec3 pos;                 // intersection center on intersecting road centerline (at deck top Z)
        Vec3 edgePos;             // T-junction: point on existing road edge; Crossroad: == pos
        Vec2 newDir;              // unit XY tangent along new road (for TEE: points toward/from edge)
        Vec2 crossDir;            // unit XY tangent along crossed road
        float newWidthM = 6.5f;
        float crossWidthM = 6.5f;
        bool atStart = false;
        bool atEnd = false;
        bool fromSelf = false;
        bool hasBridge = false;
    };

    struct SubSpan
    {
        float startM = 0.f;
        float endM = 0.f;
    };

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

    inline float clampf(float v, float lo, float hi)
    {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    inline float dot2(const Vec2& a, const Vec2& b)
    {
        return a.x * b.x + a.y * b.y;
    }

    inline float cross2(const Vec2& a, const Vec2& b)
    {
        return a.x * b.y - a.y * b.x;
    }

    inline Vec2 norm2D(const Vec2& v)
    {
        const float l = v.len();
        return (l > 1e-5f) ? Vec2(v.x / l, v.y / l) : Vec2(1.f, 0.f);
    }

    inline Vec2 closestPointSeg2D(const Vec2& p, const Vec2& a, const Vec2& b, float& outT)
    {
        const Vec2 ab = b - a;
        const float abLenSq = ab.lenSq();
        outT = (abLenSq > 1e-8f) ? clampf(dot2(p - a, ab) / abLenSq, 0.f, 1.f) : 0.f;
        return a + ab * outT;
    }

    inline bool intersectSegs2D(const Vec2& a0, const Vec2& a1, const Vec2& b0, const Vec2& b1, float& outU, float& outT)
    {
        const Vec2 r = a1 - a0;
        const Vec2 s = b1 - b0;
        const float denom = cross2(r, s);
        if (std::fabs(denom) < 1e-4f) return false;
        const Vec2 q = b0 - a0;
        const float u = cross2(q, s) / denom;
        const float t = cross2(q, r) / denom;
        if (u < -1e-4f || u > 1.f + 1e-4f || t < -1e-4f || t > 1.f + 1e-4f) return false;
        outU = clampf(u, 0.f, 1.f);
        outT = clampf(t, 0.f, 1.f);
        return true;
    }

    // Subtract any junction crossing corridors from a longitudinal kerb/parapet/stripe line [0, totalLenM].
    inline std::vector<SubSpan> trimIntervalAgainstJunctions(float totalLenM,
                                                             const Vec2& lineStart,
                                                             const Vec2& lineEnd,
                                                             const std::vector<Junction>& junctions,
                                                             float extraMarginM = 0.70f,
                                                             float minPieceM = 0.55f)
    {
        std::vector<SubSpan> spans;
        if (totalLenM < minPieceM) return spans;
        spans.push_back({ 0.f, totalLenM });

        const Vec2 mid = (lineStart + lineEnd) * 0.5f;
        const float lineReach = (lineEnd - lineStart).len() * 0.5f;

        for (const Junction& j : junctions)
        {
            const Vec2 jPos(j.pos.x, j.pos.y);
            const Vec2 eDir = norm2D(j.crossDir);
            const Vec2 ePerp(eDir.y, -eDir.x);

            // Only cut lines passing within lateral corridor of the crossing junction
            const float alongE = std::fabs(dot2(mid - jPos, eDir));
            const float maxAlong = j.newWidthM * 0.65f + lineReach + 3.0f;
            if (alongE > maxAlong) continue;

            const float cutHalf = j.crossWidthM * 0.5f + extraMarginM;
            const float d0 = dot2(lineStart - jPos, ePerp);
            const float d1 = dot2(lineEnd - jPos, ePerp);
            const float dd = d1 - d0;

            float uLo = 0.f, uHi = 1.f;
            if (std::fabs(dd) < 1e-5f)
            {
                if (std::fabs(d0) >= cutHalf) continue;
            }
            else
            {
                float ua = (-cutHalf - d0) / dd;
                float ub = (cutHalf - d0) / dd;
                if (ua > ub) std::swap(ua, ub);
                uLo = std::max(0.f, ua);
                uHi = std::min(1.f, ub);
                if (uHi <= uLo) continue;
            }

            const float cutA = uLo * totalLenM;
            const float cutB = uHi * totalLenM;
            std::vector<SubSpan> next;
            next.reserve(spans.size() + 1);
            for (const SubSpan& sp : spans)
            {
                if (cutB <= sp.startM || cutA >= sp.endM)
                {
                    next.push_back(sp);
                }
                else
                {
                    if (cutA > sp.startM + minPieceM)
                    {
                        next.push_back({ sp.startM, cutA });
                    }
                    if (sp.endM > cutB + minPieceM)
                    {
                        next.push_back({ cutB, sp.endM });
                    }
                }
            }
            spans.swap(next);
            if (spans.empty()) break;
        }
        return spans;
    }

    inline Vec2 catmullRom2D(const Vec2& p0, const Vec2& p1, const Vec2& p2, const Vec2& p3, float t)
    {
        const float t2 = t * t;
        const float t3 = t2 * t;
        return {
            0.5f * ((2.f * p1.x) + (-p0.x + p2.x) * t + (2.f * p0.x - 5.f * p1.x + 4.f * p2.x - p3.x) * t2 + (-p0.x + 3.f * p1.x - 3.f * p2.x + p3.x) * t3),
            0.5f * ((2.f * p1.y) + (-p0.y + p2.y) * t + (2.f * p0.y - 5.f * p1.y + 4.f * p2.y - p3.y) * t2 + (-p0.y + 3.f * p1.y - 3.f * p2.y + p3.y) * t3)
        };
    }

    inline std::vector<Vec2> resampleSpline(const std::vector<Vec2>& waypoints, float stepM, float regionSizeM)
    {
        std::vector<Vec2> out;
        if (waypoints.size() < 2) return out;
        const float margin = 0.75f;
        const float maxC = std::max(margin + 1.f, regionSizeM - margin);
        const float step = clampf(stepM, 0.75f, 3.0f);

        for (size_t i = 0; i + 1 < waypoints.size(); ++i)
        {
            const Vec2& p1 = waypoints[i];
            const Vec2& p2 = waypoints[i + 1];
            const Vec2 p0 = (i > 0) ? waypoints[i - 1] : (p1 * 2.f - p2);
            const Vec2 p3 = (i + 2 < waypoints.size()) ? waypoints[i + 2] : (p2 * 2.f - p1);
            const float chord = (p2 - p1).len();
            if (chord < 0.05f) continue;
            const int divs = std::max(2, (int)std::ceil(chord / step));
            const int startK = out.empty() ? 0 : 1;
            for (int k = startK; k <= divs; ++k)
            {
                const float t = (float)k / (float)divs;
                Vec2 pt = catmullRom2D(p0, p1, p2, p3, t);
                pt.x = clampf(pt.x, margin, maxC);
                pt.y = clampf(pt.y, margin, maxC);
                if (!out.empty() && (pt - out.back()).len() < 0.2f && !(i + 2 == waypoints.size() && k == divs))
                {
                    continue;
                }
                out.push_back(pt);
            }
        }
        return out;
    }

    inline Plan buildPlan(const std::vector<Vec2>& rawWaypoints,
                          const Params& p,
                          const HeightQueryFn& queryHeight,
                          const std::vector<ExistingRoadSeg>& existingRoads = {})
    {
        Plan plan;
        if (rawWaypoints.size() < 2)
        {
            plan.error = "Click at least two points on the ground to draw a road.";
            return plan;
        }

        // 0. T-junction endpoint snapping onto existing road edges (or self non-adjacent segments)
        std::vector<Vec2> waypoints = rawWaypoints;
        struct TeeSnap
        {
            bool active = false;
            Vec3 centerPos;
            Vec3 edgePos;
            Vec2 crossDir;
            float crossWidthM = 6.5f;
            bool hasBridge = false;
            bool fromSelf = false;
        };
        auto findEndpointTee = [&](bool isStart) -> TeeSnap
        {
            TeeSnap best;
            const size_t idx = isStart ? 0 : (waypoints.size() - 1);
            const Vec2 wp = waypoints[idx];
            const Vec2 neighbor = isStart ? waypoints[1] : waypoints[waypoints.size() - 2];
            float bestDist = 1e9f;

            auto trySeg = [&](const Vec3& ea, const Vec3& eb, float eWidth, ESpanKind eKind, bool selfSeg)
            {
                const Vec2 a2(ea.x, ea.y), b2(eb.x, eb.y);
                const Vec2 segV = b2 - a2;
                if (segV.len() < 0.25f) return;
                float t = 0.f;
                const Vec2 c2 = closestPointSeg2D(wp, a2, b2, t);
                const float dist = (wp - c2).len();
                const float maxSnap = eWidth * 0.5f + p.widthM * 0.5f + 3.5f;
                if (dist > maxSnap || dist >= bestDist) return;

                const float zC = ea.z + t * (eb.z - ea.z);
                float cGz = zC - 0.08f, cWz = zC - 5.f;
                if (queryHeight && !queryHeight(c2.x, c2.y, cGz, cWz)) return;
                const float expNewZ = (p.mode == MODE_BRIDGE)
                                          ? std::max(cGz + 1.8f, cWz + p.bridgeWaterClearM)
                                          : std::max(cGz + 0.08f, cWz + 0.25f);
                if (std::fabs(zC - expNewZ) > 3.0f && p.mode != MODE_BRIDGE) return;

                const Vec2 eDir = norm2D(segV);
                const Vec2 ePerp(eDir.y, -eDir.x);
                const Vec2 toNeighbor = neighbor - c2;
                const float latN = dot2(toNeighbor, ePerp);
                float side = 1.f;
                if (std::fabs(latN) > 0.35f) side = (latN >= 0.f) ? 1.f : -1.f;
                else side = (dot2(wp - c2, ePerp) >= 0.f) ? 1.f : -1.f;

                const bool collinearEnd = ((t <= 0.02f || t >= 0.98f) && std::fabs(cross2(norm2D(toNeighbor), eDir)) < 0.25f);
                const Vec2 snappedXY = collinearEnd ? c2 : (c2 + ePerp * (side * (eWidth * 0.5f)));
                if ((snappedXY - neighbor).len() < 0.8f) return;

                bestDist = dist;
                best.active = true;
                best.centerPos = { c2.x, c2.y, zC };
                best.edgePos = { snappedXY.x, snappedXY.y, zC };
                best.crossDir = eDir;
                best.crossWidthM = eWidth;
                best.hasBridge = (eKind == SPAN_BRIDGE);
                best.fromSelf = selfSeg;
            };

            for (const ExistingRoadSeg& e : existingRoads)
            {
                trySeg(e.a, e.b, e.widthM, e.kind, false);
            }
            if (!best.active && waypoints.size() >= 4)
            {
                for (size_t j = 0; j + 1 < waypoints.size(); ++j)
                {
                    if ((int)j == (int)idx || (int)(j + 1) == (int)idx) continue;
                    if (std::abs((int)j - (int)idx) <= 1) continue;
                    float g0 = 20.f, g1 = 20.f, w0 = 10.f;
                    if (!queryHeight || !queryHeight(waypoints[j].x, waypoints[j].y, g0, w0)
                        || !queryHeight(waypoints[j + 1].x, waypoints[j + 1].y, g1, w0)) continue;
                    trySeg({ waypoints[j].x, waypoints[j].y, g0 + 0.08f },
                           { waypoints[j + 1].x, waypoints[j + 1].y, g1 + 0.08f },
                           p.widthM, SPAN_GROUND, true);
                }
            }
            return best;
        };

        TeeSnap teeStart = findEndpointTee(true);
        if (teeStart.active) waypoints.front() = { teeStart.edgePos.x, teeStart.edgePos.y };
        TeeSnap teeEnd = findEndpointTee(false);
        if (teeEnd.active) waypoints.back() = { teeEnd.edgePos.x, teeEnd.edgePos.y };

        std::vector<Vec2> pts = resampleSpline(waypoints, 1.5f, p.regionSizeM);
        if (pts.size() < 2)
        {
            plan.error = "Move the second point slightly farther away from the first.";
            return plan;
        }

        const size_t n = pts.size();
        plan.samples.resize(n);
        float totalS = 0.f;
        for (size_t i = 0; i < n; ++i)
        {
            Sample& sp = plan.samples[i];
            float gz = 22.f, wz = 20.f;
            if (!queryHeight || !queryHeight(pts[i].x, pts[i].y, gz, wz))
            {
                plan.error = "Waiting for terrain heights around your road.";
                plan.samples.clear();
                return plan;
            }
            if (i > 0) totalS += (pts[i] - pts[i - 1]).len();
            sp.s = totalS;
            sp.groundZ = gz;
            sp.waterZ = wz;
            sp.pos = { pts[i].x, pts[i].y, gz + 0.08f };
        }
        plan.totalLengthM = totalS;
        if (plan.totalLengthM < 1.0f)
        {
            plan.error = "The road must be at least 1 metre long.";
            plan.samples.clear();
            return plan;
        }

        // Compute horizontal unit tangents.
        for (size_t i = 0; i < n; ++i)
        {
            Vec2 d;
            if (i == 0) d = pts[1] - pts[0];
            else if (i + 1 == n) d = pts[n - 1] - pts[n - 2];
            else d = pts[i + 1] - pts[i - 1];
            const float l = std::max(1e-4f, d.len());
            plan.samples[i].dir = { d.x / l, d.y / l };
        }

        // Build baseline smooth longitudinal elevation profile (deck Z).
        std::vector<float> deckZ(n, 0.f);
        auto endpointZ = [&](size_t idx) -> float
        {
            const Sample& sp = plan.samples[idx];
            if (p.mode == MODE_BRIDGE) return std::max(sp.groundZ + 1.8f, sp.waterZ + p.bridgeWaterClearM);
            if (sp.groundZ < sp.waterZ + 0.25f) return sp.waterZ + p.bridgeWaterClearM;
            return sp.groundZ + 0.08f;
        };

        if (p.mode == MODE_BRIDGE || p.mode == MODE_TUNNEL)
        {
            const float z0 = endpointZ(0);
            const float z1 = endpointZ(n - 1);
            for (size_t i = 0; i < n; ++i)
            {
                const float u = clampf(plan.samples[i].s / plan.totalLengthM, 0.f, 1.f);
                const float smoothU = u * u * (3.f - 2.f * u);
                float z = z0 + (z1 - z0) * smoothU;
                if (p.mode == MODE_BRIDGE)
                {
                    z = std::max(z, std::max(plan.samples[i].groundZ + 1.4f, plan.samples[i].waterZ + p.bridgeWaterClearM));
                }
                deckZ[i] = z;
                plan.samples[i].kind = (p.mode == MODE_BRIDGE) ? SPAN_BRIDGE : SPAN_TUNNEL;
            }
        }
        else if (p.mode == MODE_GROUND)
        {
            for (size_t i = 0; i < n; ++i)
            {
                deckZ[i] = std::max(plan.samples[i].groundZ + 0.08f, plan.samples[i].waterZ + 0.25f);
                plan.samples[i].kind = SPAN_GROUND;
            }
            // Laplacian smoothing passes over ground elevation to keep smooth crests/valleys
            std::vector<float> tmp = deckZ;
            for (int pass = 0; pass < 6; ++pass)
            {
                for (size_t i = 1; i + 1 < n; ++i)
                {
                    tmp[i] = 0.25f * deckZ[i - 1] + 0.50f * deckZ[i] + 0.25f * deckZ[i + 1];
                }
                deckZ = tmp;
            }
        }
        else // MODE_AUTO: pairwise chord span detection for water bridges, canyon bridges, and mountain tunnels
        {
            for (size_t i = 0; i < n; ++i)
            {
                plan.samples[i].kind = SPAN_GROUND;
                deckZ[i] = std::max(plan.samples[i].groundZ + 0.08f, plan.samples[i].waterZ + p.bridgeWaterClearM * ((plan.samples[i].groundZ < plan.samples[i].waterZ + 0.25f) ? 1.f : 0.f));
            }

            // 1. Water crossings -> bridge spans with smooth approach grades & gentle arch camber
            {
                std::vector<bool> inWater(n, false);
                for (size_t i = 0; i < n; ++i)
                {
                    inWater[i] = (plan.samples[i].groundZ < plan.samples[i].waterZ + 0.25f);
                }
                size_t i = 0;
                while (i < n)
                {
                    if (!inWater[i]) { ++i; continue; }
                    size_t j = i;
                    while (j + 1 < n && inWater[j + 1]) ++j;
                    const size_t lAnchor = (i > 0) ? (i - 1) : i;
                    const size_t rAnchor = (j + 1 < n) ? (j + 1) : j;
                    const float zMinDeck = plan.samples[i].waterZ + p.bridgeWaterClearM;
                    const float zL = std::max(plan.samples[lAnchor].groundZ + 0.08f, zMinDeck);
                    const float zR = std::max(plan.samples[rAnchor].groundZ + 0.08f, zMinDeck);
                    const float spanS = std::max(1.f, plan.samples[rAnchor].s - plan.samples[lAnchor].s);
                    const float camber = (spanS > 16.f) ? std::min(1.4f, spanS * 0.015f) : 0.f;
                    for (size_t k = lAnchor; k <= rAnchor; ++k)
                    {
                        const float u = clampf((plan.samples[k].s - plan.samples[lAnchor].s) / spanS, 0.f, 1.f);
                        const float archLift = camber * 4.f * u * (1.f - u);
                        deckZ[k] = std::max(zMinDeck + archLift, zL + (zR - zL) * u + archLift);
                        if (inWater[k] || (k > lAnchor && k < rAnchor))
                        {
                            plan.samples[k].kind = SPAN_BRIDGE;
                        }
                    }
                    // Ease approach ramps before lAnchor and after rAnchor at <= maxGrade
                    const float rampGrade = std::max(0.05f, p.maxGrade * 0.85f);
                    for (size_t k = lAnchor; k > 0; --k)
                    {
                        const float ds = std::max(0.1f, plan.samples[k].s - plan.samples[k - 1].s);
                        const float target = deckZ[k] - ds * rampGrade;
                        if (plan.samples[k - 1].groundZ + 0.08f < target && plan.samples[k - 1].kind == SPAN_GROUND)
                        {
                            deckZ[k - 1] = target;
                            if (target - plan.samples[k - 1].groundZ >= 0.75f)
                            {
                                plan.samples[k - 1].kind = SPAN_BRIDGE;
                            }
                        }
                        else break;
                    }
                    for (size_t k = rAnchor; k + 1 < n; ++k)
                    {
                        const float ds = std::max(0.1f, plan.samples[k + 1].s - plan.samples[k].s);
                        const float target = deckZ[k] - ds * rampGrade;
                        if (plan.samples[k + 1].groundZ + 0.08f < target && plan.samples[k + 1].kind == SPAN_GROUND)
                        {
                            deckZ[k + 1] = target;
                            if (target - plan.samples[k + 1].groundZ >= 0.75f)
                            {
                                plan.samples[k + 1].kind = SPAN_BRIDGE;
                            }
                        }
                        else break;
                    }
                    i = rAnchor + 1;
                }
            }

            // 2. Dry valley / canyon bridges: maximal non-overlapping rim pairs [L, R]
            {
                struct SpanCand { size_t l = 0, r = 0; float score = 0.f; };
                std::vector<SpanCand> cands;
                for (size_t l = 0; l + 2 < n; ++l)
                {
                    if (plan.samples[l].kind != SPAN_GROUND) continue;
                    const float zL = plan.samples[l].groundZ + 0.08f;
                    for (size_t r = l + 2; r < n; ++r)
                    {
                        if (plan.samples[r].kind != SPAN_GROUND) break;
                        const float spanS = plan.samples[r].s - plan.samples[l].s;
                        if (spanS < 8.0f) continue;
                        const float zR = plan.samples[r].groundZ + 0.08f;
                        if (std::fabs(zR - zL) / spanS > p.maxGrade) continue;

                        bool clearAboveGround = true;
                        float maxDrop = 0.f;
                        float dropIntegral = 0.f;
                        float minGroundInterior = 1e9f;
                        for (size_t m = l + 1; m < r; ++m)
                        {
                            const float u = (plan.samples[m].s - plan.samples[l].s) / spanS;
                            const float zChord = zL + (zR - zL) * u;
                            if (zChord < plan.samples[m].groundZ - 0.15f)
                            {
                                clearAboveGround = false;
                                break;
                            }
                            minGroundInterior = std::min(minGroundInterior, plan.samples[m].groundZ);
                            const float drop = std::max(0.f, zChord - plan.samples[m].groundZ);
                            maxDrop = std::max(maxDrop, drop);
                            const float ds = 0.5f * ((m + 1 < n ? plan.samples[m + 1].s : plan.samples[m].s)
                                                   - (m > 0 ? plan.samples[m - 1].s : plan.samples[m].s));
                            dropIntegral += drop * ds;
                        }
                        // Require a true valley floor below BOTH rims (prevents bridging off a hillside flank onto flat ground)
                        const bool trueValley = (std::min(zL, zR) - minGroundInterior >= 1.0f);
                        if (clearAboveGround && trueValley && maxDrop >= p.bridgeValleyDropM)
                        {
                            cands.push_back({ l, r, dropIntegral - 0.25f * spanS });
                        }
                    }
                }
                std::sort(cands.begin(), cands.end(), [](const SpanCand& a, const SpanCand& b) { return a.score > b.score; });
                std::vector<bool> used(n, false);
                for (const SpanCand& c : cands)
                {
                    bool overlap = false;
                    for (size_t k = c.l; k <= c.r; ++k)
                    {
                        if (used[k] || plan.samples[k].kind != SPAN_GROUND) { overlap = true; break; }
                    }
                    if (overlap) continue;
                    const float zL = plan.samples[c.l].groundZ + 0.08f;
                    const float zR = plan.samples[c.r].groundZ + 0.08f;
                    const float spanS = plan.samples[c.r].s - plan.samples[c.l].s;
                    const float camber = (spanS > 16.f) ? std::min(1.2f, spanS * 0.012f) : 0.f;
                    for (size_t k = c.l; k <= c.r; ++k) used[k] = true;
                    for (size_t m = c.l + 1; m < c.r; ++m)
                    {
                        const float u = (plan.samples[m].s - plan.samples[c.l].s) / spanS;
                        const float zChord = zL + (zR - zL) * u + camber * 4.f * u * (1.f - u);
                        deckZ[m] = std::max(deckZ[m], zChord);
                        if (zChord - plan.samples[m].groundZ >= 0.75f)
                        {
                            plan.samples[m].kind = SPAN_BRIDGE;
                        }
                    }
                }
            }

            // 3. Mountain tunnels: maximal non-overlapping portal pairs [L, R] on remaining ground samples
            {
                struct SpanCand { size_t l = 0, r = 0; float score = 0.f; };
                std::vector<SpanCand> cands;
                for (size_t l = 0; l + 2 < n; ++l)
                {
                    if (plan.samples[l].kind != SPAN_GROUND) continue;
                    const float zL = plan.samples[l].groundZ + 0.08f;
                    for (size_t r = l + 2; r < n; ++r)
                    {
                        if (plan.samples[r].kind != SPAN_GROUND) break;
                        const float spanS = plan.samples[r].s - plan.samples[l].s;
                        if (spanS < 10.0f) continue;
                        const float zR = plan.samples[r].groundZ + 0.08f;
                        if (std::fabs(zR - zL) / spanS > p.maxGrade) continue;

                        bool underRidge = true;
                        float maxCover = 0.f;
                        float coverIntegral = 0.f;
                        float maxGroundInterior = -1e9f;
                        for (size_t m = l + 1; m < r; ++m)
                        {
                            const float u = (plan.samples[m].s - plan.samples[l].s) / spanS;
                            const float zChord = zL + (zR - zL) * u;
                            if (zChord > plan.samples[m].groundZ + 0.15f || zChord < plan.samples[m].waterZ + 0.5f)
                            {
                                underRidge = false;
                                break;
                            }
                            maxGroundInterior = std::max(maxGroundInterior, plan.samples[m].groundZ);
                            const float cover = std::max(0.f, plan.samples[m].groundZ - zChord);
                            maxCover = std::max(maxCover, cover);
                            const float ds = 0.5f * ((m + 1 < n ? plan.samples[m + 1].s : plan.samples[m].s)
                                                   - (m > 0 ? plan.samples[m - 1].s : plan.samples[m].s));
                            coverIntegral += cover * ds;
                        }
                        // Require an actual ridge rising above BOTH portals
                        const bool trueRidge = (maxGroundInterior - std::max(zL, zR) >= 1.5f);
                        if (underRidge && trueRidge && maxCover >= p.tunnelHillRiseM)
                        {
                            cands.push_back({ l, r, coverIntegral - 0.25f * spanS });
                        }
                    }
                }
                std::sort(cands.begin(), cands.end(), [](const SpanCand& a, const SpanCand& b) { return a.score > b.score; });
                std::vector<bool> used(n, false);
                for (const SpanCand& c : cands)
                {
                    bool overlap = false;
                    for (size_t k = c.l; k <= c.r; ++k)
                    {
                        if (used[k] || plan.samples[k].kind != SPAN_GROUND) { overlap = true; break; }
                    }
                    if (overlap) continue;
                    const float zL = plan.samples[c.l].groundZ + 0.08f;
                    const float zR = plan.samples[c.r].groundZ + 0.08f;
                    const float spanS = plan.samples[c.r].s - plan.samples[c.l].s;
                    for (size_t k = c.l; k <= c.r; ++k) used[k] = true;
                    for (size_t m = c.l + 1; m < c.r; ++m)
                    {
                        const float u = (plan.samples[m].s - plan.samples[c.l].s) / spanS;
                        const float zChord = zL + (zR - zL) * u;
                        deckZ[m] = zChord;
                        if (plan.samples[m].groundZ - zChord >= 1.1f)
                        {
                            plan.samples[m].kind = SPAN_TUNNEL;
                        }
                    }
                }
            }

            // 4. Smooth ground-only hills & ensure hysteresis against 1-sample flicker
            std::vector<float> tmp = deckZ;
            for (int pass = 0; pass < 4; ++pass)
            {
                for (size_t i = 1; i + 1 < n; ++i)
                {
                    if (plan.samples[i].kind == SPAN_GROUND
                        && plan.samples[i - 1].kind == SPAN_GROUND
                        && plan.samples[i + 1].kind == SPAN_GROUND)
                    {
                        tmp[i] = std::max(plan.samples[i].waterZ + 0.25f,
                                          0.25f * deckZ[i - 1] + 0.50f * deckZ[i] + 0.25f * deckZ[i + 1]);
                    }
                }
                deckZ = tmp;
            }
            for (size_t i = 1; i + 1 < n; ++i)
            {
                if (plan.samples[i - 1].kind == plan.samples[i + 1].kind && plan.samples[i].kind != plan.samples[i - 1].kind)
                {
                    plan.samples[i].kind = plan.samples[i - 1].kind;
                }
            }
        }

        // Enforce grade limit along interior samples iteratively when road is not clamped to un-terraformed ground.
        for (int pass = 0; pass < 8; ++pass)
        {
            for (size_t i = 1; i < n; ++i)
            {
                const float ds = std::max(0.1f, plan.samples[i].s - plan.samples[i - 1].s);
                const float maxDz = ds * std::max(0.04f, p.maxGrade);
                const float dz = deckZ[i] - deckZ[i - 1];
                if (std::fabs(dz) > maxDz)
                {
                    const float sign = (dz > 0.f) ? 1.f : -1.f;
                    const float excess = std::fabs(dz) - maxDz;
                    if (plan.samples[i].kind != SPAN_GROUND && plan.samples[i - 1].kind != SPAN_GROUND)
                    {
                        deckZ[i - 1] += sign * excess * 0.35f;
                        deckZ[i] -= sign * excess * 0.35f;
                    }
                }
            }
        }

        // Smooth elevation blending at T-junctions & detection of 4-way crossroads (existing roads + self-crossings)
        auto blendDeckAroundS = [&](float sCenter, float targetZ, float blendRadiusM)
        {
            for (size_t k = 0; k < n; ++k)
            {
                const float d = std::fabs(plan.samples[k].s - sCenter);
                if (d < blendRadiusM)
                {
                    float w = 1.f - clampf(d / blendRadiusM, 0.f, 1.f);
                    w = w * w * (3.f - 2.f * w);
                    deckZ[k] = deckZ[k] + (targetZ - deckZ[k]) * w;
                }
            }
        };

        auto addJunctionSorted = [&](const Junction& j)
        {
            for (const Junction& ex : plan.junctions)
            {
                const float dXY = std::hypot(ex.pos.x - j.pos.x, ex.pos.y - j.pos.y);
                if (dXY < 4.0f && ex.kind == j.kind) return;
            }
            plan.junctions.push_back(j);
            if (j.kind == JUNCTION_TEE) ++plan.teeJunctionCount;
            else if (j.kind == JUNCTION_CROSS) ++plan.crossJunctionCount;
        };

        if (teeStart.active)
        {
            if (teeStart.fromSelf)
            {
                // Match current interior deckZ at centerPos if self-T
                float bestD = 1e9f, targetZ = deckZ[0];
                for (size_t k = 2; k < n; ++k)
                {
                    const float d = std::hypot(plan.samples[k].pos.x - teeStart.centerPos.x,
                                               plan.samples[k].pos.y - teeStart.centerPos.y);
                    if (d < bestD) { bestD = d; targetZ = deckZ[k]; }
                }
                teeStart.centerPos.z = targetZ;
                teeStart.edgePos.z = targetZ;
            }
            blendDeckAroundS(0.f, teeStart.centerPos.z, 14.0f);
            Junction j;
            j.kind = JUNCTION_TEE;
            j.pos = teeStart.centerPos;
            j.edgePos = teeStart.edgePos;
            j.newDir = plan.samples[0].dir;
            j.crossDir = teeStart.crossDir;
            j.newWidthM = p.widthM;
            j.crossWidthM = teeStart.crossWidthM;
            j.atStart = true;
            j.fromSelf = teeStart.fromSelf;
            j.hasBridge = teeStart.hasBridge || (plan.samples[0].kind == SPAN_BRIDGE);
            addJunctionSorted(j);
        }

        if (teeEnd.active)
        {
            if (teeEnd.fromSelf)
            {
                float bestD = 1e9f, targetZ = deckZ[n - 1];
                for (size_t k = 0; k + 2 < n; ++k)
                {
                    const float d = std::hypot(plan.samples[k].pos.x - teeEnd.centerPos.x,
                                               plan.samples[k].pos.y - teeEnd.centerPos.y);
                    if (d < bestD) { bestD = d; targetZ = deckZ[k]; }
                }
                teeEnd.centerPos.z = targetZ;
                teeEnd.edgePos.z = targetZ;
            }
            blendDeckAroundS(plan.totalLengthM, teeEnd.centerPos.z, 14.0f);
            Junction j;
            j.kind = JUNCTION_TEE;
            j.pos = teeEnd.centerPos;
            j.edgePos = teeEnd.edgePos;
            j.newDir = plan.samples[n - 1].dir;
            j.crossDir = teeEnd.crossDir;
            j.newWidthM = p.widthM;
            j.crossWidthM = teeEnd.crossWidthM;
            j.atEnd = true;
            j.fromSelf = teeEnd.fromSelf;
            j.hasBridge = teeEnd.hasBridge || (plan.samples[n - 1].kind == SPAN_BRIDGE);
            addJunctionSorted(j);
        }

        // Detect 4-way crossroads against existing roads
        for (size_t k = 0; k + 1 < n; ++k)
        {
            if (plan.samples[k].kind == SPAN_TUNNEL && plan.samples[k + 1].kind == SPAN_TUNNEL) continue;
            const Vec2 P0(plan.samples[k].pos.x, plan.samples[k].pos.y);
            const Vec2 P1(plan.samples[k + 1].pos.x, plan.samples[k + 1].pos.y);
            const Vec2 newD = norm2D(P1 - P0);

            for (const ExistingRoadSeg& e : existingRoads)
            {
                float u = 0.f, t = 0.f;
                const Vec2 A2(e.a.x, e.a.y), B2(e.b.x, e.b.y);
                if (!intersectSegs2D(P0, P1, A2, B2, u, t)) continue;
                const Vec2 eD = norm2D(B2 - A2);
                if (std::fabs(cross2(newD, eD)) < 0.22f) continue;

                const float sCross = plan.samples[k].s + u * (plan.samples[k + 1].s - plan.samples[k].s);
                if (teeStart.active && sCross < 4.5f) continue;
                if (teeEnd.active && (plan.totalLengthM - sCross) < 4.5f) continue;

                const float zNew = deckZ[k] + u * (deckZ[k + 1] - deckZ[k]);
                const float zEx = e.a.z + t * (e.b.z - e.a.z);
                // Grade-separated overpasses/underpasses (> 2.8 m apart) stay independent, not flat crossroads
                if (std::fabs(zNew - zEx) > 2.8f) continue;

                const Vec2 cXY = P0 + (P1 - P0) * u;
                blendDeckAroundS(sCross, zEx, 14.0f);

                Junction j;
                j.kind = JUNCTION_CROSS;
                j.pos = { cXY.x, cXY.y, zEx };
                j.edgePos = j.pos;
                j.newDir = newD;
                j.crossDir = eD;
                j.newWidthM = p.widthM;
                j.crossWidthM = e.widthM;
                j.hasBridge = (e.kind == SPAN_BRIDGE || plan.samples[k].kind == SPAN_BRIDGE);
                addJunctionSorted(j);
            }
        }

        // Detect self-crossings along non-adjacent loops of the same road
        const float minSelfLoopS = std::max(14.0f, p.widthM * 2.5f);
        for (size_t i = 0; i + 1 < n; ++i)
        {
            if (plan.samples[i].kind == SPAN_TUNNEL) continue;
            const Vec2 A0(plan.samples[i].pos.x, plan.samples[i].pos.y);
            const Vec2 A1(plan.samples[i + 1].pos.x, plan.samples[i + 1].pos.y);
            const Vec2 dirA = norm2D(A1 - A0);
            for (size_t j = i + 4; j + 1 < n; ++j)
            {
                if (plan.samples[j].s - plan.samples[i].s < minSelfLoopS) continue;
                if (plan.samples[j].kind == SPAN_TUNNEL) continue;
                const Vec2 B0(plan.samples[j].pos.x, plan.samples[j].pos.y);
                const Vec2 B1(plan.samples[j + 1].pos.x, plan.samples[j + 1].pos.y);
                float u = 0.f, t = 0.f;
                if (!intersectSegs2D(A0, A1, B0, B1, u, t)) continue;
                const Vec2 dirB = norm2D(B1 - B0);
                if (std::fabs(cross2(dirA, dirB)) < 0.22f) continue;

                const float zA = deckZ[i] + u * (deckZ[i + 1] - deckZ[i]);
                const float zB = deckZ[j] + t * (deckZ[j + 1] - deckZ[j]);
                if (std::fabs(zA - zB) > 2.4f) continue;

                const float zMid = 0.5f * (zA + zB);
                const float sA = plan.samples[i].s + u * (plan.samples[i + 1].s - plan.samples[i].s);
                const float sB = plan.samples[j].s + t * (plan.samples[j + 1].s - plan.samples[j].s);
                blendDeckAroundS(sA, zMid, 12.0f);
                blendDeckAroundS(sB, zMid, 12.0f);

                const Vec2 cXY = A0 + (A1 - A0) * u;
                Junction junc;
                junc.kind = JUNCTION_CROSS;
                junc.pos = { cXY.x, cXY.y, zMid };
                junc.edgePos = junc.pos;
                junc.newDir = dirA;
                junc.crossDir = dirB;
                junc.newWidthM = p.widthM;
                junc.crossWidthM = p.widthM;
                junc.fromSelf = true;
                junc.hasBridge = (plan.samples[i].kind == SPAN_BRIDGE || plan.samples[j].kind == SPAN_BRIDGE);
                addJunctionSorted(junc);
            }
        }

        for (size_t i = 0; i < n; ++i)
        {
            plan.samples[i].pos.z = deckZ[i];
        }

        // Coalesce collinear runs of identical SpanKind into buildable prim segments.
        size_t startIdx = 0;
        while (startIdx + 1 < n)
        {
            const ESpanKind kind = plan.samples[startIdx].kind;
            const float maxSegLen = (kind == SPAN_GROUND) ? 6.0f : 7.5f;
            size_t endIdx = startIdx + 1;
            while (endIdx + 1 < n && plan.samples[endIdx].kind == kind)
            {
                size_t cand = endIdx + 1;
                if (plan.samples[cand].kind != kind) break;
                const Vec3& A = plan.samples[startIdx].pos;
                const Vec3& B = plan.samples[cand].pos;
                const Vec2 AB2{ B.x - A.x, B.y - A.y };
                const float abLen = AB2.len();
                if (abLen > maxSegLen) break;
                bool fits = true;
                for (size_t m = startIdx + 1; m < cand; ++m)
                {
                    const Vec3& M = plan.samples[m].pos;
                    const float t = abLen > 1e-4f ? clampf(((M.x - A.x) * AB2.x + (M.y - A.y) * AB2.y) / (abLen * abLen), 0.f, 1.f) : 0.f;
                    const float px = A.x + t * AB2.x;
                    const float py = A.y + t * AB2.y;
                    const float pz = A.z + t * (B.z - A.z);
                    const float latErr = std::hypot(M.x - px, M.y - py);
                    const float zErr = std::fabs(M.z - pz);
                    if (latErr > 0.14f || zErr > 0.08f)
                    {
                        fits = false;
                        break;
                    }
                }
                if (!fits) break;
                endIdx = cand;
            }

            Segment seg;
            seg.a = plan.samples[startIdx].pos;
            seg.b = plan.samples[endIdx].pos;
            seg.kind = kind;
            const Vec2 dv{ seg.b.x - seg.a.x, seg.b.y - seg.a.y };
            const float horiz = std::max(0.05f, dv.len());
            const float dz = seg.b.z - seg.a.z;
            seg.lengthM = std::sqrt(horiz * horiz + dz * dz);
            seg.yawRad = std::atan2(dv.y, dv.x);
            seg.pitchRad = std::atan2(dz, horiz);
            seg.grade = std::fabs(dz) / horiz;
            seg.steep = (seg.grade > p.maxGrade + 0.015f);
            if (seg.steep)
            {
                for (size_t m = startIdx; m <= endIdx; ++m) plan.samples[m].steep = true;
                ++plan.steepCount;
            }
            plan.maxObservedGrade = std::max(plan.maxObservedGrade, seg.grade);
            seg.midGroundZ = 0.5f * (plan.samples[startIdx].groundZ + plan.samples[endIdx].groundZ);
            const Vec2 midPt{ 0.5f * (seg.a.x + seg.b.x), 0.5f * (seg.a.y + seg.b.y) };
            float dummyW = 20.f;
            if (queryHeight) queryHeight(midPt.x, midPt.y, seg.midGroundZ, dummyW);

            plan.segments.push_back(seg);
            if (kind == SPAN_BRIDGE) plan.bridgeLengthM += seg.lengthM;
            else if (kind == SPAN_TUNNEL) plan.tunnelLengthM += seg.lengthM;
            else plan.groundLengthM += seg.lengthM;

            startIdx = endIdx;
        }

        // Compute adaptive corner miter overlap pads, pier positions, streetlights, and tunnel portals.
        auto wrapAngle = [](float a) -> float
        {
            while (a > 3.14159265f) a -= 6.2831853f;
            while (a < -3.14159265f) a += 6.2831853f;
            return a;
        };

        float lightAccum = p.lightSpacingM * 0.45f;
        float pierAccum = p.pierSpacingM * 0.5f;
        for (size_t i = 0; i < plan.segments.size(); ++i)
        {
            Segment& s = plan.segments[i];
            if (i > 0)
            {
                const float dYaw = std::fabs(wrapAngle(s.yawRad - plan.segments[i - 1].yawRad));
                s.padStartM = clampf(0.16f + p.widthM * 0.5f * std::tan(std::min(1.25f, dYaw * 0.5f)), 0.16f, p.widthM * 0.55f);
            }
            else
            {
                s.padStartM = 0.05f;
            }

            if (i + 1 < plan.segments.size())
            {
                const float dYaw = std::fabs(wrapAngle(plan.segments[i + 1].yawRad - s.yawRad));
                s.padEndM = clampf(0.16f + p.widthM * 0.5f * std::tan(std::min(1.25f, dYaw * 0.5f)), 0.16f, p.widthM * 0.55f);
            }
            else
            {
                s.padEndM = 0.05f;
            }

            if (s.kind == SPAN_BRIDGE && (i == 0 || plan.segments[i - 1].kind != SPAN_BRIDGE)) ++plan.bridgeSpanCount;
            if (s.kind == SPAN_TUNNEL && (i == 0 || plan.segments[i - 1].kind != SPAN_TUNNEL))
            {
                ++plan.tunnelSpanCount;
                s.tunnelStartPortal = true;
            }
            if (s.kind == SPAN_TUNNEL && (i + 1 == plan.segments.size() || plan.segments[i + 1].kind != SPAN_TUNNEL))
            {
                s.tunnelEndPortal = true;
            }

            lightAccum += s.lengthM;
            if (p.streetLights && lightAccum >= p.lightSpacingM)
            {
                s.needsLight = true;
                lightAccum = 0.f;
            }

            if (s.kind == SPAN_BRIDGE)
            {
                pierAccum += s.lengthM;
                const bool bridgeEndsHere = (i + 1 == plan.segments.size() || plan.segments[i + 1].kind != SPAN_BRIDGE);
                if (pierAccum >= p.pierSpacingM && !bridgeEndsHere)
                {
                    float endGz = s.midGroundZ, endWz = 20.f;
                    if (queryHeight) queryHeight(s.b.x, s.b.y, endGz, endWz);
                    if (s.b.z - endGz > 0.9f)
                    {
                        s.needsPierEnd = true;
                        s.pierBottomZ = std::min(endGz - 1.0f, endWz - 2.0f);
                        pierAccum = 0.f;
                    }
                }
            }
            else
            {
                pierAccum = p.pierSpacingM * 0.5f;
            }

            // Estimate prim budget per segment
            int prims = 1; // deck slab
            if (p.sidewalks && s.kind != SPAN_TUNNEL) prims += 2;
            if (s.kind == SPAN_BRIDGE) prims += 2 + (s.needsPierEnd ? 1 : 0);
            if (s.kind == SPAN_TUNNEL) prims += 3 + (s.tunnelStartPortal ? 3 : 0) + (s.tunnelEndPortal ? 3 : 0);
            if (s.needsLight) prims += (s.kind == SPAN_TUNNEL ? 1 : 2);
            plan.estimatedPrims += prims;
        }

        plan.estimatedPrims += (plan.teeJunctionCount + plan.crossJunctionCount) * 6;
        plan.valid = !plan.segments.empty();
        return plan;
    }
}

#endif // WOLF_ROADS_MATH_H
