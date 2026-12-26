/**
 * @file wolfterrainpaint.h
 * @brief WolfViewer: painted ground textures — roads and tracks drawn on the terrain (Build > Paint).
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

#ifndef WOLF_TERRAINPAINT_H
#define WOLF_TERRAINPAINT_H

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "llpanel.h"
#include "llpointer.h"
#include "llsingleton.h"
#include "lltool.h"
#include "wolfterrainlayers.h"   // [WOLF TERRAIN TEXTURES 2026-10-16] Record::mWolf

class LLButton;
class LLCheckBoxCtrl;
class LLColorSwatchCtrl;
class LLComboBox;
class LLLineEditor;
class LLRadioGroup;
class LLGLSLShader;
class LLSliderCtrl;
class LLSpinCtrl;
class LLTextBox;
class LLTextureCtrl;
class LLViewerFetchedTexture;
class LLViewerRegion;
class LLVector3;
class LLVOWater;

// Source: wolfstorm/js/world/terrain_paint.js (2026-09-10) — the same record, the same API,
// the same rasteriser and the same map layout; keep them in step.
//
// Paul: "add a tab to the build menu ... paint textures on to the terrain ... drawn on the
// terrain after the normal terrain textures have rezzed ... roads and tracks"; "only
// available on wolf territories grid"; "the user must have the rights"; "follow the
// direction the person is painting so they can draw roads"; "add transparency level".
//
// RECORD (wolfstorm.app php/terrain_paint.php, table robust.terrain_paint), one per region:
//   textures: six slots {id, scale} (scale = metres of stroke one repeat of the texture
//   covers along it), strokes: {t (slot 0-5, -1 = erase), w (width m), o (opacity), p
//   (region-metre polyline x,y,...)}. Later strokes cover earlier ones.
//
// RENDERING: per region an RGBA16F PAINT MAP (4 px/m, at most 2048 px a side for the agent's
// region, 1024 for a neighbour) rasterised from the strokes (composite()). [SMOOTH EDGES
// 2026-10-27, ticket 262] It is two sections of W x H texels stacked in one texture (W x 2H):
// section 0 = (along-phase = fract(metres along / tile) of the last "road" stroke, metres
// across its band from the left edge of travel / tile, weight of slot 4, weight of slot 5),
// section 1 = (weights of slots 0-3). A weight is how much of that palette texture covers the
// ground there (feathered coverage x opacity); the weights add up to 1 at most and the rest is
// the ground. Until 10-27 a texel held ONE slot (coded in the R,G radius) read from the nearest
// texel, so wherever two painted textures met there was a hard 0.25 m staircase ("a very
// jagged edge when I use the paint the ground", ticket 262). terrainF.glsl / pbrterrainF.glsl
// (wolfTerrainPaint) filter the weights bilinearly and mix every palette texture in by its
// weight over the ground after the composition blend, only once the region's own detail
// textures and every palette texture in use have loaded. Bound by lldrawpoolterrain.cpp
// through bind()/unbind(); the map is uploaded lazily there.
//
// RIGHTS: the service decides (region holder: anything; parcel owner: strokes whose whole
// band is on their land); canPaintAt/canPaintSegment here are the courtesy copy so the brush
// refuses before a save can fail. No credentials live in this (public) viewer: a save
// carries the agent and session ids, verified against the grid's presence service.
class WolfTerrainPaint : public LLSingleton<WolfTerrainPaint>
{
    LLSINGLETON(WolfTerrainPaint);
    ~WolfTerrainPaint();

public:
    // [6 SLOTS 2026-09-19] Palette textures per region (four until today): php/terrain_paint.php
    // PAINT_SLOTS and WolfStorm TerrainPaint.SLOTS are the same number. Each slot has its own
    // weight in the paint map (see RENDERING above) and is one sampler in both terrain shaders:
    // llviewershadermgr.cpp terrain_sampler_count() counts them against the GPU.
    static constexpr S32 SLOTS = 6;
    // [SMOOTH EDGES 2026-10-27, ticket 262] A stroke's coverage eases from nothing to full over
    // its outer FEATHER_FRAC of the half-width, but never over fewer than FEATHER_MIN_PX map
    // texels (was 1 texel = 0.25 m at 4 px/m: every brush up to 8 m wide had a hard edge).
    static constexpr F32 FEATHER_FRAC = 0.12f;
    static constexpr F32 FEATHER_MIN_PX = 2.f;
    static constexpr F32 MAP_PX_PER_M = 4.f;
    static constexpr S32 MAP_MAX_PX = 2048;
    static constexpr S32 MAP_MAX_PX_NEIGHBOUR = 1024;
    // <WolfViewer 2026-09-18> Source: terrain_paint.js MAP_MIN_PX_PER_M / MAP_WINDOW_PX_PER_M /
    // WINDOW_FADE_PX / WINDOW_CHECK_MS. Below 2 px/m (any region over 1024 m, e.g. 1536 m or 2048 m)
    // a whole-region map cannot hold a 0.5-1 m path, so the map becomes a camera-following window at
    // 2 px/m (ensureBuffers).
    static constexpr F32 MAP_MIN_PX_PER_M = 2.f;
    static constexpr F32 MAP_WINDOW_PX_PER_M = 2.f;
    static constexpr S32 WINDOW_FADE_PX = 48;
    static constexpr F64 WINDOW_CHECK_SECS = 0.5;
    static constexpr F32 MIN_WIDTH = 0.05f;
    static constexpr F32 FINE_RIBBON_MAX_W = 0.60f;   // strokes narrower than this (or per-stroke tinted) render as crisp 3D terrain ribbons
    static constexpr F32 MAX_WIDTH = 64.f;
    static constexpr F32 MIN_SCALE = 0.5f;
    static constexpr F32 MAX_SCALE = 64.f;
    // [PAINT LIMITS 2026-10-29, ticket 364] Only the fallback now (a region up to 1024 x 1024 m): the
    // service sends each region's own caps, which grow with a big region's area (php/terrain_paint_limits.php
    // paint_limits, payload "limits"), and save() checks against Record::mMaxStrokes / mMaxPoints.
    static constexpr S32 MAX_STROKES = 4000;
    static constexpr S32 MAX_POINTS = 80000;
    static constexpr F32 REFRESH_SECS = 120.f;
    static const char* API_URL;

    struct Slot
    {
        LLUUID mId;          // null = empty slot
        F32    mScale = 4.f; // metres per texture repeat
        bool   mWorld = true;    // true: the world grid (the default — Paul 09-10); false: square tiles following the stroke ("road")
        std::string mTint;       // "" (untinted #ffffff) or lowercase "#rrggbb"
    };
    struct Stroke
    {
        S32 mSlot = 0;       // 0-5, -1 = erase, -2 = water, -3 = mesh grass/flowers, -4 = painted 3D trees, -5 = ground text
        F32 mWidth = 4.f;
        F32 mOpacity = 1.f;
        std::vector<F32> mPoints;   // x0, y0, x1, y1, ... region metres
        std::vector<F32> mZ;        // water only: surface height per point (region metres)
        F32 mDepth = 1.f;           // water only: depth (m)
        F32 mLevel = 0.3f;          // water only, while being drawn: metres above the ground
        // [2026-10-29 ticket 355] the brush's shape: false = round (every stroke before, and the record's default), true =
        // a square on the region's grid, w a side, swept along the line ("b":"square" in the record). Never on water,
        // which is a ribbon along its line whatever the brush.
        bool mSquare = false;
        // Optional per-stroke colour tint on ground strokes (slot >= 0), or text colour on slot == -5.
        std::string mTint;
        // [MESH GRASS 2026-12-10] slot == -3
        S32 mGrassPreset = 1;       // 0..4 grass/reeds/wildflowers, 5..12 distinct CC0 3D flowers
        F32 mGrassHeight = 0.42f;   // blade/bloom height, m (0.08..2.0)
        std::string mGrassTint;     // "" (preset natural colour) or lowercase "#rrggbb"
        LLUUID mCustomTex;          // slot -3: custom grass/flower cutout texture; slot -4: custom leaf texture
        // [PAINTED TREES 2026-12-21] slot == -4
        S32 mTreePreset = 0;        // 0..7 Poly Haven CC0 tree & woodland presets
        F32 mTreeHeight = 11.5f;    // average tree height, m (2.0..28.0)
        std::string mTreeTint;      // "" (preset natural colour) or lowercase "#rrggbb"
        LLUUID mCustomBarkTex;      // slot -4: optional custom bark texture UUID
        // [TYPE ON THE GROUND 2026-12-26] slot == -5
        std::string mText;          // sanitised single-line UTF-8 text (1..120 chars)
        S32 mTextFont = 0;          // 0..TEXT_FONTS-1 bundled cross-platform font index
        F32 mTextSize = 1.20f;      // letter cap height, m (0.10..32.0)
    };
    struct Record
    {
        std::string mUuid;
        std::string mName;
        U64  mHandle = 0;
        S32  mSizeX = 256;
        S32  mSizeY = 256;
        S32  mMaxStrokes = MAX_STROKES;   // [ticket 364] payload limits.strokes (this region's cap)
        S32  mMaxPoints = MAX_POINTS;     // [ticket 364] payload limits.points
        S32  mVersion = 0;
        bool mEnabled = true;
        bool mStored = false;
        Slot mTextures[SLOTS];
        std::vector<Stroke> mStrokes;
        // [WOLF TERRAIN TEXTURES 2026-10-16] layout.wolfTextures (php/terrain_paint.php header),
        // parsed by WolfTerrainLayers::parse; mHasWolf false = the region's own four textures.
        bool mHasWolf = false;
        WolfTerrainLayerSet mWolf;
    };
    /** The Build > Paint working copy of the agent region's record. */
    struct Edit
    {
        U64  mHandle = 0;
        std::string mUuid;
        std::string mName;
        S32  mBaseVersion = 0;
        std::set<std::string> mBaseKeys;   // stroke identities as fetched, for the 409 merge
        Slot mTextures[SLOTS];
        std::vector<Stroke> mStrokes;
        bool mEnabled = true;
        bool mDirty = false;
        U32  mRev = 0;
        S32  mDropped = 0;
    };

    static constexpr F32 WATER_LEVEL_DEFAULT = 0.3f;
    static constexpr F32 WATER_DEPTH_DEFAULT = 1.f;
    static constexpr F32 WATER_SIMPLIFY_M = 0.20f;   // 3D Douglas-Peucker tolerance of a finished water stroke
    static constexpr S32 MAX_WATER_PLANES = 512;    // LLVOWater meshes per region
    // [MESH GRASS 2026-12-10] Painted 3D mesh grass & flower presets & limits
    static constexpr S32 GRASS_PRESETS = 13;
    static constexpr F32 GRASS_HEIGHT_MIN = 0.08f;
    static constexpr F32 GRASS_HEIGHT_MAX = 2.0f;
    struct GrassPresetDef
    {
        const char* mName;
        F32 mDefaultHeight;
        F32 mDefaultDensity;
        F32 mPreviewRGB[3];
    };
    static const GrassPresetDef& grassPresetDef(S32 preset);
    static S32  clampGrassPreset(S32 p);
    static F32  clampGrassHeight(F32 h);
    static std::string normaliseTint(const std::string& hex);
    static bool parseTintRGB(const std::string& hex, F32 out_rgb[3]);
    static std::string colorToHex(const LLColor4& c);
    static bool isFineRibbonStroke(const Stroke& s);
    // [PAINTED TREES 2026-12-21] Painted 3D CC0 Poly Haven tree presets & limits
    static constexpr S32 TREE_PRESETS = 8;
    static constexpr F32 TREE_HEIGHT_MIN = 2.0f;
    static constexpr F32 TREE_HEIGHT_MAX = 28.0f;
    struct TreePresetDef
    {
        const char* mName;
        F32 mDefaultHeight;
        F32 mDefaultDensity;
        F32 mPreviewRGB[3];
    };
    static const TreePresetDef& treePresetDef(S32 preset);
    static S32  clampTreePreset(S32 p);
    static F32  clampTreeHeight(F32 h);
    // [TYPE ON THE GROUND 2026-12-26] Ground text stamp presets & limits
    static constexpr S32 TEXT_FONTS = 8;
    static constexpr F32 TEXT_SIZE_MIN = 0.10f;
    static constexpr F32 TEXT_SIZE_MAX = 32.0f;
    static constexpr S32 TEXT_MAX_CHARS = 120;
    struct TextFontDef
    {
        const char* mLabel;
        const char* mFile;
    };
    static const TextFontDef& textFontDef(S32 font_idx);
    static S32  clampTextFont(S32 f);
    static F32  clampTextSize(F32 h);
    static std::string sanitiseText(const std::string& raw);
    bool measureTextStrip(S32 font_idx, const std::string& text, F32 letter_size_m, F32& out_len_m, F32& out_h_m) const;
    bool canPaintText(F32 x0, F32 y0, F32 x1, F32 y1, F32 strip_h) const;
    bool beginTextStamp(const std::string& text, S32 font_idx, F32 letter_size_m, const std::string& colour_hex,
                        F32 x0, F32 y0, F32 x1, F32 y1, F32 strip_h);
    void updateTextStamp(F32 x0, F32 y0, F32 x1, F32 y1, F32 strip_h);
    /** Active stroke stream + signature for a live region (includes edits + in-progress grass/erase drag). */
    bool activeStrokesFor(U64 handle, std::vector<Stroke>& out_strokes, std::string& out_sig, bool& out_enabled) const;
    /** [SWIM BUBBLES 2026-11-02] Append every live painted-water surface mesh (every region's layer). */
    void appendWaterPlanes(std::vector<LLVOWater*>& out) const;
    /** Query painted water bodies (circular dabs and round-capped capsule ribbons). */
    bool waterAt(const LLVector3& pos_agent, F32& out_surface_agent_z, bool depth_test = true) const;
    F32  waterDistance(const LLVector3& pos_agent, bool& out_inside) const;
    static F32 clampWidth(F32 w);
    static F32 clampOpacity(F32 o);
    static F32 clampScale(F32 s);
    static std::string strokeKey(const Stroke& s);
    /** Does the erase band cross the water band? (terrain_paint_water.js intersects — keep in step) */
    static bool waterIntersects(const Stroke& water, const Stroke& erase);
    /** Douglas-Peucker on a water stroke, heights kept in step (terrain_paint_water.js simplify). */
    static void simplifyWater(Stroke& s, F32 tol);

    /** Every frame from LLAppViewer::idle (never from the render pass — it creates and kills objects): fetch on region change / every REFRESH_SECS, bake a slice, keep the water planes. */
    void idle();
    void refresh();
    const Record* current() const;
    /** [WOLF TERRAIN TEXTURES 2026-10-16] The fetched record of any region in the world by handle, or null. */
    const Record* recordFor(U64 handle) const;
    /** [WOLF TERRAIN TEXTURES 2026-10-16] Store a region payload the service returned (WolfTerrainLayers save). */
    void acceptRecord(const LLSD& region_payload);
    bool onGrid() const { return current() != nullptr; }
    bool fetching() const { return mFetching; }
    U64  fetchedFor() const { return mFetchedForHandle; }
    F64  lastFetchAgeSecs() const;
    const std::string& lastError() const { return mLastError; }

    /** lldrawpoolterrain.cpp: bind the map + palette for the region being drawn (or switch the paint off). */
    void bind(LLGLSLShader* shader, LLViewerRegion* regionp);
    void unbind(LLGLSLShader* shader);
    /** pipeline.cpp deferred pass: render fine-detail (< 0.60 m) & per-stroke-colour ground paint ribbons. */
    void renderFineDeferred();

    // ── editing ────────────────────────────────────────────────────────────────────
    Edit* beginEdit();
    Edit* edit() { return mEdit.get(); }
    void  endEdit();
    /** Something outside the brush changed (undo, clear, enabled): rebake the preview. */
    void  editChanged();
    /** A palette slot changed; rebakes only when a used slot's tile length changed. */
    void  editPaletteChanged();
    bool  canEditAll() const;
    bool  canPaintAt(F32 x, F32 y, F32 w) const;
    bool  canPaintSegment(F32 x0, F32 y0, F32 x1, F32 y1, F32 w) const;
    /** The brush over the agent's terrain (region metres). */
    /** slot -2 = water: `level` m above ground, `depth` m deep. slot -3 = mesh grass/flowers. slot -4 = painted 3D trees. */
    bool  beginStroke(S32 slot, F32 w, F32 o, F32 x, F32 y, F32 level = WATER_LEVEL_DEFAULT, F32 depth = WATER_DEPTH_DEFAULT,
                      bool square = false, S32 grass_preset = 1, F32 grass_height = 0.42f, const std::string& grass_tint = "",
                      S32 tree_preset = 0, F32 tree_height = 11.5f,
                      const std::string& stroke_tint = "", const std::string& tree_tint = "",
                      const LLUUID& custom_tex = LLUUID::null, const LLUUID& custom_bark_tex = LLUUID::null);
    void  extendStroke(F32 x, F32 y);
    const Stroke* endStroke();
    bool  strokeInProgress() const { return mLiveStroke; }
    /** True while the agent region's paint map is still being baked (a stroke cannot start yet). */
    bool  agentLayerBaking() const;
    /** True when the working copy has changes no save has taken; names the region for the quit prompt. */
    bool  hasUnsavedPaint(std::string& region_name) const;
    /** Why the last endStroke() returned null on a rights refusal (cleared when read). */
    std::string takeRefusal() { std::string m = mLastRefusal; mLastRefusal.clear(); return m; }
    /** Save the working copy; the result arrives through saving()/lastError() and a notification. */
    void  save();
    bool  saving() const { return mSaving; }
    /** Diagnostics for the panel. */
    S32   bakes() const { return mBakes; }

