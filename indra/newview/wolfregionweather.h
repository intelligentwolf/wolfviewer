/**
 * @file wolfregionweather.h
 * @brief WolfViewer: region and occupied-parcel weather state and editors.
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

#ifndef WOLF_REGION_WEATHER_H
#define WOLF_REGION_WEATHER_H

#include "llhandle.h"
#include "llsd.h"
#include "llpanel.h"
#include "llsingleton.h"
#include "llviewerparcelmgr.h"
#include "wolfhurricane.h"
#include "wolfweatherprofile.h"
#include "wolfweatherstate.h"

#include <string>
#include <vector>   // [SEA LIFE EASY 2026-11-06/] mSeaLifeNear

class LLButton;
class LLCheckBoxCtrl;
class LLColorSwatchCtrl;
class LLComboBox;
class LLRadioGroup;
class LLSliderCtrl;
class LLFloater;
class LLTextBox;

// Source: weather.php:383-505 and grid_rights.php:298-337. A draft belongs to the exact server
// row revision and, for parcels, the accepted point that resolved its stable UUID.
struct WolfWeatherSaveTarget
{
    std::string mEditorTarget;
    std::string mRegionId;
    std::string mParcelId;
    S32 mVersion = 0;
    F32 mX = 0.f;
    F32 mY = 0.f;
    WolfWeatherAsyncGate::generation_t mVisitGeneration = 0;
};

/**
 * The region and occupied parcel weather, stored by php/weather.php in grid.weather and
 * grid.weather_parcel.
 *
 * Weather already had two sources and neither was the region: a resident's own Weather menu, and
 * a scripted prim forcing it on its parcel through "wolfrain"/"wolfsnow" in the description.
 * This is the third, and the one an estate owner reaches for — rain across a whole region, seen
 * by everyone in it.
 *
 * PRECEDENCE, most specific first, applied in wolfweather.cpp:
 *   1. a parcel prim's description  — a script beats everything
 *   2. THIS parcel's stored setting
 *   3. THIS region setting
 *   4. the resident's own Weather menu choice
 *
 * A region with NO ROW has kind "" — which is NOT the same as "clear". Empty means nobody has
 * set this region's weather and the resident's own choice still applies; "clear" means the owner
 * has deliberately turned it off for everyone.
 *
 * Deliberately shaped like WolfWaveZones: same API host, same auth headers, same optimistic
 * concurrency on `version`.
 */
class WolfRegionWeather : public LLSingleton<WolfRegionWeather>
{
    LLSINGLETON(WolfRegionWeather);
    ~WolfRegionWeather();

public:
    /** Ask the grid about the region the agent is in. Cheap and idempotent; throttled inside. */
    void refresh(bool force = false);

    /** Called every frame from WolfWeather::idle; re-asks on a region change or the poll clock. */
    void idle();

    /** True when this region is known to the grid — the only case the tab exists. */
    bool onGrid() const { return mHaveRow; }
    /** <WolfViewer 2026-09-26> The grid has answered (row, no row, or error) since the agent
     *  arrived in this region — WolfWeather waits for it before deciding what happens to the
     *  snow already on the ground. */
    bool answeredThisVisit() const { return mAnsweredValid && mRegionGate.accepts(mAnsweredGeneration); }

    /**
     * The region's stored profile, complete. Usable even when the region has no opinion about
     * WHAT falls: the look and sound fields are the estate owner's art direction and
     * wolfweather.cpp applies them to a resident's own weather too.
     */
    const WolfWeatherProfile& stored() const { return mProfile; }

    /** True when the region is IMPOSING weather; then `out` is what it imposes. */
    bool forcedProfile(WolfWeatherProfile& out) const;
    /** Source: weather.php parcel_payload(): applies is authoritative, including explicit clear. */
    bool parcelForcedProfile(WolfWeatherProfile& out) const;

