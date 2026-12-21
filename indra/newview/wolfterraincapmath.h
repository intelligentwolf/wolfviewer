/**
 * @file wolfterraincapmath.h
 * @brief WolfViewer: thin LGPL-2.1 adapter bridging terrain capability batching to optional WolfCore.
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

#ifndef WOLF_TERRAIN_CAP_MATH_H
#define WOLF_TERRAIN_CAP_MATH_H

#include <cstdint>
#include <vector>

#include "wolfterraformmath.h"

namespace WolfTerrainCapMath
{
    constexpr int BLOCK = 256;
    constexpr uint8_t CELL_SET = 0, CELL_LEFT = 1, CELL_RIGHTS = 2, CELL_LIMIT = 3;

    struct Batch
    {
        int x0 = 0, y0 = 0, w = 0, h = 0;
        std::vector<float> heights;
        std::vector<WolfTerraformMath::Point> pts;
        float& at(int x, int y) { return heights[static_cast<size_t>(y - y0) * static_cast<size_t>(w) + static_cast<size_t>(x - x0)]; }
    };

    inline std::vector<Batch> makeBatches(const std::vector<WolfTerraformMath::Point>& pts)
    {
        std::vector<Batch> out;
        const auto* tf = WolfTerraformMath::api();
        if (!tf || !tf->cap_make_batches || pts.empty()) return out;
        std::vector<WolfCoreTfPoint> cp(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) cp[i] = { pts[i].x, pts[i].y, pts[i].z };
        auto sink = +[](int32_t x0, int32_t y0, int32_t w, int32_t h, const float* heights,
                        const WolfCoreTfPoint* bpts, uint32_t pc, void* user) {
            auto* vec = static_cast<std::vector<Batch>*>(user);
            Batch b;
            b.x0 = x0; b.y0 = y0; b.w = w; b.h = h;
            if (heights && w > 0 && h > 0) b.heights.assign(heights, heights + static_cast<size_t>(w) * static_cast<size_t>(h));
            b.pts.resize(pc);
            for (uint32_t i = 0; i < pc; ++i) b.pts[i] = { bpts[i].x, bpts[i].y, bpts[i].z };
            vec->push_back(std::move(b));
        };
        tf->cap_make_batches(cp.data(), static_cast<uint32_t>(cp.size()), sink, &out);
        return out;
    }

    inline std::vector<uint8_t> encode(const std::vector<float>& heights)
    {
        std::vector<uint8_t> out(heights.size() * 4u, 0u);
        const auto* tf = WolfTerraformMath::api();
        if (!tf || !tf->cap_encode_f32_le || heights.empty()) return out;
        tf->cap_encode_f32_le(heights.data(), static_cast<uint32_t>(heights.size()), out.data());
        return out;
    }

    inline std::vector<WolfTerraformMath::Point> notSet(const Batch& b, const std::vector<uint8_t>& cells, std::vector<uint8_t>& codes)
    {
        std::vector<WolfTerraformMath::Point> out;
        codes.clear();
        const auto* tf = WolfTerraformMath::api();
        if (!tf || !tf->cap_not_set || b.pts.empty() || cells.empty()) return out;
        std::vector<WolfCoreTfPoint> cp(b.pts.size());
        for (size_t i = 0; i < b.pts.size(); ++i) cp[i] = { b.pts[i].x, b.pts[i].y, b.pts[i].z };
        std::vector<WolfCoreTfPoint> ro(b.pts.size());
        std::vector<uint8_t> rc(b.pts.size());
        const uint32_t n = tf->cap_not_set(b.w, b.h, b.x0, b.y0, cp.data(), static_cast<uint32_t>(cp.size()),
                                           cells.data(), static_cast<uint32_t>(cells.size()),
                                           ro.data(), rc.data(), static_cast<uint32_t>(ro.size()));
        out.resize(n);
        codes.assign(rc.data(), rc.data() + n);
        for (uint32_t i = 0; i < n; ++i) out[i] = { ro[i].x, ro[i].y, ro[i].z };
        return out;
    }
}

#endif // WOLF_TERRAIN_CAP_MATH_H