private:
    struct Box { S32 x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool empty() const { return x1 <= x0 || y1 <= y0; } };
    /** The baked paint of one region. */
    struct Layer
    {
        U64  mHandle = 0;
        S32  mW = 0, mH = 0;
        F32  mPpm = 0.f;
        S32  mSizeX = 0, mSizeY = 0;
        // <WolfViewer 2026-09-18> Source: terrain_paint.js TerrainPaintLayer windowed/winX/winY/
        // winW/winH — the part of the region the map covers, region metres; the whole region
        // unless mWindowed.
        bool mWindowed = false;
        F32  mWinX = 0.f, mWinY = 0.f, mWinW = 0.f, mWinH = 0.f;
        // RGBA16F half floats, two sections of mW x mH texels (RENDERING above): section 0 at
        // [0, mW*mH*4) = (along-phase, across, weight 4, weight 5), section 1 after it = weights 0-3.
        std::vector<U16> mMap;
        U32  mTex = 0;                  // GL texture, uploaded lazily by bind()
        bool mDirtyGL = false;
        F64  mLastUpload = 0.0;         // uploads are throttled while a bake is in progress
        bool mHasPaint = false;
        bool mUsed[SLOTS] = {};
        F32  mScales[SLOTS] = { 4.f, 4.f, 4.f, 4.f, 4.f, 4.f };
        bool mWorld[SLOTS] = { true, true, true, true, true, true };
        std::string mTint[SLOTS];
        LLPointer<LLViewerFetchedTexture> mPalette[SLOTS];
        std::string mKey;               // the layout the layer follows (edit revision / record version)
        std::string mTexSig;            // what the paint MAP was baked from (texture strokes + tiles)
        std::string mSigKey;   // <WolfViewer 2026-10-02/> the stored record's key mTexSig was computed for (idle)
        std::string mFineKey;           // what the fine-detail / per-stroke-colour ribbon meshes were built from
        struct FineBatch
        {
            S32 mSlot = 0;
            LLPointer<class LLVertexBuffer> mVB;
            U32 mVerts = 0;
            U32 mIndices = 0;
        };
        std::vector<FineBatch> mFineBatches;
        struct TextBatch
        {
            LLPointer<class LLViewerTexture> mTex;
            LLPointer<class LLVertexBuffer> mVB;
            U32 mVerts = 0;
            U32 mIndices = 0;
        };
        std::vector<TextBatch> mTextBatches;
        std::string mWaterKey;          // what the water ribbons were built from
        std::vector<LLPointer<LLVOWater>> mWater;   // conforming ribbon/pond meshes
        std::vector<Stroke> mWaterStrokes;          // surviving strokes matching mWater (for waterAt/waterDistance)
        LLPointer<LLVOWater> mLiveWaterObj;         // live preview ribbon while dragging water
        std::string mLiveWaterSig;
        // per-stroke scratch: nearest-segment distance, metres along, signed lateral (left +)
        std::vector<F32> mSDist, mSAlong, mSLat;
        Box  mSBox;
        bool mSBoxSet = false;
        // an incremental bake in progress (idle() does a slice per frame)
        std::vector<Stroke> mPending;
        size_t mPendingIndex = 0;
        bool mBaking = false;
        // the brush drag in progress; mLiveBase is the map as committed before it began; the
        // whole stroke is re-rasterised on every update (updateLiveStroke)
        bool mLive = false;
        std::vector<U16> mLiveBase;
        Stroke mLiveStroke;
        Box  mLiveBox;
        bool mLiveBoxSet = false;
    };

    void fetchCoro(std::vector<U64> handles);
    void saveCoro(std::string region_uuid, LLSD body_layout, bool enabled, S32 version, bool retried);
    /** The working copy's layout as the service wants it (textures + strokes). */
    LLSD editLayoutLLSD() const;
    std::vector<U64> neighbourHandles() const;
    static Record parseRecord(const LLSD& r);
    static Stroke parseStroke(const LLSD& s, bool& ok);
    static LLSD strokeToLLSD(const Stroke& s);
    void mergeOnto(const Record& theirs);

    /** The layout a region should show: the edit for the agent's region, else the stored record. */
    bool layoutFor(U64 handle, const Slot*& textures, const std::vector<Stroke>*& strokes, std::string& key) const;
    Layer& layerFor(LLViewerRegion* regionp);
    void ensureBuffers(Layer& L, LLViewerRegion* regionp);
    // <WolfViewer 2026-09-18> Source: terrain_paint.js windowOriginFor / recentre /
    // _fadeWindowEdge / TerrainPaint.cameraIn.
    static void windowOriginFor(const Layer& L, F32 cx, F32 cy, F32& ox, F32& oy);
    static bool recentre(Layer& L, F32 cx, F32 cy);
    static void fadeWindowEdge(Layer& L);
    static bool cameraIn(LLViewerRegion* regionp, F32& cx, F32& cy);
    F64  mNextWindowCheck = 0.0;
    void ensureScratch(Layer& L);
    void clearScratch(Layer& L);
    void releaseLayer(Layer& L);
    void setPalette(Layer& L, const Slot* textures, bool& bakeChanged);
    void updateLiveStroke(Layer& L);
    static U16 f32_to_f16(F32 v);
    static F32 f16_to_f32(U16 h);
    void startBake(Layer& L, const std::vector<Stroke>& strokes);
    static std::string texSig(const std::string& key, const Slot* textures, const std::vector<Stroke>& strokes);
    void rebuildWater(Layer& L, LLViewerRegion* regionp, const std::vector<Stroke>& strokes);
    void rebuildFine(Layer& L, LLViewerRegion* regionp, const std::vector<Stroke>& strokes);
    void updateLiveWater(Layer& L, LLViewerRegion* regionp);
    void killWater(Layer& L);
    void bakeSlice(Layer& L, F64 budget_secs);
    Box  bbox(const Layer& L, const F32* pts, size_t n, F32 w) const;
    static void unionBox(Box& a, bool& a_set, const Box& b);
    bool rasterSegment(Layer& L, F32 x0, F32 y0, F32 x1, F32 y1, F32 w, F32 cum, bool square, Box& out);
    bool rasterPolyline(Layer& L, const std::vector<F32>& p, F32 w, bool square, Box& out);
    void composite(Layer& L, const Box& bb, const Stroke& s, const std::vector<U16>& src, std::vector<U16>& dst);
    // [SMOOTH EDGES 2026-10-27] Index in mMap of slot k's weight at texel p (= j·mW + i):
    // slots 0-3 are section 1 (R,G,B,A), slots 4-5 section 0 (B,A) - see RENDERING above.
    static size_t weightIndex(const Layer& L, size_t p, S32 k)
    {
        return k < 4 ? (size_t)L.mW * (size_t)L.mH * 4 + p * 4 + (size_t)k : p * 4 + 2 + (size_t)(k - 4);
    }
    void rasterStroke(Layer& L, const Stroke& s);
    bool layerReady(const Layer& L, LLViewerRegion* regionp) const;
    void upload(Layer& L);

    std::map<U64, Record> mByHandle;
    std::map<U64, Layer>  mLayers;
    std::unique_ptr<Edit> mEdit;
    struct TextGlyphTex
    {
        bool mValid = false;
        LLPointer<class LLViewerTexture> mTex;
        F32 mUMax = 1.f;
        F32 mVMax = 1.f;
        F32 mLenPerM = 1.f;
        F32 mHPerM = 1.f;
    };
    const TextGlyphTex* getOrBuildTextGlyphs(S32 font_idx, const std::string& text) const;
    mutable std::map<std::string, TextGlyphTex> mTextCache;
    bool mLiveStroke = false;
    bool mLiveIsWater = false;
    bool mLiveIsGrass = false;
    bool mLiveIsTree = false;
    bool mLiveIsText = false;
    Stroke mLiveWater;
    Stroke mLiveGrass;
    Stroke mLiveTree;
    Stroke mLiveText;
    std::string mLastRefusal;
    // Rubber band (terrain_paint.js extendStroke): fixed corners, the hand's path since the last
    // one, the cursor, and the deviation that fixes a corner.
    std::vector<F32> mBandAnchors, mBandRaw;
    std::vector<F32> mBandAnchorZ, mBandRawZ;
    F32  mBandCursor[2] = { 0.f, 0.f };
    F32  mBandCursorZ = 0.f;
    bool mBandHasCursor = false;
    F32  mBandTol = 0.3f;
    U64  mFetchedForHandle = 0;
    F64  mNextRefresh = 0.0;
    std::vector<U64> mRequestedHandles;   // <WolfViewer 2026-09-23/> the set the last fetch asked for
    F64 mNextNeighbourCheck = 0.0;       // <WolfViewer 2026-09-23/> idle compares the neighbour set once a second
    F64  mLastFetchAt = 0.0;
    bool mFetching = false;
    bool mSaving = false;
    S32  mBakes = 0;
    std::string mLastError;
};

