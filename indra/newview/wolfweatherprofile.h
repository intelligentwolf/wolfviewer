/**
 * @file wolfweatherprofile.h
 * @brief WolfViewer: one weather setting, whole — the C++ side of the weather profile.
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

#ifndef WOLF_WEATHER_PROFILE_H
#define WOLF_WEATHER_PROFILE_H

#include <string>
#include <vector>

#include "v4color.h"
#include "llsd.h"

/**
 * The eleven numbers About Land > Weather sets, the grid stores (grid.weather) and the particle
 * systems and the weather sound read.
 *
 * Source: wolfstorm/js/world/weather_profile.js — the SAME field names, ranges and defaults.
 * The two viewers talk to one API and must not disagree about what "density 130" means, so this
 * is a deliberate mirror rather than a parallel invention. Change one, change the other.
 *
 * EVERY FIELD IS AN INTEGER. Percents, except mMoveSpeed which is hundredths (60 = 0.60 m/s of
 * lateral drift). Floats crossing C++, JSON, PHP and MySQL invite four different roundings.
 */
struct WolfWeatherProfile
{
    enum Kind { CLEAR = 0, RAIN = 1, SNOW = 2, DUST = 3 };

    Kind        mKind        = CLEAR;
    /// 1..4 — the same digit a script writes as "wolfrain3" in a prim description.
    S32         mLevel       = 2;
    bool        mEnabled     = false;

    S32         mBrightness  = 100;     ///< 0..200 %, scales the precipitation's lit colour (2026-10-06: was 75)
    LLColor4    mTint        = LLColor4(0x80 / 255.f, 0x80 / 255.f, 0x80 / 255.f, 1.f);   ///< #808080 (2026-10-06: was #aaccff)
    S32         mTintAmount  = 100;     ///< 0..100 %, how far to the tint from the kind's neutral
    S32         mMoveSpeed   = 60;      ///< 0..1000 hundredths of a m/s of lateral drift
    S32         mDensity     = 100;     ///< 10..4000 % of the level's particle count
    S32         mVelocity    = 100;     ///< 10..1000 % of the level's fall speed
    S32         mSize        = 100;     ///< 10..1000 % of the particle's own width

    bool        mSound       = true;
    S32         mVolume      = 60;      ///< 0..100 %
    std::string mSoundPreset = "thunder";   ///< the ambience bed  (see WolfWeatherSound)
    std::string mSoundLayer  = "soft";      ///< the near layer
    // <WolfViewer 2026-09-18> Source: weather_profile.js DEFAULTS.fog / RANGE.fog. Thick air,
    // 0..100 %, 0 = none. INDEPENDENT of mKind: fog with rain, with snow, or alone under CLEAR.
    // What a number means is a visibility in metres - fogVisibility().
    S32         mFog         = 0;
    // <WolfViewer 2026-09-18> Source: weather_profile.js DEFAULTS.aurora / RANGE.aurora. The
    // northern lights, 0..100 %, 0 = none; NIGHT ONLY (WolfWeather::auroraAmount fades it with the
    // daylight) and independent of mKind. 35 faint arc, 70 bright curtains, 100 a storm overhead.
    S32         mAurora      = 0;
    // <WolfViewer 2026-09-18> Source: weather_profile.js AURORA_COLORS - green (the default),
    // red, purple, blue, pink, multi. auroraColorMode() is what the shader gets.
    std::string mAuroraColor = "green";
    // <WolfViewer 2026-10-12> [WOLF AURORA] 'real': the live space weather at the region's real place
    // (php/auto_env_lib.php ae_aurora_real: NOAA SWPC OVATION along the magnetic meridian, Kp, the
    // dipole latitude). Sent by the grid, never posted back (toLLSD), not part of operator== (as
    // weather_profile.js equal()). Source: weather_profile.js normalise() auroraReal.
    struct AuroraLive
    {
        bool mValid = false;
        F32  mFlux[24] = {};      ///< erg cm^-2 s^-1 at footpoint distances mStartKm + i x mStepKm (poleward +)
        F32  mStartKm = 0.f, mStepKm = 0.f;
        F32  mBearing = 0.f;      ///< degrees east of north to the geomagnetic pole
        F32  mMLat = 0.f;         ///< centred-dipole latitude, degrees (absolute)
        F32  mKp = -1.f;          ///< planetary K index now; < 0 = unknown
        F32  mHide = 0.f;         ///< 0..100 % of the sky's low/medium cloud (auto environment)
    };
    AuroraLive  mAuroraLive;