    S32 version() const { return mVersion; }
    const std::string& regionName() const { return mRegionName; }
    /** "" when the region has no row's worth of opinion about what falls. */
    const std::string& kind() const { return mKind; }
    bool allowParcel() const { return mAllowParcel; }
    bool overrideEnv() const { return mHaveRow && mOverrideEnv && mProfile.mEnabled; }
    bool canManageRegionWeather() const;
    std::string activeQuickPresetId() const;
    bool isQuickPreset(const std::string& id) const { return activeQuickPresetId() == id; }
    void setQuickPreset(const std::string& id);

    bool haveParcel() const { return mHaveParcel; }
    const WolfWeatherProfile& parcelStored() const { return mParcelProfile; }
    const std::string& parcelKind() const { return mParcelKind; }
    const std::string& parcelName() const { return mParcelName; }
    const std::string& parcelId() const { return mParcelId; }
    bool parcelGroupOwned() const { return mParcelGroupOwned; }
    bool parcelApplies() const { return mParcelApplies; }
    std::string regionTarget() const;
    std::string parcelTarget() const;
    WolfWeatherSaveTarget regionSaveTarget() const;
    WolfWeatherSaveTarget parcelSaveTarget() const;

    /** Save. The grid checks the caller holds the region; this is the courtesy copy. */
    U64 saveRegion(const WolfWeatherProfile& profile, bool allow_parcel,
                   const WolfWeatherSaveTarget& captured_target);
    U64 saveParcel(const WolfWeatherProfile& profile, const WolfWeatherSaveTarget& captured_target);
    const WolfWeatherSaveResult& regionSaveResult() const { return mRegionSaveResult; }
    const WolfWeatherSaveResult& parcelSaveResult() const { return mParcelSaveResult; }

    /**
     * The region pushed a change at us (a script called wolfSetRegionWeather). Takes the row as
     * the grid now has it, without a round trip. grid.weather is still the truth — this only
     * saves waiting for the next poll. Source: the GenericMessage "WolfWeather".
     */
    void applyPush(const LLSD& row);

    const std::string& lastError() const { return mLastError; }

    /**
     * <WolfViewer 2026-10-03> Jimmy Olsen's Automatic Environment, as weather.php reports it in
     * every region reply (`autoEnv`): the region follows a real place. autoEnvSky() turns on the
     * real moon phase (lldrawpoolwlsky.cpp); autoEnvWeather() means the region's weather is the
     * real place's and the Weather tab's region scope is read-only.
     */
    bool autoEnvSky() const { return mHaveRow && mAutoEnvOn && mAutoEnvSky; }
    bool autoEnvWeather() const { return mHaveRow && mAutoEnvOn && mAutoEnvWeather; }
    // <WolfViewer 2026-12-02> #1078 Cold-temp snow persistence from weather.php
    bool hasTemp() const { return mHaveRow && mHasTemp; }
    F32  tempC() const { return mTempC; }
    F32  feelsLikeC() const { return mFeelsLikeC; }
    bool effectiveTempC(F32& out_c) const { if (!hasTemp()) return false; out_c = llmin(mTempC, mFeelsLikeC); return true; }
    bool snowPersist() const { return mHaveRow && mSnowPersist; }
    bool serverSnowCover(F32& out_cover) const { if (!mHaveRow || !mHasServerSnowCover) return false; out_cover = mServerSnowCover; return true; }
    const std::string& autoEnvPlace() const { return mAutoEnvPlace; }
    F64 autoEnvLat() const { return mAutoEnvLat; }
    F64 autoEnvLon() const { return mAutoEnvLon; }
    /** [FALLING LEAVES 2026-11-10] ticket 718: the latitude of the region's place, false when it has none. Source:
     *  wolfstorm/php/wolf_ambient_lib.php wa_place_lat - the automatic environment always has a place (London unless the owner
     *  chose another); a Wolf Environment has one unless it is "No place" at 0, 0; with neither there is none. */
    bool autoEnvPlaceLat(F64& lat) const;
    /** True when the sky on screen IS the automatic one: the region follows a place AND the
     *  current day cycle is the module's (a personal sky, a parcel's own EEP or an editor
     *  preview replaces it, and then the real stars and moon must not be drawn over it). */
    bool autoEnvRealSky() const;
    /** <WolfViewer 2026-10-03> Preview time (Jimmy's Weather tab): the real sky N seconds ahead,
     *  on this viewer only. The stars and moon are placed for now + this. */
    F64  autoEnvTimeOffset() const { return mAutoEnvPreviewOn ? mAutoEnvPreview : 0.0; }
    bool autoEnvPreviewOn() const { return mAutoEnvPreviewOn; }
    /** The region's own day cycle run `seconds_ahead` on ENV_LOCAL, this viewer only. `any_cycle`
     *  [WOLF ENV 2026-10-12]: the Wolf Environment window's test slider - any baked cycle (not only the
     *  auto environment's), the parcel's when one is in force, else the region's. */
    void setAutoEnvPreview(bool on, F64 seconds_ahead, bool any_cycle = false);
    /** Seconds since the epoch, UTC, of the moment the sky shows (LLDate::now, the clock
     *  LLEnvironment's day cycle runs on, llenvironment.cpp getAdjustedNow). */
    F64  autoEnvSkyTime() const;