/**
 * The brush over the 3-D view: drag on the ground to lay a stroke (Source: lltoolbrush.cpp
 * LLToolBrushLand for the drag tool shape — mousePointOnLandGlobal, mouse capture, hover
 * cursor). The panel's "Paint on the ground" button selects it in the basic toolset.
 */
class WolfToolTerrainPaint : public LLTool, public LLSingleton<WolfToolTerrainPaint>
{
    LLSINGLETON(WolfToolTerrainPaint);
public:
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    void handleSelect() override;
    void handleDeselect() override;
    bool isAlwaysRendered() override { return true; }
    void render() override;
    void onMouseCaptureLost() override;
    /** Esc puts the brush down (back to the edit tool). */
    bool handleKey(KEY key, MASK mask) override;

    /** Brush settings the panel edits (persisted: WolfTerrainPaintBrushWidth / ...Transparency). */
    /** 0-3 a palette slot, -2 water. */
    void setSlot(S32 slot) { mSlot = slot; }
    S32  slot() const { return mSlot; }
    void setErase(bool b) { mErase = b; }
    bool erase() const { return mErase; }
    /** The tool's last complaint for the panel's status line (cleared when read). */
    std::string takeMessage() { std::string m = mMessage; mMessage.clear(); return m; }

private:
    bool hit(S32 x, S32 y, F32& rx, F32& ry, F32& rz) const;
    bool computeTextPlacement(F32 hit_x, F32 hit_y, F32 anchor_x, F32 anchor_y, bool dragging,
                              F32& out_x0, F32& out_y0, F32& out_x1, F32& out_y1, F32& out_strip_h,
                              std::string& out_err) const;
    void finishStroke();
    F32  brushWidth() const;
    F32  brushOpacity() const;
    /** [ticket 355] Square chosen in the window (WolfTerrainPaintBrushShape); water strokes are never square. */
    bool brushSquare() const;

