/**
 * @file wolfmaplive.h
 * @brief Thin LGPL-2.1 host bridge for Wolf Territories live planetary & orbital World Map layers.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer Source Code
 * Copyright (C) 2026, IntelligentWolf Ltd.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 *
 * NOTE: Proprietary relief baking, elevated 3D orbital projection, weather-front synthesis,
 * and wormhole arc solvers live in the closed-source WolfCore library (wolfcore_api.h).
 * Live telemetry originates from IntelligentWolf's proprietary map_live.php service.
 */

#ifndef WOLF_MAPLIVE_H
#define WOLF_MAPLIVE_H

#include "llrect.h"
#include "llsingleton.h"
#include "v3dmath.h"
#include "wolfmapglobe.h"
#include <string>
#include <vector>

class LLWorldMapView;

class WolfMapLive : public LLSingleton<WolfMapLive>
{
    LLSINGLETON_EMPTY_CTOR(WolfMapLive);
public:
    bool active() const;

    // Layer draws inside the current GL projection (globe or tilted flat map).
    void drawGlobe(const WolfMapGlobe::View& gv);
    void drawFlat(const WolfMapGlobe::View& gv);

    // Flat UI layer toggle pills (Relief / Weather / Transit / Orbit) drawn top-right.
    void drawControls(LLWorldMapView& view, S32 avoid_left_right);

    // Interaction hooks.
    bool clickControls(S32 x, S32 y);
    bool hoverCursor(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y);
    bool toolTipAt(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y, std::string& out_tip) const;
    bool clickMarker(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y, LLVector3d& out_pos) const;
    bool doubleClickMarker(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y, LLVector3d& out_pos) const;

private:
    struct WeatherItem
    {
        std::string region;
        F64 gx = 0.0;
        F64 gy = 0.0;
        F32 size_m = 256.f;
        U8  kind = 0;       // 0=none, 1=rain, 2=snow, 3=thunder, 4=fog
        U8  level = 1;
        U8  aurora = 0;
        U32 aurora_rgb = 0x38f0b4u;
        F32 snow_cover = 0.f;
    };

    struct HurricaneItem
    {
        std::string id;
        std::string region;
        F64 gx = 0.0;
        F64 gy = 0.0;
        F32 radius_m = 1500.f;
        F32 eye_m = 225.f;
        S32 category = 1;
        S32 hemisphere = 1;
        F32 org = 1.f;
        F32 vmax_kt = 73.f;
        std::string stage;
    };

    struct TrainItem
    {
        std::string name;
        std::string network;
        std::string region;
        std::string state;
        std::string next;
        F64 gx = 0.0;
        F64 gy = 0.0;
        F32 speed_mps = 0.f;
        S32 mph = 0;
        F32 heading_deg = 0.f;
    };

    struct AirportItem
    {
        S32 id = 0;
        std::string name;
        std::string region;
        F64 gx = 0.0;
        F64 gy = 0.0;
        F64 gz = 25.0;
    };

    struct StationItem
    {
        std::string name;
        std::string region;
        F64 gx = 0.0;
        F64 gy = 0.0;
        F64 gz = 3000.0;
        S32 size_m = 256;
        S32 tier = 1;
        S32 bases = 0;
        bool wormhole = false;
    };

    struct WormholeItem
    {
        F64 ax = 0.0, ay = 0.0, az = 3000.0;
        F64 bx = 0.0, by = 0.0, bz = 3000.0;
        std::string a_name;
        std::string b_name;
        std::string a_region;
        std::string b_region;
        bool large = false;
    };

    struct Pill
    {
        LLRect rect;
        const char* setting = nullptr;
        const char* label = nullptr;
        const char* tip = nullptr;
        S32 icon_kind = 0; // 0=relief, 1=weather, 2=transit, 3=orbit
        bool dflt = true;
    };

    struct HitResult
    {
        bool found = false;
        LLVector3d pos;
        std::string tip;
        F32 dist_sq = 1e30f;
    };

    void ensureFetched();
    void fetchCoro();
    void syncSpaceMode();
    void drawLayers(const WolfMapGlobe::View& gv);
    bool stationVisible(const StationItem& s, F32 globe_t) const;
    void trainPosNow(const TrainItem& tr, F64& out_gx, F64& out_gy) const;
    HitResult hitMarker(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y) const;
    static void drawPillIcon(S32 kind, F32 cx, F32 cy, const LLColor4& col);

    bool mFetching = false;
    F64  mFetchedAt = -1.0e9;
    F64  mDataTime = 0.0;
    bool mHaveData = false;
    bool mLastFetchOk = false;

    std::vector<WeatherItem>   mWeather;
    std::vector<HurricaneItem> mHurricanes;
    std::vector<TrainItem>     mTrains;
    std::vector<AirportItem>   mAirports;
    std::vector<StationItem>   mStations;
    std::vector<WormholeItem>  mWormholes;

    Pill mPills[4];
    S32  mHoveredPill = -1;
    bool mWasInSpaceMode = false;
};

#endif // WOLF_MAPLIVE_H
