/**
 * @file wolfweather.h
 * @brief WolfViewer: weather — rain and snow, from the World > Weather menu or from prims
 *        described "wolfrain" / "wolfsnow" in the agent's parcel.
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

#ifndef WOLF_WEATHER_H
#define WOLF_WEATHER_H

#include <map>
#include <string>
#include <vector>   // <WolfViewer 2026-09-18/> the roof grid

#include "llpointer.h"
#include "llsingleton.h"
#include "v3color.h"   // <WolfViewer 2026-10-04/> indoorAmbient()
#include "llviewerpartsource.h"
#include "llviewertexture.h"
#include "wolfweatherprofile.h"
#include "wolfweatherstate.h"
#include "wolfobjectsweep.h"   // [FAR DRAW PERF 2026-11-14/] the parcel sweep is a client of the shared object pass

// Source: wolfstorm/js/world/wolfweather.js + environment_manager.js rain/snow (2026-09-10).
//
// Paul: "add to wolfstorm and wolfviewer a weather menu, so we want to do rain, and snow to
// start with that a user can turn on and off ... then we need scripts to be able to control
// it so if there is an object in a parcel that has wolfrain in the description it rains, if it
// has wolfsnow in the description it snows".
//
// Two inputs, one output. The USER picks rain / snow / clear in World > Weather. A PARCEL
// forces rain or snow while the agent stands in it and a prim inside it (draw distance,
// LLViewerParcelMgr::inAgentParcel) carries the keyword in its description — read through the
// shared WolfObjectProps harvester exactly as fswolfwater.cpp reads "wolfwater", so a script
// controls the weather with llSetObjectDesc. The parcel wins while it lasts; the user's choice
// comes back when the agent leaves or the keyword goes. Both keywords in one parcel: rain.
//
// The weather itself is one LLViewerPartSource that follows the camera: rain as thin,
// velocity-aligned streaks falling fast through a box round the camera, snow as small soft
// white points falling slowly and drifting on the weather's own wind. It rides the viewer's own
// particle simulation (LLViewerPartSim) and its particle cap, so a heavy scene sheds weather
// before anything else.
class LLGLSLShader;   // <WolfViewer 2026-09-18/> bindSnowCover
class LLDrawable;
class LLImageRaw;
class LLViewerTexture;
class LLViewerRegion;

/**
 * <WolfViewer 2026-10-02> THE ROOF GRID: N x N cells round the camera, each the higher of the land
 * and the first thing a ray straight down from above hits. Shared by the falling weather and the
 * snow on the ground (Source: the two copies it replaces, WolfWeatherPartSource::updateLanding and
 * WolfWeather::updateShelter, 2026-09-13 / 09-18 / 09-20).
 *
 * ANCHORED TO THE WORLD, not to the camera. The old grids were centred on the camera, so every
 * camera move re-meant every cell while the heights stayed where they were, and a full refresh
 * took N*N / rays frames (24 at 24 rays a frame; ~2 s at 13 fps): rain was spawned under roofs
 * from heights measured somewhere else (Paul 10-02: "people are still complaining about rain
 * going in buildings"). Now the grid's corner is snapped to whole cells in GLOBAL coordinates (so
 * a region crossing cannot shift it), a move slides the stored heights with it, and a cell no ray
 * has answered yet is UNKNOWN — covered, never open sky.
 */
class WolfRoofGrid
{
public:
    static constexpr F32 UNKNOWN = 1.e9f;    // not rayed yet: nothing may fall or settle here
    static constexpr F32 NOTHING = -1.e9f;   // rayed, and nothing below (the void)