    S32  mSlot = 0;
    bool mErase = false;
    S32  mMouseX = 0, mMouseY = 0;
    bool mGotHover = false;
    bool mDragging = false;
    bool mStoppedOnce = false;
    F32  mLastX = 0.f, mLastY = 0.f;
    std::string mMessage;
};

/** Build floater > Paint (floater_tools.xml wolf_terrain_paint_panel). */
class WolfPanelTerrainPaint : public LLPanel
{
public:
    enum Mode
    {
        MODE_TEXTURES = 0,
        MODE_TEXT = 1,
        MODE_GRASS = 2,
        MODE_FLOWERS = 3,
        MODE_TREES = 4,
        MODE_WATER = 5,
        MODE_ERASE = 6,
        MODE_COUNT = 7
    };

    WolfPanelTerrainPaint();
    bool postBuild() override;
    void draw() override;
    bool mFitted = false;   // see draw() / WolfGrid::fitFloaterToContents
    void refresh() override;

private:
    void rebuild();
    void setMode(Mode mode, bool announce = false);
    void updateModeVisibility();
    std::string activeBrushName() const;
    void onTexture(S32 slot);
    void onActiveTexScale();
    void onClearSlot(S32 slot);
    void onTexMode(bool world);
    void onSlotTint();
    void onSlotTintReset();
    void onSolidColourSlot();
    void onStrokeTint();
    void onStrokeTintReset();
    void onSelectTexSlot(S32 slot);
    void onTextInputChanged();
    void onTextFontChanged();
    void onTextSizeSlider();
    void onTextSizeSpin();
    void onTextSizeChip(F32 h);
    void onTextColourChanged();
    void onTextColourPreset(const std::string& hex);
    void onTextFacingChanged();
    void onTextAngleChanged();
    void onWaterParam();
    void onWaterPreset(F32 level, F32 depth, const char* name);
    void onGrassPresetCard(S32 preset);
    void onGrassParam(bool from_flower);
    void onGrassTint(bool from_flower);
    void onGrassTintReset();
    void onGrassTex(bool from_flower);
    void onGrassTexReset();
    void onTreePresetCard(S32 preset);
    void onTreeParam();
    void onTreeTint();
    void onTreeTintReset();
    void onTreeTex();
    void onTreeBarkTex();
    void onTreeTexReset();
    void onWidth();
    void onWidthSpin();
    void onWidthChip(F32 w);
    void onShapeBtn(bool square);
    void onTransparency();
    void onArm();
    void onEnabled();
    void onUndo();
    void onClear();
    void onRevert();
    void onSave();
    void setStatus(const std::string& msg, bool error);
    bool armed() const;