    /** [HURRICANE 2026-10-29] ticket #367: the storm weather.php carries as `hurricane` in this region's payload while one is
     *  running (wolfhurricane.h; region-terrain-work/hurricane-2026-10-29/README.md "THE MODEL"), or nullptr. Its positions
     *  are region metres of the agent's region; it is dropped on a region change. Whether it shows NOW is its own clock
     *  (WolfHurricane::timeAt on the wall clock, LLDate::now). */
    const WolfHurricane* hurricane() const { return (mHaveRow && mHaveHurricane) ? &mHurricane : nullptr; }

    /** [BIRDS 2026-11-02] ticket 445: weather.php's `birds` block for this region ({ambient, default, on};
     *  wolfstorm/php/wolf_ambient_lib.php wa_birds_payload): true when the owner's choice, or the default, lets birds fly
     *  here. False with no row yet, or with no block (an older grid, a region not in the rollout). wolfbirds.cpp draws them. */
    bool birdsAllowed() const { return mHaveRow && mBirdsOn; }
    /** [BIRDS 2026-11-02] Allowed only over the sea and coast: nobody has chosen and the region is listed under no category
     *  (wolf_ambient_lib.php wa_birds_default `seaCoast`). Gulls and terns only, over open water. */
    bool birdsSeaOnly() const { return mHaveRow && mBirdsOn && mBirdsSeaOnly; }
    /** [BIRDS 2026-11-02] Region/Estate saved a new choice for `region` (wolfpassingplanes.cpp): show it now instead of at
     *  the next minute's poll. Ignored for any region but the agent's. */
    void setBirdsLocal(const LLUUID& region, bool on);
    /** [BIRDS ZONES 2026-11-10] t715: which birds fly here, the `birds` block's `zone` (wolf_ambient_lib.php
     *  wa_birds_zone_fields: the owner's choice, else from the place's latitude). An older grid sends none: temperate (the
     *  birds every region had before). */
    enum BirdsZone : U8 { BIRDS_TEMPERATE = 0, BIRDS_TROPICAL = 1, BIRDS_SUBTROPICAL = 2, BIRDS_POLAR = 3 };
    BirdsZone birdsZone() const { return mBirdsZone; }
    static BirdsZone birdsZoneFrom(const std::string& id);
    /** [BIRDS ZONES 2026-11-10] Region/Estate saved a kind of birds for `region`: this viewer shows it now. */
    void setBirdsZoneLocal(const LLUUID& region, const std::string& zone);