    /** Size the grid; changing either clears it. */
    void configure(S32 n, F32 half_m);
    void clear();
    /** Re-anchor on the camera (agent space), then ray the camera's own cell and `rays` more. */
    void update(const LLVector3& camera_agent, S32 rays);
    /** Re-anchor on the camera and synchronously ray every UNKNOWN cell in the grid. */
    void sweepUnknown(const LLVector3& camera_agent);
    bool ready() const { return mN > 0 && mAnchored; }
    S32  size() const { return mN; }
    F32  cell() const { return mCell; }
    /** Landing height (agent z) of the cell holding this agent-space point; UNKNOWN outside the grid. */
    F32  landingAt(F32 x_agent, F32 y_agent) const;
    F32  landing(S32 k) const { return mLand[k]; }
    F32  ground(S32 k) const { return mGround[k]; }
    F32  subRoof(S32 k) const { return mSubRoof[k]; }
    /** The grid's south-west corner in agent space. */
    LLVector3 originAgent() const;
    /** The cell the camera stands in, or -1. */
    S32  cameraCell() const { return mCameraCell; }
    /** [SNOW #1336] Skip active/moving objects so moving vehicles bake into their own local shelter tiles. */
    void setIgnoreActiveObjects(bool ignore) { mIgnoreActiveObjects = ignore; }
    /** [SNOW #1357] Wake from stillness sleep so static tile 0 re-probes newly settled geometry. */
    void wake() { mStillValid = false; mStillRays = 0; mRestUntil = 0.0; }
    /** Monotonic revision bumped whenever grid cells, geometry, or origin change. */
    U32 revision() const { return mRevision; }

private:
    void rayCell(S32 k, F32 camera_z);
    S32  mN = 0;
    F32  mHalf = 0.f;
    F32  mCell = 0.f;
    bool mAnchored = false;
    bool mIgnoreActiveObjects = false;
    F64  mOriginX = 0.0, mOriginY = 0.0;   // global metres of cell (0,0)'s corner
    LLVector3 mOriginAgent;                // that corner in agent space, as of the last update()
    S32  mNext = 0;
    S32  mCameraCell = -1;
    // [W114 FRAME RATE 2026-11-26] a camera that stands still: once every cell has been rayed again since it stopped (counted
    // in round-robin rays, see update()), the grid rests (no rays) for REST_SECS, then sweeps once more (a roof that moves
    // over a still camera is still found); an update() idle for longer than REST_SECS starts the stillness again
    static constexpr F32 STILL_M = 0.05f;
    static constexpr F64 REST_SECS = 1.0;
    LLVector3d mStillAt;
    bool mStillValid = false;
    S32  mStillRays = 0;      // round-robin rays since the camera stopped (or since the last rest ended)
    F64  mRestUntil = 0.0;
    F64  mLastUpdate = 0.0;   // when update() last ran (LLFrameTimer::getElapsedSeconds)
    U32  mRevision = 1;
    std::vector<F32> mLand;
    std::vector<F32> mGround;
    std::vector<F32> mSubRoof;
    std::vector<S32> mRadialOrder;
};

class WolfWeatherPartSource : public LLViewerPartSource
{
public:
    enum Mode { NONE, RAIN, SNOW, DUST };

    WolfWeatherPartSource();
    void setMode(Mode m) { mMode = m; }
    Mode mode() const { return mMode; }
    /** Intensity 1..4 (light, moderate, heavy, torrential / blizzard). */
    void setLevel(S32 level) { mLevel = llclamp(level, 1, 4); }
    S32  level() const { return mLevel; }
    /**
     * [WEATHER 2026-09-12] The whole profile. The level tables are the BASE figures for a band
     * and the profile's density / velocity / size are percentages OF THEM, so "Heavy Rain at
     * 130% density" is one thing rather than a fifth level with its own table.
     */
    void setProfile(const WolfWeatherProfile& p) { mProfile = p; mProfile.clampAll(); }
    const WolfWeatherProfile& profile() const { return mProfile; }
    void update(const F32 dt) override;

