/**
 * @file wolfterraformmath.h
 * @brief WolfViewer: thin LGPL-2.1 adapter bridging Smart Terraforming math to optional WolfCore.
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

#ifndef WOLF_TERRAFORM_MATH_H
#define WOLF_TERRAFORM_MATH_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "vk/wolfcore_api.h"

#ifdef WOLFCORE_STANDALONE_TEST
#include <dlfcn.h>
#else
#include "vk/wolfcoreloader.h"
#endif

namespace WolfTerraformMath
{
    inline const WolfCoreTerraformApi* api()
    {
#ifdef WOLFCORE_STANDALONE_TEST
        static const WolfCoreTerraformApi* sApi = []() -> const WolfCoreTerraformApi* {
            const char* p = std::getenv("WOLFCORE_TEST_LIB");
            if (!p || !*p) return nullptr;
            void* h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
            if (!h) return nullptr;
            auto entry = reinterpret_cast<PFN_wolfcore_get_api>(dlsym(h, "wolfcore_get_api"));
            if (!entry) return nullptr;
            const WolfCoreApi* wc = entry(WOLFCORE_ABI_VERSION);
            if (!wc || wc->struct_size < offsetof(WolfCoreApi, terraform_api) + sizeof(wc->terraform_api) || !wc->terraform_api)
                return nullptr;
            const WolfCoreTerraformApi* tf = wc->terraform_api();
            if (!tf || tf->abi_version != WOLFCORE_TERRAFORM_ABI_VERSION || tf->struct_size < sizeof(WolfCoreTerraformApi))
                return nullptr;
            return tf;
        }();
        return sApi;
#else
        return WolfCoreLoader::terraformApi();
#endif
    }

    inline bool available() { return api() != nullptr; }

    inline float nan() { return std::numeric_limits<float>::quiet_NaN(); }
    inline bool has(float v) { return !std::isnan(v); }
    inline float maxLL(float a, float b) { return a > b ? a : b; }
    inline float minLL(float a, float b) { return a < b ? a : b; }

    constexpr float MIN_TERRAIN_M = -100.f;
    constexpr float MAX_TERRAIN_M = 4000.f;
    constexpr int MAX_GRID_SIDE = 512 + 2 * 64;

    struct Grid
    {
        int x0 = 0, y0 = 0, w = 0, h = 0;
        std::vector<float> v;

        Grid() = default;
        Grid(int ax0, int ay0, int aw, int ah, float fill = nan())
            : x0(ax0), y0(ay0), w(std::max(0, aw)), h(std::max(0, ah)),
              v(static_cast<size_t>(std::max(0, aw)) * static_cast<size_t>(std::max(0, ah)), fill) {}
        bool inside(int x, int y) const { return x >= x0 && y >= y0 && x < x0 + w && y < y0 + h; }
        float at(int x, int y) const { return inside(x, y) ? v[static_cast<size_t>(y - y0) * static_cast<size_t>(w) + static_cast<size_t>(x - x0)] : nan(); }
        float& ref(int x, int y) { return v[static_cast<size_t>(y - y0) * static_cast<size_t>(w) + static_cast<size_t>(x - x0)]; }
        size_t cells() const { return v.size(); }
        size_t defined() const { size_t n = 0; for (float f : v) n += has(f) ? 1 : 0; return n; }
    };

    struct Point { int x, y; float z; };
    struct Run { int x0, x1, y0, y1; float z; };
    struct Flood { float west, south, east, north, height; };
    struct Box { int x0, y0, x1, y1; };
    struct Oval { float cx, cy, a, b; };
    struct RampShape { float ax, ay, az, bx, by, bz, width, shoulder; };
    struct Profile
    {
        std::vector<float> z;
        float len = 0.f;
        float at(float s) const
        {
            if (z.empty()) return nan();
            if (z.size() == 1 || len <= 0.f) return z[0];
            const float f = std::min(std::max(s / len, 0.f), 1.f) * static_cast<float>(z.size() - 1);
            const size_t i = std::min(static_cast<size_t>(f), z.size() - 2);
            const float u = f - static_cast<float>(i);
            return z[i] * (1.f - u) + z[i + 1] * u;
        }
    };

    inline WolfCoreTfGridView toView(const Grid& g)
    {
        return { g.x0, g.y0, g.w, g.h, g.v.empty() ? nullptr : g.v.data() };
    }

    inline void sinkToGrid(int32_t x0, int32_t y0, int32_t w, int32_t h, const float* data, void* user)
    {
        Grid* out = static_cast<Grid*>(user);
        out->x0 = x0;
        out->y0 = y0;
        out->w = std::max(0, w);
        out->h = std::max(0, h);
        const size_t n = static_cast<size_t>(out->w) * static_cast<size_t>(out->h);
        if (data && n > 0) out->v.assign(data, data + n);
        else out->v.clear();
    }

    inline Flood floodOf(const Run& r)
    {
        Flood out{};
        if (const auto* tf = api(); tf && tf->flood_of)
        {
            WolfCoreTfRun cr{ r.x0, r.x1, r.y0, r.y1, r.z };
            WolfCoreTfFlood cf{};
            tf->flood_of(&cr, &cf);
            out = { cf.west, cf.south, cf.east, cf.north, cf.height };
        }
        else
        {
            out = { static_cast<float>(r.x0), static_cast<float>(r.y0), static_cast<float>(r.x1) + 0.5f, static_cast<float>(r.y1) + 0.5f, r.z };
        }
        return out;
    }

    inline void applyFlood(Grid& map, const Run& r)
    {
        if (const auto* tf = api(); tf && tf->apply_flood && !map.v.empty())
        {
            WolfCoreTfGridOut g{ map.x0, map.y0, map.w, map.h, map.v.data() };
            WolfCoreTfRun cr{ r.x0, r.x1, r.y0, r.y1, r.z };
            tf->apply_flood(&g, &cr);
        }
    }

    inline std::vector<Run> caveRuns(const std::vector<Point>& list, bool exact, float band)
    {
        std::vector<Run> out;
        const auto* tf = api();
        if (!tf || !tf->cave_runs || list.empty()) return out;
        std::vector<WolfCoreTfPoint> cp(list.size());
        for (size_t i = 0; i < list.size(); ++i) cp[i] = { list[i].x, list[i].y, list[i].z };
        const uint32_t needed = tf->cave_runs(cp.data(), static_cast<uint32_t>(cp.size()), exact ? 1u : 0u, band, nullptr, 0u);
        if (needed == 0u) return out;
        std::vector<WolfCoreTfRun> cr(needed);
        const uint32_t got = tf->cave_runs(cp.data(), static_cast<uint32_t>(cp.size()), exact ? 1u : 0u, band, cr.data(), needed);
        out.resize(got);
        for (uint32_t i = 0; i < got; ++i) out[i] = { cr[i].x0, cr[i].x1, cr[i].y0, cr[i].y1, cr[i].z };
        return out;
    }

    inline std::vector<Run> planRuns(const Grid& target, const Grid& current, float band, float skip)
    {
        std::vector<Run> out;
        const auto* tf = api();
        if (!tf || !tf->plan_runs) return out;
        const auto tv = toView(target);
        const auto cv = toView(current);
        const uint32_t needed = tf->plan_runs(&tv, &cv, band, skip, nullptr, 0u);
        if (needed == 0u) return out;
        std::vector<WolfCoreTfRun> cr(needed);
        const uint32_t got = tf->plan_runs(&tv, &cv, band, skip, cr.data(), needed);
        out.resize(got);
        for (uint32_t i = 0; i < got; ++i) out[i] = { cr[i].x0, cr[i].x1, cr[i].y0, cr[i].y1, cr[i].z };
        return out;
    }

    inline float fall(float t)
    {
        const auto* tf = api();
        return (tf && tf->fall) ? tf->fall(t) : std::max(0.f, std::min(1.f, 1.f - t));
    }

    inline float sample(const Grid& g, float fx, float fy)
    {
        const auto* tf = api();
        if (!tf || !tf->sample_grid) return nan();
        const auto gv = toView(g);
        return tf->sample_grid(&gv, fx, fy);
    }

    inline Box boxOf(float ax, float ay, float bx, float by)
    {
        if (const auto* tf = api(); tf && tf->box_of)
        {
            WolfCoreTfBox cb{};
            tf->box_of(ax, ay, bx, by, &cb);
            return { cb.x0, cb.y0, cb.x1, cb.y1 };
        }
        const int x0 = static_cast<int>(std::floor(std::min(ax, bx)));
        const int y0 = static_cast<int>(std::floor(std::min(ay, by)));
        const int x1 = static_cast<int>(std::floor(std::max(ax, bx)));
        const int y1 = static_cast<int>(std::floor(std::max(ay, by)));
        return { x0, y0, x1, y1 };
    }

    inline float outside(const Box& b, int x, int y)
    {
        const auto* tf = api();
        if (!tf || !tf->outside) return 0.f;
        WolfCoreTfBox cb{ b.x0, b.y0, b.x1, b.y1 };
        return tf->outside(&cb, x, y);
    }

    inline int inward(const Box& b, int x, int y)
    {
        const auto* tf = api();
        if (!tf || !tf->inward) return 0;
        WolfCoreTfBox cb{ b.x0, b.y0, b.x1, b.y1 };
        return tf->inward(&cb, x, y);
    }

    inline Oval ovalOf(const Box& b)
    {
        if (const auto* tf = api(); tf && tf->oval_of)
        {
            WolfCoreTfBox cb{ b.x0, b.y0, b.x1, b.y1 };
            WolfCoreTfOval co{};
            tf->oval_of(&cb, &co);
            return { co.cx, co.cy, co.a, co.b };
        }
        return { 0.5f * (b.x0 + b.x1), 0.5f * (b.y0 + b.y1), std::max(0.5f, 0.5f * (b.x1 - b.x0)), std::max(0.5f, 0.5f * (b.y1 - b.y0)) };
    }

    inline float ovalRho(const Oval& o, int x, int y)
    {
        const auto* tf = api();
        if (!tf || !tf->oval_rho) return 0.f;
        WolfCoreTfOval co{ o.cx, o.cy, o.a, o.b };
        return tf->oval_rho(&co, x, y);
    }

    inline float ovalRadial(const Oval& o, int x, int y)
    {
        const auto* tf = api();
        if (!tf || !tf->oval_radial) return 0.f;
        WolfCoreTfOval co{ o.cx, o.cy, o.a, o.b };
        return tf->oval_radial(&co, x, y);
    }

    inline float ovalOutside(const Oval& o, int x, int y)
    {
        const auto* tf = api();
        if (!tf || !tf->oval_outside) return 0.f;
        WolfCoreTfOval co{ o.cx, o.cy, o.a, o.b };
        return tf->oval_outside(&co, x, y);
    }

    inline float ovalInward(const Oval& o, int x, int y)
    {
        const auto* tf = api();
        if (!tf || !tf->oval_inward) return 0.f;
        WolfCoreTfOval co{ o.cx, o.cy, o.a, o.b };
        return tf->oval_inward(&co, x, y);
    }

    inline float ovalWeight(const Oval& o, int x, int y, float soft)
    {
        const auto* tf = api();
        if (!tf || !tf->oval_weight) return 0.f;
        WolfCoreTfOval co{ o.cx, o.cy, o.a, o.b };
        return tf->oval_weight(&co, x, y, soft);
    }

    inline Grid areaGrid(const Box& b, int margin, int region_w)
    {
        const auto* tf = api();
        if (!tf || !tf->area_grid_bounds) return {};
        WolfCoreTfBox cb{ b.x0, b.y0, b.x1, b.y1 };
        int32_t ox0 = 0, oy0 = 0, ow = 0, oh = 0;
        if (!tf->area_grid_bounds(&cb, margin, region_w, &ox0, &oy0, &ow, &oh)) return {};
        return Grid(ox0, oy0, ow, oh);
    }

    inline float roundCell(const Oval& o, int x, int y, float g, float z, float soft, float edge)
    {
        const auto* tf = api();
        if (!tf || !tf->round_cell) return nan();
        WolfCoreTfOval co{ o.cx, o.cy, o.a, o.b };
        return tf->round_cell(&co, x, y, g, z, soft, edge);
    }

    inline Grid level(const Grid& ground, const Box& box, float height, float edge, int region_w, bool round = false, float soft = 1.f)
    {
        Grid out;
        const auto* tf = api();
        if (!tf || !tf->level) return out;
        const auto gv = toView(ground);
        WolfCoreTfBox cb{ box.x0, box.y0, box.x1, box.y1 };
        tf->level(&gv, &cb, height, edge, region_w, round ? 1u : 0u, soft, &sinkToGrid, &out);
        return out;
    }

    inline float grade(float ax, float ay, float az, float bx, float by, float bz)
    {
        const auto* tf = api();
        return (tf && tf->grade) ? tf->grade(ax, ay, az, bx, by, bz) : 0.f;
    }

    inline bool rampAt(const RampShape& r, float px, float py, float& z, float& d)
    {
        const auto* tf = api();
        if (!tf || !tf->ramp_at) return false;
        WolfCoreTfRamp cr{ r.ax, r.ay, r.az, r.bx, r.by, r.bz, r.width, r.shoulder };
        return tf->ramp_at(&cr, px, py, &z, &d) != 0u;
    }

    inline Grid ramp(const Grid& ground, const RampShape& r, int region_w)
    {
        Grid out;
        const auto* tf = api();
        if (!tf || !tf->ramp) return out;
        const auto gv = toView(ground);
        WolfCoreTfRamp cr{ r.ax, r.ay, r.az, r.bx, r.by, r.bz, r.width, r.shoulder };
        tf->ramp(&gv, &cr, region_w, &sinkToGrid, &out);
        return out;
    }

    inline float terraced(float g, float step, float sharpness)
    {
        const auto* tf = api();
        return (tf && tf->terraced) ? tf->terraced(g, step, sharpness) : g;
    }

    inline Grid terrace(const Grid& ground, const Box& box, float step, float sharpness, float edge, int region_w, bool round = false, float soft = 1.f)
    {
        Grid out;
        const auto* tf = api();
        if (!tf || !tf->terrace) return out;
        const auto gv = toView(ground);
        WolfCoreTfBox cb{ box.x0, box.y0, box.x1, box.y1 };
        tf->terrace(&gv, &cb, step, sharpness, edge, region_w, round ? 1u : 0u, soft, &sinkToGrid, &out);
        return out;
    }

    inline Grid smooth(const Grid& ground, const Box& box, int radius, float strength, int region_w, bool round = false, float soft = 1.f)
    {
        Grid out;
        const auto* tf = api();
        if (!tf || !tf->smooth) return out;
        const auto gv = toView(ground);
        WolfCoreTfBox cb{ box.x0, box.y0, box.x1, box.y1 };
        tf->smooth(&gv, &cb, radius, strength, region_w, round ? 1u : 0u, soft, &sinkToGrid, &out);
        return out;
    }

    inline float slopeDegrees(float grade_ratio)
    {
        const auto* tf = api();
        if (tf && tf->slope_degrees) return tf->slope_degrees(grade_ratio);
        return std::atan(std::max(0.f, grade_ratio)) * (180.f / 3.14159265f);
    }

    struct RouteLine
    {
        std::vector<float> x, y, cum;
        float len = 0.f;

        explicit RouteLine(const std::vector<float>& xy)
        {
            const auto* tf = api();
            const uint32_t pairs = static_cast<uint32_t>(xy.size() / 2);
            if (!tf || !tf->route_build || pairs == 0u) return;
            x.resize(pairs);
            y.resize(pairs);
            cum.resize(pairs);
            const uint32_t got = tf->route_build(xy.data(), pairs, x.data(), y.data(), cum.data(), pairs, &len);
            x.resize(got);
            y.resize(got);
            cum.resize(got);
        }

        bool usable() const { return x.size() >= 2 && len > 0.f; }

        void nearest(float px, float py, float& dist, float& along) const
        {
            dist = 1e30f;
            along = 0.f;
            const auto* tf = api();
            if (tf && tf->route_nearest && x.size() >= 2)
                tf->route_nearest(x.data(), y.data(), cum.data(), static_cast<uint32_t>(x.size()), px, py, &dist, &along);
        }

        void at(float s, float& px, float& py) const
        {
            px = 0.f;
            py = 0.f;
            const auto* tf = api();
            if (tf && tf->route_at && x.size() >= 2)
                tf->route_at(x.data(), y.data(), cum.data(), static_cast<uint32_t>(x.size()), len, s, &px, &py);
        }

        Box bounds(float reach) const
        {
            const auto* tf = api();
            if (!tf || !tf->route_bounds || x.empty()) return { 0, 0, 0, 0 };
            WolfCoreTfBox cb{};
            tf->route_bounds(x.data(), y.data(), static_cast<uint32_t>(x.size()), reach, &cb);
            return { cb.x0, cb.y0, cb.x1, cb.y1 };
        }
    };

    inline bool groundProfile(const Grid& ground, const RouteLine& line, Profile& out)
    {
        out.z.clear();
        out.len = line.len;
        const auto* tf = api();
        if (!tf || !tf->ground_profile || !line.usable()) return false;
        const auto gv = toView(ground);
        uint8_t ok = 0u;
        const uint32_t n = tf->ground_profile(&gv, line.x.data(), line.y.data(), line.cum.data(),
                                              static_cast<uint32_t>(line.x.size()), line.len, nullptr, 0u, &ok);
        if (n == 0u) return false;
        out.z.resize(n);
        tf->ground_profile(&gv, line.x.data(), line.y.data(), line.cum.data(),
                           static_cast<uint32_t>(line.x.size()), line.len, out.z.data(), n, &ok);
        if (!ok) { out.z.clear(); return false; }
        return true;
    }

    inline Profile smoothProfile(const Profile& in, float sigma_m)
    {
        Profile out;
        out.len = in.len;
        const auto* tf = api();
        if (!tf || !tf->smooth_profile || in.z.empty()) return in;
        out.z.resize(in.z.size());
        tf->smooth_profile(in.z.data(), static_cast<uint32_t>(in.z.size()), in.len, sigma_m, out.z.data());
        return out;
    }

    inline void limitGrade(Profile& p, float max_grade)
    {
        const auto* tf = api();
        if (tf && tf->limit_grade && !p.z.empty())
            tf->limit_grade(p.z.data(), static_cast<uint32_t>(p.z.size()), p.len, max_grade);
    }

    inline float steepest(const Profile& p)
    {
        const auto* tf = api();
        if (!tf || !tf->steepest || p.z.empty()) return 0.f;
        return tf->steepest(p.z.data(), static_cast<uint32_t>(p.z.size()), p.len);
    }

    inline Profile roadProfile(const Profile& in, float width, bool follow, float max_grade)
    {
        Profile out;
        out.len = in.len;
        const auto* tf = api();
        if (!tf || !tf->road_profile || in.z.empty()) return out;
        out.z.resize(in.z.size());
        tf->road_profile(in.z.data(), static_cast<uint32_t>(in.z.size()), in.len, width, follow ? 1u : 0u, max_grade, out.z.data());
        return out;
    }

    inline Profile riverBed(const Profile& in, float width, float depth, float sea_bed)
    {
        Profile out;
        out.len = in.len;
        const auto* tf = api();
        if (!tf || !tf->river_bed || in.z.empty()) return out;
        out.z.resize(in.z.size());
        tf->river_bed(in.z.data(), static_cast<uint32_t>(in.z.size()), in.len, width, depth, sea_bed, out.z.data());
        return out;
    }

    inline Grid road(const Grid& ground, const RouteLine& line, const Profile& prof, float width, float shoulder, int region_w)
    {
        Grid out;
        const auto* tf = api();
        if (!tf || !tf->road || !line.usable() || prof.z.empty()) return out;
        const auto gv = toView(ground);
        tf->road(&gv, line.x.data(), line.y.data(), line.cum.data(), static_cast<uint32_t>(line.x.size()), line.len,
                 prof.z.data(), static_cast<uint32_t>(prof.z.size()), width, shoulder, region_w, &sinkToGrid, &out);
        return out;
    }

    inline Grid rampRoute(const Grid& ground, const RouteLine& line, float za, float zb, float width, float shoulder, int region_w)
    {
        Grid out;
        const auto* tf = api();
        if (!tf || !tf->ramp_route || !line.usable()) return out;
        const auto gv = toView(ground);
        tf->ramp_route(&gv, line.x.data(), line.y.data(), line.cum.data(), static_cast<uint32_t>(line.x.size()), line.len,
                       za, zb, width, shoulder, region_w, &sinkToGrid, &out);
        return out;
    }

    inline float riverAcross(float bed, float depth, float half, float banks, float d, float g)
    {
        const auto* tf = api();
        return (tf && tf->river_across) ? tf->river_across(bed, depth, half, banks, d, g) : g;
    }

    inline Grid river(const Grid& ground, const RouteLine& line, const Profile& bed, float width, float depth, float banks, int region_w)
    {
        Grid out;
        const auto* tf = api();
        if (!tf || !tf->river || !line.usable() || bed.z.empty()) return out;
        const auto gv = toView(ground);
        tf->river(&gv, line.x.data(), line.y.data(), line.cum.data(), static_cast<uint32_t>(line.x.size()), line.len,
                  bed.z.data(), static_cast<uint32_t>(bed.z.size()), width, depth, banks, region_w, &sinkToGrid, &out);
        return out;
    }

    inline Grid shoreDistance(const Grid& ground, float water)
    {
        Grid out(ground.x0, ground.y0, ground.w, ground.h, nan());
        const auto* tf = api();
        if (!tf || !tf->shore_distance || ground.v.empty()) return out;
        const auto gv = toView(ground);
        tf->shore_distance(&gv, water, out.v.data());
        return out;
    }

    inline Grid beach(const Grid& ground, const Box& box, float water, float slope, float above, float below, float edge, int region_w,
                      bool round = false, float soft = 1.f)
    {
        Grid out;
        const auto* tf = api();
        if (!tf || !tf->beach) return out;
        const auto gv = toView(ground);
        WolfCoreTfBox cb{ box.x0, box.y0, box.x1, box.y1 };
        tf->beach(&gv, &cb, water, slope, above, below, edge, region_w, round ? 1u : 0u, soft, &sinkToGrid, &out);
        return out;
    }
}

#endif // WOLF_TERRAFORM_MATH_H