    /** [NATURE SOUNDS 2026-11-03] ticket 475: weather.php's `sounds` block for this region (wolfstorm/php/wolf_ambient_lib.php
     *  wa_sounds_payload: {ambient, default, on} and, while on, the night insects' climate {insects, place, lat, tempC,
     *  season}). Nature sounds play only where the estate owner or a manager turned them on; no block (an older grid) or no
     *  row yet is off. wolfnaturesounds.cpp plays them. */
    bool soundsAllowed() const { return mHaveRow && mSoundsOn; }
    /** [NATURE SOUNDS 2026-11-03] 0..1: how much of a night-insect chorus the region's place and season allow (the grid's
     *  wa_sounds_payload `insects`; 0 when not known). The viewer adds the night and the weather it shows. */
    F32 soundsInsects() const { return (mHaveRow && mSoundsOn) ? mSoundsInsects : 0.f; }
    /** [NATURE SOUNDS 2026-11-03] Region/Estate saved a new choice for `region` (wolfpassingplanes.cpp): play or stop now.
     *  Ignored for any region but the agent's. Turning on keeps the insects silent until the next weather read brings the
     *  climate (within the minute). */
    void setSoundsLocal(const LLUUID& region, bool on);

    /** [SEA LIFE 2026-11-03] ticket 499: weather.php's `sealife` block for this region (wolfstorm/php/wolf_ambient_lib.php
     *  wa_sealife_payload: {ambient, default (false), on} and, while on, {dolphins 0..1, lat}). Dolphins and whales swim
     *  only where the estate owner or a manager turned them on; no block (an older grid) or no row yet is off.
     *  wolfsealife.cpp draws them. */
    bool seaLifeAllowed() const { return mHaveRow && mSeaLifeOn; }
    /** [SEA LIFE 2026-11-03] 0..1: how many dolphins the region's place has (game tuning: fewer in polar seas;
     *  wa_dolphin_climate). 1 when not known. Whales are the same everywhere. */
    F32 seaLifeDolphins() const { return (mHaveRow && mSeaLifeOn) ? mSeaLifeDolphins : 1.f; }
    /** [SEA LIFE EASY 2026-11-06] Whether the region `id` round this one may hold this region's dolphins and whales: this
     *  region's sea life is on and `id` is in its `sealife.near` (wolfstorm/php/wolf_ambient_lib.php wa_sealife_near: the
     *  regions within 300 m whose own owner has turned sea life on). wolfsealife.cpp counts and uses their sea too. */
    bool seaLifeNear(const LLUUID& id) const;
    /** [SEA LIFE 2026-11-03] Region/Estate saved a new choice for `region` (wolfpassingplanes.cpp): show it now instead of
     *  at the next minute's poll. Ignored for any region but the agent's. */
    void setSeaLifeLocal(const LLUUID& region, bool on);

    /** [UNDERSEA 2026-11-09] ticket 652: weather.php's `undersea` block for this region (wolfstorm/php/wolf_ambient_lib.php
     *  wa_undersea_payload: {ambient, default (true), on} and, while on, {warm, cold, lat, near}). Sea plants and fish live
     *  in the sea unless the estate owner or a manager switched them off; no block (an older grid) or no row yet is off.
     *  wolfundersea.cpp draws them. */
    bool underSeaAllowed() const { return mHaveRow && mUnderSeaOn; }
    /** [UNDERSEA 2026-11-09] 0..1: how tropical the region's sea is (corals, reef fish, sharks) and how cold (kelp and rock,
     *  few seagrass meadows); wa_undersea_climate from the place's latitude. Both 0 when the place is not known. */
    F32 underSeaWarm() const { return (mHaveRow && mUnderSeaOn) ? mUnderSeaWarm : 0.f; }
    F32 underSeaCold() const { return (mHaveRow && mUnderSeaOn) ? mUnderSeaCold : 0.f; }
    /** [UNDERSEA 2026-11-09] Whether the region `id` round this one may hold this region's plants and fish: this region's
     *  undersea life is on and `id` is in `undersea.near` (wa_undersea_near: the regions within 150 m whose own switch is on). */
    bool underSeaNear(const LLUUID& id) const;
    /** [UNDERSEA 2026-11-09] Region/Estate saved a new choice for `region` (wolfpassingplanes.cpp): show it now instead of at
     *  the next minute's poll. Ignored for any region but the agent's. */
    void setUnderSeaLocal(const LLUUID& region, bool on);

