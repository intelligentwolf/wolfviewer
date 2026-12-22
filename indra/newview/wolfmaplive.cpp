/**
 * @file wolfmaplive.cpp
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
 */

#include "llviewerprecompiledheaders.h"

#include "wolfmaplive.h"

#include "llagent.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "llfontgl.h"
#include "llglstates.h"
#include "llhttpconstants.h"
#include "llrender.h"
#include "llrender2dutils.h"
#include "llsdjson.h"
#include "lltimer.h"
#include "llviewercontrol.h"
#include "llviewerregion.h"
#include "llviewerwindow.h"
#include "llworldmapview.h"
#include "wolfaltitudesky.h"
#include "wolfdrive.h"
#include "wolfgrid.h"
#include "wolfstarbase.h"
#include "wolfstarfold.h"
#include "../llrender/vk/wolfcoreloader.h"

#include <boost/json.hpp>
#include <algorithm>
#include <cmath>

namespace
{
    const char* LIVE_URL = "https://wolfstorm.app/php/map_live.php";
    constexpr F64 LIVE_REFRESH_S = 15.0;
    constexpr F64 LIVE_RETRY_S   = 30.0;
    constexpr F32 MARKER_HIT_R   = 11.f;
    constexpr F32 DEG2RAD_F      = 0.01745329251994329577f;

    LLSD parse_json_bytes(const LLSD::Binary& bytes)
    {
        std::string text(bytes.begin(), bytes.end());
        boost::system::error_code ec;
        boost::json::value v = boost::json::parse(text, ec);
        if (ec)
        {
            return LLSD();
        }
        return LlsdFromJson(v);
    }

    U32 parse_hex_rgb(const std::string& hex)
    {
        if (hex.size() == 7 && hex[0] == '#')
        {
            char* endp = nullptr;
            const unsigned long val = std::strtoul(hex.c_str() + 1, &endp, 16);
            if (endp && *endp == '\0')
            {
                return static_cast<U32>(val & 0x00ffffffu);
            }
        }
        return 0x38f0b4u;
    }

    WolfCoreMapView to_core_view(const WolfMapGlobe::View& gv)
    {
        WolfCoreMapView cv{};
        cv.centre_x  = gv.centre.mdV[VX];
        cv.centre_y  = gv.centre.mdV[VY];
        cv.radius    = gv.radius;
        cv.ppr       = gv.ppr;
        cv.globe_t   = gv.t;
        cv.view_w    = gv.width;
        cv.view_h    = gv.height;
        cv.clock_sec = LLTimer::getElapsedSeconds();
        return cv;
    }

    bool project_pt(const WolfCoreMapApi* map_api, const WolfMapGlobe::View& gv, const WolfCoreMapView& cv,
                    F64 gx, F64 gy, F64 alt_m, F32& out_x, F32& out_y, F32* out_shade = nullptr, F32* out_scale = nullptr)
    {
        if (map_api && map_api->project_elevated)
        {
            WolfCoreMapScreenPt sp{};
            if (!map_api->project_elevated(&cv, gx, gy, alt_m, &sp))
            {
                return false;
            }
            out_x = sp.x;
            out_y = sp.y;
            if (out_shade) *out_shade = sp.shade;
            if (out_scale) *out_scale = sp.scale;
            return true;
        }
        // Clean LGPL fallback when WolfCore is not installed (flat projection onto the globe surface).
        if (!WolfMapGlobe::project(gv, LLVector3d(gx, gy, alt_m), out_x, out_y, out_shade))
        {
            return false;
        }
        if (out_scale) *out_scale = 1.f;
        return true;
    }

    void draw_diamond(F32 cx, F32 cy, F32 r, const LLColor4& fill, const LLColor4& rim)
    {
        gGL.color4fv(fill.mV);
        gGL.begin(LLRender::TRIANGLES);
        gGL.vertex2f(cx, cy + r);
        gGL.vertex2f(cx - r, cy);
        gGL.vertex2f(cx + r, cy);
        gGL.vertex2f(cx, cy - r);
        gGL.vertex2f(cx + r, cy);
        gGL.vertex2f(cx - r, cy);
        gGL.end();

        gGL.color4fv(rim.mV);
        gGL.begin(LLRender::LINE_STRIP);
        gGL.vertex2f(cx, cy + r);
        gGL.vertex2f(cx + r, cy);
        gGL.vertex2f(cx, cy - r);
        gGL.vertex2f(cx - r, cy);
        gGL.vertex2f(cx, cy + r);
        gGL.end();
    }

    void draw_ring(F32 cx, F32 cy, F32 r, S32 segs, const LLColor4& col)
    {
        gGL.color4fv(col.mV);
        gGL.begin(LLRender::LINE_STRIP);
        for (S32 i = 0; i <= segs; ++i)
        {
            const F32 a = F_TWO_PI * (F32)i / (F32)segs;
            gGL.vertex2f(cx + cosf(a) * r, cy + sinf(a) * r);
        }
        gGL.end();
    }

