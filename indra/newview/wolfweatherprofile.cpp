/**
 * @file wolfweatherprofile.cpp
 * @brief WolfViewer: the weather profile — mirror of wolfstorm/js/world/weather_profile.js.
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

#include "wolfweatherprofile.h"

// strtol / tolower. The Linux precompiled header happens to pull these in; relying on that is
// how a file builds on one platform and not another.
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "llstring.h"

namespace
{
    // Source: weather_profile.js LEVELS — four stops, not the design's three, because the
    // engine and the "wolfrain<N>" script keyword have always had four and showing three would
    // make level 4 unreachable from the tab.
    struct LevelRow { const char* mRain; const char* mSnow; const char* mDust; const char* mDensity; };
    const LevelRow LEVELS[5] = {
        { "",              "",            "",             ""                },
        { "Light Drizzle", "Light Snow",  "Light Dust",   "Low density"     },
        { "Medium Rain",   "Snow",        "Blowing Sand", "Medium density"  },
        { "Heavy Rain",    "Heavy Snow",  "Heavy Sand",   "High density"    },
        { "Torrential",    "Blizzard",    "Sandstorm",    "Maximum density" },
    };

    S32 clamp_int(S32 v, S32 lo, S32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

    /// An LLSD field that may be absent: absent keeps `dflt`, never becomes 0.
    S32 sd_int(const LLSD& sd, const char* key, S32 dflt)
    {
        return (sd.has(key) && sd[key].isDefined()) ? sd[key].asInteger() : dflt;
    }
    bool sd_bool(const LLSD& sd, const char* key, bool dflt)
    {
        return (sd.has(key) && sd[key].isDefined()) ? sd[key].asBoolean() : dflt;
    }
    std::string sd_str(const LLSD& sd, const char* key, const std::string& dflt)
    {
        if (!sd.has(key) || !sd[key].isDefined()) return dflt;
        const std::string s = sd[key].asString();
        return s.empty() ? dflt : s;
    }

    bool in_list(const std::vector<WolfWeatherProfile::Preset>& list, const std::string& id)
    {
        for (const auto& p : list) { if (id == p.mId) return true; }
        return false;
    }
}

// ═══════════════════════════════════════════════════════════════════════════════════════════
// colours
// ═══════════════════════════════════════════════════════════════════════════════════════════

// static
LLColor4 WolfWeatherProfile::neutralColor(Kind k)
{
    // <WolfViewer 2026-10-06> #808080 for both - weather_profile.js NEUTRAL. Jimmy Olsen: rain and
    // snow at (0.5, 0.5, 0.5) look most like real life; Paul: "rain and snow DEFAULT to that
    // colour". Was rain #aaccff, snow #ffffff.
    // [t706 2026-11-10] Snow is white again (#ffffff, its colour before 10-06); rain stays #808080. Jimmy Olsen, TROMSO
    // at night: "For rain its ok being light grey.. but for snow, maybe make it white?". Snow is LIT, not emissive
    // (wolfweather.cpp emit(): no LL_PART_EMISSIVE_MASK; llvopartgroup.cpp:361-367 / :647 give it the alpha pass's
    // sun, moon and ambient light), so this is the flake's albedo: a 0.5 flake was half as bright as the sky light that
    // reaches it and read as dark specks against the night sky; a white one takes that light as it is - white by day,
    // as dim as everything else at night, never glowing.
    if (k == SNOW) return LLColor4(1.f, 1.f, 1.f, 1.f);
    if (k == DUST) return LLColor4(0xd2 / 255.f, 0xa8 / 255.f, 0x6e / 255.f, 1.f);
    return LLColor4(0x80 / 255.f, 0x80 / 255.f, 0x80 / 255.f, 1.f);
}

// static
std::string WolfWeatherProfile::colorToHex(const LLColor4& c)
{
    auto byte = [](F32 v) -> S32 { return clamp_int((S32)llround(v * 255.f), 0, 255); };
    return llformat("#%02x%02x%02x", byte(c.mV[VRED]), byte(c.mV[VGREEN]), byte(c.mV[VBLUE]));
}

// static
LLColor4 WolfWeatherProfile::colorFromHex(const std::string& hex, const LLColor4& dflt)
{
    if (hex.size() != 7 || hex[0] != '#') return dflt;
    for (size_t i = 1; i < 7; ++i)
    {
        const char c = (char)tolower(hex[i]);
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return dflt;
    }
    const S32 v = (S32)strtol(hex.c_str() + 1, nullptr, 16);
    return LLColor4(((v >> 16) & 0xff) / 255.f, ((v >> 8) & 0xff) / 255.f, (v & 0xff) / 255.f, 1.f);
}

LLColor4 WolfWeatherProfile::drawColor() const
{
    const LLColor4 base = neutralColor(mKind);
    const F32 t = (F32)clamp_int(mTintAmount, TINT_MIN, TINT_MAX) / 100.f;
    const F32 k = (F32)clamp_int(mBrightness, BRIGHTNESS_MIN, BRIGHTNESS_MAX) / 100.f;
    return LLColor4((base.mV[VRED]   + (mTint.mV[VRED]   - base.mV[VRED])   * t) * k,
                    (base.mV[VGREEN] + (mTint.mV[VGREEN] - base.mV[VGREEN]) * t) * k,
                    (base.mV[VBLUE]  + (mTint.mV[VBLUE]  - base.mV[VBLUE])  * t) * k,
                    1.f);
}

// ═══════════════════════════════════════════════════════════════════════════════════════════
// names
// ═══════════════════════════════════════════════════════════════════════════════════════════

// static
const char* WolfWeatherProfile::kindName(Kind k)
{
    switch (k) { case RAIN: return "rain"; case SNOW: return "snow"; case DUST: return "dust"; default: return "clear"; }
}

// static
WolfWeatherProfile::Kind WolfWeatherProfile::kindFromName(const std::string& s)
{
    std::string l(s);
    LLStringUtil::toLower(l);
    if (l == "rain") return RAIN;
    if (l == "snow") return SNOW;
    if (l == "dust") return DUST;
    return CLEAR;
}

// static
std::string WolfWeatherProfile::levelLabel(Kind k, S32 level)
{
    const LevelRow& r = LEVELS[clamp_int(level, 1, 4)];
    return (k == SNOW) ? r.mSnow : (k == DUST) ? r.mDust : r.mRain;
}

// static
std::string WolfWeatherProfile::levelDensity(S32 level)
{
    return LEVELS[clamp_int(level, 1, 4)].mDensity;
}

// ═══════════════════════════════════════════════════════════════════════════════════════════
// validation and transport
// ═══════════════════════════════════════════════════════════════════════════════════════════

void WolfWeatherProfile::clampAll()
{
    mLevel      = clamp_int(mLevel, 1, 4);
    mBrightness = clamp_int(mBrightness, BRIGHTNESS_MIN, BRIGHTNESS_MAX);
    mTintAmount = clamp_int(mTintAmount, TINT_MIN, TINT_MAX);
    mMoveSpeed  = clamp_int(mMoveSpeed, MOVE_MIN, MOVE_MAX);
    mDensity    = clamp_int(mDensity, DENSITY_MIN, DENSITY_MAX);
    mVelocity   = clamp_int(mVelocity, VELOCITY_MIN, VELOCITY_MAX);
    mSize       = clamp_int(mSize, PSIZE_MIN, PSIZE_MAX);
    mVolume     = clamp_int(mVolume, VOLUME_MIN, VOLUME_MAX);
    mAurora     = clamp_int(mAurora, AURORA_MIN, AURORA_MAX);   // Source: weather_profile.js normalise()
    mFog        = clamp_int(mFog, FOG_MIN, FOG_MAX);   // Source: weather_profile.js normalise()
    if (!in_list(soundPresets(), mSoundPreset)) mSoundPreset = "thunder";
    if (!in_list(soundLayers(), mSoundLayer))   mSoundLayer  = "soft";
    if (!in_list(auroraColors(), mAuroraColor)) mAuroraColor = "green";   // Source: weather_profile.js normalise()
}

void WolfWeatherProfile::fromLLSD(const LLSD& sd)
{
    if (!sd.isMap()) return;
    // A null / absent kind is "the region has no opinion" and is NOT turned into clear here;
    // the caller decides what an opinionless region means. An explicit "clear" is a choice.
    if (sd.has("kind") && sd["kind"].isDefined() && !sd["kind"].asString().empty())
    {
        mKind = kindFromName(sd["kind"].asString());
    }
    mLevel       = sd_int(sd, "level", mLevel);
    mEnabled     = sd_bool(sd, "enabled", mEnabled);
    mBrightness  = sd_int(sd, "brightness", mBrightness);
    mTint        = colorFromHex(sd_str(sd, "tintColor", colorToHex(mTint)), mTint);
    mTintAmount  = sd_int(sd, "tintAmount", mTintAmount);
    mMoveSpeed   = sd_int(sd, "moveSpeed", mMoveSpeed);
    mDensity     = sd_int(sd, "density", mDensity);
    mVelocity    = sd_int(sd, "velocity", mVelocity);
    mSize        = sd_int(sd, "size", mSize);
    mSound       = sd_bool(sd, "sound", mSound);
    mVolume      = sd_int(sd, "volume", mVolume);
    mAurora      = sd_int(sd, "aurora", mAurora);
    mAuroraColor = sd_str(sd, "auroraColor", mAuroraColor);   // Source: weather_profile.js normalise()
    // <WolfViewer 2026-10-12> [WOLF AURORA] Source: weather_profile.js normalise() auroraReal - a
    // payload without one (or a malformed one) has no live data
    if (sd.has("auroraReal"))
    {
        const LLSD& r = sd["auroraReal"];
        AuroraLive live;
        if (r.isMap() && r.has("flux") && r["flux"].isArray() && r["flux"].size() == 24
            && r.has("startKm") && r.has("stepKm") && r["stepKm"].asReal() > 0.0)
        {
            live.mValid = true;
            for (S32 i = 0; i < 24; ++i)
            {
                const F32 f = (F32)r["flux"][i].asReal();
                live.mFlux[i] = std::isfinite(f) ? llclamp(f, 0.f, 1000.f) : 0.f;
            }
            live.mStartKm = (F32)r["startKm"].asReal();
            live.mStepKm  = (F32)r["stepKm"].asReal();
            live.mBearing = (F32)r["bearing"].asReal();
            live.mMLat    = llclamp(fabsf((F32)r["mlat"].asReal()), 0.f, 90.f);
            live.mKp      = (r.has("kp") && (r["kp"].isReal() || r["kp"].isInteger())) ? llclamp((F32)r["kp"].asReal(), 0.f, 9.f) : -1.f;
            live.mHide    = llclamp((F32)r["hide"].asReal(), 0.f, 100.f);
        }
        mAuroraLive = live;
    }
    mFog         = sd_int(sd, "fog", mFog);   // Source: weather_profile.js normalise(); a row from before the column existed has no key and keeps 0
    mSoundPreset = sd_str(sd, "soundPreset", mSoundPreset);
    mSoundLayer  = sd_str(sd, "soundLayer", mSoundLayer);
    clampAll();
}

LLSD WolfWeatherProfile::toLLSD() const
{
    LLSD sd;
    sd["kind"]        = kindName(mKind);
    sd["level"]       = mLevel;
    sd["enabled"]     = mEnabled;
    sd["brightness"]  = mBrightness;
    sd["tintColor"]   = colorToHex(mTint);
    sd["tintAmount"]  = mTintAmount;
    sd["moveSpeed"]   = mMoveSpeed;
    sd["density"]     = mDensity;
    sd["velocity"]    = mVelocity;
    sd["size"]        = mSize;
    sd["sound"]       = mSound;
    sd["volume"]      = mVolume;
    sd["aurora"]      = mAurora;
    sd["auroraColor"] = mAuroraColor;   // Source: weather_profile.js toJSON()
    sd["fog"]         = mFog;   // Source: weather_profile.js toJSON()
    sd["soundPreset"] = mSoundPreset;
    sd["soundLayer"]  = mSoundLayer;
    return sd;
}

// Source: weather_profile.js fogVisibility() - 2000 * 0.02^(fog/100) metres, never under
// FOG_MIN_VISIBILITY_M (2026-10-04).
F32 WolfWeatherProfile::fogVisibility(S32 fog)
{
    const S32 f = clamp_int(fog, FOG_MIN, FOG_MAX);
    return f <= 0 ? 0.f : llmax(FOG_MIN_VISIBILITY_M, 2000.f * powf(0.02f, (F32)f / 100.f));
}

bool WolfWeatherProfile::operator==(const WolfWeatherProfile& o) const
{
    return mKind == o.mKind && mLevel == o.mLevel && mEnabled == o.mEnabled
        && mBrightness == o.mBrightness && mTintAmount == o.mTintAmount
        && colorToHex(mTint) == colorToHex(o.mTint)
        && mMoveSpeed == o.mMoveSpeed && mDensity == o.mDensity
        && mVelocity == o.mVelocity && mSize == o.mSize
        && mSound == o.mSound && mVolume == o.mVolume
        && mSoundPreset == o.mSoundPreset && mSoundLayer == o.mSoundLayer
        && mAurora == o.mAurora && mAuroraColor == o.mAuroraColor   // Source: weather_profile.js equal()
        && mFog == o.mFog;   // Source: weather_profile.js equal() - without it a fog-only edit never lights Apply
}

// ═══════════════════════════════════════════════════════════════════════════════════════════
// presets — the same eight as weather_profile.js PRESETS, field for field
// ═══════════════════════════════════════════════════════════════════════════════════════════

// static
const std::vector<WolfWeatherProfile::Preset>& WolfWeatherProfile::presets()
{
    static const std::vector<Preset> sPresets = {
        { "clear",        "Clear Skies"   },
        { "drizzle",      "Light Drizzle" },
        { "steady",       "Steady Rain"   },
        { "downpour",     "Heavy Rain"    },
        { "thunderstorm", "Thunderstorm"  },
        { "lightsnow",    "Light Snow"    },
        { "snowfall",     "Snowfall"      },
        { "heavysnow",    "Heavy Snow"    },
        { "blizzard",     "Blizzard"      },
        { "sanddust",     "Sand / Dust"   },
        { "sandstorm",    "Sandstorm"     },
    };
    return sPresets;
}

// static
const std::vector<WolfWeatherProfile::Preset>& WolfWeatherProfile::soundPresets()
{
    static const std::vector<Preset> sList = {
        { "none",    "No ambience"   },
        { "thunder", "Thunderstorms" },
        { "steady",  "Steady Rain"   },
        { "wind",    "Wind"          },
        { "distant", "Distant Storm" },
    };
    return sList;
}

// static
const std::vector<WolfWeatherProfile::Preset>& WolfWeatherProfile::soundLayers()
{
    static const std::vector<Preset> sList = {
        { "none",   "Silent"       },
        { "soft",   "Soft Patter"  },
        { "heavy",  "Heavy Patter" },
        { "leaves", "On Leaves"    },
        { "water",  "On Water"     },
    };
    return sList;
}

// Source: weather_profile.js AURORA_COLORS - same ids, same order (the order IS the shader's palette index).
const std::vector<WolfWeatherProfile::Preset>& WolfWeatherProfile::auroraColors()
{
    static const std::vector<Preset> list = {
        { "green",  "Green (natural)" }, { "red", "Red" }, { "purple", "Purple" },
        { "blue",   "Blue" },  { "pink", "Pink" }, { "multi", "Multi-coloured" },
        { "real",   "Real sky (live space weather)" },   // <WolfViewer 2026-10-12/> [WOLF AURORA]
    };
    return list;
}

S32 WolfWeatherProfile::auroraColorMode(const std::string& id)
{
    const std::vector<Preset>& list = auroraColors();
    for (size_t i = 0; i < list.size(); ++i) if (list[i].mId == id) return (S32)i;
    return 0;
}

// static
WolfWeatherProfile WolfWeatherProfile::applyPreset(const WolfWeatherProfile& base,
                                                   const std::string& id)
{
    WolfWeatherProfile p = base;
    // Source: weather_profile.js applyPreset - a preset is a COMPLETE sky: one that does not
    // mention fog means no fog, not "whatever fog was there before".
    p.mFog = 0;
    p.mAurora = 0;
    p.mAuroraColor = "green";
    auto set = [&p](Kind kind, S32 level, S32 bright, const char* hex, S32 tintAmt, S32 move,
                    S32 density, S32 velocity, S32 size, bool sound, S32 vol,
                    const char* amb, const char* near_layer)
    {
        p.mKind = kind; p.mLevel = level; p.mEnabled = true;
        p.mBrightness = bright; p.mTint = colorFromHex(hex, neutralColor(kind));
        p.mTintAmount = tintAmt; p.mMoveSpeed = move;
        p.mDensity = density; p.mVelocity = velocity; p.mSize = size;
        p.mSound = sound; p.mVolume = vol;
        p.mSoundPreset = amb; p.mSoundLayer = near_layer;
    };

    if (id == "clear")
    {
        p.mKind = CLEAR; p.mLevel = 2; p.mEnabled = true; p.mSound = false;
    }
    else if (id == "drizzle")      set(RAIN, 1, 100, "#808080", 100,  40,  90,  85,  90, true, 40, "steady",  "soft");
    else if (id == "steady")       set(RAIN, 2, 100, "#808080", 100,  60, 100, 100, 100, true, 60, "steady",  "soft");
    else if (id == "downpour")     set(RAIN, 3, 100, "#808080", 100, 110, 130, 120, 115, true, 75, "steady",  "heavy");
    else if (id == "thunderstorm") set(RAIN, 4, 100, "#808080", 100, 180, 170, 140, 120, true, 85, "thunder", "heavy");
    else if (id == "lightsnow")    set(SNOW, 1, 100, "#ffffff", 100,  50,  90,  80, 100, true, 30, "wind",    "none");
    else if (id == "snowfall")     set(SNOW, 2, 100, "#ffffff", 100,  70, 110, 100, 110, true, 40, "wind",    "none");
    else if (id == "heavysnow")  { set(SNOW, 3, 100, "#ffffff", 100, 220, 175, 130, 115, true, 60, "wind",    "none"); p.mFog = 18; }
    else if (id == "blizzard")   { set(SNOW, 4, 100, "#ffffff", 100, 600, 300, 160, 120, true, 80, "wind",    "none"); p.mFog = 45; }
    else if (id == "sanddust")   { set(DUST, 2, 100, "#d2a86e", 100, 525, 220, 140, 115, true, 55, "wind",    "none"); p.mFog = 28; }
    else if (id == "sandstorm")  { set(DUST, 4, 100, "#d2a86e", 100, 975, 420, 230, 145, true, 85, "wind",    "none"); p.mFog = 72; }
    // Source: weather_profile.js PRESETS mist / thickfog - fog on its own: CLEAR means nothing
    // falling, not no weather.
    else if (id == "mist")       { p.mKind = CLEAR; p.mLevel = 2; p.mEnabled = true; p.mSound = false; p.mFog = 30; }
    else if (id == "thickfog")   { p.mKind = CLEAR; p.mLevel = 2; p.mEnabled = true; p.mSound = false; p.mFog = 80; }
    // Source: weather_profile.js PRESETS aurora / aurorastorm
    else if (id == "aurora")      { p.mKind = CLEAR; p.mLevel = 2; p.mEnabled = true; p.mSound = false; p.mAurora = 70; }
    else if (id == "aurorastorm") { p.mKind = CLEAR; p.mLevel = 2; p.mEnabled = true; p.mSound = false; p.mAurora = 100; p.mAuroraColor = "multi"; }
    else return base;

    p.clampAll();
    return p;
}

// ═══════════════════════════════════════════════════════════════════════════════════════════
// the prim-description form — what a script writes and a builder can type
// ═══════════════════════════════════════════════════════════════════════════════════════════

namespace
{
    /// The integer after "key=" in a description, or `dflt` when the key is absent or unreadable.
    S32 desc_int(const std::string& s, const char* key, S32 dflt)
    {
        const std::string k = std::string(key) + "=";
        const size_t at = s.find(k);
        if (at == std::string::npos) return dflt;
        size_t i = at + k.size();
        bool neg = false;
        if (i < s.size() && s[i] == '-') { neg = true; ++i; }
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return dflt;
        S32 v = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i] - '0'); ++i; }
        return neg ? -v : v;
    }

    /// The word after "key=", up to the next space, or "" when absent.
    std::string desc_word(const std::string& s, const char* key)
    {
        const std::string k = std::string(key) + "=";
        const size_t at = s.find(k);
        if (at == std::string::npos) return std::string();
        const size_t start = at + k.size();
        size_t end = s.find(' ', start);
        if (end == std::string::npos) end = s.size();
        return s.substr(start, end - start);
    }
}

bool WolfWeatherProfile::fromDescription(const std::string& lower)
{
    if (lower.empty()) return false;
    const size_t clear_at     = lower.find("wolfclear");
    const size_t rain_at      = lower.find("wolfrain");
    const size_t sandstorm_at = lower.find("wolfsandstorm");
    const size_t dust_at      = lower.find("wolfdust");
    const size_t snow_at      = lower.find("wolfsnow");
    if (clear_at == std::string::npos && rain_at == std::string::npos
        && sandstorm_at == std::string::npos && dust_at == std::string::npos
        && snow_at == std::string::npos)
    {
        return false;
    }

    // Precedence: wolfclear > wolfrain > wolfsandstorm > wolfdust > wolfsnow (mirrors weather_profile.js).
    size_t keyword_end;
    S32 default_level = 2;
    if (clear_at != std::string::npos)
    {
        mKind = CLEAR;
        keyword_end = clear_at + 9;         // strlen("wolfclear")
    }
    else if (rain_at != std::string::npos)
    {
        mKind = RAIN;
        keyword_end = rain_at + 8;          // strlen("wolfrain")
    }
    else if (sandstorm_at != std::string::npos)
    {
        mKind = DUST;
        keyword_end = sandstorm_at + 13;    // strlen("wolfsandstorm")
        default_level = 4;
    }
    else if (dust_at != std::string::npos)
    {
        mKind = DUST;
        keyword_end = dust_at + 8;          // strlen("wolfdust")
    }
    else
    {
        mKind = SNOW;
        keyword_end = snow_at + 8;          // strlen("wolfsnow")
    }

    // "wolfrain3" -> 3; "wolfrain" alone -> 2 (moderate); "wolfsandstorm" alone -> 4. A space is allowed between.
    if (mKind != CLEAR)
    {
        size_t i = keyword_end;
        while (i < lower.size() && lower[i] == ' ') ++i;
        mLevel = (i < lower.size() && lower[i] >= '1' && lower[i] <= '4') ? (lower[i] - '0') : default_level;
    }

    mBrightness = desc_int(lower, "bright", mBrightness);
    mTintAmount = desc_int(lower, "tint",   mTintAmount);
    mMoveSpeed  = desc_int(lower, "move",   mMoveSpeed);
    mDensity    = desc_int(lower, "dens",   mDensity);
    mVelocity   = desc_int(lower, "vel",    mVelocity);
    mSize       = desc_int(lower, "size",   mSize);
    mVolume     = desc_int(lower, "vol",    mVolume);
    mAurora     = desc_int(lower, "aurora", mAurora);
    const std::string acol = desc_word(lower, "acol");   // Source: weather_profile.js fromDescription word('acol')
    if (!acol.empty()) mAuroraColor = acol;   // Source: weather_profile.js fromDescription num('aurora')
    mFog        = desc_int(lower, "fog",    mFog);      // Source: weather_profile.js fromDescription num('fog')

    const std::string col = desc_word(lower, "col");
    // [t706 2026-11-10] Source: weather_profile.js fromDescription - tintColor: word('col') || NEUTRAL[kind]. Without a
    // col= the colour is the kind's neutral one, so a plain "wolfsnow" prim falls white (neutralColor), not the #808080
    // the member starts at.
    mTint = col.empty() ? neutralColor(mKind) : colorFromHex(col, neutralColor(mKind));
    const std::string amb = desc_word(lower, "amb");
    if (!amb.empty()) mSoundPreset = amb;
    const std::string nr = desc_word(lower, "near");
    if (!nr.empty()) mSoundLayer = nr;
    const std::string snd = desc_word(lower, "snd");
    if (snd == "on") mSound = true; else if (snd == "off") mSound = false;

    mEnabled = true;
    // Clamped, not refused: a description is somewhere people type words, not an API call.
    clampAll();
    return true;
}