    /** The roof test grid: LANDING_N x LANDING_N cells over the weather box round the camera. */
    // <WolfViewer 2026-09-18/> 12 -> 24 cells (11.7 m -> 5.8 m over the box): Paul saw "a bit of
    // snowfall in the house" — a cell straddling a wall let flakes through. 24 rays a frame keeps
    // the sweep at 24 frames. wolfstorm environment_manager.js LANDING_N 24 same.
    // Raised 24 -> 32 to keep ~2.25-2.5 m cells across the wider snapshot-ready precipitation boxes.
    static constexpr S32 LANDING_N = 32;
    static constexpr S32 LANDING_RAYS_PER_FRAME = 32;
    /** Pre-seed open-air falling weather around the camera (after camera jumps or before snapshots). */
    void prewarmForCamera(const LLVector3& camera_pos, bool force_full = false);
    /**
     * [LIGHTNING 2026-09-13] Is there a roof over the camera? The landing grid's own answer for
     * the camera's cell: a surface above the camera means indoors. Used by WolfLightning so no
     * bolt is ever drawn inside a room (Paul: "NO WEATHER CAN ENTER A BUILDING").
     */
    bool cameraUnderRoof() const;

private:
    void emit(const LLVector3& camera_pos, bool prewarm = false);
    F32  prepareStateForCamera(const LLVector3& cam, F32& out_rate, F32& out_half_xy, F32& out_bottom_m, F32& out_top_m) ;
    /**
     * <WolfViewer 2026-10-02> How long a drop starting at `pos` with constant velocity `vel` may
     * live: until its own path first meets a roof or the ground, or `max_age`; 0 = do not spawn.
     * Stepping along the path, not reading the start cell alone, is what stops wind carrying a
     * drop that began outdoors through a wall and down to the floor inside.
     */
    F32  pathLife(const LLVector3& pos, const LLVector3& vel, F32 max_age) const;
    /** The wind the weather leans on, from the profile's movement speed. Slowly turning, so
        rain does not fall in one fixed diagonal for the whole session. */
    LLVector3 wind() const;
    Mode mMode = NONE;
    S32  mLevel = 2;
    WolfWeatherProfile mProfile;
    F32  mAge = 0.f;     // seconds this source has been alive, for the wind's rotation
    F32  mCarry = 0.f;   // fractional particles carried to the next frame
    F32  mBudgetSize = 1.f;   // [HURRICANE 2026-10-30/] each new drop's size x this: 1 / sqrt(the frame budget) (update())
    LLVector3 mLastEmitCam;
    bool mHasEmitCam = false;
    WolfRoofGrid mRoofs;   // <WolfViewer 2026-10-02/> was mLandingZ / mLandingNext / mLandingInit
    // [t613 2026-11-07] Jimmy: rain and snow fell under the sea. The water surface this frame (LLViewerCamera::underwaterLevel,
    // the same level cameraUnderWater uses): pathLife ends every drop there, as at a roof or the ground. -1e9 = no region.
    F32  mWaterFloor = -1.e9f;
    // [t1231 2026-12-08] Elevation snow-line (agent Z, 0 = off): rain above this height falls as snow.
    F32  mSnowLineAgentZ = 0.f;
    // [t1294] Procedural 4x2 crystalline snowflake sprite atlas shared across snow particles.
    LLPointer<LLViewerTexture> mSnowImagep;
    // [TICKET #1426] Procedural 4x2 soft sand/dust grain & wisp sprite atlas.
    LLPointer<LLViewerTexture> mDustImagep;
};

class WolfWeather : public LLSingleton<WolfWeather>, public WolfObjectSweep::Client
{
    LLSINGLETON(WolfWeather);
    ~WolfWeather();

public:
    using Mode = WolfWeatherPartSource::Mode;