    /** [KRAKEN 2026-11-17] ticket 823: weather.php's `kraken` block for this region (wolfstorm/php/wolf_ambient_lib.php
     *  wa_kraken_payload: {ambient, default (true), on} and, while on, {near}). Kraken sightings happen in the sea unless the
     *  estate owner or a manager switched them off; no block (an older grid) or no row yet is off. wolfkraken.cpp draws it. */
    bool krakenAllowed() const { return mHaveRow && mKrakenOn; }
    /** [KRAKEN 2026-11-17] Whether region `id` round this one allows a sighting: this region's is on and `id` is in
     *  `kraken.near` (wa_kraken_near: the regions within 600 m whose own switch is on; one within 600 m not listed is off). */
    bool krakenNear(const LLUUID& id) const;
    /** [KRAKEN 2026-11-17] Region/Estate saved a new choice for `region` (wolfpassingplanes.cpp): show it now instead of at
     *  the next minute's poll. Ignored for any region but the agent's. */
    void setKrakenLocal(const LLUUID& region, bool on);

    /** [METEOR SHOWERS 2026-11-18] ticket 895: weather.php's `meteors` block for this region (wolfstorm/php/wolf_ambient_lib.php
     *  wa_meteors_payload: {ambient, default (true), on}). The annual meteor showers show in this region's night sky unless the
     *  estate owner or a manager switched them off; no block (an older grid) or no row yet is off. wolfmeteors.cpp schedules them. */
    bool meteorsAllowed() const { return mHaveRow && mMeteorsOn; }
    /** [METEOR SHOWERS 2026-11-18] Region/Estate saved a new choice for `region` (wolfpassingplanes.cpp): show it now instead of
     *  at the next minute's poll. Ignored for any region but the agent's. */
    void setMeteorsLocal(const LLUUID& region, bool on);

    /** Bumped whenever the answer changes, so a panel can notice without polling fields. */
    S32 generation() const { return mGeneration; }

    static const char* API_URL;

private:
    static void fetchCoro(std::string region_id, bool include_parcel, F32 x, F32 y,
                          WolfWeatherAsyncGate::generation_t region_generation,
                          WolfWeatherAsyncGate::generation_t parcel_generation, U64 fetch_serial);
    static void saveCoro(std::string body, std::string scope, std::string region_id,
                         std::string parcel_id, WolfWeatherAsyncGate::generation_t target_generation,
                         U64 save_serial);
    struct QuickPresetRollback
    {
        bool mHadRow = false;
        bool mAllowParcel = true;
        bool mOverrideEnv = false;
        S32  mVersion = 0;
        std::string mKind;
        WolfWeatherProfile mProfile;
    };
    static void quickPresetCoro(std::string preset_id, std::string preset_label,
                                std::string region_id, WolfWeatherProfile target_profile,
                                bool want_override, QuickPresetRollback prev,
                                WolfWeatherAsyncGate::generation_t target_generation,
                                U64 save_serial);
    void syncMenuBranches();
    void applyToWeather();
    void onRegionChanged();
    void onParcelChanged();
    void invalidateParcel();
    void finishFetch();
    void recomputeParcelApplies();
    void readAutoEnv(const LLSD& row);   ///< <WolfViewer 2026-10-03/> weather.php region_payload `autoEnv`
    void readHurricane(const LLSD& row); ///< [HURRICANE 2026-10-29/] weather.php region payload `hurricane` (absent = no storm)
    void readBirds(const LLSD& row);     ///< [BIRDS 2026-11-02/] weather.php region payload `birds` (absent = no birds)
    void readSounds(const LLSD& row);    ///< [NATURE SOUNDS 2026-11-03/] weather.php region payload `sounds` (absent = off)
    void readSeaLife(const LLSD& row);   ///< [SEA LIFE 2026-11-03/] weather.php region payload `sealife` (absent = off)
    void readUnderSea(const LLSD& row);  ///< [UNDERSEA 2026-11-09/] weather.php region payload `undersea` (absent = off)
    void readKraken(const LLSD& row);    ///< [KRAKEN 2026-11-17/] weather.php region payload `kraken` (absent = off)
    void readMeteors(const LLSD& row);   ///< [METEOR SHOWERS 2026-11-18/] weather.php region payload `meteors` (absent = off)