    Mode mMode = MODE_TEXTURES;
    bool mModeInitialized = false;
    S32  mActiveTexSlot = 0;
    S32  mLastGrassPreset = 1;
    S32  mLastFlowerPreset = 7;

    LLTextBox*      mRegionHdr = nullptr;
    LLTextBox*      mNote = nullptr;
    LLTextBox*      mStatus = nullptr;
    LLTextBox*      mCount = nullptr;
    LLButton*       mModeBtn[MODE_COUNT] = {};
    LLTextBox*      mModeCnt[MODE_COUNT] = {};
    LLPanel*        mModePanel[MODE_COUNT] = {};

    // Textures mode
    LLTextureCtrl*  mTex[WolfTerrainPaint::SLOTS] = {};
    LLButton*       mUse[WolfTerrainPaint::SLOTS] = {};
    LLButton*       mClearSlot[WolfTerrainPaint::SLOTS] = {};
    LLTextBox*      mSlotMeta[WolfTerrainPaint::SLOTS] = {};
    LLTextBox*      mSlotUsed[WolfTerrainPaint::SLOTS] = {};
    LLTextBox*      mActiveSlotLbl = nullptr;
    LLSpinCtrl*     mActiveTexScale = nullptr;
    LLButton*       mTexModeGrid = nullptr;
    LLButton*       mTexModePath = nullptr;
    LLColorSwatchCtrl* mSlotTint = nullptr;
    LLButton*       mSlotTintReset = nullptr;
    LLButton*       mSlotSolidBtn = nullptr;
    LLColorSwatchCtrl* mStrokeTint = nullptr;
    LLButton*       mStrokeTintReset = nullptr;