    // [FAR DRAW PERF 2026-11-14] Now how often a shared object pass is asked for (wolfobjectsweep.h): the parcel sweep takes
    // that pass's frames, so a weather prim's word is acted on up to one pass later and sweeps come every max(2 s, one pass).
    // Within what this feature tolerates: the description is re-asked only every REFRESH_SECS (120 s, wolfobjectprops.h) and
    // drained every 1.5 s, and a region change already waits up to COVER_SETTLE_MAX_SECS (15 s) for a sweep. A pass is never
    // used across a change of the agent's region or parcel (beginSlice spoils it; a fresh one is asked for at once).
    // [review 2] Two spoiled in a row (a resident walking along parcel edges) and the next sweep is one whole walk in one
    // frame (WolfObjectSweep::walkNow: the old sweep), so the parcel weather can never stay stale.
    static constexpr F64 SWEEP_INTERVAL_SECS = 2.0;
    static constexpr F64 STATS_INTERVAL_SECS = 30.0;
    static const std::string KEYWORD_RAIN;
    static const std::string KEYWORD_SNOW;
    static const std::string KEYWORD_DUST;
    static const std::string KEYWORD_SANDSTORM;
    /** "wolfclear": no weather HERE, even when the region is raining. A cave, a covered market. */
    static const std::string KEYWORD_CLEAR;

    /**
     * [WEATHER 2026-09-12] THE WEATHER SWITCH. Paul: "allow the user to have a weather on off
     * button rather than the snow rain buttons ... so the user can turn off the region weather
     * like how they turn on and off the environment".
     *
     * Off means NOTHING falls for this resident — not the region's weather, not a parcel's, not
     * their own menu choice, and not an unsaved preview either. It is an opt-out from the whole
     * feature, the same shape as declining the shared environment, and it outranks every rule
     * below because a switch that something else can override is not a switch.
     *
     * Stored in WolfWeatherEnabled, so it survives a restart.
     */
    static bool enabled();
    void toggleEnabled();

    /** Menu / toolbar: the user's choice. Toggling the mode that is on turns the weather off. */
    void toggle(Mode m);
    /**
     * [WEATHER 2026-09-12] The REGION's weather changed (wolfregionweather.cpp). Re-decides
     * what falls, using the precedence below.
     */
    void onRegionWeatherChanged();
    /**
     * LIVE PREVIEW for About Land > Weather: an unsaved edit shown to its author only. It
     * outranks everything, including a parcel prim, because it is not weather — it is the
     * editor showing the owner what they are about to save. Pass nullptr to put the rule back.
     */
    using preview_owner_t = WolfWeatherPreviewRegistry<WolfWeatherProfile>::owner_t;
    preview_owner_t acquirePreviewOwner();
    void setPreview(preview_owner_t owner, const WolfWeatherProfile* p);
    /** What is actually falling, and which rule chose it ("parcel" / "region" / "menu"). */
    const WolfWeatherProfile& activeProfile() const { return mActive; }
    const std::string& activeSource() const { return mActiveSource; }
    /** Menu: pick a level 1..4 for a mode and turn it on at that level. */
    void setLevel(Mode m, S32 level);
    void clear();
    // <WolfViewer 2026-09-18> fog. Source: wolfweather.js setUserFog / render_manager.js _applyWeatherFog.
    /** Menu: the resident's own fog, 0..100 (0 = off). */
    void setUserFog(S32 percent);
    /** Menu tick: is THIS the fog in the air now (whoever set it)? */
    bool isFog(S32 percent) const { return mActive.mFog == percent; }
    /** The fog in the air now as an extinction coefficient, 1/metre; 0 = none. Safe before login and after shutdown.
        <WolfViewer 2026-10-04/> Faded out while the camera is under a roof (updateIndoors). */
    static F32 fogExtinction();
    // <WolfViewer 2026-10-04> INDOORS. Paul: "fog should never go inside buildings" and "add a
    // slight bit of light inside buildings". One roof cell over the camera is rayed every frame
    // (the precipitation's own roof test, WolfRoofGrid — rain and snow have their own grid, but
    // it only exists while something falls). Under a roof, eased over INDOOR_FADE_SECS:
    //  - the weather fog fades out (fogExtinction): it is the atmosphere's own distance haze
    //    thickened (llsettingsvo.cpp wolf_fogged_distance_multiplier), so it filled every room;
    //  - the ambient light is lifted to at least INDOOR_AMBIENT_FLOOR (indoorAmbient), so a room
    //    at night or under a black storm sky is dim, never pitch dark. 0.25 grey is EEP's own
    //    default ambient (llsettingsvo.cpp SETTING_AMBIENT DefaultParam); a brighter sky is untouched.
    static constexpr F32 INDOOR_ROOF_HALF_M = 1.f;     // one 2 m cell round the camera
    static constexpr F32 INDOOR_FADE_SECS = 0.5f;
    static constexpr F32 INDOOR_AMBIENT_FLOOR = 0.25f;
    /** 0 outdoors .. 1 under a roof, eased. Safe before login and after shutdown. */
    static F32 indoors();
    /** True when the agent avatar's head has a roof/cover overhead, independent of camera zoom. */
    static bool isAvatarUnderRoof();
    /** The sky's ambient with the indoor floor applied (unchanged outdoors). */
    static LLColor3 indoorAmbient(const LLColor3& ambient);
    // <WolfViewer 2026-09-18> the northern lights. Source: wolfweather.js setUserAurora /
    // render_manager.js _applyWeatherAurora.
    void setUserAurora(S32 percent);
    bool isAurora(S32 percent) const { return mActive.mAurora == percent; }
    /** The aurora's gate (WolfAurora::gate, wolfaurora.cpp): 0..1, the night and the fog; 0 = none. */
    static F32 auroraAmount();
    /** The active profile's aurora colour as the shader's palette index (0 = green). */
    static S32 auroraColorMode();