    bool               mHaveRow = false;
    bool               mBirdsOn = false;        // [BIRDS 2026-11-02/] weather.php `birds.on`
    bool               mBirdsSeaOnly = false;   // [BIRDS 2026-11-02/] ... by the sea-and-coast default only
    BirdsZone          mBirdsZone = BIRDS_TEMPERATE;   // [BIRDS ZONES 2026-11-10/] weather.php `birds.zone`
    bool               mSoundsOn = false;       // [NATURE SOUNDS 2026-11-03/] weather.php `sounds.on`
    F32                mSoundsInsects = 0.f;    // [NATURE SOUNDS 2026-11-03/] weather.php `sounds.insects`, 0..1
    bool               mSeaLifeOn = false;      // [SEA LIFE 2026-11-03/] weather.php `sealife.on`
    F32                mSeaLifeDolphins = 1.f;  // [SEA LIFE 2026-11-03/] weather.php `sealife.dolphins`, 0..1
    std::vector<LLUUID> mSeaLifeNear;           // [SEA LIFE EASY 2026-11-06/] weather.php `sealife.near`
    bool               mUnderSeaOn = false;     // [UNDERSEA 2026-11-09/] weather.php `undersea.on`
    F32                mUnderSeaWarm = 0.f;     // [UNDERSEA 2026-11-09/] weather.php `undersea.warm`, 0..1
    F32                mUnderSeaCold = 0.f;     // [UNDERSEA 2026-11-09/] weather.php `undersea.cold`, 0..1
    std::vector<LLUUID> mUnderSeaNear;          // [UNDERSEA 2026-11-09/] weather.php `undersea.near`
    bool               mKrakenOn = false;       // [KRAKEN 2026-11-17/] weather.php `kraken.on`
    std::vector<LLUUID> mKrakenNear;            // [KRAKEN 2026-11-17/] weather.php `kraken.near`
    bool               mMeteorsOn = false;      // [METEOR SHOWERS 2026-11-18/] weather.php `meteors.on`
    bool               mAutoEnvOn = false;      // <WolfViewer 2026-10-03/>
    bool               mAutoEnvSky = false;
    bool               mAutoEnvWeather = false;
    std::string        mAutoEnvPlace;
    F64                mAutoEnvLat = 0.0;
    F64                mAutoEnvLon = 0.0;
    bool               mAutoEnvWolfEnv = false;  // [FALLING LEAVES 2026-11-10/] weather.php autoEnv.wolfEnvironment
    F64                mAutoEnvSkyShift = 0.0;   // [GRID TIME 2026-10-03] weather.php autoEnv.skyShift
    bool               mHasTemp = false;
    F32                mTempC = 0.f;
    F32                mFeelsLikeC = 0.f;
    bool               mSnowPersist = false;
    bool               mHasServerSnowCover = false;
    F32                mServerSnowCover = 0.f;
    bool               mAutoEnvPreviewOn = false;
    bool               mHaveHurricane = false;   // [HURRICANE 2026-10-29/] readHurricane
    WolfHurricane      mHurricane;
    F64                mAutoEnvPreview = 0.0;
    WolfWeatherProfile mProfile;
    std::string        mKind;         // "" = no opinion; NOT the same as "clear"
    bool               mAllowParcel = true;
    bool               mOverrideEnv = false;
    S32                mVersion = 0;
    std::string        mRegionName;
    std::string        mFetchedFor;   // region uuid already asked about
    std::string        mAttemptedFor; // target whose retry clock is already running
    S32                mFetchesInFlight = 0;
    bool               mFetchPending = false;
    bool               mFetchPendingForce = false;
    bool               mAwaitingParcel = true;
    bool               mSharedEnvPending = false;   // [WOLF GRID GATE 2026-10-17] wolf_use_shared_environment waits for this region's own word (idle)
    bool               mSavingRegion = false;
    bool               mSavingParcel = false;
    std::string        mLastError;
    S32                mGeneration = 0;
    F32                mNextPoll = 0.f;
    bool               mHaveParcel = false;
    WolfWeatherProfile mParcelProfile;
    std::string        mParcelKind;
    std::string        mParcelName;
    std::string        mParcelId;
    bool               mParcelGroupOwned = false;
    bool               mParcelApplies = false;
    S32                mParcelVersion = 0;
    F32                mParcelX = 0.f;
    F32                mParcelY = 0.f;
    WolfWeatherAsyncGate mRegionGate;
    WolfWeatherAsyncGate::generation_t mAnsweredGeneration = 0;   // <WolfViewer 2026-09-26/>
    bool mAnsweredValid = false;
    WolfWeatherAsyncGate mParcelGate;
    U64                mNextFetchSerial = 0;
    U64                mAcceptedFetchSerial = 0;
    U64                mRegionSaveSerial = 0;
    U64                mParcelSaveSerial = 0;
    WolfWeatherSaveResult mRegionSaveResult;
    WolfWeatherSaveResult mParcelSaveResult;
    boost::signals2::connection mRegionChangedConnection;
    boost::signals2::connection mParcelChangedConnection;

public:
    bool fetching() const { return mFetchesInFlight > 0; }
    bool savingRegion() const { return mSavingRegion; }
    bool savingParcel() const { return mSavingParcel; }
};

