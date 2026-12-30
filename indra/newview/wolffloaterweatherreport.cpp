/**
 * @file wolffloaterweatherreport.cpp
 * @brief WolfViewer: Jimmy's Weather Report. See wolffloaterweatherreport.h.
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

#include "wolffloaterweatherreport.h"

#include <cmath>
#include <ctime>

#include <boost/json.hpp>

#include "llagent.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "llenvironment.h"
#include "llframetimer.h"
#include "llsdjson.h"
#include "llsettingsdaycycle.h"
#include "lltextbox.h"
#include "llviewerregion.h"
#include "wolfenvironmentrender.h"   // [W92 ticket 460/] eclipticNorthAt
#include "wolfgrid.h"
#include "wolfregionweather.h"       // [W92 ticket 460/] autoEnvRealSky / autoEnvSkyTime
#include "wolfweather.h"

namespace
{
    // The same public read the Region / Estate tab makes (wolfautoenvironment.cpp API_URL).
    const char* API_URL = "https://wolfstorm.app/php/auto_environment.php";
    const F64 REFRESH_SECONDS = 30.0;

    std::string hhmm(time_t t)
    {
        struct tm g;
#if LL_WINDOWS
        gmtime_s(&g, &t);
#else
        gmtime_r(&t, &g);
#endif
        return llformat("%02d:%02d", g.tm_hour, g.tm_min);
    }

    std::string utc_text(S32 off)
    {
        const S32 a = off < 0 ? -off : off;
        std::string s = llformat("UTC%s%d", off < 0 ? "-" : "+", a / 3600);
        if ((a % 3600) / 60) s += llformat(":%02d", (a % 3600) / 60);
        return s;
    }

    std::string compass(F64 deg)
    {
        static const char* n[16] = { "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW" };
        return n[(S32)floor(fmod(deg + 11.25 + 360.0, 360.0) / 22.5) % 16];
    }

    /** [W92 ticket 460 2026-11-02] Where a body is, in region axes (+x east, +y north, +z up): "12° above the horizon,
     *  200° (SSW)". Azimuth from north, clockwise - Source: wolfautoenvironment.cpp azimuth_of(). */
    std::string body_position(const LLVector3& dir)
    {
        LLVector3 d = dir;
        d.normalize();
        const S32 elev = ll_round(asinf(llclamp(d.mV[VZ], -1.f, 1.f)) * RAD_TO_DEG);
        F32 az = atan2f(d.mV[VX], d.mV[VY]) * RAD_TO_DEG;
        if (az < 0.f) az += 360.f;
        const std::string where = elev > 0 ? llformat("%d° above the horizon", elev)
                                : elev < 0 ? llformat("%d° below the horizon", -elev)
                                           : std::string("on the horizon");
        return where + llformat(", %d° (%s)", ll_round(az) % 360, compass((F64)az).c_str());
    }

    /** [W92 ticket 460 2026-11-02] The moon's phase in words. Source: region_weather_lib.php rw_moon_phase() - the same bands
     *  (2 % / 98 % for new / full, quarters within 3 points of half). waxing: 1 waxing, 0 waning, -1 not known (a sky that
     *  is not a real place's has no waxing or waning, only the lit share it draws). */
    std::string moon_phase_words(F32 lit, S32 waxing)
    {
        if (lit < 0.02f) return "New moon";
        if (lit > 0.98f) return "Full moon";
        if (fabsf(lit - 0.5f) <= 0.03f) return waxing < 0 ? "Half moon" : (waxing ? "First quarter" : "Last quarter");
        if (lit < 0.5f) return waxing < 0 ? "Crescent" : (waxing ? "Waxing crescent" : "Waning crescent");
        return waxing < 0 ? "Gibbous" : (waxing ? "Waxing gibbous" : "Waning gibbous");
    }
}

WolfFloaterWeatherReport::WolfFloaterWeatherReport(const LLSD& key) : LLFloater(key)
{
}