    // <WolfViewer 2026-09-18> SNOW ON THE GROUND. Source: wolfstorm environment_manager.js
    // updateSnowCover / snowCoverStep / sheltered and terrain_manager.js setSnowCover - same
    // numbers, same rules. Paul: "make the snow settle with the weather" "but obviously not in
    // houses". ONE number, mSnowCover 0..1, rises while it snows (a full cover in
    // SNOW_COVER_SECS[level]) and melts over SNOW_MELT_SECS; the terrain shaders lay snow by it.
    // WHERE NOT: a roof grid of SHELTER_N x SHELTER_N cells round the camera, each rayed from
    // above (the precipitation's own roof test, kept here so it lives on while the cover melts);
    // ground with something above it gets none. Beyond the grid the ground counts as open.
    static constexpr S32 SHELTER_N = 64;
    static constexpr S32 SHELTER_ATLAS_TILES = 4;    // 4x4 grid of 64x64 tiles = 256x256 atlas (tile 0 static, 1..15 dynamic linksets)
    static constexpr S32 SHELTER_ATLAS_DIM = SHELTER_N * SHELTER_ATLAS_TILES;
    static constexpr S32 DYN_SHELTER_SLOTS = 15;
    static constexpr S32 DYN_SHELTER_RAYS_PER_FRAME = 512; // 8 rows/frame -> full 64x64 tile in 8 frames
    static constexpr F32 SHELTER_HALF_M = 70.f;      // the snow box: 140 m round the camera
    static constexpr S32 SHELTER_RAYS_PER_FRAME = 48;
    static constexpr F32 SHELTER_HEADROOM_M = 0.6f;  // a hit this far above the ground is a roof
    static F32  snowCoverStep(F32 cover, bool snowing, S32 level, F32 dt, bool hold_cold = false, F32 melt_scale = 1.f);   // pure, for tests
    static bool sheltered(F32 landing_z, F32 ground_z);
    /** True when an agent-space point is open to settled snow (terrain or top of outdoor roads/docks/roofs). */
    bool isSnowOpenAtAgent(const LLVector3& pos_agent) const;
    F32  snowCover() const { return mSnowCover; }
    F32  rainWetness() const { return mRainWetness; }
    F32  rainIntensity() const { return mRainIntensity; }
    F32  avatarSnow() const { return mAvatarSnow; }
    /** Terrain draw pools: the cover, rain wetness/puddles, the roof grid and where it sits, region metres. */
    void bindSnowCover(LLGLSLShader* shader, LLViewerRegion* regionp);
    void unbindSnowCover(LLGLSLShader* shader);
    /** Per-batch local coordinates & local shelter tile for moving objects (mode 1) and non-rigged attachments (mode 2). */
    void applyObjectSnow(LLGLSLShader* shader, U8 mode, const LLUUID& root_id, const LLMatrix4* model_matrix);
    /** True only when a prim or its linkset root is actively moving/rocking/animated (excludes stationary scripted houses). */
    static bool isDynamicSnowObject(const LLViewerObject* vobj, const LLDrawable* drawable);
    /** Avatar/attachment shaders: outdoor snowfall accumulation + active rain sheen. */
    void bindAvatarWeather(LLGLSLShader* shader);
    // </WolfViewer>
    /** Menu tick: is this mode what is ACTUALLY falling now (preview, parcel, region or user)? */
    bool isOn(Mode m) const { return modeOf(mActive.mKind) == m; }
    /** Menu tick: is this mode on at this level? */
    bool isLevel(Mode m, S32 level) const { return isOn(m) && mActive.mLevel == level; }
    /**
     * True while something other than the resident's own menu decides the weather, so the
     * Weather menu can say so instead of silently doing nothing.
     * @return "parcel", "region" or "" — never "preview", which is the editor's own doing.
     */
    std::string overriddenBy() const;
    /** [WolfViewer 2026-10-15] the resident chose weather, fog or aurora from the menu (it outranks the land in this viewer). */
    bool hasOwnChoice() const { return menuChoice(); }
    /** [WolfViewer 2026-10-15] Paul: "make it default to regions weather when they land on the region to start with or
     *  parcels weather" - arriving on a region forgets the resident's own menu choice (rain/snow, fog, aurora); the land's
     *  weather applies again when its row arrives (WolfRegionWeather -> onRegionWeatherChanged). */
    void forgetOwnChoice() { mUser = Mode::NONE; mUserFog = 0; mUserAurora = 0; }
    /** Kept for callers that only ask "is the menu locked out". */
    bool forced() const { return !overriddenBy().empty(); }
    static Mode modeOf(WolfWeatherProfile::Kind k)
    {
        return k == WolfWeatherProfile::RAIN ? Mode::RAIN
             : k == WolfWeatherProfile::SNOW ? Mode::SNOW
             : k == WolfWeatherProfile::DUST ? Mode::DUST : Mode::NONE;
    }
    /** Every frame from LLAppViewer::idle(): the parcel sweep and the emitter's mode. */
    void idle();
    /** Synchronously complete roof probes and pre-seed weather particles around the camera for snapshots. */
    void prepareForSnapshot();
    // [FAR DRAW PERF 2026-11-14] The parcel sweep as a client of the shared object pass: the old sweep()'s loop body is
    // visit(), its tail endPass().
    void beginPass() override;
    void beginSlice() override;
    void visit(LLViewerObject* objectp) override;
    void endPass() override;
    /** [LIGHTNING 2026-09-13] The emitter's roof test at the camera; false when nothing falls. */
    bool cameraUnderRoof() const { return mSource.notNull() && !mSource->isDead() && mSource->cameraUnderRoof(); }

private:
    Mode effective() const { return mForced != Mode::NONE ? mForced : mUser; }
    S32  effectiveLevel() const
    {
        return mForced != Mode::NONE ? mForcedLevel
             : (mUser == Mode::RAIN ? mUserRainLevel
             : (mUser == Mode::DUST ? mUserDustLevel : mUserSnowLevel));
    }
    void apply();
    /** [FAR DRAW PERF 2026-11-14] The agent's region handle (0 = none) and parcel local id: what inAgentParcel tests against. */
    static void parcelKey(U64& region, S32& parcel);