    // Text mode (Type on the Ground)
    LLLineEditor*   mTextInput = nullptr;
    LLTextBox*      mTextChars = nullptr;
    LLComboBox*     mTextFont = nullptr;
    LLColorSwatchCtrl* mTextColour = nullptr;
    LLSpinCtrl*     mTextSizeSpin = nullptr;
    LLSliderCtrl*   mTextSize = nullptr;
    LLComboBox*     mTextFacing = nullptr;
    LLSpinCtrl*     mTextAngle = nullptr;

    // Grass mode (presets 0..4) & Flowers mode (presets 5..12)
    LLButton*       mGrassCard[5] = {};
    LLSpinCtrl*     mGrassHeight = nullptr;
    LLSliderCtrl*   mGrassDensity = nullptr;
    LLColorSwatchCtrl* mGrassTint = nullptr;
    LLTextureCtrl*  mGrassTex = nullptr;
    LLButton*       mFlowerCard[8] = {};
    LLSpinCtrl*     mFlowerHeight = nullptr;
    LLSliderCtrl*   mFlowerDensity = nullptr;
    LLColorSwatchCtrl* mFlowerTint = nullptr;
    LLTextureCtrl*  mFlowerTex = nullptr;

    // Trees mode (presets 0..7)
    LLButton*       mTreeCard[WolfTerrainPaint::TREE_PRESETS] = {};
    LLSpinCtrl*     mTreeHeight = nullptr;
    LLSliderCtrl*   mTreeDensity = nullptr;
    LLColorSwatchCtrl* mTreeTint = nullptr;
    LLTextureCtrl*  mTreeTex = nullptr;
    LLTextureCtrl*  mTreeBarkTex = nullptr;