bool WolfFloaterWeatherReport::postBuild()
{
    mReport = getChild<LLTextBox>("report");
    mSky = getChild<LLTextBox>("sky");
    mStatus = getChild<LLTextBox>("status");
    return true;
}

void WolfFloaterWeatherReport::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    mNextFetch = 0.0;
    mFetchedFor.clear();
}

void WolfFloaterWeatherReport::draw()
{
    LLViewerRegion* region = gAgent.getRegion();
    const std::string id = region ? region->getRegionID().asString() : std::string();
    const F64 now = LLFrameTimer::getTotalSeconds();
    if (!id.empty() && !mBusy && (id != mFetchedFor || now >= mNextFetch))
    {
        mNextFetch = now + REFRESH_SECONDS;
        fetch();
    }
    showSky();
    LLFloater::draw();
}

void WolfFloaterWeatherReport::fetch()
{
    LLViewerRegion* region = gAgent.getRegion();
    if (!region) return;
    // [WOLF GRID GATE 2026-10-17] Confirmed: right after a region change the lenient answer is still the last region's, so
    // nothing is sent until this region has said it is Wolf - draw() comes back next frame (mFetchedFor is left alone).
    // Off Wolf the refusal is recorded for this region (asked again at the next refresh) and the old report goes too.
    // [WOLF VISITOR SEES 2026-10-18] the report is the REGION's: a hypergrid visitor on a Wolf region reads it too, without a
    // session (auto_environment.php answers a GET for anyone; fetchCoro adds ours only for our own residents)
    if (!WolfGrid::isOnWolfRegionConfirmed())
    {
        if (!WolfGrid::showsWolfRegion())
        {
            // Nothing is asked off Wolf regions.
            mStatus->setText(std::string("The weather report is for Wolf Territories regions."));
            mReply = LLSD();
            mReport->setText(LLStringUtil::null);
            mSky->setText(LLStringUtil::null);
            mFetchedFor = region->getRegionID().asString();
        }
        return;
    }
    mBusy = true;
    const std::string id = region->getRegionID().asString();
    mFetchedFor = id;
    const LLHandle<LLFloater> h = getHandle();
    LLCoros::instance().launch("WolfWeatherReport", [h, id]() { fetchCoro(h, id); });
}

