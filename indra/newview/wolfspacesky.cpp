/**
 * @file wolfspacesky.cpp
 * @brief WolfViewer: thin LGPL-2.1 adapter bridging the shared Wolf Space Sky to optional WolfCore.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Copyright (C) 2026, IntelligentWolf Ltd.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"
#include "wolfspacesky.h"

#include "llimage.h"
#include "vk/wolfcoreloader.h"

#include <cmath>
#include <cstring>

namespace
{
    const F32 SKY_SPACE_RGB[3] = { 0.010f, 0.015f, 0.040f };

    std::vector<WolfSpaceSky::Point> sAdd, sOver;
    bool sMade = false;

    void copyLayer(uint8_t dust_layer, std::vector<WolfSpaceSky::Point>& dst)
    {
        dst.clear();
        const WolfCoreWorldMeshApi* wm = WolfCoreLoader::worldMeshApi();
        if (!wm || !wm->spacesky_copy_points) return;
        const uint32_t count = wm->spacesky_copy_points(dust_layer, nullptr, 0u);
        if (count == 0u) return;
        std::vector<WolfCoreWmSkyPoint> tmp(count);
        const uint32_t got = wm->spacesky_copy_points(dust_layer, tmp.data(), count);
        dst.resize(got);
        for (uint32_t i = 0u; i < got; ++i)
        {
            const auto& sp = tmp[i];
            dst[i] = { { sp.d[0], sp.d[1], sp.d[2] }, sp.size, { sp.c[0], sp.c[1], sp.c[2] }, sp.a };
        }
    }

    void ensure()
    {
        if (sMade) return;
        sMade = true;
        copyLayer(0u, sAdd);
        copyLayer(1u, sOver);
    }

    void fillFlatSpace(U8* out, size_t pixels)
    {
        if (!out) return;
        const U8 r = (U8)llclamp(ll_round(SKY_SPACE_RGB[0] * 255.f), 0, 255);
        const U8 g = (U8)llclamp(ll_round(SKY_SPACE_RGB[1] * 255.f), 0, 255);
        const U8 b = (U8)llclamp(ll_round(SKY_SPACE_RGB[2] * 255.f), 0, 255);
        for (size_t i = 0; i < pixels; ++i)
        {
            out[i * 3 + 0] = r;
            out[i * 3 + 1] = g;
            out[i * 3 + 2] = b;
        }
    }
}

const std::vector<WolfSpaceSky::Point>& WolfSpaceSky::starlight()
{
    ensure();
    return sAdd;
}

const std::vector<WolfSpaceSky::Point>& WolfSpaceSky::dust()
{
    ensure();
    return sOver;
}

WolfSpaceSky::View WolfSpaceSky::experiencesView()
{
    View v;
    v.yaw = -75.0 * F_PI / 180.0;
    v.pitch = 8.0 * F_PI / 180.0;
    v.lens = 0.34;
    v.starGain = 2.2f;
    v.cloudGain = 2.6f;
    v.exposure = 1.f;
    return v;
}

LLPointer<LLImageRaw> WolfSpaceSky::paint(S32 width, S32 height, F32 scale, const View& view)
{
    const S32 W = llmax(1, ll_round((F32)width * scale));
    const S32 H = llmax(1, ll_round((F32)height * scale));
    LLPointer<LLImageRaw> raw = new LLImageRaw((U16)W, (U16)H, 3);
    U8* out = raw->getData();
    if (!out) return nullptr;
    const WolfCoreWorldMeshApi* wm = WolfCoreLoader::worldMeshApi();
    if (!wm || !wm->spacesky_paint_rgb)
    {
        fillFlatSpace(out, (size_t)W * (size_t)H);
        return raw;
    }
    WolfCoreWmSkyView cv{ view.yaw, view.pitch, view.lens, view.starGain, view.cloudGain, view.exposure };
    wm->spacesky_paint_rgb(width, height, scale, &cv, out, W, H);
    return raw;
}

LLPointer<LLImageRaw> WolfSpaceSky::paintSphere(S32 width)
{
    const S32 W = llmax(64, width), H = W / 2;
    LLPointer<LLImageRaw> raw = new LLImageRaw((U16)W, (U16)H, 3);
    U8* out = raw->getData();
    if (!out) return nullptr;
    const WolfCoreWorldMeshApi* wm = WolfCoreLoader::worldMeshApi();
    if (!wm || !wm->spacesky_paint_sphere_rgb)
    {
        std::memset(out, 0, (size_t)W * (size_t)H * 3u);
        return raw;
    }
    wm->spacesky_paint_sphere_rgb(width, out);
    return raw;
}