    WolfWeatherProfile mActive;          ///< what is falling right now, whole
    std::string        mActiveSource;    ///< "preview" / "parcel" / "region" / "menu" / "hurricane" (the region's storm, apply())
    WolfWeatherPreviewRegistry<WolfWeatherProfile> mPreviews;
    preview_owner_t mNextPreviewOwner = 0;

    Mode mUser = Mode::NONE;
    S32  mUserRainLevel = 2;
    S32  mUserSnowLevel = 2;
    S32  mUserDustLevel = 2;
    S32  mUserAurora = 0;       // <WolfViewer 2026-09-18/> Source: wolfweather.js userAurora
    S32  mUserFog = 0;          // <WolfViewer 2026-09-18/> Source: wolfweather.js userFog
    Mode mForced = Mode::NONE;
    S32  mForcedLevel = 2;
    /** The whole profile a parcel prim asked for, so its look and sound travel with it. */
    WolfWeatherProfile mForcedProfile;
    bool mForcedFound = false;
    F64  mNextSweep = 0.0;
    F64  mNextStats = 0.0;
    // [FAR DRAW PERF 2026-11-14] the pass in progress: what the old sweep() kept in locals, and this frame's camera
    bool mPassFound = false;
    WolfWeatherProfile mPassProfile;
    S32  mPassInRange = 0;
    S32  mPassKnown = 0;
    U64  mPassRegion = 0;
    S32  mPassParcel = 0;
    bool mPassSpoiled = false;
    S32  mSpoiledRun = 0;   // [review 2] passes spoiled in a row; at 2 the next sweep is one whole walk (walkNow)
    LLVector3 mSliceCamera;
    F32  mSliceRangeSq = 0.f;
    class WolfObjectProps* mSliceProps = nullptr;
    class LLViewerParcelMgr* mSliceParcels = nullptr;
    LLPointer<WolfWeatherPartSource> mSource;
    // <WolfViewer 2026-09-18> snow cover state (see the note above)
    void updateSnowCover(F64 now);
    void updateIndoors(F64 now);   // <WolfViewer 2026-10-04/>
    // <WolfViewer 2026-10-04> The resident overrides the land's weather (wolfweatherstate.h
    // wolfWeatherSource `personal`): they chose weather from the menu, or they are not using the
    // shared environment (EEP off / their own sky or day cycle). Re-applied when that changes.
    static bool usingSharedEnvironment();
    bool menuChoice() const { return mUser != Mode::NONE || mUserFog > 0 || mUserAurora > 0; }
    /** [HURRICANE 2026-10-29] ticket #367: the region's storm (WolfRegionWeather::hurricane) at the camera now - README
     *  "Rain at a point": `level` 0..4 and whether the storm's share w = C env(r) >= 0.5 (its level then REPLACES the
     *  region's). False when no storm is running here. */
    static bool stormRainAtCamera(S32& level, bool& replaces);
    /** The last stormRainAtCamera answer apply() used (-1 = no storm, else level x 2 + replaces); idle() re-applies on a change. */
    static S32 stormRainKey();
    S32  mStormRainKey = -1;
    bool mSharedEnv = true;
    void updateShelter();
    F32  mSnowCover = 0.f;
    F32  mRainWetness = 0.f;
    F32  mRainIntensity = 0.f;
    F32  mAvatarSnow = 0.f;
    F64  mCoverLast = 0.0;
    // <WolfViewer 2026-09-26> The snow on the ground belongs to the region it fell in. After a
    // region change it is HELD (neither building nor melting) until the new region's weather
    // is known — the grid has answered and a parcel sweep has run — then kept if it snows
    // there too, or cleared at once if not. Before this it melted for MELT_SECS (8 minutes)
    // wherever the resident went (reported by a resident, 2026-09-26: "when one jumps from a region it
    // has the snow covered ... to one it has not, one still can see the snow").
    static constexpr F64 COVER_SETTLE_MAX_SECS = 15.0;   // give up waiting for an answer
    U64  mCoverRegion = 0;         // region handle the cover belongs to
    bool mCoverPending = false;
    F64  mCoverPendingSince = 0.0;
    U32  mCoverPendingSweep = 0;
    U32  mSweepCount = 0;
    // <WolfViewer 2026-12-08> #1258 Persist per-region ground snow/wetness across logoff/teleports.
    struct SavedSurfaceState
    {
        F32 mSnowCover = 0.f;
        F32 mRainWetness = 0.f;
        F64 mSavedEpoch = 0.0;
    };
    void loadSurfaceCache();
    void saveSurfaceCache(U64 handle, F32 snow_cover, F32 rain_wetness, bool flush_disk);
    bool mSurfaceCacheLoaded = false;
    std::map<U64, SavedSurfaceState> mSavedSurfaces;
    F64  mNextSurfaceFlush = 0.0;
    F32  mLastFlushedSnow = -1.f;
    F32  mLastFlushedWet = -1.f;
    U64  mSeededRegion = 0;
    U64  mSeedWaitingRegion = 0;
    F64  mSeedWaitSince = 0.0;
    U32  mSeedWaitSweep = 0;
    WolfRoofGrid mIndoorRoof;              // <WolfViewer 2026-10-04/> the roof over the camera
    F32  mIndoors = 0.f;                   // 0 outdoors .. 1 under a roof, eased
    F64  mIndoorLast = 0.0;
    WolfRoofGrid mShelter;                 // <WolfViewer 2026-10-02/> was mShelterZ / mShelterNext / mShelterCam
    bool mShelterInit = false;
    std::vector<U8> mShelterData;          // SHELTER_N^2 * 4 RGBA8 (RG encodes 16-bit roof height / open / unknown)
    LLPointer<LLImageRaw> mShelterRaw;
    LLPointer<LLViewerTexture> mShelterImage;
    F32  mShelterRegionOriginZ = 0.f;
    U32  mLastShelterRev = 0;
    F32  mLastShelterOriginZ = 0.f;
    bool mLastShelterFallbackOpen = true;
    bool mShelterDirty = false;
    bool mBindLogged = false;