    // Water mode
    LLSpinCtrl*     mWaterLevel = nullptr;
    LLSpinCtrl*     mWaterDepth = nullptr;

    // Erase mode
    LLTextBox*      mEraseSummary = nullptr;

    // Brush controls
    LLSliderCtrl*   mWidth = nullptr;
    LLSpinCtrl*     mWidthSpin = nullptr;
    LLButton*       mShapeRound = nullptr;
    LLButton*       mShapeSquare = nullptr;
    LLTextBox*      mTransparencyLbl = nullptr;
    LLSliderCtrl*   mTransparency = nullptr;
    LLTextBox*      mBrushContextTip = nullptr;

    // Actions
    LLButton*       mArm = nullptr;
    LLCheckBoxCtrl* mEnabled = nullptr;
    LLButton*       mUndo = nullptr;
    LLButton*       mClear = nullptr;
    LLButton*       mSave = nullptr;
    LLButton*       mCaves = nullptr;        // [WOLF CAVE 2026-10-12] Caves... (Wolf only)
    std::vector<WolfTerrainPaint::Stroke> mClearedStrokes;
    U64  mShownHandle = 0;
    S32  mShownVersion = -1;
    U32  mShownRev = 0xffffffff;
    bool mWasSaving = false;
    bool mShownFetching = false;
    bool mShownArmed = false;
    F64  mNextPoll = 0.0;
};

#endif // WOLF_TERRAINPAINT_H