// static
void WolfFloaterWeatherReport::fetchCoro(LLHandle<LLFloater> handle, std::string region_id)
{
    // Source: wolfautoenvironment.cpp fetchCoro - the same verified options and identity headers.
    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
        std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfWeatherReport", LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
    LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
    options->setTimeout(20);
    LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
    headers->append(HTTP_OUT_HEADER_ACCEPT, "application/json");
    // [WOLF VISITOR SEES 2026-10-18] Only for our own residents: a hypergrid visitor's session belongs to another grid and is
    // not ours to send anywhere; the read is anonymous for them (as WolfRegionWeather::fetchCoro).
    if (WolfGrid::isOnWolfTerritoriesConfirmed())
    {
        headers->append("X-Wolf-Agent", gAgentID.asString());
        headers->append("X-Wolf-Session", gAgentSessionID.asString());
    }
    LLSD result = adapter->getRawAndSuspend(request, std::string(API_URL) + "?region=" + region_id, options, headers);
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(
        result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
    LLSD reply;
    if (result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
    {
        const LLSD::Binary& raw = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary();
        boost::system::error_code ec;
        boost::json::value v = boost::json::parse(std::string(raw.begin(), raw.end()), ec);
        if (!ec) reply = LlsdFromJson(v);
    }
    WolfFloaterWeatherReport* self = static_cast<WolfFloaterWeatherReport*>(handle.get());
    if (!self) return;
    self->mBusy = false;
    if (!status || !reply.isMap() || !reply["success"].asBoolean())
    {
        self->mStatus->setText("Could not read the weather: " + (reply.isMap() && reply.has("error") ? reply["error"].asString() : status.toString()));
        return;
    }
    self->show(reply);
}

void WolfFloaterWeatherReport::show(const LLSD& reply)
{
    mReply = reply;
    const LLSD& cfg = reply["config"];
    const LLSD& obs = reply["obs"];
    if (!cfg["enabled"].asBoolean())
    {
        mReport->setText(std::string("This region does not follow a real place's weather.\n\n"
                                     "The region owner can turn it on in World > Region Details > Wolf Environments > Real place."));
        mStatus->setText(std::string());
        return;
    }
    std::string t;
    t += "Weather for " + cfg["placeName"].asString() + ":\n";
    if (!obs.isMap())
    {
        t += "(no reading yet - it is fetched while someone is on the region)\n";
        mReport->setText(t);
        return;
    }
    t += (obs["condition"].asString().empty() ? std::string("Unknown") : obs["condition"].asString()) + "\n";
    if (obs.has("temperature") && obs["temperature"].isReal())
    {
        const F64 c = obs["temperature"].asReal();
        t += llformat("Temperature: %.1f °C (%.1f °F)\n", c, c * 9.0 / 5.0 + 32.0);
    }
    if (obs.has("humidity") && obs["humidity"].isReal()) t += llformat("Humidity: %d%%\n", (S32)llround(obs["humidity"].asReal()));
    if (obs.has("pressure") && obs["pressure"].isReal()) t += llformat("Pressure: %d hPa\n", (S32)llround(obs["pressure"].asReal()));
    if (obs.has("windSpeed") && obs["windSpeed"].isReal())
    {
        t += llformat("Wind: %.1f m/s", obs["windSpeed"].asReal());
        if (obs.has("windFrom") && obs["windFrom"].isReal())
            t += llformat(" from %d° (%s)", (S32)llround(obs["windFrom"].asReal()), compass(obs["windFrom"].asReal()).c_str());
        t += "\n";
    }
    const S32 off = cfg["utcOffset"].asInteger();
    t += "Local time there: " + hhmm(time(nullptr) + off) + " [" + utc_text(off) + "]\n";
    if (cfg.has("clockLabel") && cfg["clockLabel"].asString() != "Time there")
    {
        const S32 coff = cfg["clockUtcOffset"].asInteger();
        t += "The sky follows: " + cfg["clockLabel"].asString() + " (" + hhmm(time(nullptr) + coff) + ")\n";
    }
    t += "Source: MET Norway (yr.no), CC BY 4.0";
    // [CONVECTION 2026-10-14] auto_env_lib.php ae_add_convection: Open-Meteo's instability where MET has no thunder
    // data (observation thunderSource), credited as WolfStorm floater_wolf_weather_report.js:212 does (CC BY 4.0).
    if (obs["thunderSource"].asString() == "open-meteo") t += "; thunder and instability: Open-Meteo.com, CC BY 4.0";
    if (obs["stale"].asBoolean()) t += " - the last reading is old";
    mReport->setText(t);
    mStatus->setText(obs["fetchedAt"].asString().empty() ? std::string() : "Read " + obs["fetchedAt"].asString());
}

// The sky the region shows now: the region's day-cycle frame for this moment. WolfAutoEnvironment
// names each frame "AutoSkyNN <Jimmy's sky>" (DayLength 86400, DayOffset 0, so the cycle position
// is the UTC time of day). The sun and moon from the sky the viewer is drawing.
void WolfFloaterWeatherReport::showSky()
{
    std::string t;
    // [W92 ticket 460 2026-11-02] Jimmy: "i see only sun pos but no mention to moon". The sun and the moon the viewer DRAWS:
    // LLEnvironment::getSunDirection / getMoonDirection are the native sky's bodies when it draws, the EEP's otherwise
    // (llenvironment.cpp wolfNativeBodies). Was the EEP sky's sun only.
    LLSettingsSky::ptr_t sky = LLEnvironment::instance().getCurrentSky();
    LLVector3 sun, moon;
    if (sky)
    {
        sun = LLEnvironment::instance().getSunDirection();
        moon = LLEnvironment::instance().getMoonDirection();
        sun.normalize();
        moon.normalize();
        t += "Sun: " + body_position(sun);
    }
    const LLSD& cfg = mReply["config"];
    if (cfg.isMap() && cfg.has("lon"))
    {
        // Source: Jimmy's slave sunElevationDeg - solar time = UTC + longitude / 15.
        const time_t now = time(nullptr);
        F64 solar = fmod((F64)(now % 86400) / 3600.0 + cfg["lon"].asReal() / 15.0 + 48.0, 24.0);
        t += llformat("  |  solar time %.2fh", solar);
        t += cfg["lat"].asReal() < 0.0 ? "  |  southern hemisphere" : "  |  northern hemisphere";
    }
    if (sky)
    {
        // The lit share the disc is drawn with: (1 - cos elongation) / 2 (Meeus ch. 48; wolfautoenvironment.cpp "Sky here").
        const F32 lit = llclamp((1.f - sun * moon) * 0.5f, 0.f, 1.f);
        // Waxing while the moon is east of the sun along the ecliptic (WolfAstronomy.cs Compute: Norm360(moonLon - sunLon)
        // < 180): sun x moon points to the ecliptic north pole. The pole is the one the real moon's disc is turned by
        // (wolfenvironmentrender.cpp lunarNorthAt at autoEnvSkyTime), so only on a real place's sky.
        S32 waxing = -1;
        if (WolfRegionWeather::instance().autoEnvRealSky())
        {
            const LLVector3 pole = WolfEnvironmentRender::eclipticNorthAt(WolfRegionWeather::instance().autoEnvSkyTime());
            waxing = ((sun % moon) * pole) > 0.f ? 1 : 0;
        }
        t += "\nMoon: " + body_position(moon)
           + llformat("  |  %s, %d%% lit", moon_phase_words(lit, waxing).c_str(), ll_round(lit * 100.f));
    }
    std::string using_sky;
    LLSettingsDay::ptr_t day = LLEnvironment::instance().getCurrentDay();
    if (day)
    {
        const LLSettingsDay::CycleTrack_t& track = day->getCycleTrackConst(1);
        const F32 frac = (F32)((F64)(time(nullptr) % 86400) / 86400.0);
        LLSettingsBase::ptr_t best;
        for (const auto& kv : track)
        {
            if ((F32)kv.first <= frac) best = kv.second;
        }
        if (!best && !track.empty()) best = track.rbegin()->second;
        std::string name;
        if (best)
        {
            name = best->getName();
        }
        if (name.empty())
        {
            const LLSD settings = day->getSettings();
            const LLSD tracks = settings["tracks"];
            if (tracks.isArray() && tracks.size() > 1 && tracks[1].isArray())
            {
                bool found = false;
                F32 best_key = -1.f;
                std::string last_name;
                for (LLSD::array_const_iterator it = tracks[1].beginArray(); it != tracks[1].endArray(); ++it)
                {
                    if (!it->isMap() || !(*it).has("key_name")) continue;
                    const F32 k = (F32)(*it)["key_keyframe"].asReal();
                    const std::string kn = (*it)["key_name"].asString();
                    last_name = kn;
                    if (k <= frac && k >= best_key)
                    {
                        best_key = k;
                        name = kn;
                        found = true;
                    }
                }
                if (!found && !last_name.empty())
                {
                    name = last_name;
                }
            }
        }
        const size_t sp = name.find(' ');
        if (name.rfind("AutoSky", 0) == 0)
        {
            using_sky = sp != std::string::npos ? name.substr(sp + 1) : std::string("the earlier look (no weather code yet)");
        }
        else if (WolfRegionWeather::instance().autoEnvRealSky() && day->getName() == "Wolf Environment")
        {
            using_sky = "Wolf Environment (automatic weather sky)";
        }
    }
    t += "\nSky in use: " + (using_sky.empty() ? std::string("not the automatic sky (the region or parcel has its own)") : using_sky);
    if (WolfWeather::instance().activeProfile().mAurora > 0)
        t += llformat("\nAurora level: %d%%", WolfWeather::instance().activeProfile().mAurora);
    else
        t += "\nAurora: none tonight";
    mSky->setText(t);
}