/**
 * About Land > Weather — the region weather control panel.
 *
 * Built to the design Paul gave, and the same panel as the web viewer's
 * (wolfstorm/js/ui/floaters/land_weather_tab.js), control for control:
 *
 *   General Weather Control   Apply Preset, Use Inventory Preset
 *   Global Controls           Current Weather Type, Apply Global Weather
 *   Weather Dynamics          Precipitation Brightness, Precipitation Colour,
 *                             Weather Movement Speed
 *   Sound                     Enable/Disable Sound, Sound Volume
 *   Particle Effects          the intensity ladder, Particle density, Velocity, Size
 *   Sound Presets             the ambience bed, the near layer, Reset
 *
 * LIVE PREVIEW: moving anything shows it in THIS viewer at once through
 * WolfWeather::setPreview — you judge rain by looking at it. Apply writes it to the grid for
 * everyone; Revert drops the preview. Closing the floater drops it too, so an abandoned edit
 * never sticks.
 *
 * Source: wolfwavezones.h WolfPanelLandWaves for the About Land panel shape.
 */
class WolfPanelWeather : public LLPanel
{
public:
    enum Scope { REGION, PARCEL };
    explicit WolfPanelWeather(Scope scope);
    ~WolfPanelWeather();
    bool postBuild() override;
    void refresh() override;
    /** The grid's answers land asynchronously; LLFloaterLand::refresh only runs on parcel changes. */
    void draw() override;
    void onVisibilityChange(bool visible) override;
    void clearPreview();

private:
    void onApplyPreset();
    void onInventoryPreset();
    void onControlChanged();       ///< any slider / combo / check: update the edit and preview
    void onKindChanged();
    void onReset();
    void onApply();
    void onRevert();

