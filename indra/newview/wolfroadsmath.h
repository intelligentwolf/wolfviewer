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
        STYLE_GRAVEL = 3,
        STYLE_FARM_TRACK = 4,
        STYLE_SPACE_ROAD = 5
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
        float airAltitudeM = 0.f;    // 0 = terrain-following; > 0 = elevated/sky road at region altitude Z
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
        Vec3 a;
        Vec3 b;
        float widthM = 6.5f;
        ESpanKind kind = SPAN_GROUND;
    };

    enum EJunctionKind
    {
        JUNCTION_NONE = 0,
        JUNCTION_TEE = 1,
        JUNCTION_CROSS = 2,
        JUNCTION_CORNER = 3
    };

    struct JunctionArm
    {
        Vec2 dir; // Unit XY direction pointing outward away from junction center
        float halfW = 3.25f;
    };

    struct Junction
    {
        EJunctionKind kind = JUNCTION_NONE;
        Vec3 pos;                 // intersection center on intersecting road centerline (at deck top Z)
        Vec3 edgePos;             // T-junction: point on existing road edge; Crossroad/Corner: == pos
        Vec2 cornerOrigin;        // True 2D intersection of outgoing arm centerlines
        Vec2 newDir;              // unit XY tangent along new road (for TEE: points toward/from edge)
        Vec2 crossDir;            // unit XY tangent along crossed road (for CORNER: points away into other arm)
        float newWidthM = 6.5f;
        float crossWidthM = 6.5f;
        float sAlongNew = 0.f;    // cumulative s along new road where junction sits
        float sAlongSelfB = -1.f; // second pass s along new road for self-crossings
        float plateauHalfM = 4.0f;
        float crossSlope = 0.f;   // longitudinal dz/ds along crossed road at pos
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

    inline Vec2 computeCornerOrigin(const Junction& j)
    {
        if (j.kind != JUNCTION_TEE)
        {
            return { j.pos.x, j.pos.y };
        }
        const Vec2 stemDir = norm2D(j.atEnd ? (j.newDir * -1.f) : j.newDir);
        const Vec2 cDir = norm2D(j.crossDir);
        const Vec2 cPerp(cDir.y, -cDir.x);
        const float denom = dot2(stemDir, cPerp);
        if (std::fabs(denom) < 0.22f)
        {
            return { j.pos.x, j.pos.y };
        }
        const Vec2 e2(j.edgePos.x, j.edgePos.y), p2(j.pos.x, j.pos.y);
        const float u = -dot2(e2 - p2, cPerp) / denom;
        return e2 + stemDir * u;
    }

    inline std::vector<JunctionArm> collectJunctionArms(const Junction& j)
    {
        std::vector<JunctionArm> arms;
        const Vec2 cD = norm2D(j.crossDir);
        const Vec2 nD = norm2D(j.newDir);
        const float ch = j.crossWidthM * 0.5f;
        const float nh = j.newWidthM * 0.5f;
        if (j.kind == JUNCTION_CROSS)
        {
            arms.push_back({ nD, nh });
            arms.push_back({ nD * -1.f, nh });
            arms.push_back({ cD, ch });
            arms.push_back({ cD * -1.f, ch });
        }
        else if (j.kind == JUNCTION_TEE)
        {
            const Vec2 stemOut = norm2D(j.atEnd ? (nD * -1.f) : nD);
            if (std::fabs(cross2(stemOut, cD)) >= 0.18f)
            {
                arms.push_back({ cD, ch });
                arms.push_back({ cD * -1.f, ch });
                arms.push_back({ stemOut, nh });
            }
        }
        else if (j.kind == JUNCTION_CORNER)
        {
            const Vec2 newOut = norm2D(j.atEnd ? (nD * -1.f) : nD);
            arms.push_back({ newOut, nh });
            arms.push_back({ cD, ch });
        }
        return arms;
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

    // Subtract any junction crossing corridors from a longitudinal kerb/parapet/stripe/rut line [0, totalLenM].
    // Tests both intersecting corridors using exact 2D Liang-Barsky clipping with oblique corner projection.
    inline std::vector<SubSpan> trimIntervalAgainstJunctions(float totalLenM,
                                                             const Vec2& lineStart,
                                                             const Vec2& lineEnd,
                                                             const std::vector<Junction>& junctions,
                                                             float clearanceM = 0.14f,
                                                             float minPieceM = 0.25f,
                                                             float primHalfWidthM = 0.575f)
    {
        std::vector<SubSpan> spans;
        if (totalLenM < minPieceM) return spans;
        spans.push_back({ 0.f, totalLenM });

        const Vec2 segV = lineEnd - lineStart;
        const Vec2 lineDir = norm2D(segV);
        const Vec2 linePerp(lineDir.y, -lineDir.x);

        auto clipInterval = [](float d0, float dd, float loBound, float hiBound, float& uLo, float& uHi) -> bool
        {
            if (std::fabs(dd) < 1e-6f)
            {
                return (d0 >= loBound && d0 <= hiBound);
            }
            float ua = (loBound - d0) / dd;
            float ub = (hiBound - d0) / dd;
            if (ua > ub) std::swap(ua, ub);
            uLo = std::max(uLo, ua);
            uHi = std::min(uHi, ub);
            return uLo < uHi;
        };

        auto subtractRange = [&](float cutA, float cutB)
        {
            if (cutB <= cutA) return;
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
        };

        for (const Junction& j : junctions)
        {
            const Vec2 jPos(j.pos.x, j.pos.y);
            const Vec2 jEdge(j.edgePos.x, j.edgePos.y);
            const Vec2 cAxis0 = norm2D(j.crossDir);
            const Vec2 nAxis0 = norm2D(j.newDir);
            const float sinAng = std::max(0.22f, std::fabs(cross2(nAxis0, cAxis0)));
            const float cosAng = std::fabs(dot2(nAxis0, cAxis0));

            Vec2 teeStemSide(0.f, 0.f);
            if (j.kind == JUNCTION_TEE)
            {
                const Vec2 edgeDelta = jEdge - jPos;
                teeStemSide = (edgeDelta.len() > 0.10f)
                                  ? norm2D(edgeDelta)
                                  : (nAxis0 * (j.atEnd ? -1.f : 1.f));
            }

            auto testCorridor = [&](const Vec2& origin,
                                    const Vec2& cAxis,
                                    const Vec2& otherAxis,
                                    float cHalfW,
                                    float oHalfW,
                                    bool isStemCorridor)
            {
                if (spans.empty()) return;
                // Only clip lines that actually cross this corridor (skip parallel/near-parallel segments on the same road)
                const float sinToThis = std::fabs(cross2(lineDir, cAxis));
                const float sinToOther = std::fabs(cross2(lineDir, otherAxis));
                if (sinToThis < 0.22f || (sinToThis < sinToOther && sinToThis < std::max(0.24f, 0.60f * sinAng))) return;

                const Vec2 cPerp(cAxis.y, -cAxis.x);
                const float capAllow = primHalfWidthM * std::fabs(dot2(linePerp, cPerp));
                const float cutHalf = cHalfW + capAllow + clearanceM;
                const float maxAlongC = (oHalfW + 1.85f + cutHalf * cosAng) / sinAng + 0.65f;

                float uLo = 0.f, uHi = 1.f;
                const float dPerp0 = dot2(lineStart - origin, cPerp);
                const float dPerp1 = dot2(lineEnd - origin, cPerp);
                if (!clipInterval(dPerp0, dPerp1 - dPerp0, -cutHalf, cutHalf, uLo, uHi)) return;

                const float dAlong0 = dot2(lineStart - origin, cAxis);
                const float dAlong1 = dot2(lineEnd - origin, cAxis);
                if (!clipInterval(dAlong0, dAlong1 - dAlong0, -maxAlongC, maxAlongC, uLo, uHi)) return;

                if (j.kind == JUNCTION_TEE)
                {
                    const float dStem0 = dot2(lineStart - origin, teeStemSide);
                    const float dStem1 = dot2(lineEnd - origin, teeStemSide);
                    const float stemMin = isStemCorridor ? -0.10f : (-cHalfW - capAllow - clearanceM);
                    if (!clipInterval(dStem0, dStem1 - dStem0, stemMin, 1e6f, uLo, uHi)) return;
                }

                // Confirm the clipped interval comes within clearance of this corridor's carriageway (accounting for box width)
                const float da = dPerp0 + uLo * (dPerp1 - dPerp0);
                const float db = dPerp0 + uHi * (dPerp1 - dPerp0);
                const float minAbsD = (da * db <= 0.f) ? 0.f : std::min(std::fabs(da), std::fabs(db));
                if (minAbsD >= cutHalf) return;

                subtractRange(uLo * totalLenM, uHi * totalLenM);
            };

            if (j.kind == JUNCTION_CORNER)
            {
                const Vec2 cOrig = computeCornerOrigin(j);
                const Vec2 armN = norm2D(j.atEnd ? (nAxis0 * -1.f) : nAxis0);
                const Vec2 armC = cAxis0;
                if (std::fabs(cross2(armN, armC)) < 0.20f) continue;

                // At a 2-arm corner, only trim kerbs/stripes on the inner side or entering the other carriageway
                Vec2 a1 = armN, a2 = armC;
                float h1 = j.newWidthM * 0.5f, h2 = j.crossWidthM * 0.5f;
                if (cross2(a1, a2) < 0.f) { std::swap(a1, a2); std::swap(h1, h2); }
                const Vec2 l1(-a1.y, a1.x);
                const Vec2 r2(a2.y, -a2.x);
                const Vec2 mid = (lineStart + lineEnd) * 0.5f;
                if (dot2(mid - cOrig, l1) > 0.f && std::fabs(cross2(lineDir, a2)) >= 0.20f)
                {
                    const Vec2 p2(a2.y, -a2.x);
                    const float capA = primHalfWidthM * std::fabs(dot2(linePerp, p2));
                    const float cH = h2 + capA + clearanceM;
                    const float maxA = (h1 + 1.85f + cH * cosAng) / sinAng + 0.65f;
                    float uLo = 0.f, uHi = 1.f;
                    const float dp0 = dot2(lineStart - cOrig, p2), dp1 = dot2(lineEnd - cOrig, p2);
                    const float da0 = dot2(lineStart - cOrig, a2), da1 = dot2(lineEnd - cOrig, a2);
                    const float dl0 = dot2(lineStart - cOrig, l1), dl1 = dot2(lineEnd - cOrig, l1);
                    if (clipInterval(dp0, dp1 - dp0, -cH, cH, uLo, uHi)
                        && clipInterval(da0, da1 - da0, -0.25f, maxA, uLo, uHi)
                        && clipInterval(dl0, dl1 - dl0, -0.25f, 1e6f, uLo, uHi))
                    {
                        subtractRange(uLo * totalLenM, uHi * totalLenM);
                    }
                }
                if (dot2(mid - cOrig, r2) > 0.f && std::fabs(cross2(lineDir, a1)) >= 0.20f)
                {
                    const Vec2 p1(a1.y, -a1.x);
                    const float capA = primHalfWidthM * std::fabs(dot2(linePerp, p1));
                    const float cH = h1 + capA + clearanceM;
                    const float maxA = (h2 + 1.85f + cH * cosAng) / sinAng + 0.65f;
                    float uLo = 0.f, uHi = 1.f;
                    const float dp0 = dot2(lineStart - cOrig, p1), dp1 = dot2(lineEnd - cOrig, p1);
                    const float da0 = dot2(lineStart - cOrig, a1), da1 = dot2(lineEnd - cOrig, a1);
                    const float dr0 = dot2(lineStart - cOrig, r2), dr1 = dot2(lineEnd - cOrig, r2);
                    if (clipInterval(dp0, dp1 - dp0, -cH, cH, uLo, uHi)
                        && clipInterval(da0, da1 - da0, -0.25f, maxA, uLo, uHi)
                        && clipInterval(dr0, dr1 - dr0, -0.25f, 1e6f, uLo, uHi))
                    {
                        subtractRange(uLo * totalLenM, uHi * totalLenM);
                    }
                }
            }
            else
            {
                testCorridor(jPos, cAxis0, nAxis0, j.crossWidthM * 0.5f, j.newWidthM * 0.5f, false);
                testCorridor(jEdge, nAxis0, cAxis0, j.newWidthM * 0.5f, j.crossWidthM * 0.5f, true);
            }
            if (spans.empty()) break;
        }
        return spans;
    }

    // Trim straight kerbs using their OUTER edge [outerStart, outerEnd] so radial end-caps meet curved
    // corner kerbs flush at exact center C, or fall back to carriageway trimming when sidewalks are unlinked.
    inline std::vector<SubSpan> trimKerbOuterEdgeAgainstJunctions(float totalLenM,
                                                                   const Vec2& outerStart,
                                                                   const Vec2& outerEnd,
                                                                   const Vec2& centerStart,
                                                                   const Vec2& centerEnd,
                                                                   float swWidthM,
                                                                   const std::vector<Junction>& junctions,
                                                                   bool connectCurvedCorners,
                                                                   float minPieceM = 0.18f)
    {
        if (!connectCurvedCorners)
        {
            return trimIntervalAgainstJunctions(totalLenM, centerStart, centerEnd, junctions, 0.14f, minPieceM, swWidthM * 0.5f);
        }

        std::vector<SubSpan> spans;
        if (totalLenM < minPieceM) return spans;
        spans.push_back({ 0.f, totalLenM });

        const Vec2 lineDir = norm2D(outerEnd - outerStart);
        const Vec2 midOut = (outerStart + outerEnd) * 0.5f;

        auto clipInterval = [](float d0, float dd, float loBound, float hiBound, float& uLo, float& uHi) -> bool
        {
            if (std::fabs(dd) < 1e-6f) return (d0 >= loBound && d0 <= hiBound);
            float ua = (loBound - d0) / dd;
            float ub = (hiBound - d0) / dd;
            if (ua > ub) std::swap(ua, ub);
            uLo = std::max(uLo, ua);
            uHi = std::min(uHi, ub);
            return uLo < uHi;
        };

        auto subtractRange = [&](float cutA, float cutB)
        {
            if (cutB <= cutA) return;
            std::vector<SubSpan> next;
            next.reserve(spans.size() + 1);
            for (const SubSpan& sp : spans)
            {
                if (cutB <= sp.startM || cutA >= sp.endM) next.push_back(sp);
                else
                {
                    if (cutA > sp.startM + minPieceM) next.push_back({ sp.startM, cutA });
                    if (sp.endM > cutB + minPieceM) next.push_back({ cutB, sp.endM });
                }
            }
            spans.swap(next);
        };

        for (const Junction& j : junctions)
        {
            const Vec2 jPos(j.pos.x, j.pos.y);
            const Vec2 jEdge(j.edgePos.x, j.edgePos.y);
            const Vec2 cAxis0 = norm2D(j.crossDir);
            const Vec2 nAxis0 = norm2D(j.newDir);
            const float sinAng = std::max(0.22f, std::fabs(cross2(nAxis0, cAxis0)));
            const float cosAng = std::fabs(dot2(nAxis0, cAxis0));

            if (j.kind == JUNCTION_CORNER)
            {
                const Vec2 cOrig = computeCornerOrigin(j);
                const Vec2 armN = norm2D(j.atEnd ? (nAxis0 * -1.f) : nAxis0);
                const Vec2 armC = cAxis0;
                if (std::fabs(cross2(armN, armC)) < 0.20f) continue;

                Vec2 a1 = armN, a2 = armC;
                float h1 = j.newWidthM * 0.5f, h2 = j.crossWidthM * 0.5f;
                if (cross2(a1, a2) < 0.f) { std::swap(a1, a2); std::swap(h1, h2); }
                const Vec2 l1(-a1.y, a1.x);
                const Vec2 r2(a2.y, -a2.x);

                if (dot2(midOut - cOrig, l1) > 0.f && std::fabs(cross2(lineDir, a2)) >= 0.20f)
                {
                    const Vec2 p2(a2.y, -a2.x);
                    const float cH = h2 + swWidthM - 0.05f;
                    const float maxA = (h1 + swWidthM + cH * cosAng) / sinAng + 0.45f;
                    float uLo = 0.f, uHi = 1.f;
                    if (clipInterval(dot2(outerStart - cOrig, p2), dot2(outerEnd - outerStart, p2), -cH, cH, uLo, uHi)
                        && clipInterval(dot2(outerStart - cOrig, a2), dot2(outerEnd - outerStart, a2), -0.25f, maxA, uLo, uHi)
                        && clipInterval(dot2(outerStart - cOrig, l1), dot2(outerEnd - outerStart, l1), -0.25f, 1e6f, uLo, uHi))
                    {
                        subtractRange(uLo * totalLenM, uHi * totalLenM);
                    }
                }
                if (dot2(midOut - cOrig, r2) > 0.f && std::fabs(cross2(lineDir, a1)) >= 0.20f)
                {
                    const Vec2 p1(a1.y, -a1.x);
                    const float cH = h1 + swWidthM - 0.05f;
                    const float maxA = (h2 + swWidthM + cH * cosAng) / sinAng + 0.45f;
                    float uLo = 0.f, uHi = 1.f;
                    if (clipInterval(dot2(outerStart - cOrig, p1), dot2(outerEnd - outerStart, p1), -cH, cH, uLo, uHi)
                        && clipInterval(dot2(outerStart - cOrig, a1), dot2(outerEnd - outerStart, a1), -0.25f, maxA, uLo, uHi)
                        && clipInterval(dot2(outerStart - cOrig, r2), dot2(outerEnd - outerStart, r2), -0.25f, 1e6f, uLo, uHi))
                    {
                        subtractRange(uLo * totalLenM, uHi * totalLenM);
                    }
                }
                continue;
            }

            Vec2 teeStemSide(0.f, 0.f);
            if (j.kind == JUNCTION_TEE)
            {
                const Vec2 edgeDelta = jEdge - jPos;
                teeStemSide = (edgeDelta.len() > 0.10f)
                                  ? norm2D(edgeDelta)
                                  : (nAxis0 * (j.atEnd ? -1.f : 1.f));
            }

            auto clipAgainstArm = [&](const Vec2& origin, const Vec2& cAxis, const Vec2& otherAxis, float cHalfW, float oHalfW, bool isStem)
            {
                if (spans.empty()) return;
                const float sinToThis = std::fabs(cross2(lineDir, cAxis));
                const float sinToOther = std::fabs(cross2(lineDir, otherAxis));
                if (sinToThis < 0.22f || (sinToThis < sinToOther && sinToThis < std::max(0.24f, 0.60f * sinAng))) return;
                const Vec2 cPerp(cAxis.y, -cAxis.x);
                const float cH = cHalfW + swWidthM - 0.05f;
                const float maxA = (oHalfW + swWidthM + cH * cosAng) / sinAng + 0.45f;

                float uLo = 0.f, uHi = 1.f;
                const float dp0 = dot2(outerStart - origin, cPerp);
                const float ddp = dot2(outerEnd - outerStart, cPerp);
                if (!clipInterval(dp0, ddp, -cH, cH, uLo, uHi)) return;
                if (!clipInterval(dot2(outerStart - origin, cAxis), dot2(outerEnd - outerStart, cAxis), -maxA, maxA, uLo, uHi)) return;

                if (j.kind == JUNCTION_TEE)
                {
                    const float ds0 = dot2(outerStart - origin, teeStemSide);
                    const float dds = dot2(outerEnd - outerStart, teeStemSide);
                    const float stemMin = isStem ? -0.10f : (-cHalfW + 0.05f);
                    if (!clipInterval(ds0, dds, stemMin, 1e6f, uLo, uHi)) return;
                }

                subtractRange(uLo * totalLenM, uHi * totalLenM);
            };

            clipAgainstArm(jPos, cAxis0, nAxis0, j.crossWidthM * 0.5f, j.newWidthM * 0.5f, false);
            clipAgainstArm(jEdge, nAxis0, cAxis0, j.newWidthM * 0.5f, j.crossWidthM * 0.5f, true);
            if (spans.empty()) break;
        }
        return spans;
    }

    // Angularly trims an existing SHAPE_DISC_SECTOR sidewalk arc (outer bend swArc) or drops a solid
    // corner pie (innerPie / previous cKerb) against new junction openings while preserving unaffected curve arcs.
    inline std::vector<SubSpan> trimCurvedKerbSectorAgainstJunctions(float beginS,
                                                                      float endS,
                                                                      float rIn,
                                                                      float rOut,
                                                                      const Vec2& centreXY,
                                                                      const Vec2& basisX_XY,
                                                                      const Vec2& basisY_XY,
                                                                      const std::vector<Junction>& junctions,
                                                                      bool connectCurvedCorners)
    {
        if (endS <= beginS + 1e-4f || junctions.empty())
        {
            return { { beginS, endS } };
        }
        constexpr float TWO_PI_M = 6.28318530717958647692f;
        const Vec2 bx = norm2D(basisX_XY);
        const Vec2 by = norm2D(basisY_XY);

        if (rIn > 0.15f)
        {
            // Case A: Hollow outer bend sidewalk arc — subdivide into angular steps & merge surviving runs
            constexpr int N = 16;
            const float stepS = (endS - beginS) / (float)N;
            const float rMid = 0.5f * (rIn + rOut);
            const float swW = std::max(0.2f, rOut - rIn);
            bool alive[N];
            for (int k = 0; k < N; ++k)
            {
                const float sA = beginS + stepS * (float)k;
                const float sB = beginS + stepS * (float)(k + 1);
                const float aA = sA * TWO_PI_M;
                const float aB = sB * TWO_PI_M;
                const Vec2 dirA = bx * std::cos(aA) + by * std::sin(aA);
                const Vec2 dirB = bx * std::cos(aB) + by * std::sin(aB);
                const Vec2 outA = centreXY + dirA * rOut;
                const Vec2 outB = centreXY + dirB * rOut;
                const Vec2 midA = centreXY + dirA * rMid;
                const Vec2 midB = centreXY + dirB * rMid;
                const float chordLen = std::max(0.02f, (outB - outA).len());
                const auto sub = trimKerbOuterEdgeAgainstJunctions(
                    chordLen, outA, outB, midA, midB, swW, junctions, connectCurvedCorners, 0.005f);
                float survLen = 0.f;
                for (const SubSpan& sp : sub) survLen += (sp.endM - sp.startM);
                alive[k] = (survLen >= 0.5f * chordLen);
            }

            std::vector<SubSpan> out;
            int k = 0;
            while (k < N)
            {
                if (!alive[k]) { ++k; continue; }
                const int k0 = k;
                while (k < N && alive[k]) ++k;
                const float runB = beginS + stepS * (float)k0;
                const float runE = beginS + stepS * (float)k;
                if ((runE - runB) >= 0.021f && rOut * (runE - runB) * TWO_PI_M >= 0.18f)
                {
                    out.push_back({ runB, runE });
                }
            }
            return out;
        }

        // Case B: Solid corner sidewalk pie (rIn <= 0.15 m) — drop cleanly if any sample lies in a junction opening
        std::vector<Vec2> samples;
        samples.reserve(5);
        samples.push_back(centreXY);
        for (int k = 0; k < 4; ++k)
        {
            const float a = (beginS + (endS - beginS) * ((float)k + 0.5f) / 4.f) * TWO_PI_M;
            samples.push_back(centreXY + (bx * std::cos(a) + by * std::sin(a)) * (0.65f * rOut));
        }

        for (const Junction& j : junctions)
        {
            const Vec2 jPos(j.pos.x, j.pos.y);
            const Vec2 jEdge(j.edgePos.x, j.edgePos.y);
            const Vec2 nAxis = norm2D(j.newDir);
            const Vec2 nPerp(nAxis.y, -nAxis.x);
            const Vec2 cAxis = norm2D(j.crossDir);
            const float sinAng = std::max(0.22f, std::fabs(cross2(nAxis, cAxis)));
            const float cosAng = std::fabs(dot2(nAxis, cAxis));
            const float cH = j.newWidthM * 0.5f + rOut + 0.12f;
            const float maxAlong = (j.crossWidthM * 0.5f + rOut + cH * cosAng) / sinAng + 1.0f;

            for (const Vec2& pt : samples)
            {
                if (j.kind == JUNCTION_CORNER)
                {
                    if ((pt - jPos).len() <= std::max(j.newWidthM, j.crossWidthM) * 0.5f + rOut + 0.35f)
                        return {};
                }
                else if (j.kind == JUNCTION_CROSS)
                {
                    if (std::fabs(dot2(pt - jPos, nPerp)) <= cH && std::fabs(dot2(pt - jPos, nAxis)) <= maxAlong)
                        return {};
                }
                else if (j.kind == JUNCTION_TEE)
                {
                    const Vec2 edgeDelta = jEdge - jPos;
                    const Vec2 teeStemSide = (edgeDelta.len() > 0.10f)
                                                 ? norm2D(edgeDelta)
                                                 : (nAxis * (j.atEnd ? -1.f : 1.f));
                    if (dot2(pt - jPos, teeStemSide) >= -0.20f
                        && std::fabs(dot2(pt - jEdge, nPerp)) <= cH
                        && std::fabs(dot2(pt - jPos, nAxis)) <= maxAlong)
                        return {};
                }
            }
        }
        return { { beginS, endS } };
    }

    // Hard safety guard: trim a kerb/parapet interval against every non-own road segment's 2D carriageway
    // (both planned and existing) so curved bends or tight loops can never leave a kerb protruding into any driving lane.
    inline void trimLineAgainstSegmentsCarriageway(std::vector<SubSpan>& spans,
                                                   float totalLenM,
                                                   const Vec2& centerStart,
                                                   const Vec2& centerEnd,
                                                   float lineZ,
                                                   float primHalfWidthM,
                                                   const std::vector<Segment>& segments,
                                                   size_t ownSegIdx,
                                                   float roadWidthM,
                                                   float minPieceM = 0.18f,
                                                   const std::vector<ExistingRoadSeg>& existingRoads = {})
    {
        if (spans.empty() || totalLenM < minPieceM) return;
        const Vec2 lineDir = norm2D(centerEnd - centerStart);
        const Vec2 linePerp(lineDir.y, -lineDir.x);

        auto clipInterval = [](float d0, float dd, float loBound, float hiBound, float& uLo, float& uHi) -> bool
        {
            if (std::fabs(dd) < 1e-6f) return (d0 >= loBound && d0 <= hiBound);
            float ua = (loBound - d0) / dd;
            float ub = (hiBound - d0) / dd;
            if (ua > ub) std::swap(ua, ub);
            uLo = std::max(uLo, ua);
            uHi = std::min(uHi, ub);
            return uLo < uHi;
        };

        auto subtractRange = [&](float cutA, float cutB)
        {
            if (cutB <= cutA) return;
            std::vector<SubSpan> next;
            next.reserve(spans.size() + 1);
            for (const SubSpan& sp : spans)
            {
                if (cutB <= sp.startM || cutA >= sp.endM) next.push_back(sp);
                else
                {
                    if (cutA > sp.startM + minPieceM) next.push_back({ sp.startM, cutA });
                    if (sp.endM > cutB + minPieceM) next.push_back({ cutB, sp.endM });
                }
            }
            spans.swap(next);
        };

        auto clipSeg = [&](const Vec2& sa, const Vec2& sb, float segW, float padS, float padE)
        {
            if (spans.empty()) return;
            const Vec2 delta = sb - sa;
            const float horizLen = delta.len();
            if (horizLen < 0.05f) return;
            const Vec2 sDir = delta * (1.f / horizLen);
            const Vec2 sPerp(sDir.y, -sDir.x);
            const float capAllow = primHalfWidthM * std::fabs(dot2(linePerp, sPerp));
            const float cH = segW * 0.5f + capAllow - 0.08f;
            float uLo = 0.f, uHi = 1.f;
            if (!clipInterval(dot2(centerStart - sa, sPerp), dot2(centerEnd - centerStart, sPerp), -cH, cH, uLo, uHi)) return;
            if (!clipInterval(dot2(centerStart - sa, sDir), dot2(centerEnd - centerStart, sDir), -padS, horizLen + padE, uLo, uHi)) return;
            subtractRange(uLo * totalLenM, uHi * totalLenM);
        };

        for (size_t m = 0; m < segments.size(); ++m)
        {
            if (m == ownSegIdx) continue;
            const Segment& s = segments[m];
            const float segZ = 0.5f * (s.a.z + s.b.z);
            if (std::fabs(lineZ - segZ) > 2.2f) continue;
            clipSeg({ s.a.x, s.a.y }, { s.b.x, s.b.y }, roadWidthM, s.padStartM, s.padEndM);
            if (spans.empty()) return;
        }
        for (const ExistingRoadSeg& e : existingRoads)
        {
            const float segZ = 0.5f * (e.a.z + e.b.z);
            if (std::fabs(lineZ - segZ) > 2.2f) continue;
            clipSeg({ e.a.x, e.a.y }, { e.b.x, e.b.y }, e.widthM, 0.05f, 0.05f);
            if (spans.empty()) return;
        }
    }

    inline bool isPointInSegmentsCarriageway(const Vec2& pt,
                                             float ptZ,
                                             float marginM,
                                             const std::vector<Segment>& segments,
                                             const std::vector<ExistingRoadSeg>& existingRoads = {})
    {
        for (const Segment& s : segments)
        {
            if (std::fabs(ptZ - 0.5f * (s.a.z + s.b.z)) > 3.0f) continue;
            const Vec2 sa(s.a.x, s.a.y), sb(s.b.x, s.b.y);
            const Vec2 dv = sb - sa;
            const float len = dv.len();
            if (len < 0.05f) continue;
            const Vec2 u = dv * (1.f / len);
            const Vec2 p(u.y, -u.x);
            const float along = dot2(pt - sa, u);
            const float lat = std::fabs(dot2(pt - sa, p));
            if (along >= -s.padStartM && along <= len + s.padEndM && lat <= marginM) return true;
        }
        for (const ExistingRoadSeg& e : existingRoads)
        {
            if (std::fabs(ptZ - 0.5f * (e.a.z + e.b.z)) > 3.0f) continue;
            const Vec2 sa(e.a.x, e.a.y), sb(e.b.x, e.b.y);
            const Vec2 dv = sb - sa;
            const float len = dv.len();
            if (len < 0.05f) continue;
            const Vec2 u = dv * (1.f / len);
            const Vec2 p(u.y, -u.x);
            const float along = dot2(pt - sa, u);
            const float lat = std::fabs(dot2(pt - sa, p));
            if (along >= -0.15f && along <= len + 0.15f && lat <= e.widthM * 0.5f + 0.35f) return true;
        }
        return false;
    }

    inline Vec2 nudgeCornerCenterOutOfCarriageways(Vec2 cPt,
                                                   const Vec2& bisDir,
                                                   float cornerZ,
                                                   float kerbRadiusM,
                                                   float roadWidthM,
                                                   const std::vector<Segment>& segments,
                                                   const std::vector<ExistingRoadSeg>& existingRoads = {})
    {
        auto minDeficit = [&](const Vec2& p, Vec2& pushSum, int& count) -> float
        {
            float worst = 0.f;
            pushSum = { 0.f, 0.f };
            count = 0;
            auto check = [&](const Vec2& sa, const Vec2& sb, float segW, float padS, float padE)
            {
                const Vec2 dv = sb - sa;
                const float len = dv.len();
                if (len < 0.05f) return;
                const Vec2 u = dv * (1.f / len);
                const float along = clampf(dot2(p - sa, u), -padS, len + padE);
                const Vec2 cp = sa + u * along;
                const Vec2 away = p - cp;
                const float dist = away.len();
                const float req = segW * 0.5f + kerbRadiusM - 0.03f;
                if (dist < req && dist > 1e-4f)
                {
                    const float def = req - dist;
                    if (def > worst) worst = def;
                    pushSum = pushSum + away * (def / dist);
                    ++count;
                }
            };
            for (const Segment& s : segments)
            {
                if (std::fabs(cornerZ - 0.5f * (s.a.z + s.b.z)) > 2.4f) continue;
                check({ s.a.x, s.a.y }, { s.b.x, s.b.y }, roadWidthM, s.padStartM, s.padEndM);
            }
            for (const ExistingRoadSeg& e : existingRoads)
            {
                if (std::fabs(cornerZ - 0.5f * (e.a.z + e.b.z)) > 2.4f) continue;
                check({ e.a.x, e.a.y }, { e.b.x, e.b.y }, e.widthM, 0.05f, 0.05f);
            }
            return worst;
        };

        for (int iter = 0; iter < 32; ++iter)
        {
            Vec2 pushSum;
            int cnt = 0;
            const float worst = minDeficit(cPt, pushSum, cnt);
            if (worst <= 1e-4f) break;
            if (cnt >= 2 && pushSum.len() < worst * 0.5f)
            {
                cPt = cPt + bisDir * (worst * 1.5f);
            }
            else if (pushSum.len() > 1e-4f)
            {
                cPt = cPt + norm2D(pushSum) * (worst * 1.05f);
            }
            else
            {
                cPt = cPt + bisDir * worst;
            }
        }
        return cPt;
    }

    inline bool isPointInJunctionCorridor(const Vec2& pt,
                                          const std::vector<Junction>& junctions,
                                          float marginM = 1.6f)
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
                    const float along = dot2(pt - jPos, d);
                    const float lat = std::fabs(dot2(pt - jPos, perp));
                    if (along >= -marginM && along <= rMax * 2.0f && lat <= hw) return true;
                }
                continue;
            }
            const Vec2 jEdge(j.edgePos.x, j.edgePos.y);
            const Vec2 cDir = norm2D(j.crossDir);
            const Vec2 cPerp(cDir.y, -cDir.x);
            const Vec2 nDir = norm2D(j.newDir);
            const Vec2 nPerp(nDir.y, -nDir.x);
            const float sinAng = std::max(0.22f, std::fabs(cross2(nDir, cDir)));
            const float cosAng = std::fabs(dot2(nDir, cDir));
            const float cHalfW = j.crossWidthM * 0.5f + marginM;
            const float nHalfW = j.newWidthM * 0.5f + marginM;

            const float dcPerp = dot2(pt - jPos, cPerp);
            const float dcAlong = dot2(pt - jPos, cDir);
            const float maxAlongC = (nHalfW + cHalfW * cosAng) / sinAng + marginM;
            if (std::fabs(dcPerp) <= cHalfW && std::fabs(dcAlong) <= maxAlongC)
            {
                return true;
            }

            if (j.kind == JUNCTION_TEE)
            {
                const Vec2 edgeDelta = jEdge - jPos;
                const Vec2 stemSide = (edgeDelta.len() > 0.10f)
                                          ? norm2D(edgeDelta)
                                          : (nDir * (j.atEnd ? -1.f : 1.f));
                if (dot2(pt - jEdge, stemSide) < -0.5f)
                {
                    continue;
                }
            }
            const float dnPerp = dot2(pt - jEdge, nPerp);
            const float dnAlong = dot2(pt - jEdge, nDir);
            const float maxAlongN = (cHalfW + nHalfW * cosAng) / sinAng + marginM;
            if (std::fabs(dnPerp) <= nHalfW && std::fabs(dnAlong) <= maxAlongN)
            {
                return true;
            }
        }
        return false;
    }

    inline bool isPointOnExistingRoad(const Vec2& pt,
                                      float z,
                                      const std::vector<ExistingRoadSeg>& existingRoads,
                                      float marginM = 1.6f,
                                      float maxVertSepM = 24.0f)
    {
        for (const ExistingRoadSeg& e : existingRoads)
        {
            const Vec2 a(e.a.x, e.a.y), b(e.b.x, e.b.y);
            float t = 0.f;
            const Vec2 c = closestPointSeg2D(pt, a, b, t);
            const float ez = e.a.z + t * (e.b.z - e.a.z);
            if (z < ez - 1.0f || z > ez + maxVertSepM) continue;
            if ((pt - c).len() <= e.widthM * 0.5f + marginM)
            {
                return true;
            }
        }
        return false;
    }

    inline Vec2 hermite2D(const Vec2& p0, const Vec2& m0, const Vec2& p1, const Vec2& m1, float t)
    {
        const float t2 = t * t;
        const float t3 = t2 * t;
        const float h00 = 2.f * t3 - 3.f * t2 + 1.f;
        const float h10 = t3 - 2.f * t2 + t;
        const float h01 = -2.f * t3 + 3.f * t2;
        const float h11 = t3 - t2;
        return {
            h00 * p0.x + h10 * m0.x + h01 * p1.x + h11 * m1.x,
            h00 * p0.y + h10 * m0.y + h01 * p1.y + h11 * m1.y
        };
    }

    inline std::vector<Vec2> resampleSpline(const std::vector<Vec2>& waypoints, float stepM, float regionSizeM)
    {
        std::vector<Vec2> out;
        if (waypoints.size() < 2) return out;
        const float margin = 0.75f;
        const float maxC = std::max(margin + 1.f, regionSizeM - margin);
        const float step = clampf(stepM, 0.75f, 3.0f);
        const size_t nw = waypoints.size();

        std::vector<Vec2> mIn(nw), mOut(nw);
        for (size_t i = 0; i < nw; ++i)
        {
            if (i == 0)
            {
                mOut[0] = waypoints[1] - waypoints[0];
                mIn[0] = mOut[0];
            }
            else if (i + 1 == nw)
            {
                mIn[i] = waypoints[i] - waypoints[i - 1];
                mOut[i] = mIn[i];
            }
            else
            {
                const Vec2 prevV = waypoints[i] - waypoints[i - 1];
                const Vec2 nextV = waypoints[i + 1] - waypoints[i];
                const float lPrev = prevV.len();
                const float lNext = nextV.len();
                if (lPrev > 0.1f && lNext > 0.1f && dot2(norm2D(prevV), norm2D(nextV)) < 0.5f)
                {
                    // Sharp corner (> 60 deg): clamp incoming/outgoing tangents along chords to prevent S-hooks
                    mIn[i] = prevV * 0.45f;
                    mOut[i] = nextV * 0.45f;
                }
                else
                {
                    const Vec2 cm = (waypoints[i + 1] - waypoints[i - 1]) * 0.5f;
                    const float cmLen = cm.len();
                    mIn[i] = (lPrev > 0.1f && cmLen > 1.15f * lPrev) ? (cm * (1.15f * lPrev / cmLen)) : cm;
                    mOut[i] = (lNext > 0.1f && cmLen > 1.15f * lNext) ? (cm * (1.15f * lNext / cmLen)) : cm;
                }
            }
        }

        for (size_t i = 0; i + 1 < nw; ++i)
        {
            const Vec2& p1 = waypoints[i];
            const Vec2& p2 = waypoints[i + 1];
            const float chord = (p2 - p1).len();
            if (chord < 0.05f) continue;
            const int divs = std::max(2, (int)std::ceil(chord / step));
            const int startK = out.empty() ? 0 : 1;
            for (int k = startK; k <= divs; ++k)
            {
                const float t = (float)k / (float)divs;
                Vec2 pt = hermite2D(p1, mOut[i], p2, mIn[i + 1], t);
                pt.x = clampf(pt.x, margin, maxC);
                pt.y = clampf(pt.y, margin, maxC);
                if (!out.empty() && (pt - out.back()).len() < 0.2f && !(i + 2 == nw && k == divs))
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

        // 0. Closed self-loop, open-endpoint corner join, & T-junction endpoint snapping
        std::vector<Vec2> waypoints = rawWaypoints;
        bool selfClosedLoop = false;
        if (waypoints.size() >= 3)
        {
            float rawLen = 0.f;
            for (size_t i = 1; i < waypoints.size(); ++i) rawLen += (waypoints[i] - waypoints[i - 1]).len();
            if (rawLen >= p.widthM * 3.0f && (waypoints.back() - waypoints.front()).len() <= p.widthM * 0.85f + 2.5f)
            {
                waypoints.back() = waypoints.front();
                selfClosedLoop = true;
            }
        }

        const std::vector<Vec2> prelimPts = (!selfClosedLoop && waypoints.size() >= 3)
                                                ? resampleSpline(waypoints, 1.5f, p.regionSizeM)
                                                : std::vector<Vec2>();

        auto isOpenExistingEndpoint = [&](const Vec2& pt, const Vec2& awayDir) -> bool
        {
            for (const ExistingRoadSeg& e : existingRoads)
            {
                const Vec2 a2(e.a.x, e.a.y), b2(e.b.x, e.b.y);
                const Vec2 segV = b2 - a2;
                if (segV.len() < 0.25f) continue;
                const Vec2 eDir = norm2D(segV);
                if ((pt - a2).len() < 1.25f && dot2(eDir, awayDir) < -0.30f) return false;
                if ((pt - b2).len() < 1.25f && dot2(eDir, awayDir) > 0.30f) return false;
            }
            return true;
        };

        struct EndSnap
        {
            bool active = false;
            bool isCorner = false;
            bool collinearJoin = false;
            Vec3 centerPos;
            Vec3 edgePos;
            Vec2 crossDir; // For TEE: along through road; for CORNER: pointing AWAY from corner into other arm
            float crossWidthM = 6.5f;
            float crossSlope = 0.f;
            float selfS = -1.f;
            bool hasBridge = false;
            bool fromSelf = false;
        };

        const bool airborneMode = (p.airAltitudeM > 0.05f && p.mode != MODE_TUNNEL);
        auto expectedSnapZ = [&](float gz, float wz) -> float
        {
            if (airborneMode)
            {
                const float groundDeck = std::max(p.airAltitudeM, gz + 0.35f);
                return (gz < wz + 0.25f) ? std::max(groundDeck, wz + p.bridgeWaterClearM) : groundDeck;
            }
            if (p.mode == MODE_BRIDGE) return std::max(gz + 1.8f, wz + p.bridgeWaterClearM);
            return std::max(gz + 0.08f, wz + 0.25f);
        };
        auto snapZCompatible = [&](float zEx, float gz, float wz, bool isStart, ESpanKind eKind = SPAN_GROUND) -> bool
        {
            if (!airborneMode && (p.mode == MODE_BRIDGE || p.mode == MODE_TUNNEL)) return true;
            if (airborneMode && isStart)
            {
                const float groundZ = (gz < wz + 0.25f) ? (wz + p.bridgeWaterClearM) : (gz + 0.08f);
                return std::fabs(zEx - groundZ) <= 3.0f;
            }
            const float expZ = expectedSnapZ(gz, wz);
            const float tol = airborneMode ? 12.0f : 3.0f;
            if (std::fabs(zEx - expZ) <= tol) return true;
            if (!airborneMode && eKind == SPAN_TUNNEL && zEx <= gz + 3.0f && zEx >= wz - 1.0f)
            {
                const Vec2 endPt = isStart ? waypoints.front() : waypoints.back();
                const Vec2 oppPt = isStart ? waypoints[1] : waypoints[waypoints.size() - 2];
                float oGz = gz, oWz = wz;
                if (queryHeight && queryHeight(oppPt.x, oppPt.y, oGz, oWz))
                {
                    const float maxDrop = (oppPt - endPt).len() * std::max(0.06f, p.maxGrade) + 3.5f;
                    return std::fabs(zEx - expectedSnapZ(oGz, oWz)) <= maxDrop;
                }
            }
            return false;
        };

        auto findEndpointSnap = [&](bool isStart) -> EndSnap
        {
            EndSnap best;
            const size_t idx = isStart ? 0 : (waypoints.size() - 1);
            const Vec2 wp = waypoints[idx];
            const Vec2 neighbor = isStart ? waypoints[1] : waypoints[waypoints.size() - 2];
            const Vec2 intoNeighborDir = norm2D(neighbor - wp);
            float bestDist = 1e9f;

            // 1. Check open endpoints of existing roads first (snap centerline-to-centerline as JUNCTION_CORNER or seamless continuation)
            for (const ExistingRoadSeg& e : existingRoads)
            {
                const Vec2 a2(e.a.x, e.a.y), b2(e.b.x, e.b.y);
                const Vec2 segV = b2 - a2;
                if (segV.len() < 0.25f) continue;
                const Vec2 eDir = norm2D(segV);
                for (int endIdx = 0; endIdx < 2; ++endIdx)
                {
                    const Vec3 end3 = (endIdx == 0) ? e.a : e.b;
                    const Vec2 end2(end3.x, end3.y);
                    const Vec2 intoExistingDir = (endIdx == 0) ? eDir : (eDir * -1.f);
                    if (!isOpenExistingEndpoint(end2, intoExistingDir)) continue;

                    const float dist = (wp - end2).len();
                    const float maxEndSnap = e.widthM * 0.75f + 3.0f;
                    if (dist > maxEndSnap || dist >= bestDist) continue;
                    if ((end2 - neighbor).len() < 1.0f) continue;

                    float cGz = end3.z - 0.08f, cWz = end3.z - 5.f;
                    if (queryHeight && !queryHeight(end2.x, end2.y, cGz, cWz)) continue;
                    if (!snapZCompatible(end3.z, cGz, cWz, isStart, e.kind)) continue;

                    const Vec2 newOut = norm2D(neighbor - end2);
                    const bool collinear = (std::fabs(cross2(newOut, intoExistingDir)) < 0.13f
                                            && dot2(newOut, intoExistingDir) < -0.5f);
                    bestDist = dist;
                    best.active = true;
                    best.isCorner = true;
                    best.collinearJoin = collinear;
                    best.centerPos = end3;
                    best.edgePos = end3;
                    best.crossDir = intoExistingDir;
                    best.crossWidthM = e.widthM;
                    const float eHoriz = std::max(0.1f, segV.len());
                    const float eZAlong = (endIdx == 0) ? (e.b.z - e.a.z) : (e.a.z - e.b.z);
                    best.crossSlope = eZAlong / eHoriz;
                    best.hasBridge = (e.kind == SPAN_BRIDGE);
                    best.fromSelf = false;
                }
            }
            if (best.active) return best;

            // 2. Interior T-junction snapping onto existing road edges (or self non-adjacent curved spline)
            auto trySegTee = [&](const Vec3& ea, const Vec3& eb, float eWidth, ESpanKind eKind, bool selfSeg)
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
                if (!snapZCompatible(zC, cGz, cWz, isStart, eKind)) return;

                const Vec2 eDir = norm2D(segV);
                const Vec2 ePerp(eDir.y, -eDir.x);
                const Vec2 toNeighbor = neighbor - c2;
                const float latN = dot2(toNeighbor, ePerp);
                float side = 1.f;
                if (std::fabs(latN) > 0.35f) side = (latN >= 0.f) ? 1.f : -1.f;
                else side = (dot2(wp - c2, ePerp) >= 0.f) ? 1.f : -1.f;

                const Vec2 snappedXY = c2 + ePerp * (side * (eWidth * 0.5f));
                if ((snappedXY - neighbor).len() < 0.8f) return;

                bestDist = dist;
                best.active = true;
                best.isCorner = false;
                best.collinearJoin = false;
                best.centerPos = { c2.x, c2.y, zC };
                best.edgePos = { snappedXY.x, snappedXY.y, zC };
                best.crossDir = eDir;
                best.crossWidthM = eWidth;
                best.crossSlope = (eb.z - ea.z) / std::max(0.1f, segV.len());
                best.hasBridge = (eKind == SPAN_BRIDGE);
                best.fromSelf = selfSeg;
            };

            for (const ExistingRoadSeg& e : existingRoads)
            {
                trySegTee(e.a, e.b, e.widthM, e.kind, false);
            }
            if (!best.active && prelimPts.size() >= 6)
            {
                const float minSelfGap = std::max(14.0f, p.widthM * 2.5f);
                std::vector<float> preS(prelimPts.size(), 0.f);
                for (size_t i = 1; i < prelimPts.size(); ++i) preS[i] = preS[i - 1] + (prelimPts[i] - prelimPts[i - 1]).len();
                const float refS = isStart ? 0.f : preS.back();
                for (size_t j = 0; j + 1 < prelimPts.size(); ++j)
                {
                    if (std::fabs(preS[j] - refS) < minSelfGap || std::fabs(preS[j + 1] - refS) < minSelfGap) continue;
                    float g0 = 20.f, g1 = 20.f, w0 = 10.f;
                    if (!queryHeight || !queryHeight(prelimPts[j].x, prelimPts[j].y, g0, w0)
                        || !queryHeight(prelimPts[j + 1].x, prelimPts[j + 1].y, g1, w0)) continue;
                    const float z0 = airborneMode ? expectedSnapZ(g0, w0) : (g0 + 0.08f);
                    const float z1 = airborneMode ? expectedSnapZ(g1, w0) : (g1 + 0.08f);
                    trySegTee({ prelimPts[j].x, prelimPts[j].y, z0 },
                              { prelimPts[j + 1].x, prelimPts[j + 1].y, z1 },
                              p.widthM, airborneMode ? SPAN_BRIDGE : SPAN_GROUND, true);
                }
            }
            (void)intoNeighborDir;
            return best;
        };

        EndSnap teeStart;
        EndSnap teeEnd;
        if (!selfClosedLoop)
        {
            teeStart = findEndpointSnap(true);
            if (teeStart.active) waypoints.front() = { teeStart.edgePos.x, teeStart.edgePos.y };
            teeEnd = findEndpointSnap(false);
            if (teeEnd.active) waypoints.back() = { teeEnd.edgePos.x, teeEnd.edgePos.y };
        }

        std::vector<Vec2> pts = resampleSpline(waypoints, 1.5f, p.regionSizeM);
        if (pts.size() < 2)
        {
            plan.error = "Move the second point slightly farther away from the first.";
            return plan;
        }

        // Auto-truncate short endpoint overshoots past an existing or self road into clean T-junctions
        auto truncateEndpointOvershoots = [&]()
        {
            const float minSelfLoop = std::max(14.0f, p.widthM * 2.5f);
            auto calcS = [&]()
            {
                std::vector<float> sOut(pts.size(), 0.f);
                for (size_t i = 1; i < pts.size(); ++i) sOut[i] = sOut[i - 1] + (pts[i] - pts[i - 1]).len();
                return sOut;
            };

            if (!selfClosedLoop && !teeStart.active && pts.size() >= 3)
            {
                const std::vector<float> sVec = calcS();
                const float tot = sVec.back();
                bool done = false;
                for (size_t k = 0; k + 1 < pts.size() && !done; ++k)
                {
                    if (sVec[k] > 16.0f) break;
                    const Vec2 newD = norm2D(pts[k + 1] - pts[k]);
                    auto tryTrunc = [&](const Vec3& ea, const Vec3& eb, float cw, ESpanKind ck, bool fromSelf)
                    {
                        if (done) return;
                        float u = 0.f, t = 0.f;
                        const Vec2 A2(ea.x, ea.y), B2(eb.x, eb.y);
                        if (!intersectSegs2D(pts[k], pts[k + 1], A2, B2, u, t)) return;
                        const Vec2 eD = norm2D(B2 - A2);
                        if (std::fabs(cross2(newD, eD)) < 0.22f) return;
                        const float sCross = sVec[k] + u * (sVec[k + 1] - sVec[k]);
                        if (sCross > cw * 0.5f + 5.0f || (tot - sCross) < 5.0f) return;

                        const float zEx = ea.z + t * (eb.z - ea.z);
                        float gz = zEx - 0.08f, wz = zEx - 5.f;
                        if (queryHeight && !queryHeight(ea.x + t * (eb.x - ea.x), ea.y + t * (eb.y - ea.y), gz, wz)) return;
                        if (!snapZCompatible(zEx, gz, wz, true, ck)) return;

                        const Vec2 cXY = pts[k] + (pts[k + 1] - pts[k]) * u;
                        const Vec2 ePerp(eD.y, -eD.x);
                        const float dDot = dot2(newD, ePerp);
                        const float edgeS = sCross + (cw * 0.5f) / std::max(0.22f, std::fabs(dDot));
                        if (edgeS >= tot - 4.0f) return;
                        const Vec2 edgeXY = cXY + newD * (edgeS - sCross);

                        std::vector<Vec2> trimmed;
                        trimmed.push_back(edgeXY);
                        for (size_t m = k + 1; m < pts.size(); ++m)
                        {
                            if (sVec[m] > edgeS + 0.35f && (pts[m] - edgeXY).len() >= 0.35f) trimmed.push_back(pts[m]);
                        }
                        if (trimmed.size() < 2) return;
                        pts.swap(trimmed);
                        teeStart.active = true;
                        teeStart.isCorner = false;
                        teeStart.centerPos = { cXY.x, cXY.y, zEx };
                        teeStart.edgePos = { edgeXY.x, edgeXY.y, zEx };
                        teeStart.crossDir = eD;
                        teeStart.crossWidthM = cw;
                        teeStart.crossSlope = (eb.z - ea.z) / std::max(0.1f, (B2 - A2).len());
                        teeStart.hasBridge = (ck == SPAN_BRIDGE);
                        teeStart.fromSelf = fromSelf;
                        done = true;
                    };
                    for (const ExistingRoadSeg& e : existingRoads) tryTrunc(e.a, e.b, e.widthM, e.kind, false);
                    for (size_t j = k + 4; j + 1 < pts.size() && !done; ++j)
                    {
                        if (sVec[j] - sVec[k] < minSelfLoop) continue;
                        float g0 = 20.f, g1 = 20.f, w0 = 10.f;
                        if (!queryHeight || !queryHeight(pts[j].x, pts[j].y, g0, w0) || !queryHeight(pts[j + 1].x, pts[j + 1].y, g1, w0)) continue;
                        const float z0 = airborneMode ? expectedSnapZ(g0, w0) : (g0 + 0.08f);
                        const float z1 = airborneMode ? expectedSnapZ(g1, w0) : (g1 + 0.08f);
                        tryTrunc({ pts[j].x, pts[j].y, z0 }, { pts[j + 1].x, pts[j + 1].y, z1 }, p.widthM, airborneMode ? SPAN_BRIDGE : SPAN_GROUND, true);
                    }
                }
            }

            if (!selfClosedLoop && !teeEnd.active && pts.size() >= 3)
            {
                const std::vector<float> sVec = calcS();
                const float tot = sVec.back();
                bool done = false;
                for (int k = (int)pts.size() - 2; k >= 0 && !done; --k)
                {
                    if ((tot - sVec[k + 1]) > 16.0f) break;
                    const Vec2 newD = norm2D(pts[k + 1] - pts[k]);
                    auto tryTrunc = [&](const Vec3& ea, const Vec3& eb, float cw, ESpanKind ck, bool fromSelf)
                    {
                        if (done) return;
                        float u = 0.f, t = 0.f;
                        const Vec2 A2(ea.x, ea.y), B2(eb.x, eb.y);
                        if (!intersectSegs2D(pts[k], pts[k + 1], A2, B2, u, t)) return;
                        const Vec2 eD = norm2D(B2 - A2);
                        if (std::fabs(cross2(newD, eD)) < 0.22f) return;
                        const float sCross = sVec[k] + u * (sVec[k + 1] - sVec[k]);
                        if ((tot - sCross) > cw * 0.5f + 5.0f || sCross < 5.0f) return;

                        const float zEx = ea.z + t * (eb.z - ea.z);
                        float gz = zEx - 0.08f, wz = zEx - 5.f;
                        if (queryHeight && !queryHeight(ea.x + t * (eb.x - ea.x), ea.y + t * (eb.y - ea.y), gz, wz)) return;
                        if (!snapZCompatible(zEx, gz, wz, false, ck)) return;

                        const Vec2 cXY = pts[k] + (pts[k + 1] - pts[k]) * u;
                        const Vec2 ePerp(eD.y, -eD.x);
                        const float dDot = dot2(newD, ePerp);
                        const float edgeS = sCross - (cw * 0.5f) / std::max(0.22f, std::fabs(dDot));
                        if (edgeS <= 4.0f) return;
                        const Vec2 edgeXY = cXY - newD * (sCross - edgeS);

                        std::vector<Vec2> trimmed;
                        for (int m = 0; m <= k; ++m)
                        {
                            if (sVec[m] < edgeS - 0.35f && (pts[m] - edgeXY).len() >= 0.35f) trimmed.push_back(pts[m]);
                        }
                        trimmed.push_back(edgeXY);
                        if (trimmed.size() < 2) return;
                        pts.swap(trimmed);
                        teeEnd.active = true;
                        teeEnd.isCorner = false;
                        teeEnd.centerPos = { cXY.x, cXY.y, zEx };
                        teeEnd.edgePos = { edgeXY.x, edgeXY.y, zEx };
                        teeEnd.crossDir = eD;
                        teeEnd.crossWidthM = cw;
                        teeEnd.crossSlope = (eb.z - ea.z) / std::max(0.1f, (B2 - A2).len());
                        teeEnd.hasBridge = (ck == SPAN_BRIDGE);
                        teeEnd.fromSelf = fromSelf;
                        done = true;
                    };
                    for (const ExistingRoadSeg& e : existingRoads) tryTrunc(e.a, e.b, e.widthM, e.kind, false);
                    for (int j = 0; j + 4 <= k && !done; ++j)
                    {
                        if (sVec[k] - sVec[j + 1] < minSelfLoop) continue;
                        float g0 = 20.f, g1 = 20.f, w0 = 10.f;
                        if (!queryHeight || !queryHeight(pts[j].x, pts[j].y, g0, w0) || !queryHeight(pts[j + 1].x, pts[j + 1].y, g1, w0)) continue;
                        const float z0 = airborneMode ? expectedSnapZ(g0, w0) : (g0 + 0.08f);
                        const float z1 = airborneMode ? expectedSnapZ(g1, w0) : (g1 + 0.08f);
                        tryTrunc({ pts[j].x, pts[j].y, z0 }, { pts[j + 1].x, pts[j + 1].y, z1 }, p.widthM, airborneMode ? SPAN_BRIDGE : SPAN_GROUND, true);
                    }
                }
            }
        };
        truncateEndpointOvershoots();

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

        // Tunnel envelope & multi-point cross-corridor terrain sampling (must match generatePrims in wolfroadsgen.h)
        const float innerW = p.widthM + 1.2f;
        const float wallThick = 0.55f;
        const float outerW = innerW + wallThick * 2.f;
        const float vaultTopH = 2.25f + outerW * 0.5f;
        const float minPortalBurialM = vaultTopH + 0.80f;
        const float deckHalfCheck = p.widthM * 0.5f + (p.sidewalks ? 1.35f : 0.75f);
        const float sideCheckOff = outerW * 0.5f + 1.0f;

        std::vector<float> gzMinCorridor(n, 0.f);
        std::vector<float> gzMaxCorridor(n, 0.f);
        std::vector<float> gzMaxDeck(n, 0.f);
        std::vector<float> gzMinDeck(n, 0.f);
        for (size_t i = 0; i < n; ++i)
        {
            const Vec2 right(plan.samples[i].dir.y, -plan.samples[i].dir.x);
            const float maxXY = std::max(1.f, p.regionSizeM - 0.5f);
            auto qLat = [&](float off) -> float
            {
                float gz = plan.samples[i].groundZ, wz = plan.samples[i].waterZ;
                if (queryHeight)
                {
                    queryHeight(clampf(plan.samples[i].pos.x + right.x * off, 0.5f, maxXY),
                                clampf(plan.samples[i].pos.y + right.y * off, 0.5f, maxXY),
                                gz, wz);
                }
                return gz;
            };
            const float gzC  = plan.samples[i].groundZ;
            const float gzDL = qLat(-deckHalfCheck);
            const float gzML = qLat(-0.5f * deckHalfCheck);
            const float gzMR = qLat(0.5f * deckHalfCheck);
            const float gzDR = qLat(deckHalfCheck);
            const float gzL  = qLat(-sideCheckOff);
            const float gzR  = qLat(sideCheckOff);
            gzMinDeck[i] = std::min(gzC, std::min(gzDL, gzDR));
            gzMaxDeck[i] = std::max(gzC, std::max(std::max(gzDL, gzDR), std::max(gzML, gzMR)));
            gzMinCorridor[i] = std::min(std::min(gzMinDeck[i], std::min(gzML, gzMR)), std::min(gzL, gzR));
            gzMaxCorridor[i] = std::max(gzMaxDeck[i], std::max(gzL, gzR));
        }

        auto enforceGradeWithPins = [&](std::vector<float>& zVec,
                                        const std::vector<bool>& pinned,
                                        bool upwardOnly,
                                        int passes)
        {
            const float effGrade = std::max(0.04f, p.maxGrade);
            for (int pass = 0; pass < passes; ++pass)
            {
                for (size_t i = 1; i < n; ++i)
                {
                    if (pinned[i]) continue;
                    const float ds = std::max(0.1f, plan.samples[i].s - plan.samples[i - 1].s);
                    const float maxDz = ds * effGrade;
                    if (upwardOnly)
                    {
                        zVec[i] = std::max(zVec[i], zVec[i - 1] - maxDz);
                    }
                    else
                    {
                        zVec[i] = clampf(zVec[i], zVec[i - 1] - maxDz, zVec[i - 1] + maxDz);
                    }
                }
                for (size_t i = n - 1; i-- > 0;)
                {
                    if (pinned[i]) continue;
                    const float ds = std::max(0.1f, plan.samples[i + 1].s - plan.samples[i].s);
                    const float maxDz = ds * effGrade;
                    if (upwardOnly)
                    {
                        zVec[i] = std::max(zVec[i], zVec[i + 1] - maxDz);
                    }
                    else
                    {
                        zVec[i] = clampf(zVec[i], zVec[i + 1] - maxDz, zVec[i + 1] + maxDz);
                    }
                }
            }
        };

        // Build baseline smooth longitudinal elevation profile (deck Z).
        std::vector<float> deckZ(n, 0.f);
        auto endpointZ = [&](size_t idx) -> float
        {
            const Sample& sp = plan.samples[idx];
            if (p.mode == MODE_BRIDGE) return std::max(sp.groundZ + 1.8f, sp.waterZ + p.bridgeWaterClearM);
            if (sp.groundZ < sp.waterZ + 0.25f) return sp.waterZ + p.bridgeWaterClearM;
            return sp.groundZ + 0.08f;
        };

        if (airborneMode)
        {
            const Sample& sp0 = plan.samples[0];
            const float startGroundZ = (sp0.groundZ < sp0.waterZ + 0.25f)
                                           ? (sp0.waterZ + p.bridgeWaterClearM)
                                           : (sp0.groundZ + 0.08f);
            const bool allowAirTunnels = (p.mode == MODE_AUTO);
            auto cruiseAirAt = [&](size_t idx) -> float
            {
                const Sample& sp = plan.samples[idx];
                float z = p.airAltitudeM;
                if (sp.groundZ < sp.waterZ + 0.25f)
                {
                    z = std::max(z, sp.waterZ + p.bridgeWaterClearM);
                }
                if (!allowAirTunnels)
                {
                    z = std::max(z, gzMaxDeck[idx] + 0.35f);
                }
                return z;
            };
            const float dz0 = std::max(0.f, cruiseAirAt(0) - startGroundZ);
            const float effGrade = std::max(0.06f, p.maxGrade * 0.95f);
            const float idealRampLen = (dz0 > 0.05f) ? std::max(12.0f, 1.5f * dz0 / effGrade) : 0.f;
            const float launchRampLen = (idealRampLen > 0.f)
                                            ? std::min(idealRampLen, std::max(12.0f, plan.totalLengthM * 0.65f))
                                            : 0.f;

            for (size_t i = 0; i < n; ++i)
            {
                const Sample& sp = plan.samples[i];
                const float airZ = cruiseAirAt(i);
                float z = airZ;
                if (i == 0)
                {
                    z = startGroundZ;
                }
                else if (launchRampLen > 0.05f && sp.s < launchRampLen)
                {
                    const float u = clampf(sp.s / launchRampLen, 0.f, 1.f);
                    const float w = u * u * (3.f - 2.f * u);
                    z = startGroundZ + (airZ - startGroundZ) * w;
                    if (!allowAirTunnels)
                    {
                        const float minFloorZ = (sp.groundZ < sp.waterZ + 0.25f)
                                                    ? (sp.waterZ + p.bridgeWaterClearM)
                                                    : (gzMaxDeck[i] + 0.08f);
                        z = std::max(z, minFloorZ);
                    }
                }
                deckZ[i] = z;
            }
            // Smoothly ramp end endpoint if resting near an existing elevated/Space road at nearby altitude
            {
                const size_t idx = n - 1;
                const Vec2 pt(plan.samples[idx].pos.x, plan.samples[idx].pos.y);
                const float baseZ = deckZ[idx];
                float bestDist = 1e9f;
                float matchZ = baseZ;
                bool found = false;
                for (const ExistingRoadSeg& er : existingRoads)
                {
                    const Vec2 ea(er.a.x, er.a.y), eb(er.b.x, er.b.y);
                    float t = 0.f;
                    const Vec2 cp = closestPointSeg2D(pt, ea, eb, t);
                    const float d = (pt - cp).len();
                    const float maxD = std::max(er.widthM, p.widthM) * 0.85f;
                    if (d > maxD || d >= bestDist) continue;
                    const float zEx = er.a.z + t * (er.b.z - er.a.z);
                    if (std::fabs(zEx - baseZ) > 16.0f) continue;
                    bestDist = d;
                    matchZ = zEx;
                    found = true;
                }
                if (found && std::fabs(matchZ - baseZ) > 0.02f)
                {
                    const float dz = matchZ - baseZ;
                    const float rampLen = std::max(10.0f, std::fabs(dz) / std::max(0.05f, p.maxGrade));
                    for (size_t i = 1; i < n; ++i)
                    {
                        const float distFromEnd = plan.totalLengthM - plan.samples[i].s;
                        if (distFromEnd >= rampLen) continue;
                        const float u = 1.f - clampf(distFromEnd / rampLen, 0.f, 1.f);
                        const float w = u * u * (3.f - 2.f * u);
                        deckZ[i] += dz * w;
                    }
                }
            }

            std::vector<bool> isAirTunnel(n, false);
            if (allowAirTunnels)
            {
                // Keep Space / airborne roads tunnelling straight through tall mountains at flight level
                // while lifting gently over small ground or cross-slope bumps (< tunnelHillRiseM).
                std::vector<bool> encroached(n, false);
                for (size_t k = 1; k < n; ++k)
                {
                    encroached[k] = (gzMaxDeck[k] > deckZ[k] - 0.30f);
                }
                // Bridge narrow dips/gullies (< 22 m) inside mountains so one mountain forms one continuous tunnel
                for (size_t i = 1; i < n;)
                {
                    if (!encroached[i]) { ++i; continue; }
                    size_t j = i;
                    while (j + 1 < n && encroached[j + 1]) ++j;
                    size_t kNext = j + 1;
                    while (kNext < n && !encroached[kNext]) ++kNext;
                    if (kNext < n && (plan.samples[kNext].s - plan.samples[j].s) < 22.0f)
                    {
                        for (size_t m = j + 1; m < kNext; ++m) encroached[m] = true;
                        i = kNext;
                        continue;
                    }
                    i = kNext;
                }

                size_t i = 1;
                while (i < n)
                {
                    if (!encroached[i]) { ++i; continue; }
                    size_t j = i;
                    while (j + 1 < n && encroached[j + 1]) ++j;
                    bool allAboveWater = true;
                    float maxCover = -1e9f;
                    size_t bL = n, bR = 0;
                    for (size_t k = i; k <= j; ++k)
                    {
                        if (deckZ[k] < plan.samples[k].waterZ + 0.5f) allAboveWater = false;
                        maxCover = std::max(maxCover, plan.samples[k].groundZ - deckZ[k]);
                        const bool coveredBore = (plan.samples[k].groundZ - deckZ[k] >= 1.60f)
                                              && (gzMaxCorridor[k] - deckZ[k] >= vaultTopH * 0.65f);
                        if (coveredBore)
                        {
                            if (bL == n) bL = k;
                            bR = k;
                        }
                    }
                    const float coreLen = (bR > bL && bL < n) ? (plan.samples[bR].s - plan.samples[bL].s) : 0.f;
                    if (allAboveWater && maxCover >= p.tunnelHillRiseM && coreLen >= 12.0f)
                    {
                        for (size_t k = bL; k <= bR; ++k)
                        {
                            isAirTunnel[k] = true;
                        }
                        if (!p.terraformGround)
                        {
                            for (size_t k = i; k < bL; ++k)
                            {
                                if (plan.samples[bL].s - plan.samples[k].s > 6.0f)
                                {
                                    const Sample& sp = plan.samples[k];
                                    const float floorZ = (sp.groundZ < sp.waterZ + 0.25f)
                                                             ? (sp.waterZ + p.bridgeWaterClearM)
                                                             : (gzMaxDeck[k] + 0.35f);
                                    deckZ[k] = std::max(deckZ[k], floorZ);
                                }
                            }
                            for (size_t k = bR + 1; k <= j; ++k)
                            {
                                if (plan.samples[k].s - plan.samples[bR].s > 6.0f)
                                {
                                    const Sample& sp = plan.samples[k];
                                    const float floorZ = (sp.groundZ < sp.waterZ + 0.25f)
                                                             ? (sp.waterZ + p.bridgeWaterClearM)
                                                             : (gzMaxDeck[k] + 0.35f);
                                    deckZ[k] = std::max(deckZ[k], floorZ);
                                }
                            }
                        }
                    }
                    else
                    {
                        for (size_t k = i; k <= j; ++k)
                        {
                            const Sample& sp = plan.samples[k];
                            const float floorZ = (sp.groundZ < sp.waterZ + 0.25f)
                                                     ? (sp.waterZ + p.bridgeWaterClearM)
                                                     : (gzMaxDeck[k] + ((sp.s > 8.0f && k > 0) ? 0.40f : 0.10f));
                            deckZ[k] = std::max(deckZ[k], floorZ);
                        }
                    }
                    i = j + 1;
                }
                const std::vector<bool> noPins(n, false);
                enforceGradeWithPins(deckZ, noPins, true, 6);
            }

            deckZ[0] = std::max(deckZ[0], startGroundZ);
            for (size_t i = 0; i < n; ++i)
            {
                const Sample& sp = plan.samples[i];
                const float clearM = deckZ[i] - sp.groundZ;
                if (allowAirTunnels && i > 0 && isAirTunnel[i])
                {
                    plan.samples[i].kind = SPAN_TUNNEL;
                }
                else if (i > 0 && clearM >= (p.style == STYLE_SPACE_ROAD ? 0.45f : 0.85f))
                {
                    plan.samples[i].kind = SPAN_BRIDGE;
                }
                else
                {
                    plan.samples[i].kind = SPAN_GROUND;
                }
            }
        }
        else if (p.mode == MODE_BRIDGE || p.mode == MODE_TUNNEL)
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
                const float gFloor = p.terraformGround ? plan.samples[i].groundZ : gzMaxDeck[i];
                deckZ[i] = std::max(gFloor + 0.08f, plan.samples[i].waterZ + 0.25f);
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
        else // MODE_AUTO: terrain-flattened ground road, unified water-bridge transitions, & deep-buried mountain tunnels
        {
            std::vector<bool> inWater(n, false);
            for (size_t i = 0; i < n; ++i)
            {
                plan.samples[i].kind = SPAN_GROUND;
                inWater[i] = (plan.samples[i].groundZ < plan.samples[i].waterZ + 0.25f);
            }

            // 1. Unified C1/grade-limited baseline profile across land & water crossings
            const float smoothSigma = std::max(10.0f, p.widthM * 2.2f);
            for (size_t i = 0; i < n; ++i)
            {
                float sumW = 0.f, sumZ = 0.f;
                for (size_t k = 0; k < n; ++k)
                {
                    const float ds = plan.samples[k].s - plan.samples[i].s;
                    if (std::fabs(ds) > smoothSigma * 2.5f) continue;
                    if (inWater[k] && !inWater[i]) continue;
                    const float refZ = std::max(plan.samples[k].groundZ + 0.08f, plan.samples[k].waterZ + 0.35f);
                    const float w = std::exp(-(ds * ds) / (2.f * smoothSigma * smoothSigma));
                    sumW += w;
                    sumZ += w * refZ;
                }
                const float fallbackZ = std::max(plan.samples[i].groundZ + 0.08f, plan.samples[i].waterZ + 0.35f);
                deckZ[i] = (sumW > 1e-5f) ? (sumZ / sumW) : fallbackZ;
                if (!p.terraformGround)
                {
                    const float minGroundClear = std::max(gzMaxDeck[i] + 0.08f, plan.samples[i].waterZ + 0.35f);
                    deckZ[i] = std::max(deckZ[i], minGroundClear);
                }
            }

            // Pin water bridge spans with minimum clearance + gentle camber, and grade approaches seamlessly
            std::vector<bool> bridgePinned(n, false);
            std::vector<bool> waterOnlyPinned(n, false);
            std::vector<float> minBridgeDeckZ(n, -1e9f);
            {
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
                    const float camber = (spanS > 20.f) ? std::min(0.65f, spanS * 0.008f) : 0.f;
                    for (size_t k = lAnchor; k <= rAnchor; ++k)
                    {
                        const float u = clampf((plan.samples[k].s - plan.samples[lAnchor].s) / spanS, 0.f, 1.f);
                        const float archLift = camber * 4.f * u * (1.f - u);
                        const float bMin = zMinDeck + archLift;
                        minBridgeDeckZ[k] = std::max(minBridgeDeckZ[k], bMin);
                        deckZ[k] = std::max(bMin, zL + (zR - zL) * u + archLift);
                        if (inWater[k] || (k > lAnchor && k < rAnchor))
                        {
                            plan.samples[k].kind = SPAN_BRIDGE;
                            bridgePinned[k] = true;
                            waterOnlyPinned[k] = true;
                        }
                    }
                    // Shoreline anchors pinned for initial coastal grade cut, then relaxed in smoothing for C1 alignment
                    if (p.terraformGround)
                    {
                        bridgePinned[lAnchor] = true;
                        bridgePinned[rAnchor] = true;
                    }
                    i = rAnchor + 1;
                }
            }

            if (p.terraformGround)
            {
                enforceGradeWithPins(deckZ, bridgePinned, false, 6);
                std::vector<float> tmp = deckZ;
                for (int pass = 0; pass < 6; ++pass)
                {
                    for (size_t i = 1; i + 1 < n; ++i)
                    {
                        const float floorZ = std::max(plan.samples[i].waterZ + 0.35f, minBridgeDeckZ[i]);
                        tmp[i] = std::max(floorZ,
                                          0.25f * deckZ[i - 1] + 0.50f * deckZ[i] + 0.25f * deckZ[i + 1]);
                    }
                    deckZ = tmp;
                }
                enforceGradeWithPins(deckZ, waterOnlyPinned, false, 4);
                for (size_t i = 0; i < n; ++i)
                {
                    deckZ[i] = std::max(deckZ[i], std::max(plan.samples[i].waterZ + 0.35f, minBridgeDeckZ[i]));
                }
            }
            else
            {
                enforceGradeWithPins(deckZ, bridgePinned, true, 4);
                for (size_t i = 0; i < n; ++i)
                {
                    if (plan.samples[i].kind == SPAN_GROUND && (deckZ[i] - plan.samples[i].groundZ >= 0.75f))
                    {
                        plan.samples[i].kind = SPAN_BRIDGE;
                        bridgePinned[i] = true;
                    }
                }
            }

            std::vector<float> dsSample(n, 0.f);
            for (size_t m = 0; m < n; ++m)
            {
                dsSample[m] = 0.5f * ((m + 1 < n ? plan.samples[m + 1].s : plan.samples[m].s)
                                      - (m > 0 ? plan.samples[m - 1].s : plan.samples[m].s));
            }

            // 2. Deep mountain / cliff tunnels: bore ONLY where open-cut roadbed is blocked by steep high rock
            // and ALL cross-corridor ground (center, left & right) covers deckZ + vaultTopH + 0.80 m for >= 14 m.
            {
                struct TunnelCand
                {
                    size_t l = 0, r = 0;
                    size_t bL = 0, bR = 0;
                    float zL = 0.f, zR = 0.f;
                    float score = 0.f;
                };
                std::vector<TunnelCand> cands;
                constexpr float MAX_CHORD_M = 320.0f;
                constexpr float MIN_BURIED_CORE_M = 14.0f;
                constexpr float MIN_OPENCUT_SAVED_M = 6.5f;
                const float reqPeakCover = std::max(p.tunnelHillRiseM, minPortalBurialM + 3.0f);

                for (size_t l = 0; l + 2 < n; ++l)
                {
                    if (plan.samples[l].kind != SPAN_GROUND) continue;
                    const float zL = p.terraformGround ? deckZ[l] : std::max(plan.samples[l].groundZ + 0.08f, deckZ[l]);
                    if (zL < plan.samples[l].waterZ + 0.5f) continue;

                    for (size_t r = l + 2; r < n; ++r)
                    {
                        if (plan.samples[r].kind != SPAN_GROUND) break;
                        const float spanS = plan.samples[r].s - plan.samples[l].s;
                        if (spanS > MAX_CHORD_M) break;
                        if (spanS < MIN_BURIED_CORE_M + 4.0f) continue;

                        const float zR = p.terraformGround ? deckZ[r] : std::max(plan.samples[r].groundZ + 0.08f, deckZ[r]);
                        if (zR < plan.samples[r].waterZ + 0.5f) continue;

                        const float slope = (zR - zL) / spanS;
                        if (std::fabs(slope) > p.maxGrade + 1e-4f) continue;

                        bool chordValid = true;
                        float maxCover = -1e9f;
                        float maxCutInGraded = -1e9f;

                        // Find longest contiguous deeply-buried core [curBL..curBR] where gzMinCorridor - zChord >= minPortalBurialM
                        size_t bestBL = 0, bestBR = 0;
                        float bestCoreLen = 0.f;
                        float bestCoreScore = 0.f;
                        bool inCore = false;
                        size_t curBL = 0;
                        float curCoreIntegral = 0.f;

                        for (size_t m = l + 1; m < r; ++m)
                        {
                            const float zChord = zL + slope * (plan.samples[m].s - plan.samples[l].s);
                            if (zChord < plan.samples[m].waterZ + 0.5f
                                || zChord > plan.samples[m].groundZ + (p.terraformGround ? 3.50f : 0.75f))
                            {
                                chordValid = false;
                                break;
                            }
                            const float cover = gzMinCorridor[m] - zChord;
                            maxCover = std::max(maxCover, cover);
                            maxCutInGraded = std::max(maxCutInGraded, gzMinCorridor[m] - deckZ[m]);

                            if (cover >= minPortalBurialM)
                            {
                                if (!inCore)
                                {
                                    inCore = true;
                                    curBL = m;
                                    curCoreIntegral = 0.f;
                                }
                                curCoreIntegral += cover * dsSample[m];
                                const float coreLen = plan.samples[m].s - plan.samples[curBL].s;
                                if (coreLen > bestCoreLen)
                                {
                                    bestCoreLen = coreLen;
                                    bestBL = curBL;
                                    bestBR = m;
                                    bestCoreScore = curCoreIntegral - 0.25f * spanS;
                                }
                            }
                            else
                            {
                                inCore = false;
                            }
                        }

                        if (!chordValid) continue;
                        if (maxCover < reqPeakCover) continue;
                        if (p.terraformGround && maxCutInGraded < MIN_OPENCUT_SAVED_M) continue;
                        if (bestCoreLen < MIN_BURIED_CORE_M || bestBR <= bestBL) continue;

                        cands.push_back({ l, r, bestBL, bestBR, zL, zR, bestCoreScore });
                    }
                }

                std::sort(cands.begin(), cands.end(), [](const TunnelCand& a, const TunnelCand& b) { return a.score > b.score; });
                std::vector<bool> used(n, false);
                bool anyTunnel = false;
                for (const TunnelCand& c : cands)
                {
                    bool overlap = false;
                    for (size_t k = c.bL; k <= c.bR; ++k)
                    {
                        if (used[k] || plan.samples[k].kind != SPAN_GROUND) { overlap = true; break; }
                    }
                    if (overlap) continue;
                    // Enforce at least 18 m between distinct tunnel bores so portals don't collide
                    for (size_t k = c.bL; k > 0 && (plan.samples[c.bL].s - plan.samples[k].s) < 18.0f; --k)
                    {
                        if (used[k]) { overlap = true; break; }
                    }
                    for (size_t k = c.bR; k < n && (plan.samples[k].s - plan.samples[c.bR].s) < 18.0f; ++k)
                    {
                        if (used[k]) { overlap = true; break; }
                    }
                    if (overlap) continue;

                    const float spanS = std::max(1.f, plan.samples[c.r].s - plan.samples[c.l].s);
                    for (size_t m = c.bL; m <= c.bR; ++m)
                    {
                        used[m] = true;
                        const float u = (plan.samples[m].s - plan.samples[c.l].s) / spanS;
                        deckZ[m] = c.zL + (c.zR - c.zL) * u;
                        plan.samples[m].kind = SPAN_TUNNEL;
                        bridgePinned[m] = true;
                    }
                    // Smoothly seat open-cut approach samples toward portal chord elevations
                    if (p.terraformGround)
                    {
                        for (size_t m = c.l + 1; m < c.bL; ++m)
                        {
                            const float u = (plan.samples[m].s - plan.samples[c.l].s) / spanS;
                            const float zChord = c.zL + (c.zR - c.zL) * u;
                            deckZ[m] = std::min(deckZ[m], std::max(zChord, plan.samples[m].waterZ + 0.35f));
                        }
                        for (size_t m = c.bR + 1; m < c.r; ++m)
                        {
                            const float u = (plan.samples[m].s - plan.samples[c.l].s) / spanS;
                            const float zChord = c.zL + (c.zR - c.zL) * u;
                            deckZ[m] = std::min(deckZ[m], std::max(zChord, plan.samples[m].waterZ + 0.35f));
                        }
                    }
                    anyTunnel = true;
                }
                if (anyTunnel && p.terraformGround)
                {
                    enforceGradeWithPins(deckZ, bridgePinned, false, 6);
                }
            }

            // 3. Dry valley / canyon bridges on remaining ground samples
            {
                const float effValleyDropM = p.terraformGround ? std::max(p.bridgeValleyDropM, 4.5f) : p.bridgeValleyDropM;
                const float minClearToBridge = p.terraformGround ? 1.50f : 0.75f;
                struct SpanCand { size_t l = 0, r = 0; float score = 0.f; };
                std::vector<SpanCand> cands;
                for (size_t l = 0; l + 2 < n; ++l)
                {
                    if (plan.samples[l].kind != SPAN_GROUND) continue;
                    const float zL = p.terraformGround ? deckZ[l] : std::max(plan.samples[l].groundZ + 0.08f, deckZ[l]);

                    float minBridgeSlope = -p.maxGrade;
                    float minGroundInterior = 1e9f;
                    float maxGradedFill = -1e9f;
                    size_t valleyM = l + 1;
                    float sumGroundRelDs = 0.f;
                    float sumRelSDs = 0.f;
                    bool abortL = false;

                    for (size_t r = l + 1; r < n; ++r)
                    {
                        if (plan.samples[r].kind != SPAN_GROUND) break;
                        const float spanS = plan.samples[r].s - plan.samples[l].s;
                        if (spanS > (p.terraformGround ? 120.0f : 280.0f)) break;
                        if (r >= l + 2)
                        {
                            const size_t m = r - 1;
                            const float relS = plan.samples[m].s - plan.samples[l].s;
                            if (relS > 1e-4f)
                            {
                                minBridgeSlope = std::max(minBridgeSlope, (plan.samples[m].groundZ - 0.15f - zL) / relS);
                                if (minBridgeSlope > p.maxGrade) { abortL = true; break; }
                                if (plan.samples[m].groundZ < minGroundInterior)
                                {
                                    minGroundInterior = plan.samples[m].groundZ;
                                    valleyM = m;
                                }
                                maxGradedFill = std::max(maxGradedFill, deckZ[m] - plan.samples[m].groundZ);
                                sumGroundRelDs += (plan.samples[m].groundZ - zL) * dsSample[m];
                                sumRelSDs += relS * dsSample[m];
                            }
                            if (spanS >= 10.0f)
                            {
                                const float zR = p.terraformGround ? deckZ[r] : std::max(plan.samples[r].groundZ + 0.08f, deckZ[r]);
                                const float slope = (zR - zL) / spanS;
                                if (slope >= minBridgeSlope - 1e-5f && slope <= p.maxGrade + 1e-5f
                                    && (std::min(zL, zR) - minGroundInterior >= effValleyDropM * 0.75f)
                                    && (!p.terraformGround || maxGradedFill >= 3.0f))
                                {
                                    const float dropIntegral = slope * sumRelSDs - sumGroundRelDs;
                                    const float dropAtValley = (zL + slope * (plan.samples[valleyM].s - plan.samples[l].s))
                                                               - plan.samples[valleyM].groundZ;
                                    bool enoughDrop = (dropAtValley >= effValleyDropM)
                                                      || (dropIntegral >= effValleyDropM * spanS);
                                    if (!enoughDrop && (dropIntegral > 0.f))
                                    {
                                        float exactMaxDrop = dropAtValley;
                                        for (size_t m = l + 1; m < r; ++m)
                                        {
                                            const float zChord = zL + slope * (plan.samples[m].s - plan.samples[l].s);
                                            exactMaxDrop = std::max(exactMaxDrop, zChord - plan.samples[m].groundZ);
                                            if (exactMaxDrop >= effValleyDropM) { enoughDrop = true; break; }
                                        }
                                    }
                                    if (enoughDrop)
                                    {
                                        cands.push_back({ l, r, dropIntegral - 0.25f * spanS });
                                    }
                                }
                            }
                        }
                        if (abortL) break;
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
                    const float zL = p.terraformGround ? deckZ[c.l] : std::max(plan.samples[c.l].groundZ + 0.08f, deckZ[c.l]);
                    const float zR = p.terraformGround ? deckZ[c.r] : std::max(plan.samples[c.r].groundZ + 0.08f, deckZ[c.r]);
                    const float spanS = plan.samples[c.r].s - plan.samples[c.l].s;
                    const float camber = (spanS > 16.f) ? std::min(1.0f, spanS * 0.010f) : 0.f;
                    deckZ[c.l] = zL;
                    deckZ[c.r] = zR;
                    for (size_t k = c.l; k <= c.r; ++k) used[k] = true;
                    for (size_t m = c.l + 1; m < c.r; ++m)
                    {
                        const float u = (plan.samples[m].s - plan.samples[c.l].s) / spanS;
                        const float zChord = zL + (zR - zL) * u + camber * 4.f * u * (1.f - u);
                        deckZ[m] = std::max(deckZ[m], zChord);
                        if (zChord - plan.samples[m].groundZ >= minClearToBridge)
                        {
                            plan.samples[m].kind = SPAN_BRIDGE;
                            bridgePinned[m] = true;
                        }
                    }
                }
            }

            // 4. Final hysteresis against 1-sample span flicker & smooth ground-only transitions
            for (size_t i = 1; i + 1 < n; ++i)
            {
                if (plan.samples[i - 1].kind == plan.samples[i + 1].kind && plan.samples[i].kind != plan.samples[i - 1].kind)
                {
                    plan.samples[i].kind = plan.samples[i - 1].kind;
                }
            }
            if (p.terraformGround)
            {
                enforceGradeWithPins(deckZ, bridgePinned, false, 4);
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

        // Flatten horizontal junction plateaus (T-junctions, 4-way crossroads & self-crossings)
        // so intersecting decks meet coplanar with zero vertical step.
        struct FlatZone
        {
            float sCenter = 0.f;
            float flatHalf = 3.0f;
            float rampLen = 14.0f;
            float targetZ = 20.f;
        };
        std::vector<FlatZone> flatZones;

        auto addJunctionSorted = [&](Junction j)
        {
            j.cornerOrigin = computeCornerOrigin(j);
            for (const Junction& ex : plan.junctions)
            {
                const float dXY = std::hypot(ex.pos.x - j.pos.x, ex.pos.y - j.pos.y);
                if (dXY < 4.0f && ex.kind == j.kind) return;
            }
            plan.junctions.push_back(j);
            if (j.kind == JUNCTION_TEE || j.kind == JUNCTION_CORNER) ++plan.teeJunctionCount;
            else if (j.kind == JUNCTION_CROSS) ++plan.crossJunctionCount;
        };

        auto terrainCeilingAroundS = [&](float sCenter, float halfM) -> float
        {
            float maxG = -1e9f;
            for (size_t k = 0; k < n; ++k)
            {
                if (std::fabs(plan.samples[k].s - sCenter) <= halfM)
                {
                    const float gFloor = p.terraformGround ? plan.samples[k].groundZ : gzMaxDeck[k];
                    maxG = std::max(maxG, std::max(gFloor + 0.08f, plan.samples[k].waterZ + 0.25f));
                }
            }
            return maxG;
        };

        if (selfClosedLoop)
        {
            const Vec2 arm0 = norm2D(plan.samples[0].dir);
            const Vec2 arm1 = norm2D(plan.samples[n - 1].dir * -1.f);
            float zClose = 0.5f * (deckZ[0] + deckZ[n - 1]);
            if (!p.terraformGround && plan.samples[0].kind == SPAN_GROUND)
            {
                zClose = std::max(zClose, std::max(terrainCeilingAroundS(0.f, 4.f), terrainCeilingAroundS(plan.totalLengthM, 4.f)));
            }
            const float flatHalf = p.widthM * 0.5f + 2.5f;
            flatZones.push_back({ 0.f, flatHalf, 12.0f, zClose });
            flatZones.push_back({ plan.totalLengthM, flatHalf, 12.0f, zClose - 0.002f });

            if (std::fabs(cross2(arm0, arm1)) >= 0.13f)
            {
                Junction jc;
                jc.kind = JUNCTION_CORNER;
                jc.pos = { plan.samples[0].pos.x, plan.samples[0].pos.y, zClose };
                jc.edgePos = jc.pos;
                jc.newDir = arm0;
                jc.crossDir = arm1;
                jc.newWidthM = p.widthM;
                jc.crossWidthM = p.widthM;
                jc.sAlongNew = 0.f;
                jc.sAlongSelfB = plan.totalLengthM;
                jc.plateauHalfM = flatHalf;
                jc.atStart = true;
                jc.fromSelf = true;
                jc.hasBridge = (plan.samples[0].kind == SPAN_BRIDGE || plan.samples[n - 1].kind == SPAN_BRIDGE);
                addJunctionSorted(jc);
            }
        }

        const float minSelfLoopS = std::max(14.0f, p.widthM * 2.5f);

        if (teeStart.active)
        {
            if (teeStart.fromSelf)
            {
                float bestD = 1e9f, targetZ = deckZ[0];
                size_t bestK = 0;
                bool foundSelf = false;
                for (size_t k = 0; k < n; ++k)
                {
                    if (plan.samples[k].s < minSelfLoopS) continue;
                    const float d = std::hypot(plan.samples[k].pos.x - teeStart.centerPos.x,
                                               plan.samples[k].pos.y - teeStart.centerPos.y);
                    if (d < bestD) { bestD = d; targetZ = deckZ[k]; bestK = k; foundSelf = true; }
                }
                if (foundSelf)
                {
                    teeStart.centerPos.z = targetZ;
                    teeStart.edgePos.z = targetZ;
                    teeStart.selfS = plan.samples[bestK].s;
                    teeStart.crossDir = plan.samples[bestK].dir;
                    teeStart.crossSlope = 0.f;
                    if (plan.samples[bestK].kind == SPAN_BRIDGE) teeStart.hasBridge = true;
                }
            }
            const float sinAng = std::max(0.28f, std::fabs(cross2(plan.samples[0].dir, teeStart.crossDir)));
            const float cosAng = std::sqrt(std::max(0.f, 1.f - sinAng * sinAng));
            const float sideAllow = p.sidewalks ? 1.30f : 0.75f;
            const float flatHalf = teeStart.isCorner
                                     ? (std::max(p.widthM, teeStart.crossWidthM) * 0.5f + sideAllow + 2.2f)
                                     : (((std::max(p.widthM, teeStart.crossWidthM) * 0.5f + sideAllow) * (1.f + cosAng)) / sinAng + 1.8f);
            const float dzStart = std::fabs(deckZ[0] - teeStart.centerPos.z);
            float dzThru = 0.f;
            if (teeStart.fromSelf && teeStart.selfS >= 0.f)
            {
                for (size_t k = 0; k < n; ++k)
                {
                    if (std::fabs(plan.samples[k].s - teeStart.selfS) <= flatHalf)
                        dzThru = std::max(dzThru, std::fabs(deckZ[k] - teeStart.centerPos.z));
                }
            }
            const float rampLen = std::max(16.0f, std::max(dzStart, dzThru) / std::max(0.06f, p.maxGrade * 0.85f));
            flatZones.push_back({ 0.f, flatHalf, rampLen, teeStart.centerPos.z - 0.002f });
            if (teeStart.fromSelf && teeStart.selfS >= 0.f)
            {
                flatZones.push_back({ teeStart.selfS, flatHalf, rampLen, teeStart.centerPos.z });
            }

            if (!teeStart.collinearJoin)
            {
                Junction j;
                j.kind = teeStart.isCorner ? JUNCTION_CORNER : JUNCTION_TEE;
                j.pos = teeStart.centerPos;
                j.edgePos = teeStart.edgePos;
                j.newDir = plan.samples[0].dir;
                j.crossDir = teeStart.crossDir;
                j.newWidthM = p.widthM;
                j.crossWidthM = teeStart.crossWidthM;
                j.sAlongNew = 0.f;
                j.sAlongSelfB = teeStart.selfS;
                j.plateauHalfM = flatHalf;
                j.crossSlope = teeStart.crossSlope;
                j.atStart = true;
                j.fromSelf = teeStart.fromSelf;
                j.hasBridge = teeStart.hasBridge || (plan.samples[0].kind == SPAN_BRIDGE);
                addJunctionSorted(j);
            }
        }

        if (teeEnd.active)
        {
            if (teeEnd.fromSelf)
            {
                float bestD = 1e9f, targetZ = deckZ[n - 1];
                size_t bestK = n - 1;
                bool foundSelf = false;
                for (size_t k = 0; k < n; ++k)
                {
                    if ((plan.totalLengthM - plan.samples[k].s) < minSelfLoopS) continue;
                    const float d = std::hypot(plan.samples[k].pos.x - teeEnd.centerPos.x,
                                               plan.samples[k].pos.y - teeEnd.centerPos.y);
                    if (d < bestD) { bestD = d; targetZ = deckZ[k]; bestK = k; foundSelf = true; }
                }
                if (foundSelf)
                {
                    teeEnd.centerPos.z = targetZ;
                    teeEnd.edgePos.z = targetZ;
                    teeEnd.selfS = plan.samples[bestK].s;
                    teeEnd.crossDir = plan.samples[bestK].dir;
                    teeEnd.crossSlope = 0.f;
                    if (plan.samples[bestK].kind == SPAN_BRIDGE) teeEnd.hasBridge = true;
                }
            }
            const float sinAng = std::max(0.28f, std::fabs(cross2(plan.samples[n - 1].dir, teeEnd.crossDir)));
            const float cosAng = std::sqrt(std::max(0.f, 1.f - sinAng * sinAng));
            const float sideAllow = p.sidewalks ? 1.30f : 0.75f;
            const float flatHalf = teeEnd.isCorner
                                   ? (std::max(p.widthM, teeEnd.crossWidthM) * 0.5f + sideAllow + 2.2f)
                                   : (((std::max(p.widthM, teeEnd.crossWidthM) * 0.5f + sideAllow) * (1.f + cosAng)) / sinAng + 1.8f);
            const float dzEnd = std::fabs(deckZ[n - 1] - teeEnd.centerPos.z);
            float dzThru = 0.f;
            if (teeEnd.fromSelf && teeEnd.selfS >= 0.f)
            {
                for (size_t k = 0; k < n; ++k)
                {
                    if (std::fabs(plan.samples[k].s - teeEnd.selfS) <= flatHalf)
                        dzThru = std::max(dzThru, std::fabs(deckZ[k] - teeEnd.centerPos.z));
                }
            }
            const float rampLen = std::max(16.0f, std::max(dzEnd, dzThru) / std::max(0.06f, p.maxGrade * 0.85f));
            flatZones.push_back({ plan.totalLengthM, flatHalf, rampLen, teeEnd.centerPos.z - 0.002f });
            if (teeEnd.fromSelf && teeEnd.selfS >= 0.f)
            {
                flatZones.push_back({ teeEnd.selfS, flatHalf, rampLen, teeEnd.centerPos.z });
            }

            if (!teeEnd.collinearJoin)
            {
                Junction j;
                j.kind = teeEnd.isCorner ? JUNCTION_CORNER : JUNCTION_TEE;
                j.pos = teeEnd.centerPos;
                j.edgePos = teeEnd.edgePos;
                j.newDir = plan.samples[n - 1].dir;
                j.crossDir = teeEnd.crossDir;
                j.newWidthM = p.widthM;
                j.crossWidthM = teeEnd.crossWidthM;
                j.sAlongNew = plan.totalLengthM;
                j.sAlongSelfB = teeEnd.selfS;
                j.plateauHalfM = flatHalf;
                j.crossSlope = teeEnd.crossSlope;
                j.atEnd = true;
                j.fromSelf = teeEnd.fromSelf;
                j.hasBridge = teeEnd.hasBridge || (plan.samples[n - 1].kind == SPAN_BRIDGE);
                addJunctionSorted(j);
            }
        }

        // Detect 4-way crossroads against existing roads (same-elevation intersections only)
        for (size_t k = 0; k + 1 < n; ++k)
        {
            const Vec2 P0(plan.samples[k].pos.x, plan.samples[k].pos.y);
            const Vec2 P1(plan.samples[k + 1].pos.x, plan.samples[k + 1].pos.y);
            const Vec2 newD = norm2D(P1 - P0);

            for (const ExistingRoadSeg& e : existingRoads)
            {
                float u = 0.f, t = 0.f;
                const Vec2 A2(e.a.x, e.a.y), B2(e.b.x, e.b.y);
                if (!intersectSegs2D(P0, P1, A2, B2, u, t)) continue;
                const Vec2 eD = norm2D(B2 - A2);
                const float sinAng = std::fabs(cross2(newD, eD));
                if (sinAng < 0.22f) continue;

                const float sCross = plan.samples[k].s + u * (plan.samples[k + 1].s - plan.samples[k].s);
                if (teeStart.active && sCross < 4.5f) continue;
                if (teeEnd.active && (plan.totalLengthM - sCross) < 4.5f) continue;

                const float zNew = deckZ[k] + u * (deckZ[k + 1] - deckZ[k]);
                const float zEx = e.a.z + t * (e.b.z - e.a.z);
                // Grade-separated overpasses/underpasses (> 2.8 m apart) stay independent, not flat crossroads
                if (std::fabs(zNew - zEx) > 2.8f) continue;

                const float cosAng = std::sqrt(std::max(0.f, 1.f - sinAng * sinAng));
                const float flatHalf = (e.widthM * 0.5f + p.widthM * 0.5f * cosAng + (p.sidewalks ? 1.50f : 0.85f)) / std::max(0.28f, sinAng) + 1.55f;
                const float rampLen = std::max(14.0f, std::fabs(zNew - zEx) / std::max(0.06f, p.maxGrade * 0.85f));
                const float eHoriz = std::max(0.1f, (B2 - A2).len());

                const Vec2 cXY = P0 + (P1 - P0) * u;
                Junction j;
                j.kind = JUNCTION_CROSS;
                j.pos = { cXY.x, cXY.y, zEx };
                j.edgePos = j.pos;
                j.newDir = newD;
                j.crossDir = eD;
                j.newWidthM = p.widthM;
                j.crossWidthM = e.widthM;
                j.sAlongNew = sCross;
                j.plateauHalfM = flatHalf;
                j.crossSlope = (e.b.z - e.a.z) / eHoriz;
                j.hasBridge = (e.kind == SPAN_BRIDGE || plan.samples[k].kind == SPAN_BRIDGE);
                const size_t beforeCount = plan.junctions.size();
                addJunctionSorted(j);
                if (plan.junctions.size() > beforeCount)
                {
                    flatZones.push_back({ sCross, flatHalf, rampLen, zEx - 0.002f });
                }
            }
        }

        // Detect self-crossings along non-adjacent loops of the same road
        for (size_t i = 0; i + 1 < n; ++i)
        {
            const Vec2 A0(plan.samples[i].pos.x, plan.samples[i].pos.y);
            const Vec2 A1(plan.samples[i + 1].pos.x, plan.samples[i + 1].pos.y);
            const Vec2 dirA = norm2D(A1 - A0);
            for (size_t j = i + 4; j + 1 < n; ++j)
            {
                if (plan.samples[j].s - plan.samples[i].s < minSelfLoopS) continue;
                const Vec2 B0(plan.samples[j].pos.x, plan.samples[j].pos.y);
                const Vec2 B1(plan.samples[j + 1].pos.x, plan.samples[j + 1].pos.y);
                float u = 0.f, t = 0.f;
                if (!intersectSegs2D(A0, A1, B0, B1, u, t)) continue;
                const Vec2 dirB = norm2D(B1 - B0);
                const float sinAng = std::fabs(cross2(dirA, dirB));
                if (sinAng < 0.22f) continue;

                const float zA = deckZ[i] + u * (deckZ[i + 1] - deckZ[i]);
                const float zB = deckZ[j] + t * (deckZ[j + 1] - deckZ[j]);
                if (std::fabs(zA - zB) > 2.4f) continue;

                const float cosAng = std::sqrt(std::max(0.f, 1.f - sinAng * sinAng));
                const float flatHalf = (p.widthM * 0.5f * (1.f + cosAng) + (p.sidewalks ? 1.50f : 0.85f)) / std::max(0.28f, sinAng) + 1.55f;
                const float sA = plan.samples[i].s + u * (plan.samples[i + 1].s - plan.samples[i].s);
                const float sB = plan.samples[j].s + t * (plan.samples[j + 1].s - plan.samples[j].s);
                if ((selfClosedLoop || teeStart.active) && sA < 4.5f) continue;
                if ((selfClosedLoop || teeEnd.active) && (plan.totalLengthM - sB) < 4.5f) continue;

                float zMid = 0.5f * (zA + zB);
                if (!p.terraformGround && plan.samples[i].kind == SPAN_GROUND && plan.samples[j].kind == SPAN_GROUND)
                {
                    zMid = std::max(zMid, std::max(terrainCeilingAroundS(sA, flatHalf), terrainCeilingAroundS(sB, flatHalf)));
                }
                const float rampLen = std::max(14.0f, std::fabs(zA - zB) / std::max(0.06f, p.maxGrade * 0.85f));

                const Vec2 cXY = A0 + (A1 - A0) * u;
                Junction junc;
                junc.kind = JUNCTION_CROSS;
                junc.pos = { cXY.x, cXY.y, zMid };
                junc.edgePos = junc.pos;
                junc.newDir = dirA;
                junc.crossDir = dirB;
                junc.newWidthM = p.widthM;
                junc.crossWidthM = p.widthM;
                junc.sAlongNew = sA;
                junc.sAlongSelfB = sB;
                junc.plateauHalfM = flatHalf;
                junc.fromSelf = true;
                junc.hasBridge = (plan.samples[i].kind == SPAN_BRIDGE || plan.samples[j].kind == SPAN_BRIDGE);
                const size_t beforeCount = plan.junctions.size();
                addJunctionSorted(junc);
                if (plan.junctions.size() > beforeCount)
                {
                    flatZones.push_back({ sA, flatHalf, rampLen, zMid });
                    flatZones.push_back({ sB, flatHalf, rampLen, zMid - 0.002f });
                }
            }
        }

        // Daylight any shallow hillside junctions inside MODE_AUTO tunnels and prune sub-minimum fragments
        if (p.mode == MODE_AUTO && !plan.junctions.empty())
        {
            bool anyDaylighted = false;
            for (const Junction& j : plan.junctions)
            {
                const float jZone = std::max(8.0f, j.plateauHalfM + 6.0f);
                bool touchesTunnel = false;
                float maxCover = 0.f;
                for (size_t k = 0; k < n; ++k)
                {
                    if (plan.samples[k].kind != SPAN_TUNNEL) continue;
                    const float dXY = std::hypot(plan.samples[k].pos.x - j.pos.x, plan.samples[k].pos.y - j.pos.y);
                    if (dXY <= jZone && std::fabs(deckZ[k] - j.pos.z) <= 4.5f)
                    {
                        touchesTunnel = true;
                        maxCover = std::max(maxCover, gzMinCorridor[k] - deckZ[k]);
                    }
                }
                if (touchesTunnel && (!p.terraformGround || maxCover < vaultTopH + 5.5f))
                {
                    for (size_t k = 0; k < n; ++k)
                    {
                        if (plan.samples[k].kind != SPAN_TUNNEL) continue;
                        const float dXY = std::hypot(plan.samples[k].pos.x - j.pos.x, plan.samples[k].pos.y - j.pos.y);
                        if (dXY <= jZone && std::fabs(deckZ[k] - j.pos.z) <= 4.5f)
                        {
                            plan.samples[k].kind = SPAN_GROUND;
                            anyDaylighted = true;
                        }
                    }
                }
            }
            if (anyDaylighted)
            {
                size_t k = 0;
                while (k < n)
                {
                    if (plan.samples[k].kind != SPAN_TUNNEL) { ++k; continue; }
                    size_t endK = k;
                    while (endK + 1 < n && plan.samples[endK + 1].kind == SPAN_TUNNEL) ++endK;
                    const float len = plan.samples[endK].s - plan.samples[k].s;
                    bool buriedOk = (len >= 14.0f);
                    for (size_t m = k; m <= endK && buriedOk; ++m)
                    {
                        if (gzMinCorridor[m] - deckZ[m] < minPortalBurialM) buriedOk = false;
                    }
                    if (!buriedOk)
                    {
                        for (size_t m = k; m <= endK; ++m) plan.samples[m].kind = SPAN_GROUND;
                    }
                    k = endK + 1;
                }
            }
        }

        // Apply all flat junction plateaus + C1 smoothstep approach ramps to deckZ simultaneously
        std::vector<bool> inPlateau(n, false);
        if (!flatZones.empty())
        {
            const std::vector<float> baseDeckZ = deckZ;
            for (size_t k = 0; k < n; ++k)
            {
                const float sK = plan.samples[k].s;
                float platSum = 0.f;
                int platCount = 0;
                float rampWMax = 0.f;
                float rampWSum = 0.f;
                float rampZSum = 0.f;

                for (const FlatZone& z : flatZones)
                {
                    const float d = std::fabs(sK - z.sCenter);
                    if (d <= z.flatHalf)
                    {
                        platSum += z.targetZ;
                        ++platCount;
                    }
                    else if (d < z.flatHalf + z.rampLen)
                    {
                        float t = 1.f - clampf((d - z.flatHalf) / z.rampLen, 0.f, 1.f);
                        float w = t * t * (3.f - 2.f * t);
                        rampWMax = std::max(rampWMax, w);
                        rampWSum += w;
                        rampZSum += w * z.targetZ;
                    }
                }

                if (platCount > 0)
                {
                    deckZ[k] = platSum / (float)platCount;
                    inPlateau[k] = true;
                }
                else if (rampWSum > 1e-5f)
                {
                    const float target = rampZSum / rampWSum;
                    deckZ[k] = baseDeckZ[k] + (target - baseDeckZ[k]) * rampWMax;
                }
            }

            // Re-sync junction stored pos.z with final resolved plateau height
            for (Junction& j : plan.junctions)
            {
                const float refS = (j.fromSelf && j.sAlongSelfB >= 0.f) ? j.sAlongSelfB : j.sAlongNew;
                size_t bestK = 0;
                float bestD = 1e9f;
                for (size_t k = 0; k < n; ++k)
                {
                    const float d = std::fabs(plan.samples[k].s - refS);
                    if (d < bestD) { bestD = d; bestK = k; }
                }
                float zSync = deckZ[bestK];
                if (!(j.fromSelf && j.sAlongSelfB >= 0.f) && (j.kind == JUNCTION_TEE || j.kind == JUNCTION_CORNER))
                {
                    zSync += 0.002f;
                }
                j.pos.z = zSync;
                j.edgePos.z = zSync;
            }
        }

        // Convert high (> 1.8 m above terrain) approach samples connected to bridge junctions into bridge ramps
        if (p.mode == MODE_AUTO)
        {
            bool changedBridge = true;
            while (changedBridge)
            {
                changedBridge = false;
                for (size_t k = 0; k < n; ++k)
                {
                    if (plan.samples[k].kind != SPAN_GROUND) continue;
                    if (deckZ[k] - plan.samples[k].groundZ < 1.80f) continue;
                    bool touchesBridge = (k > 0 && plan.samples[k - 1].kind == SPAN_BRIDGE)
                                      || (k + 1 < n && plan.samples[k + 1].kind == SPAN_BRIDGE);
                    if (!touchesBridge)
                    {
                        for (const Junction& j : plan.junctions)
                        {
                            if (!j.hasBridge) continue;
                            if (std::hypot(plan.samples[k].pos.x - j.pos.x, plan.samples[k].pos.y - j.pos.y) <= j.plateauHalfM + 10.0f)
                            {
                                touchesBridge = true;
                                break;
                            }
                        }
                    }
                    if (touchesBridge)
                    {
                        plan.samples[k].kind = SPAN_BRIDGE;
                        changedBridge = true;
                    }
                }
            }
        }

        if (!p.terraformGround)
        {
            for (size_t k = 0; k < n; ++k)
            {
                if (plan.samples[k].kind == SPAN_GROUND && !inPlateau[k])
                {
                    deckZ[k] = std::max(deckZ[k], std::max(gzMaxDeck[k] + 0.06f, plan.samples[k].waterZ + 0.25f));
                }
            }
        }

        for (size_t i = 0; i < n; ++i)
        {
            plan.samples[i].pos.z = deckZ[i];
        }

        // Coalesce collinear runs of identical SpanKind into buildable prim segments,
        // keeping flat junction plateaus in pure horizontal (pitchRad == 0) segments.
        size_t startIdx = 0;
        while (startIdx + 1 < n)
        {
            const ESpanKind kind = plan.samples[startIdx].kind;
            const bool startPlat = inPlateau[startIdx];
            const float maxSegLen = (kind == SPAN_GROUND) ? 6.0f : 7.5f;
            size_t endIdx = startIdx + 1;
            while (endIdx + 1 < n && plan.samples[endIdx].kind == kind)
            {
                // Keep plateau interiors isolated from non-plateau ramp samples
                if (inPlateau[endIdx] != startPlat) break;
                size_t cand = endIdx + 1;
                if (plan.samples[cand].kind != kind) break;
                if (inPlateau[cand] != startPlat) break;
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
                    const float maxZErr = startPlat ? 0.004f : 0.08f;
                    if (latErr > 0.14f || zErr > maxZErr)
                    {
                        fits = false;
                        break;
                    }
                }
                if (!fits) break;
                endIdx = cand;
            }

            ESpanKind segKind = kind;
            if (endIdx == startIdx + 1 && plan.samples[endIdx].kind != kind)
            {
                if (kind == SPAN_TUNNEL || plan.samples[endIdx].kind == SPAN_TUNNEL)
                {
                    segKind = SPAN_TUNNEL;
                }
            }

            Segment seg;
            seg.a = plan.samples[startIdx].pos;
            seg.b = plan.samples[endIdx].pos;
            seg.kind = segKind;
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
            seg.maxDeckGroundZ = seg.midGroundZ;
            for (size_t m = startIdx; m <= endIdx; ++m)
            {
                seg.maxDeckGroundZ = std::max(seg.maxDeckGroundZ, gzMaxDeck[m]);
            }
            if (queryHeight)
            {
                const Vec2 midDir(std::cos(seg.yawRad), std::sin(seg.yawRad));
                const Vec2 midRight(midDir.y, -midDir.x);
                const float maxXY = std::max(1.f, p.regionSizeM - 0.5f);
                for (float fOff : { -deckHalfCheck, -0.5f * deckHalfCheck, 0.f, 0.5f * deckHalfCheck, deckHalfCheck })
                {
                    float gzM = seg.midGroundZ, wzM = 20.f;
                    queryHeight(clampf(midPt.x + midRight.x * fOff, 0.5f, maxXY),
                                clampf(midPt.y + midRight.y * fOff, 0.5f, maxXY),
                                gzM, wzM);
                    seg.maxDeckGroundZ = std::max(seg.maxDeckGroundZ, gzM);
                }
            }
            seg.needsCliffCut = (segKind != SPAN_TUNNEL) && (seg.maxDeckGroundZ > std::min(seg.a.z, seg.b.z) - 0.14f);

            plan.segments.push_back(seg);
            if (segKind == SPAN_BRIDGE) plan.bridgeLengthM += seg.lengthM;
            else if (segKind == SPAN_TUNNEL) plan.tunnelLengthM += seg.lengthM;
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

        auto computePortalExt = [&](const Vec2& anchor, const Vec2& outDir, float anchorZ) -> float
        {
            float ext = 2.10f;
            if (!p.terraformGround && queryHeight)
            {
                const Vec2 rXY(outDir.y, -outDir.x);
                const float maxXY = std::max(1.f, p.regionSizeM - 0.5f);
                for (float dOut = 1.5f; dOut <= 7.5f; dOut += 0.5f)
                {
                    const Vec2 cOut = anchor + outDir * dOut;
                    float maxG = -1e9f;
                    for (float fOff : { -deckHalfCheck, 0.f, deckHalfCheck })
                    {
                        float gz = anchorZ - 2.f, wz = 20.f;
                        queryHeight(clampf(cOut.x + rXY.x * fOff, 0.5f, maxXY),
                                    clampf(cOut.y + rXY.y * fOff, 0.5f, maxXY),
                                    gz, wz);
                        maxG = std::max(maxG, gz);
                    }
                    if (maxG > anchorZ - 0.15f)
                    {
                        ext = std::max(ext, std::min(8.0f, dOut + 0.85f));
                    }
                }
            }
            return ext;
        };

        float lightAccum = p.lightSpacingM * 0.45f;
        float pierAccum = p.pierSpacingM * 0.5f;
        for (size_t i = 0; i < plan.segments.size(); ++i)
        {
            Segment& s = plan.segments[i];
            auto jointPadFor = [&](const Segment& prevSeg, const Segment& nextSeg, float dYaw) -> float
            {
                if (prevSeg.kind == SPAN_TUNNEL && nextSeg.kind == SPAN_TUNNEL)
                {
                    const float outerHalf = (p.widthM + 2.35f) * 0.5f;
                    return clampf(0.08f + outerHalf * std::tan(std::min(1.25f, dYaw * 0.5f)), 0.08f, outerHalf * 0.55f);
                }
                if (prevSeg.kind == SPAN_TUNNEL || nextSeg.kind == SPAN_TUNNEL)
                {
                    const float openHalf = p.widthM * 0.5f + (p.sidewalks ? 1.15f : 0.25f);
                    return clampf(0.10f + openHalf * std::tan(std::min(1.25f, dYaw * 0.5f)), 0.10f, openHalf * 0.50f);
                }
                return clampf(0.06f + p.widthM * 0.5f * std::tan(std::min(1.25f, dYaw * 0.5f)), 0.06f, p.widthM * 0.45f);
            };
            if (i > 0)
            {
                const Segment& prevS = plan.segments[i - 1];
                const float dYaw = std::fabs(wrapAngle(s.yawRad - prevS.yawRad));
                if (dYaw >= 0.13f && s.kind != SPAN_TUNNEL && prevS.kind != SPAN_TUNNEL)
                {
                    s.padStartM = 0.0f;
                }
                else if (s.kind == SPAN_TUNNEL && prevS.kind != SPAN_TUNNEL)
                {
                    s.padStartM = 0.06f;
                }
                else
                {
                    s.padStartM = jointPadFor(prevS, s, dYaw);
                }
            }
            else if (teeStart.active)
            {
                if (teeStart.isCorner)
                {
                    s.padStartM = 0.0f;
                }
                else
                {
                    const float sinAng = std::max(0.28f, std::fabs(cross2(Vec2(std::cos(s.yawRad), std::sin(s.yawRad)), teeStart.crossDir)));
                    const float cosAng = std::sqrt(std::max(0.f, 1.f - sinAng * sinAng));
                    const float hCross = teeStart.crossWidthM * 0.5f;
                    const float hNew = p.widthM * 0.5f;
                    s.padStartM = clampf(std::min(hCross * 0.85f / sinAng, (1.65f * hCross - hNew * cosAng) / sinAng), 0.05f, hCross * 1.15f);
                }
            }
            else
            {
                s.padStartM = 0.05f;
            }

            if (i + 1 < plan.segments.size())
            {
                const Segment& nextS = plan.segments[i + 1];
                const float dYaw = std::fabs(wrapAngle(nextS.yawRad - s.yawRad));
                if (dYaw >= 0.13f && s.kind != SPAN_TUNNEL && nextS.kind != SPAN_TUNNEL)
                {
                    s.padEndM = 0.0f;
                }
                else if (s.kind == SPAN_TUNNEL && nextS.kind != SPAN_TUNNEL)
                {
                    s.padEndM = 0.06f;
                }
                else
                {
                    s.padEndM = jointPadFor(s, nextS, dYaw);
                }
            }
            else if (teeEnd.active)
            {
                if (teeEnd.isCorner)
                {
                    s.padEndM = 0.0f;
                }
                else
                {
                    const float sinAng = std::max(0.28f, std::fabs(cross2(Vec2(std::cos(s.yawRad), std::sin(s.yawRad)), teeEnd.crossDir)));
                    const float cosAng = std::sqrt(std::max(0.f, 1.f - sinAng * sinAng));
                    const float hCross = teeEnd.crossWidthM * 0.5f;
                    const float hNew = p.widthM * 0.5f;
                    s.padEndM = clampf(std::min(hCross * 0.85f / sinAng, (1.65f * hCross - hNew * cosAng) / sinAng), 0.05f, hCross * 1.15f);
                }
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
                const Vec2 outDir(-std::cos(s.yawRad), -std::sin(s.yawRad));
                s.portalExtStartM = computePortalExt({ s.a.x, s.a.y }, outDir, s.a.z);
                if (i > 0 && plan.segments[i - 1].kind != SPAN_TUNNEL && plan.segments[i - 1].lengthM <= 12.0f)
                {
                    Segment& prevS = plan.segments[i - 1];
                    if (prevS.maxDeckGroundZ > std::min(prevS.a.z, prevS.b.z) - 0.18f)
                        prevS.needsCliffCut = true;
                }
            }
            if (s.kind == SPAN_TUNNEL && (i + 1 == plan.segments.size() || plan.segments[i + 1].kind != SPAN_TUNNEL))
            {
                s.tunnelEndPortal = true;
                const Vec2 outDir(std::cos(s.yawRad), std::sin(s.yawRad));
                s.portalExtEndM = computePortalExt({ s.b.x, s.b.y }, outDir, s.b.z);
            }
            if (s.kind != SPAN_TUNNEL && i > 0 && plan.segments[i - 1].tunnelEndPortal && s.lengthM <= 12.0f)
            {
                if (s.maxDeckGroundZ > std::min(s.a.z, s.b.z) - 0.18f)
                    s.needsCliffCut = true;
            }

            lightAccum += s.lengthM;
            if (p.streetLights && lightAccum >= p.lightSpacingM)
            {
                bool lightClear = true;
                if (s.kind != SPAN_TUNNEL)
                {
                    const Vec2 midXY(0.5f * (s.a.x + s.b.x), 0.5f * (s.a.y + s.b.y));
                    const Vec2 rightXY(std::sin(s.yawRad), -std::cos(s.yawRad));
                    const float postOff = p.widthM * 0.5f + (p.sidewalks ? 0.9f : 0.45f);
                    const float prefSide = (i % 2 == 0) ? 1.f : -1.f;
                    const Vec2 baseA = midXY + rightXY * (prefSide * postOff);
                    const Vec2 baseB = midXY - rightXY * (prefSide * postOff);
                    const bool clearA = !isPointInJunctionCorridor(baseA, plan.junctions, 1.4f);
                    const bool clearB = !isPointInJunctionCorridor(baseB, plan.junctions, 1.4f);
                    lightClear = clearA || clearB;
                }
                if (lightClear)
                {
                    s.needsLight = true;
                    lightAccum = 0.f;
                }
            }

            if (s.kind == SPAN_BRIDGE)
            {
                pierAccum += s.lengthM;
                const bool bridgeEndsHere = (i + 1 == plan.segments.size() || plan.segments[i + 1].kind != SPAN_BRIDGE);
                if (pierAccum >= p.pierSpacingM && !bridgeEndsHere)
                {
                    float endGz = s.midGroundZ, endWz = 20.f;
                    if (queryHeight) queryHeight(s.b.x, s.b.y, endGz, endWz);
                    const float clearH = s.b.z - endGz;
                    const bool isFloatingPod = (p.style == STYLE_SPACE_ROAD && clearH > 56.0f);
                    const float roadCheckZ = isFloatingPod ? 5.0f : 32.0f;
                    const Vec2 pierXY(s.b.x, s.b.y);
                    const bool blockedByRoad = isPointInJunctionCorridor(pierXY, plan.junctions, 2.0f)
                                            || isPointOnExistingRoad(pierXY, s.b.z, existingRoads, 2.0f, roadCheckZ);
                    if (!blockedByRoad)
                    {
                        if (isFloatingPod)
                        {
                            s.needsPierEnd = true;
                            s.floatingPod = true;
                            s.pierBottomZ = s.b.z - 4.2f;
                            pierAccum = 0.f;
                        }
                        else if (clearH > ((p.style == STYLE_SPACE_ROAD) ? 1.2f : 0.9f))
                        {
                            s.needsPierEnd = true;
                            s.floatingPod = false;
                            s.pierBottomZ = (p.style == STYLE_SPACE_ROAD)
                                                ? (endGz - 0.5f)
                                                : std::min(endGz - 1.0f, endWz - 2.0f);
                            pierAccum = 0.f;
                        }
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
            if (p.style == STYLE_SPACE_ROAD)
            {
                prims += 3; // left & right luminous round edges + luminous centre guide
                if (s.kind == SPAN_BRIDGE && s.needsPierEnd) prims += 6;
            }
            else
            {
                if (p.style == STYLE_FARM_TRACK && s.kind == SPAN_GROUND) prims += 3; // central grass crown + twin verges over stony rut bed
                if (s.kind == SPAN_BRIDGE) prims += 2 + (s.needsPierEnd ? 1 : 0);
            }
            if (s.kind == SPAN_TUNNEL) prims += 3 + (s.tunnelStartPortal ? 17 : 0) + (s.tunnelEndPortal ? 17 : 0);
            if (s.needsLight) prims += (s.kind == SPAN_TUNNEL ? 1 : 2);
            plan.estimatedPrims += prims;
        }

        plan.estimatedPrims += (plan.teeJunctionCount + plan.crossJunctionCount) * (p.style == STYLE_SPACE_ROAD ? 4 : 2);
        plan.valid = !plan.segments.empty();
        return plan;
    }
}

#endif // WOLF_ROADS_MATH_H