    void draw_tag(const LLFontGL* font, const std::string& text, F32 x, F32 y, const LLColor4& bg, const LLColor4& fg)
    {
        if (!font || text.empty()) return;
        const S32 w = font->getWidth(text);
        const S32 h = (S32)font->getLineHeight();
        const F32 pad_x = 4.f;
        const F32 pad_y = 2.f;
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gl_rect_2d(ll_round(x - pad_x), ll_round(y + h * 0.5f + pad_y),
                   ll_round(x + w + pad_x), ll_round(y - h * 0.5f - pad_y), bg, true);
        font->renderUTF8(text, 0, x, y, fg,
                         LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }

    void draw_rounded_box(const LLRect& r, const LLColor4& fill, const LLColor4& border)
    {
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gl_rect_2d(r, fill, true);
        gl_rect_2d(r, border, false);
    }

    bool setting_bool(const char* name, bool def_val = true)
    {
        if (!gSavedSettings.controlExists(name))
        {
            return def_val;
        }
        return gSavedSettings.getBOOL(name);
    }

    bool in_space_mode()
    {
        const WolfStarfold& sf = WolfStarfold::instance();
        if (sf.piloting() || (sf.spaceHere() && sf.station().mDocked) || sf.panelShown() || sf.spaceFade() >= 0.5f)
        {
            return true;
        }
        if (WolfStarbase::instance().shown())
        {
            return true;
        }
        if (WolfDrive::instance().showingDesign(WolfDrive::TYPE_SPACESHIP))
        {
            return true;
        }
        if (WolfAltitudeSky::spaceStarAlpha() >= 0.5f)
        {
            return true;
        }
        return false;
    }
}

void WolfMapLive::syncSpaceMode()
{
    const bool space_now = active() && in_space_mode();
    if (space_now != mWasInSpaceMode)
    {
        mWasInSpaceMode = space_now;
        if (gSavedSettings.controlExists("WolfMapLiveSpace"))
        {
            gSavedSettings.setBOOL("WolfMapLiveSpace", space_now);
        }
    }
}

bool WolfMapLive::active() const
{
    return WolfGrid::showsWolfRegion();
}

void WolfMapLive::ensureFetched()
{
    if (!active() || mFetching)
    {
        return;
    }
    const F64 now = LLTimer::getElapsedSeconds();
    if (now - mFetchedAt < (mLastFetchOk ? LIVE_REFRESH_S : LIVE_RETRY_S))
    {
        return;
    }
    mFetching = true;
    LLCoros::instance().launch("WolfMapLive fetch", []()
    {
        WolfMapLive::instance().fetchCoro();
    });
}

void WolfMapLive::fetchCoro()
{
    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
        std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfMapLive", LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
    LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
    options->setTimeout(15);
    LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
    headers->append(HTTP_OUT_HEADER_ACCEPT, "application/json");

    LLSD result = adapter->getRawAndSuspend(request, LIVE_URL, options, headers);
    LLSD httpResults = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(httpResults);

    mFetching = false;
    mFetchedAt = LLTimer::getElapsedSeconds();
    if (!status)
    {
        mLastFetchOk = false;
        LL_WARNS("WolfMapLive") << "live telemetry fetch failed: " << status.toString() << LL_ENDL;
        return;
    }

    LLSD reply;
    if (result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
    {
        reply = parse_json_bytes(result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary());
    }
    if (!reply.isMap() || !reply["success"].asBoolean())
    {
        mLastFetchOk = false;
        LL_WARNS("WolfMapLive") << "live telemetry: unexpected reply" << LL_ENDL;
        return;
    }

    std::vector<WeatherItem> next_weather;
    if (reply["weather"].isArray())
    {
        for (const LLSD& w : llsd::inArray(reply["weather"]))
        {
            if (!w.isMap()) continue;
            WeatherItem item;
            item.region = w["region"].asString();
            item.gx = w["gx"].asReal();
            item.gy = w["gy"].asReal();
            item.size_m = (F32)llmax(256.0, w["size"].asReal());
            const std::string kind = w["kind"].asString();
            if (kind == "rain") item.kind = 1;
            else if (kind == "snow") item.kind = 2;
            else if (kind == "thunder") item.kind = 3;
            else if (kind == "fog") item.kind = 4;
            item.level = (U8)llclamp(w["level"].asInteger(), 1, 4);
            item.aurora = (U8)llclamp(w["aurora"].asInteger(), 0, 100);
            item.aurora_rgb = parse_hex_rgb(w["aurora_color"].asString());
            item.snow_cover = (F32)llclamp(w["snow_cover"].asReal(), 0.0, 1.0);
            next_weather.push_back(std::move(item));
        }
    }

    std::vector<HurricaneItem> next_hurricanes;
    if (reply["hurricanes"].isArray())
    {
        for (const LLSD& h : llsd::inArray(reply["hurricanes"]))
        {
            if (!h.isMap()) continue;
            HurricaneItem item;
            item.id = h["id"].asString();
            item.region = h["region"].asString();
            item.gx = h["gx"].asReal();
            item.gy = h["gy"].asReal();
            item.radius_m = (F32)llmax(500.0, h["radius"].asReal());
            item.eye_m = (F32)llmax(60.0, h["eye"].asReal());
            item.category = llclamp(h["category"].asInteger(), 1, 5);
            item.hemisphere = (h["hemisphere"].asInteger() < 0) ? -1 : 1;
            item.org = (F32)llclamp(h["org"].asReal(), 0.0, 1.0);
            item.vmax_kt = (F32)h["vmax_kt"].asReal();
            item.stage = h["stage"].asString();
            next_hurricanes.push_back(std::move(item));
        }
    }

    std::vector<TrainItem> next_trains;
    if (reply["trains"].isArray())
    {
        for (const LLSD& tr : llsd::inArray(reply["trains"]))
        {
            if (!tr.isMap()) continue;
            TrainItem item;
            item.name = tr["name"].asString();
            item.network = tr["network"].asString();
            item.region = tr["region"].asString();
            item.state = tr["state"].asString();
            item.next = tr["next"].asString();
            item.gx = tr["gx"].asReal();
            item.gy = tr["gy"].asReal();
            item.speed_mps = (F32)llmax(0.0, tr["speed"].asReal());
            item.mph = tr["mph"].asInteger();
            item.heading_deg = (F32)tr["heading"].asReal();
            next_trains.push_back(std::move(item));
        }
    }

    std::vector<AirportItem> next_airports;
    if (reply["airports"].isArray())
    {
        for (const LLSD& ap : llsd::inArray(reply["airports"]))
        {
            if (!ap.isMap()) continue;
            AirportItem item;
            item.id = ap["id"].asInteger();
            item.name = ap["name"].asString();
            item.region = ap["region"].asString();
            item.gx = ap["gx"].asReal();
            item.gy = ap["gy"].asReal();
            item.gz = llclamp(ap["gz"].asReal(), 0.0, 10000.0);
            next_airports.push_back(std::move(item));
        }
    }

    std::vector<StationItem> next_stations;
    if (reply["stations"].isArray())
    {
        for (const LLSD& st : llsd::inArray(reply["stations"]))
        {
            if (!st.isMap()) continue;
            StationItem item;
            item.name = st["name"].asString();
            item.region = st["region"].asString();
            item.gx = st["gx"].asReal();
            item.gy = st["gy"].asReal();
            item.gz = llclamp(st["gz"].asReal(), 1000.0, 20000.0);
            item.size_m = llmax(256, st["size"].asInteger());
            item.tier = llclamp(st["tier"].asInteger(), 1, 3);
            item.bases = llmax(0, st["bases"].asInteger());
            item.wormhole = st["wormhole"].asBoolean();
            next_stations.push_back(std::move(item));
        }
    }

    std::vector<WormholeItem> next_wormholes;
    if (reply["wormholes"].isArray())
    {
        for (const LLSD& wh : llsd::inArray(reply["wormholes"]))
        {
            if (!wh.isMap()) continue;
            WormholeItem item;
            item.ax = wh["ax"].asReal();
            item.ay = wh["ay"].asReal();
            item.az = wh["az"].asReal();
            item.bx = wh["bx"].asReal();
            item.by = wh["by"].asReal();
            item.bz = wh["bz"].asReal();
            item.a_name = wh["a_name"].asString();
            item.b_name = wh["b_name"].asString();
            item.a_region = wh["a_region"].asString();
            item.b_region = wh["b_region"].asString();
            item.large = wh["large"].asBoolean();
            next_wormholes.push_back(std::move(item));
        }
    }

    mWeather.swap(next_weather);
    mHurricanes.swap(next_hurricanes);
    mTrains.swap(next_trains);
    mAirports.swap(next_airports);
    mStations.swap(next_stations);
    mWormholes.swap(next_wormholes);
    mDataTime = mFetchedAt;
    mHaveData = true;
    mLastFetchOk = true;
}

bool WolfMapLive::stationVisible(const StationItem& s, F32 globe_t) const
{
    if (globe_t > 0.65f)
    {
        return s.tier >= 3 || s.bases > 0 || s.wormhole;
    }
    if (globe_t > 0.20f)
    {
        return s.tier >= 2 || s.bases > 0 || s.wormhole;
    }
    return true;
}

void WolfMapLive::trainPosNow(const TrainItem& tr, F64& out_gx, F64& out_gy) const
{
    out_gx = tr.gx;
    out_gy = tr.gy;
    if (tr.state == "running" && tr.speed_mps > 0.1f)
    {
        const F64 dt = llclamp(LLTimer::getElapsedSeconds() - mDataTime, 0.0, LIVE_REFRESH_S);
        const F32 hrad = tr.heading_deg * DEG2RAD_F;
        out_gx += sinf(hrad) * tr.speed_mps * dt;
        out_gy += cosf(hrad) * tr.speed_mps * dt;
    }
}

void WolfMapLive::drawGlobe(const WolfMapGlobe::View& gv)
{
    if (!active()) return;
    ensureFetched();
    if (!mHaveData) return;
    drawLayers(gv);
}

void WolfMapLive::drawFlat(const WolfMapGlobe::View& gv)
{
    if (!active()) return;
    ensureFetched();
    if (!mHaveData) return;
    WolfMapGlobe::View flat = gv;
    flat.t = 0.f;
    drawLayers(flat);
}

void WolfMapLive::drawLayers(const WolfMapGlobe::View& gv)
{
    syncSpaceMode();

    const WolfCoreMapApi* map_api = WolfCoreLoader::mapApi();
    const WolfCoreMapView cv = to_core_view(gv);
    const LLFontGL* small = LLFontGL::getFontSansSerifSmall();

    const bool show_weather = setting_bool("WolfMapLiveWeather", true);
    const bool show_transit = setting_bool("WolfMapLiveTransit", true);
    const bool show_space   = setting_bool("WolfMapLiveSpace", false);

    LLGLSUIDefault gls_ui;
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

    // 1. Live weather fronts, auroras & hurricanes (WolfCore vertex batch).
    if (show_weather && map_api && map_api->build_weather_front_tris && (!mWeather.empty() || !mHurricanes.empty()))
    {
        std::vector<WolfCoreMapWeatherCell> cells;
        cells.reserve(mWeather.size());
        for (const WeatherItem& w : mWeather)
        {
            WolfCoreMapWeatherCell c{};
            c.gx = w.gx;
            c.gy = w.gy;
            c.size_m = w.size_m;
            c.kind = w.kind;
            c.level = w.level;
            c.aurora = w.aurora;
            c.snow_cover = w.snow_cover;
            c.aurora_rgb = w.aurora_rgb;
            cells.push_back(c);
        }

        std::vector<WolfCoreMapHurricane> storms;
        storms.reserve(mHurricanes.size());
        for (const HurricaneItem& h : mHurricanes)
        {
            WolfCoreMapHurricane hs{};
            hs.gx = h.gx;
            hs.gy = h.gy;
            hs.radius_m = h.radius_m;
            hs.eye_m = h.eye_m;
            hs.category = h.category;
            hs.hemisphere = h.hemisphere;
            hs.org = h.org;
            storms.push_back(hs);
        }

        const uint32_t max_verts = static_cast<uint32_t>(llmin<size_t>(48000, (cells.size() + storms.size() * 8 + 1) * 96));
        std::vector<WolfCoreMapColorVert> verts(max_verts);
        const uint32_t n = map_api->build_weather_front_tris(
            &cv,
            cells.empty() ? nullptr : cells.data(), static_cast<uint32_t>(cells.size()),
            storms.empty() ? nullptr : storms.data(), static_cast<uint32_t>(storms.size()),
            verts.data(), max_verts);
        if (n >= 3u)
        {
            gGL.begin(LLRender::TRIANGLES);
            for (uint32_t i = 0; i < n; ++i)
            {
                gGL.color4f(verts[i].r, verts[i].g, verts[i].b, verts[i].a);
                gGL.vertex2f(verts[i].x, verts[i].y);
            }
            gGL.end();
        }

        for (const HurricaneItem& h : mHurricanes)
        {
            F32 sx, sy;
            if (project_pt(map_api, gv, cv, h.gx, h.gy, 600.0, sx, sy))
            {
                draw_tag(small, llformat("CAT %d HURRICANE", h.category), sx + 10.f, sy + 6.f,
                         LLColor4(0.45f, 0.08f, 0.08f, 0.88f), LLColor4(1.f, 0.94f, 0.92f, 1.f));
            }
        }
    }

    // 2. Live airports & moving public trains.
    if (show_transit)
    {
        for (const AirportItem& ap : mAirports)
        {
            F32 sx, sy, shade;
            if (!project_pt(map_api, gv, cv, ap.gx, ap.gy, 0.0, sx, sy, &shade)) continue;
            if (sx < -24.f || sy < -24.f || sx > gv.width + 24.f || sy > gv.height + 24.f) continue;

            draw_diamond(sx, sy, 5.5f, LLColor4(0.14f, 0.72f, 0.96f, 0.92f), LLColor4(1.f, 1.f, 1.f, 0.95f));
            // Crisp mini plane cross inside/around airport marker
            gGL.color4f(1.f, 1.f, 1.f, 0.95f);
            gGL.begin(LLRender::LINES);
            gGL.vertex2f(sx - 3.5f, sy); gGL.vertex2f(sx + 3.5f, sy);
            gGL.vertex2f(sx, sy - 3.0f); gGL.vertex2f(sx, sy + 3.5f);
            gGL.end();

            if (gv.ppr >= 24.f)
            {
                draw_tag(small, ap.name, sx + 8.f, sy,
                         LLColor4(0.04f, 0.09f, 0.16f, 0.82f), LLColor4(0.75f, 0.94f, 1.f, 1.f));
            }
        }

        for (const TrainItem& tr : mTrains)
        {
            F64 tx, ty;
            trainPosNow(tr, tx, ty);
            F32 sx, sy;
            if (!project_pt(map_api, gv, cv, tx, ty, 0.0, sx, sy)) continue;
            if (sx < -24.f || sy < -24.f || sx > gv.width + 24.f || sy > gv.height + 24.f) continue;

            const F32 hrad = tr.heading_deg * DEG2RAD_F;
            const F32 fx = sinf(hrad), fy = cosf(hrad);
            const F32 rx = fy, ry = -fx;

            // Motion wake when running
            if (tr.state == "running")
            {
                gGL.color4f(1.f, 0.78f, 0.24f, 0.55f);
                gGL.begin(LLRender::LINES);
                gGL.vertex2f(sx, sy);
                gGL.vertex2f(sx - fx * 11.f, sy - fy * 11.f);
                gGL.end();
            }

            // Directional amber-gold train chevron
            gGL.color4f(tr.state == "running" ? 1.f : 0.92f,
                        tr.state == "running" ? 0.78f : 0.62f,
                        0.20f, 0.96f);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(sx + fx * 6.5f, sy + fy * 6.5f);
            gGL.vertex2f(sx - fx * 4.5f + rx * 4.5f, sy - fy * 4.5f + ry * 4.5f);
            gGL.vertex2f(sx - fx * 4.5f - rx * 4.5f, sy - fy * 4.5f - ry * 4.5f);
            gGL.end();

            if (gv.ppr >= 18.f)
            {
                const std::string lbl = (tr.state == "running" && tr.mph > 0)
                    ? llformat("%s (%d mph)", tr.name.c_str(), tr.mph)
                    : tr.name;
                draw_tag(small, lbl, sx + 8.f, sy,
                         LLColor4(0.14f, 0.09f, 0.02f, 0.84f), LLColor4(1.f, 0.88f, 0.52f, 1.f));
            }
        }
    }

    // 3. Elevated orbital space stations, player starbases & glowing 3D wormhole corridors.
    if (show_space)
    {
        if (!mWormholes.empty())
        {
            gGL.blendFunc(LLRender::BF_SOURCE_ALPHA, LLRender::BF_ONE_MINUS_SOURCE_ALPHA);

            const LLViewerRegion* agent_reg = gAgent.getRegion();
            const std::string cur_region = agent_reg ? agent_reg->getName() : std::string();
            const LLVector3d cur_orig = agent_reg ? agent_reg->getOriginGlobal() : LLVector3d::zero;
            const F64 cur_w = agent_reg ? llmax<F64>(256.0, (F64)agent_reg->getWidth()) : 0.0;

            auto pt_in_cur = [&](F64 gx, F64 gy) -> bool
            {
                return cur_w > 0.0
                    && gx >= cur_orig.mdV[VX] && gx < cur_orig.mdV[VX] + cur_w
                    && gy >= cur_orig.mdV[VY] && gy < cur_orig.mdV[VY] + cur_w;
            };

            auto is_current_region_wormhole = [&](const WormholeItem& w) -> bool
            {
                if (!cur_region.empty())
                {
                    if (LLStringUtil::compareInsensitive(w.a_region, cur_region) == 0 ||
                        LLStringUtil::compareInsensitive(w.b_region, cur_region) == 0)
                    {
                        return true;
                    }
                }
                return pt_in_cur(w.ax, w.ay) || pt_in_cur(w.bx, w.by);
            };

            struct ArchPt { F32 x = 0.f, y = 0.f; bool ok = false; };
            constexpr S32 kSteps = 28;
            constexpr F32 kDashLen = 5.f;
            constexpr F32 kPeriod  = 12.f;

            auto project_arch = [&](const WormholeItem& w, ArchPt (&pts)[kSteps + 1], F64& out_arch)
            {
                const F64 dist_m = std::hypot(w.bx - w.ax, w.by - w.ay);
                out_arch = llclamp(dist_m * 0.28, 4500.0, 42000.0) * (0.25 + 0.75 * (F64)gv.t);
                for (S32 s = 0; s <= kSteps; ++s)
                {
                    const F64 u = (F64)s / (F64)kSteps;
                    const F64 gx = w.ax + (w.bx - w.ax) * u;
                    const F64 gy = w.ay + (w.by - w.ay) * u;
                    const F64 alt = w.az + (w.bz - w.az) * u + std::sin(F_PI * u) * out_arch;
                    pts[s].ok = project_pt(map_api, gv, cv, gx, gy, alt, pts[s].x, pts[s].y);
                }
            };

            auto emit_solid_strip = [&](const ArchPt (&pts)[kSteps + 1], F32 half_w, const LLColor4& col)
            {
                gGL.color4fv(col.mV);
                gGL.begin(LLRender::TRIANGLES);
                for (S32 s = 0; s < kSteps; ++s)
                {
                    if (!pts[s].ok || !pts[s + 1].ok) continue;
                    const F32 dx = pts[s + 1].x - pts[s].x;
                    const F32 dy = pts[s + 1].y - pts[s].y;
                    const F32 len = std::hypot(dx, dy);
                    if (len < 1e-4f) continue;
                    const F32 nx = (-dy / len) * half_w;
                    const F32 ny = ( dx / len) * half_w;
                    const F32 x0 = pts[s].x,     y0 = pts[s].y;
                    const F32 x1 = pts[s + 1].x, y1 = pts[s + 1].y;
                    gGL.vertex2f(x0 + nx, y0 + ny);
                    gGL.vertex2f(x0 - nx, y0 - ny);
                    gGL.vertex2f(x1 + nx, y1 + ny);
                    gGL.vertex2f(x1 + nx, y1 + ny);
                    gGL.vertex2f(x0 - nx, y0 - ny);
                    gGL.vertex2f(x1 - nx, y1 - ny);
                }
                gGL.end();
            };

            // Pass 1: Non-current-region wormholes as faint dashed lines (normal alpha, no pulse dots).
            gGL.begin(LLRender::LINES);
            for (const WormholeItem& w : mWormholes)
            {
                if (is_current_region_wormhole(w)) continue;
                ArchPt pts[kSteps + 1];
                F64 arch = 0.0;
                project_arch(w, pts, arch);
                const LLColor4 col = w.large
                    ? LLColor4(0.66f, 0.52f, 1.0f, 0.20f)
                    : LLColor4(0.45f, 0.78f, 1.0f, 0.16f);
                gGL.color4fv(col.mV);

                F32 acc_px = 0.f;
                for (S32 s = 0; s < kSteps; ++s)
                {
                    if (!pts[s].ok || !pts[s + 1].ok)
                    {
                        acc_px = 0.f;
                        continue;
                    }
                    const F32 dx = pts[s + 1].x - pts[s].x;
                    const F32 dy = pts[s + 1].y - pts[s].y;
                    const F32 seg_len = std::hypot(dx, dy);
                    if (seg_len < 1e-4f) continue;

                    F32 pos = acc_px;
                    const F32 end_pos = acc_px + seg_len;
                    while (pos < end_pos)
                    {
                        const F32 phase = std::fmod(pos, kPeriod);
                        const F32 rem = (phase < kDashLen) ? (kDashLen - phase) : (kPeriod - phase);
                        const F32 step = llmin(end_pos - pos, rem);
                        if (step <= 1e-4f) break;
                        if (phase < kDashLen && step > 0.05f)
                        {
                            const F32 t0 = (pos - acc_px) / seg_len;
                            const F32 t1 = (pos + step - acc_px) / seg_len;
                            gGL.vertex2f(pts[s].x + dx * t0, pts[s].y + dy * t0);
                            gGL.vertex2f(pts[s].x + dx * t1, pts[s].y + dy * t1);
                        }
                        pos += step;
                    }
                    acc_px = end_pos;
                }
            }
            gGL.end();

            // Pass 2: Current-region wormholes as crisp solid lines on top, with subtle halo and travelling pulse.
            for (size_t idx = 0; idx < mWormholes.size(); ++idx)
            {
                const WormholeItem& w = mWormholes[idx];
                if (!is_current_region_wormhole(w)) continue;
                ArchPt pts[kSteps + 1];
                F64 arch = 0.0;
                project_arch(w, pts, arch);

                const LLColor4 halo_col = w.large
                    ? LLColor4(0.74f, 0.58f, 1.0f, 0.24f)
                    : LLColor4(0.38f, 0.88f, 1.0f, 0.22f);
                const LLColor4 core_col = w.large
                    ? LLColor4(0.74f, 0.58f, 1.0f, 0.94f)
                    : LLColor4(0.38f, 0.88f, 1.0f, 0.92f);

                emit_solid_strip(pts, w.large ? 2.4f : 1.9f, halo_col);
                emit_solid_strip(pts, w.large ? 1.25f : 0.95f, core_col);

                const F64 pu = std::fmod(cv.clock_sec * 0.30 + (F64)idx * 0.37, 1.0);
                const F64 pgx = w.ax + (w.bx - w.ax) * pu;
                const F64 pgy = w.ay + (w.by - w.ay) * pu;
                const F64 palt = w.az + (w.bz - w.az) * pu + std::sin(F_PI * pu) * arch;
                F32 px, py;
                if (project_pt(map_api, gv, cv, pgx, pgy, palt, px, py))
                {
                    draw_diamond(px, py, w.large ? 3.2f : 2.5f,
                                 LLColor4(0.84f, 0.97f, 1.0f, 0.96f),
                                 LLColor4(0.28f, 0.78f, 1.0f, 0.45f));
                }
            }
        }

        for (const StationItem& st : mStations)
        {
            if (!stationVisible(st, gv.t)) continue;
            F32 ox, oy, oshade, oscale;
            if (!project_pt(map_api, gv, cv, st.gx, st.gy, st.gz, ox, oy, &oshade, &oscale)) continue;
            if (ox < -28.f || oy < -28.f || ox > gv.width + 28.f || oy > gv.height + 28.f) continue;

            // Luminous orbital tether stalk from surface region up to orbital station
            if (gv.t > 0.02f)
            {
                F32 bx, by;
                if (project_pt(map_api, gv, cv, st.gx, st.gy, 0.0, bx, by))
                {
                    gGL.color4f(0.45f, 0.85f, 1.f, 0.34f * gv.t);
                    gGL.begin(LLRender::LINES);
                    gGL.vertex2f(bx, by);
                    gGL.vertex2f(ox, oy);
                    gGL.end();
                    // Tiny surface anchor dot
                    draw_diamond(bx, by, 2.0f, LLColor4(0.45f, 0.85f, 1.f, 0.50f * gv.t),
                                 LLColor4(0.45f, 0.85f, 1.f, 0.f));
                }
            }

            if (st.tier >= 3)
            {
                draw_ring(ox, oy, 7.5f, 16, LLColor4(0.62f, 0.90f, 1.f, 0.92f));
                draw_diamond(ox, oy, 4.5f, LLColor4(0.28f, 0.78f, 1.f, 0.95f), LLColor4(1.f, 1.f, 1.f, 0.95f));
            }
            else if (st.tier == 2)
            {
                draw_ring(ox, oy, 5.5f, 12, LLColor4(0.55f, 0.84f, 1.f, 0.80f));
                draw_diamond(ox, oy, 3.2f, LLColor4(0.32f, 0.70f, 1.f, 0.90f), LLColor4(0.95f, 0.98f, 1.f, 0.90f));
            }
            else
            {
                draw_diamond(ox, oy, 3.0f, LLColor4(0.50f, 0.78f, 1.f, 0.82f), LLColor4(1.f, 1.f, 1.f, 0.80f));
            }

            if (st.bases > 0)
            {
                draw_diamond(ox + 6.f, oy + 6.f, 2.8f, LLColor4(1.f, 0.82f, 0.25f, 1.f),
                             LLColor4(0.1f, 0.08f, 0.02f, 1.f));
            }

            if (gv.ppr >= 22.f || (st.tier >= 3 && gv.ppr >= 6.f))
            {
                draw_tag(small, st.name, ox + 10.f, oy,
                         LLColor4(0.04f, 0.06f, 0.14f, 0.82f), LLColor4(0.76f, 0.92f, 1.f, 1.f));
            }
        }
    }
}

void WolfMapLive::drawPillIcon(S32 kind, F32 cx, F32 cy, const LLColor4& col)
{
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.color4fv(col.mV);
    switch (kind)
    {
    case 0: // Relief: mountain triangle
        gGL.begin(LLRender::TRIANGLES);
        gGL.vertex2f(cx, cy + 4.5f);
        gGL.vertex2f(cx - 5.0f, cy - 3.5f);
        gGL.vertex2f(cx + 5.0f, cy - 3.5f);
        gGL.end();
        break;
    case 1: // Weather: soft cloud cluster
        draw_ring(cx - 2.2f, cy - 0.5f, 2.4f, 8, col);
        draw_ring(cx + 1.8f, cy - 0.5f, 2.2f, 8, col);
        draw_ring(cx, cy + 1.4f, 2.6f, 8, col);
        break;
    case 2: // Transit: directional arrow / wing
        gGL.begin(LLRender::LINES);
        gGL.vertex2f(cx - 4.5f, cy); gGL.vertex2f(cx + 4.5f, cy);
        gGL.vertex2f(cx, cy - 3.5f); gGL.vertex2f(cx, cy + 4.5f);
        gGL.vertex2f(cx - 2.5f, cy + 2.0f); gGL.vertex2f(cx, cy + 4.5f);
        gGL.vertex2f(cx + 2.5f, cy + 2.0f); gGL.vertex2f(cx, cy + 4.5f);
        gGL.end();
        break;
    case 3: // Orbit: ringed star diamond
    default:
        draw_ring(cx, cy, 4.2f, 10, col);
        draw_diamond(cx, cy, 2.0f, col, col);
        break;
    }
}

void WolfMapLive::drawControls(LLWorldMapView& view, S32 avoid_left_right)
{
    if (!active())
    {
        for (Pill& p : mPills) p.rect = LLRect();
        return;
    }

    syncSpaceMode();

    static const struct { const char* setting; const char* label; const char* tip; S32 icon; bool dflt; } kDefs[4] = {
        { "WolfMapRelief",      "Relief",  "Toggle 3D terrain relief hillshade & shallow coastal bathymetry", 0, true },
        { "WolfMapLiveWeather", "Weather", "Toggle live regional rain, snow, thunder, auroras & hurricanes", 1, true },
        { "WolfMapLiveTransit", "Transit", "Toggle live moving trains & airports", 2, true },
        { "WolfMapLiveSpace",   "Orbit",   "Toggle orbital space stations, starbases & wormhole corridors", 3, false },
    };

    const LLFontGL* font = LLFontGL::getFontSansSerifSmall();
    const S32 pill_h = 22;
    const S32 gap = 6;
    const S32 pad_l = 22; // room for vector icon
    const S32 pad_r = 9;
    const S32 vw = view.getRect().getWidth();
    const S32 vh = view.getRect().getHeight();

    S32 total_w = 0;
    S32 widths[4] = {};
    for (int i = 0; i < 4; ++i)
    {
        widths[i] = pad_l + font->getWidth(kDefs[i].label) + pad_r;
        total_w += widths[i] + (i > 0 ? gap : 0);
    }

    S32 top = vh - 10;
    S32 left = vw - 10 - total_w;
    if (avoid_left_right > 0 && left < avoid_left_right + 12)
    {
        top -= (pill_h + 6);
    }
    left = llmax(10, left);

    LLGLSUIDefault gls_ui;
    S32 x = left;
    for (int i = 0; i < 4; ++i)
    {
        mPills[i].rect.setLeftTopAndSize(x, top, widths[i], pill_h);
        mPills[i].setting = kDefs[i].setting;
        mPills[i].label   = kDefs[i].label;
        mPills[i].tip     = kDefs[i].tip;
        mPills[i].icon_kind = kDefs[i].icon;
        mPills[i].dflt    = kDefs[i].dflt;

        const bool on = setting_bool(kDefs[i].setting, kDefs[i].dflt);
        const bool hov = (mHoveredPill == i);
        const LLColor4 bg = on
            ? (hov ? LLColor4(0.11f, 0.25f, 0.42f, 0.94f) : LLColor4(0.05f, 0.14f, 0.26f, 0.90f))
            : (hov ? LLColor4(0.10f, 0.12f, 0.16f, 0.90f) : LLColor4(0.04f, 0.06f, 0.10f, 0.84f));
        const LLColor4 border = on
            ? LLColor4(0.38f, 0.78f, 1.0f, 0.92f)
            : LLColor4(0.55f, 0.62f, 0.72f, 0.55f);
        const LLColor4 fg = on
            ? LLColor4(0.95f, 0.98f, 1.0f, 1.0f)
            : LLColor4(0.76f, 0.82f, 0.88f, 0.92f);
        const LLColor4 ic = on
            ? (i == 0 ? LLColor4(0.42f, 0.90f, 0.78f, 1.f)
              : i == 1 ? LLColor4(0.56f, 0.84f, 1.f, 1.f)
              : i == 2 ? LLColor4(1.f, 0.82f, 0.34f, 1.f)
                       : LLColor4(0.68f, 0.78f, 1.f, 1.f))
            : LLColor4(0.62f, 0.68f, 0.76f, 0.80f);

        draw_rounded_box(mPills[i].rect, bg, border);
        drawPillIcon(i, (F32)(x + 11), (F32)(top - pill_h / 2), ic);
        font->renderUTF8(kDefs[i].label, 0, (F32)(x + pad_l), (F32)(top - pill_h / 2), fg,
                         LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        x += widths[i] + gap;
    }
}

bool WolfMapLive::clickControls(S32 x, S32 y)
{
    if (!active()) return false;
    for (int i = 0; i < 4; ++i)
    {
        if (mPills[i].rect.notEmpty() && mPills[i].rect.pointInRect(x, y) && mPills[i].setting)
        {
            const bool next = !setting_bool(mPills[i].setting, mPills[i].dflt);
            if (gSavedSettings.controlExists(mPills[i].setting))
            {
                gSavedSettings.setBOOL(mPills[i].setting, next);
            }
            if (i == 0)
            {
                WolfMapGlobe::instance().clearKeyedTiles();
            }
            return true;
        }
    }
    return false;
}

WolfMapLive::HitResult WolfMapLive::hitMarker(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y) const
{
    HitResult best;
    if (!active() || !mHaveData) return best;

    const WolfCoreMapApi* map_api = WolfCoreLoader::mapApi();
    const WolfCoreMapView cv = to_core_view(gv);
    const bool show_transit = setting_bool("WolfMapLiveTransit", true);
    const bool show_space   = setting_bool("WolfMapLiveSpace", false);
    const F32 hit_r2 = MARKER_HIT_R * MARKER_HIT_R;

    auto consider = [&](F32 sx, F32 sy, const LLVector3d& pos, const std::string& tip)
    {
        const F32 dx = sx - (F32)x;
        const F32 dy = sy - (F32)y;
        const F32 d2 = dx * dx + dy * dy;
        if (d2 <= hit_r2 && d2 < best.dist_sq)
        {
            best.found = true;
            best.dist_sq = d2;
            best.pos = pos;
            best.tip = tip;
        }
    };

    auto proj_view = [&](F64 gx, F64 gy, F64 alt_m, F32& sx, F32& sy) -> bool
    {
        if (gv.t > 0.f)
        {
            return project_pt(map_api, gv, cv, gx, gy, alt_m, sx, sy);
        }
        const LLVector3 p = view.globalPosToView(LLVector3d(gx, gy, alt_m));
        sx = p.mV[VX];
        sy = p.mV[VY];
        return true;
    };

    if (show_space)
    {
        for (const StationItem& st : mStations)
        {
            if (!stationVisible(st, gv.t)) continue;
            F32 sx, sy;
            if (!proj_view(st.gx, st.gy, st.gz, sx, sy)) continue;
            std::string tip = llformat("%s\nOrbital Station above %s (%.0f m)", st.name.c_str(), st.region.c_str(), st.gz);
            if (st.bases > 0) tip += llformat("\n%d active starbase%s", st.bases, st.bases == 1 ? "" : "s");
            if (st.wormhole) tip += "\nActive wormhole link";
            tip += "\nDouble-click to teleport to orbit";
            consider(sx, sy, LLVector3d(st.gx, st.gy, st.gz), tip);
        }
    }

    if (show_transit)
    {
        for (const AirportItem& ap : mAirports)
        {
            F32 sx, sy;
            if (!proj_view(ap.gx, ap.gy, 0.0, sx, sy)) continue;
            const std::string tip = llformat("%s\nAirport in %s (%.0f m)\nDouble-click to teleport",
                                             ap.name.c_str(), ap.region.c_str(), ap.gz);
            consider(sx, sy, LLVector3d(ap.gx, ap.gy, ap.gz), tip);
        }
        for (const TrainItem& tr : mTrains)
        {
            F64 tx, ty;
            trainPosNow(tr, tx, ty);
            F32 sx, sy;
            if (!proj_view(tx, ty, 0.0, sx, sy)) continue;
            std::string tip = llformat("%s (%s)\n%s — %s", tr.name.c_str(), tr.network.c_str(), tr.region.c_str(), tr.state.c_str());
            if (tr.state == "running" && tr.mph > 0) tip += llformat(" (%d mph)", tr.mph);
            if (!tr.next.empty()) tip += "\nNext stop: " + tr.next;
            consider(sx, sy, LLVector3d(tx, ty, 25.0), tip);
        }
    }

    return best;
}

bool WolfMapLive::hoverCursor(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y)
{
    mHoveredPill = -1;
    if (!active()) return false;
    for (int i = 0; i < 4; ++i)
    {
        if (mPills[i].rect.notEmpty() && mPills[i].rect.pointInRect(x, y))
        {
            mHoveredPill = i;
            gViewerWindow->setCursor(UI_CURSOR_HAND);
            return true;
        }
    }
    if (hitMarker(gv, view, x, y).found)
    {
        gViewerWindow->setCursor(UI_CURSOR_HAND);
        return true;
    }
    return false;
}

bool WolfMapLive::toolTipAt(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y, std::string& out_tip) const
{
    if (!active()) return false;
    for (int i = 0; i < 4; ++i)
    {
        if (mPills[i].rect.notEmpty() && mPills[i].rect.pointInRect(x, y) && mPills[i].tip)
        {
            out_tip = mPills[i].tip;
            return true;
        }
    }
    const HitResult h = hitMarker(gv, view, x, y);
    if (h.found)
    {
        out_tip = h.tip;
        return true;
    }
    return false;
}

bool WolfMapLive::clickMarker(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y, LLVector3d& out_pos) const
{
    const HitResult h = hitMarker(gv, view, x, y);
    if (!h.found) return false;
    out_pos = h.pos;
    return true;
}

bool WolfMapLive::doubleClickMarker(const WolfMapGlobe::View& gv, LLWorldMapView& view, S32 x, S32 y, LLVector3d& out_pos) const
{
    const HitResult h = hitMarker(gv, view, x, y);
    if (!h.found) return false;
    out_pos = h.pos;
    return true;
}