    struct DynShelterSlot
    {
        LLUUID mRootId;
        U64    mGeomSig = 0;
        F64    mLastUsed = 0.0;
        LLVector3 mLocalU = LLVector3(1.f, 0.f, 0.f);
        LLVector3 mLocalV = LLVector3(0.f, 1.f, 0.f);
        LLVector3 mLocalUp = LLVector3(0.f, 0.f, 1.f);
        F32    mMinU = -0.5f, mMaxU = 0.5f;
        F32    mMinV = -0.5f, mMaxV = 0.5f;
        F32    mMinH = -0.5f, mMaxH = 0.5f;
        F32    mInvSpanU = 1.f;
        F32    mInvSpanV = 1.f;
        bool   mNeedsTile = false;
        bool   mBaked = false;
        bool   mHasTileData = false;
        LLVector3 mBakeLocalU = LLVector3(1.f, 0.f, 0.f);
        LLVector3 mBakeLocalV = LLVector3(0.f, 1.f, 0.f);
        LLVector3 mBakeLocalUp = LLVector3(0.f, 0.f, 1.f);
        F32    mBakeMinU = -0.5f, mBakeMaxU = 0.5f;
        F32    mBakeMinV = -0.5f, mBakeMaxV = 0.5f;
        F32    mBakeMinH = -0.5f, mBakeMaxH = 0.5f;
        F32    mBakeInvSpanU = 1.f;
        F32    mBakeInvSpanV = 1.f;
        bool   mBakeNeedsTile = false;
        S32    mNextRow = 0;
        std::vector<F32> mHeights;
    };
    DynShelterSlot mDynShelterSlots[DYN_SHELTER_SLOTS];
    LLGLSLShader*  mLastObjSnowShader = nullptr;
    U8             mLastObjSnowMode = 255;
    LLUUID         mLastObjSnowRootId;
    const LLMatrix4* mLastObjSnowMatrix = nullptr;
    // </WolfViewer>
};

#endif // WOLF_WEATHER_H