    // ── ranges, shared by the clamp and the XUI sliders ─────────────────────────────────────
    static constexpr S32 BRIGHTNESS_MIN = 0,  BRIGHTNESS_MAX = 200;
    static constexpr S32 TINT_MIN       = 0,  TINT_MAX       = 100;
    static constexpr S32 MOVE_MIN       = 0,  MOVE_MAX       = 1000;
    static constexpr S32 DENSITY_MIN    = 10, DENSITY_MAX    = 4000;   // Source: weather_profile.js RANGE.density (1000 until 2026-09-18)
    static constexpr S32 VELOCITY_MIN   = 10, VELOCITY_MAX   = 1000;
    // NOT SIZE_MIN / SIZE_MAX: <stdint.h> defines SIZE_MAX, so those names expand to a
    // numeric constant here and the declaration does not compile.
    static constexpr S32 PSIZE_MIN      = 10, PSIZE_MAX      = 1000;
    static constexpr S32 VOLUME_MIN     = 0,  VOLUME_MAX     = 100;
    static constexpr S32 AURORA_MIN     = 0,  AURORA_MAX     = 100;   // Source: weather_profile.js RANGE.aurora
    static constexpr S32 FOG_MIN        = 0,  FOG_MAX        = 100;   // Source: weather_profile.js RANGE.fog

    /** Force every field into range. Called after anything that came from outside this process. */
    void clampAll();

    /** Read a payload from php/weather.php (or a preset notecard). Missing fields keep the
        DEFAULTS, never zero — a profile written before a field existed must not arrive with
        brightness 0 and a black sky. */
    void fromLLSD(const LLSD& sd);
    /** The POST body / notecard form: exactly the JSON keys weather_profile.js uses. */
    LLSD toLLSD() const;

    /**
     * The colour the particles are actually drawn in: the kind's neutral colour moved
     * mTintAmount percent of the way to mTint, then scaled by mBrightness. The one place that
     * arithmetic lives, so the tab's swatch and the falling rain cannot drift apart.
     * Source: weather_profile.js drawColor().
     */
    LLColor4 drawColor() const;

    /**
     * Source: weather_profile.js fogVisibility(). What a fog number MEANS: how far you can see,
     * metres. 2000 * 0.02^(fog/100): 25 -> ~752, 50 -> ~283, 75 -> ~106, 100 -> 40. A geometric
     * scale, because the eye reads visibility in ratios. Returns 0 for "no fog" (mFog <= 0) -
     * the JS returns Infinity; callers test mFog first.
     */
    static F32 fogVisibility(S32 fog);
    // <WolfViewer 2026-10-04> Paul: "it should never be so dark you can't see anything". The
    // thickest fog still lets you see this far (fog 100 was 40 m: in Jimmy's Weather's real London
    // fog at night everything past a few metres went black). A visual calibration, not a
    // measurement. Source: weather_profile.js FOG_MIN_VISIBILITY_M, same value.
    static constexpr F32 FOG_MIN_VISIBILITY_M = 150.f;


    /** The neutral colour of a kind, before the tint moves it. #808080 for rain (2026-10-06), #ffffff for snow (t706 2026-11-10), #d2a86e for dust (#1426). */
    static LLColor4 neutralColor(Kind k);

    static const char* kindName(Kind k);
    static Kind        kindFromName(const std::string& s);
    /** "Heavy Rain" / "Heavy Snow" etc. — the ladder's labels, in the language of the kind. */
    static std::string levelLabel(Kind k, S32 level);
    /** The density hint under each ladder band: "Low density" ... "Maximum density". */
    static std::string levelDensity(S32 level);

    static std::string colorToHex(const LLColor4& c);
    static LLColor4    colorFromHex(const std::string& hex, const LLColor4& dflt);

    /** True when two profiles are the same in every field — what "unsaved" means in the panel. */
    bool operator==(const WolfWeatherProfile& o) const;
    bool operator!=(const WolfWeatherProfile& o) const { return !(*this == o); }

    /**
     * Read a prim description's weather keyword into this profile. [WEATHER 2026-09-12]
     *
     * The form a script writes with wolfSetParcelWeather, and the form a builder can type by
     * hand into a prim's description:
     *
     *   wolfrain3 bright=60 col=#8fb4e6 move=180 dens=170 amb=thunder near=heavy vol=85
     *   wolfsnow                       (no digit = level 2, moderate)
     *   wolfclear                      (no weather HERE, even when the region is raining)
     *
     * Unknown tokens are ignored rather than refusing the whole description: a description is
     * also a place people write ordinary words, and "wolfrain — my storm build" must still rain.
     * Out-of-range values are clamped for the same reason; a description is not an API call.
     *
     * @param lower the description, ALREADY lower-cased (WolfObjectProps::mDescriptionLower)
     * @return false when the description carries no weather keyword at all
     */
    bool fromDescription(const std::string& lower);

    /** A ready-made complete profile for the Apply Preset control. */
    struct Preset { const char* mId; const char* mLabel; };
    static const std::vector<Preset>& presets();
    /** The named preset, applied over `base`. Unknown id leaves `base` untouched. */
    static WolfWeatherProfile applyPreset(const WolfWeatherProfile& base, const std::string& id);

    /** The two Sound Presets dropdowns. id / label, in the order they are shown. */
    static const std::vector<Preset>& soundPresets();
    static const std::vector<Preset>& soundLayers();
    /** Source: weather_profile.js AURORA_COLORS / auroraColorMode(): the aurora's colour ids and the shader's palette index (0 = green). */
    static const std::vector<Preset>& auroraColors();
    static S32 auroraColorMode(const std::string& id);
};

#endif // WOLF_WEATHER_PROFILE_H