    void readControls();           ///< controls -> mEdit
    void writeControls();          ///< mEdit -> controls
    void updatePreview();
    void setStatus(const std::string& msg, bool error);
    /** Region-level rights — the same rule php/weather.php enforces. A courtesy, not the check. */
    bool canEdit() const;
    std::string currentTarget() const;
    WolfWeatherSaveTarget currentSaveTarget() const;
    const WolfWeatherProfile& currentStored() const;
    bool currentAllowParcel() const;
    bool dirty() const;
    void adoptTarget(bool announce_discard);
    void cancelPresetLoad();
    void markEdited();

    WolfWeatherProfile mEdit;      ///< the working copy, edited until Apply or Revert
    WolfWeatherProfile mStored;    ///< the grid's row, to know whether anything is unsaved
    S32  mShownGeneration = -1;
    bool mWriting = false;         ///< writeControls() is setting values: ignore the commits
    Scope mScope;
    std::string mTarget;
    WolfWeatherSaveTarget mSaveTarget;
    bool mEditAllowParcel = true;
    bool mStoredAllowParcel = true;
    WolfWeatherEditGate mEditGate;
    U64 mEditRevision = 0;
    U64 mSubmittedEditRevision = 0;
    U64 mSubmittedSaveSerial = 0;
    WolfWeatherProfile mSubmittedProfile;
    bool mSubmittedAllowParcel = true;
    bool mSavePending = false;
    U64 mPreviewOwner = 0;
    boost::signals2::connection mPanelRegionChangedConnection;
    boost::signals2::connection mPanelParcelChangedConnection;

    LLComboBox*        mPreset = nullptr;
    LLComboBox*        mKind = nullptr;
    LLCheckBoxCtrl*    mEnabled = nullptr;
    LLCheckBoxCtrl*    mUseRegion = nullptr;
    LLCheckBoxCtrl*    mAllowParcel = nullptr;
    LLRadioGroup*      mLadder = nullptr;
    LLSliderCtrl*      mBrightness = nullptr;
    LLSliderCtrl* mAurora = nullptr;
    LLComboBox*   mAuroraColor = nullptr;   // <WolfViewer 2026-09-18/> Source: land_weather_tab.js wx-acol       // <WolfViewer 2026-09-18/> Source: land_weather_tab.js wx-aurora
    LLSliderCtrl* mFog = nullptr;          // <WolfViewer 2026-09-18/> Source: land_weather_tab.js wx-fog
    LLColorSwatchCtrl* mTint = nullptr;
    LLSliderCtrl*      mTintAmount = nullptr;
    LLSliderCtrl*      mMoveSpeed = nullptr;
    LLSliderCtrl*      mDensity = nullptr;
    LLSliderCtrl*      mVelocity = nullptr;
    LLSliderCtrl*      mSize = nullptr;
    LLCheckBoxCtrl*    mSound = nullptr;
    LLSliderCtrl*      mVolume = nullptr;
    LLComboBox*        mAmbience = nullptr;
    LLComboBox*        mNearLayer = nullptr;
    LLButton*          mApply = nullptr;
    LLTextBox*         mRegionLine = nullptr;
    LLTextBox*         mStatus = nullptr;
    LLTextBox*         mParticlesTitle = nullptr;
    /** The notecard picker, one at a time; a handle so a closed window is not a dangling one. */
    LLHandle<LLFloater> mPickerHandle;
};

class WolfPanelRegionWeather final : public WolfPanelWeather
{
public:
    WolfPanelRegionWeather() : WolfPanelWeather(REGION) {}
};

class WolfPanelLandWeather final : public WolfPanelWeather
{
public:
    explicit WolfPanelLandWeather(LLParcelSelectionHandle&) : WolfPanelWeather(PARCEL) {}
};

#endif // WOLF_REGION_WEATHER_H
