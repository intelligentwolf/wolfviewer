/**
 * @file wolfterrainpaint.cpp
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

#include "llviewerprecompiledheaders.h"
#include <algorithm>
#include <array>
#include <cmath>

#include "wolfterrainpaint.h"

#include <boost/json.hpp>

#include "llagent.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llcolorswatch.h"
#include "llcombobox.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "lldir.h"
#include "llfloatertools.h"
#include "llfocusmgr.h"
#include "llfontfreetype.h"
#include "llfontgl.h"
#include "llframetimer.h"
#include "llgl.h"
#include "llglslshader.h"
#include "llhttpconstants.h"
#include "llimage.h"
#include "llimagegl.h"
#include "lllineeditor.h"
#include "llnotificationsutil.h"
#include "llradiogroup.h"
#include "llrender.h"
#include "llsdjson.h"
#include "llsliderctrl.h"
#include "llspinctrl.h"
#include "llsurface.h"
#include "lltextbox.h"
#include "lltexturectrl.h"
#include "lltoolcomp.h"
#include "lltoolmgr.h"
#include "lluictrlfactory.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerparceloverlay.h"
#include "llviewerregion.h"
#include "llviewershadermgr.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include "llviewerwindow.h"
#include "llvertexbuffer.h"
#include "llvlcomposition.h"
#include "llworld.h"
#include "llviewerobjectlist.h"
#include "roles_constants.h"
#include "llvowater.h"
#include "m3math.h"
#include "pipeline.h"
#include "vk/wolfvkstate.h"
#include "wolfcave.h"   // [WOLF CAVE 2026-10-12]
#include "llfloaterreg.h"
#include "vk/wolfcoreloader.h"
#include "wolfgrid.h"
#include "wolfnearbyregions.h"
#include "wolfweather.h"

// Source: wolfstorm/js/world/terrain_paint.js TerrainPaint.API — one host owns the data for every viewer.
const char* WolfTerrainPaint::API_URL = "https://wolfstorm.app/php/terrain_paint.php";

static LLPanelInjector<WolfPanelTerrainPaint> t_wolf_panel_terrain_paint("wolf_panel_terrain_paint");

namespace
{
    constexpr F32 TAU = 6.2831853f;

    LLSD json_to_llsd(const LLSD::Binary& bytes)
    {
        std::string text(bytes.begin(), bytes.end());
        boost::system::error_code ec;
        boost::json::value v = boost::json::parse(text, ec);
        if (ec) return LLSD();
        return LlsdFromJson(v);
    }

    void notify(const std::string& msg)
    {
        LLNotificationsUtil::add("GenericAlertOK", LLSD().with("MESSAGE", msg));
    }

    F32 round2(F32 v) { return roundf(v * 100.f) / 100.f; }
    F32 round3(F32 v) { return roundf(v * 1000.f) / 1000.f; }

    inline bool pt_covered_by_erase(F32 px, F32 py, const WolfTerrainPaint::Stroke& er)
    {
        if (er.mPoints.size() < 2) return false;
        const F32 r = WolfTerrainPaint::clampWidth(er.mWidth) * 0.5f;
        const F32 r2 = r * r;
        auto check_seg = [&](F32 ax, F32 ay, F32 bx, F32 by) -> bool
        {
            if (er.mSquare)
            {
                const F32 rx = px - ax, ry = py - ay, dx = bx - ax, dy = by - ay;
                auto at = [&](F32 t) { return llmax(fabsf(rx - t * dx), fabsf(ry - t * dy)); };
                F32 best = llmin(at(0.f), at(1.f));
                auto try_t = [&](F32 num, F32 den) {
                    if (fabsf(den) <= 1e-9f) return;
                    const F32 t = num / den;
                    if (t > 0.f && t < 1.f) best = llmin(best, at(t));
                };
                try_t(rx, dx);
                try_t(ry, dy);
                try_t(rx - ry, dx - dy);
                try_t(rx + ry, dx + dy);
                return best <= r;
            }
            const F32 vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
            const F32 t = l2 > 1e-9f ? llclamp(((px - ax) * vx + (py - ay) * vy) / l2, 0.f, 1.f) : 0.f;
            const F32 qx = px - (ax + t * vx), qy = py - (ay + t * vy);
            return (qx * qx + qy * qy) <= r2;
        };
        if (er.mPoints.size() == 2) return check_seg(er.mPoints[0], er.mPoints[1], er.mPoints[0], er.mPoints[1]);
        for (size_t k = 2; k + 1 < er.mPoints.size(); k += 2)
        {
            if (check_seg(er.mPoints[k - 2], er.mPoints[k - 1], er.mPoints[k], er.mPoints[k + 1])) return true;
        }
        return false;
    }

    struct FineVert
    {
        LLVector3 mP, mN;
        LLVector2 mUV;
        LLColor4U mC;
    };
}

// IEEE 754 binary16, round to nearest even — the same numbers THREE.DataUtils.toHalfFloat writes.
U16 WolfTerrainPaint::f32_to_f16(F32 v)
{
    U32 x; memcpy(&x, &v, 4);
    const U16 sign = (U16)((x >> 16) & 0x8000);
    S32 exp = (S32)((x >> 23) & 0xff);
    U32 mant = x & 0x7fffff;
    if (exp == 0xff) return (U16)(sign | 0x7c00 | (mant ? 0x200 : 0));
    S32 e = exp - 127 + 15;
    if (e >= 0x1f) return (U16)(sign | 0x7c00);
    if (e <= 0)
    {
        if (e < -10) return sign;
        mant |= 0x800000;
        const S32 shift = 14 - e;
        U32 hm = mant >> shift;
        if ((mant >> (shift - 1)) & 1) ++hm;
        return (U16)(sign | hm);
    }
    U32 hv = sign | ((U32)e << 10) | (mant >> 13);
    if (mant & 0x1000) ++hv;
    return (U16)hv;
}

F32 WolfTerrainPaint::f16_to_f32(U16 hv)
{
    const F32 sign = (hv & 0x8000) ? -1.f : 1.f;
    const S32 exp = (hv >> 10) & 0x1f;
    const S32 mant = hv & 0x3ff;
    if (exp == 0) return sign * (F32)mant * ldexpf(1.f, -24);
    if (exp == 0x1f) return mant ? NAN : sign * INFINITY;
    return sign * (1.f + (F32)mant / 1024.f) * ldexpf(1.f, exp - 15);
}

// ═══════════════════════════════════════════════════════════════════════════════════════
// WolfTerrainPaint — records, layers, the brush, save
// ═══════════════════════════════════════════════════════════════════════════════════════

WolfTerrainPaint::WolfTerrainPaint() {}
WolfTerrainPaint::~WolfTerrainPaint()
{
    for (auto& kv : mLayers) releaseLayer(kv.second);
    mTextCache.clear();
}

F32 WolfTerrainPaint::clampWidth(F32 w)   { return std::isfinite(w) ? llclamp(w, MIN_WIDTH, MAX_WIDTH) : 4.f; }
F32 WolfTerrainPaint::clampOpacity(F32 o) { return std::isfinite(o) ? llclamp(o, 0.05f, 1.f) : 1.f; }
F32 WolfTerrainPaint::clampScale(F32 s)   { return std::isfinite(s) ? llclamp(s, MIN_SCALE, MAX_SCALE) : 4.f; }
S32 WolfTerrainPaint::clampGrassPreset(S32 p) { return llclamp(p, 0, GRASS_PRESETS - 1); }
F32 WolfTerrainPaint::clampGrassHeight(F32 h) { return std::isfinite(h) ? llclamp(h, GRASS_HEIGHT_MIN, GRASS_HEIGHT_MAX) : 0.42f; }
S32 WolfTerrainPaint::clampTreePreset(S32 p) { return llclamp(p, 0, TREE_PRESETS - 1); }
F32 WolfTerrainPaint::clampTreeHeight(F32 h) { return std::isfinite(h) ? llclamp(h, TREE_HEIGHT_MIN, TREE_HEIGHT_MAX) : 11.5f; }
S32 WolfTerrainPaint::clampTextFont(S32 f) { return llclamp(f, 0, TEXT_FONTS - 1); }
F32 WolfTerrainPaint::clampTextSize(F32 h) { return std::isfinite(h) ? llclamp(h, TEXT_SIZE_MIN, TEXT_SIZE_MAX) : 1.20f; }

const WolfTerrainPaint::TextFontDef& WolfTerrainPaint::textFontDef(S32 font_idx)
{
    static const TextFontDef DEFS[TEXT_FONTS] = {
        { "Clean Sans (Bold)",             "B612-Bold.ttf" },
        { "Classic Carved (Roman)",        "Cinzel-Bold.ttf" },
        { "Poetry & Calligraphy (Italic)", "DroidSerif-BoldItalic.ttf" },
        { "Classic Serif (Bold)",          "DroidSerif-Bold.ttf" },
        { "Storybook Display",             "CelestiaMediumRedux1.55.ttf" },
        { "Rounded Friendly",              "Ubuntu-M.ttf" },
        { "Technical / Runway Mono",       "B612Mono-Bold.ttf" },
        { "Sci-Fi OCR",                    "ocra.ttf" },
    };
    return DEFS[clampTextFont(font_idx)];
}

std::string WolfTerrainPaint::sanitiseText(const std::string& raw)
{
    LLWString w = utf8str_to_wstring(raw);
    LLWString out;
    out.reserve(llmin((size_t)TEXT_MAX_CHARS, w.size()));
    for (llwchar ch : w)
    {
        if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
        else if (ch < 0x20 || ch == 0x7F) continue;
        out.push_back(ch);
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ')  out.pop_back();
    if (out.size() > (size_t)TEXT_MAX_CHARS) out.resize((size_t)TEXT_MAX_CHARS);
    return wstring_to_utf8str(out);
}

namespace
{
    std::string resolve_bundled_font_path(const char* filename)
    {
        if (!filename || !*filename) return {};
        const std::string sep = gDirUtilp->getDirDelimiter();
        std::vector<std::string> candidates;
        const std::string local = LLFontGL::getFontPathLocal();
        if (!local.empty()) candidates.push_back(local + filename);
        const std::string app_fonts = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "..", "fonts");
        if (!app_fonts.empty()) candidates.push_back(app_fonts + sep + filename);
        const std::string exe_fonts = gDirUtilp->getExpandedFilename(LL_PATH_EXECUTABLE, "fonts", filename);
        if (!exe_fonts.empty()) candidates.push_back(exe_fonts);
        for (const std::string& p : candidates)
        {
            if (gDirUtilp->fileExists(p)) return p;
        }
        return {};
    }

    S32 next_pot(S32 v, S32 min_v, S32 max_v)
    {
        S32 p = min_v;
        while (p < v && p < max_v) p <<= 1;
        return llclamp(p, min_v, max_v);
    }
}

const WolfTerrainPaint::TextGlyphTex* WolfTerrainPaint::getOrBuildTextGlyphs(S32 font_idx, const std::string& text) const
{
    const S32 fi = clampTextFont(font_idx);
    const std::string clean = sanitiseText(text);
    if (clean.empty()) return nullptr;
    const std::string key = llformat("%d|%s", fi, clean.c_str());
    auto it = mTextCache.find(key);
    if (it != mTextCache.end())
    {
        return it->second.mValid ? &it->second : nullptr;
    }
    if (mTextCache.size() >= 256)
    {
        mTextCache.clear();
    }

    TextGlyphTex entry;
    const std::string primary = resolve_bundled_font_path(textFontDef(fi).mFile);
    std::string fallback = resolve_bundled_font_path("NotoSansCombined-Regular.ttf");
    if (fallback.empty()) fallback = resolve_bundled_font_path("LiberationSans-Regular.ttf");

    std::vector<U8> alpha;
    S32 tight_w = 0, tight_h = 0;
    F32 cap_px = 0.f;
    if (!primary.empty() &&
        LLFontFreetype::rasterizeTextAlpha(clean, primary, fallback, 144, alpha, tight_w, tight_h, cap_px) &&
        tight_w >= 4 && tight_h >= 4 && cap_px > 1.f)
    {
        const S32 pot_w = next_pot(tight_w, 16, 2048);
        const S32 pot_h = next_pot(tight_h, 16, 512);
        LLPointer<LLImageRaw> raw = new LLImageRaw((U16)pot_w, (U16)pot_h, 4);
        U8* dst = raw->getData();
        if (dst)
        {
            const size_t total = (size_t)pot_w * (size_t)pot_h;
            for (size_t i = 0; i < total; ++i)
            {
                dst[i * 4 + 0] = 255;
                dst[i * 4 + 1] = 255;
                dst[i * 4 + 2] = 255;
                dst[i * 4 + 3] = 0;
            }
            const S32 copy_w = llmin(tight_w, pot_w);
            const S32 copy_h = llmin(tight_h, pot_h);
            for (S32 y = 0; y < copy_h; ++y)
            {
                const U8* srow = alpha.data() + (size_t)y * (size_t)tight_w;
                U8* drow = dst + (size_t)y * (size_t)pot_w * 4;
                for (S32 x = 0; x < copy_w; ++x)
                {
                    drow[x * 4 + 3] = srow[x];
                }
            }
            LLPointer<LLViewerTexture> tex = LLViewerTextureManager::getLocalTexture(raw.get(), true);
            if (tex.notNull())
            {
                tex->setAddressMode(LLTexUnit::TAM_CLAMP);
                entry.mValid = true;
                entry.mTex = tex;
                entry.mUMax = (F32)copy_w / (F32)pot_w;
                entry.mVMax = (F32)copy_h / (F32)pot_h;
                entry.mLenPerM = (F32)tight_w / cap_px;
                entry.mHPerM = (F32)tight_h / cap_px;
            }
        }
    }

    auto inserted = mTextCache.emplace(key, std::move(entry)).first;
    return inserted->second.mValid ? &inserted->second : nullptr;
}

bool WolfTerrainPaint::measureTextStrip(S32 font_idx, const std::string& text, F32 letter_size_m, F32& out_len_m, F32& out_h_m) const
{
    const F32 h = clampTextSize(letter_size_m);
    const TextGlyphTex* g = getOrBuildTextGlyphs(font_idx, text);
    if (!g)
    {
        out_len_m = 0.f;
        out_h_m = 0.f;
        return false;
    }
    out_len_m = llclamp(h * g->mLenPerM, 0.05f, 256.f);
    out_h_m = llclamp(h * g->mHPerM, MIN_WIDTH, MAX_WIDTH);
    return true;
}

const WolfTerrainPaint::GrassPresetDef& WolfTerrainPaint::grassPresetDef(S32 preset)
{
    static const GrassPresetDef DEFS[GRASS_PRESETS] = {
        { "Lawn",                   0.18f, 0.85f, { 0.26f, 0.54f, 0.20f } },
        { "Meadow",                 0.42f, 0.75f, { 0.34f, 0.56f, 0.22f } },
        { "Tall Wild",              0.85f, 0.70f, { 0.38f, 0.50f, 0.20f } },
        { "Wildflowers (Mixed)",    0.48f, 0.75f, { 0.42f, 0.58f, 0.25f } },
        { "Dry Reeds",              1.15f, 0.65f, { 0.62f, 0.54f, 0.28f } },
        { "Dandelions & Puffballs", 0.44f, 0.78f, { 0.85f, 0.71f, 0.15f } },
        { "Flame Gazanias",         0.46f, 0.80f, { 0.88f, 0.48f, 0.14f } },
        { "Periwinkle & Bluebells", 0.45f, 0.80f, { 0.42f, 0.50f, 0.90f } },
        { "Lavender & Heather",     0.56f, 0.82f, { 0.63f, 0.42f, 0.84f } },
        { "Poppies & Daisies",      0.54f, 0.76f, { 0.85f, 0.22f, 0.28f } },
        { "Roses & Garden Blooms",  0.60f, 0.80f, { 0.84f, 0.36f, 0.56f } },
        { "Spring Tulips & Lilies", 0.50f, 0.78f, { 0.88f, 0.40f, 0.40f } },
        { "Tall Sunflowers",        0.95f, 0.72f, { 0.90f, 0.72f, 0.18f } },
    };
    return DEFS[clampGrassPreset(preset)];
}

const WolfTerrainPaint::TreePresetDef& WolfTerrainPaint::treePresetDef(S32 preset)
{
    static const TreePresetDef DEFS[TREE_PRESETS] = {
        { "Mixed Woodland",          11.5f, 0.65f, { 0.25f, 0.48f, 0.22f } },
        { "Parkland Oak & Canopy",   13.5f, 0.55f, { 0.29f, 0.52f, 0.24f } },
        { "Birch & Light Grove",     10.5f, 0.70f, { 0.36f, 0.59f, 0.27f } },
        { "Alpine Fir Forest",       15.0f, 0.70f, { 0.18f, 0.36f, 0.24f } },
        { "Scots Pine Woodland",     16.0f, 0.65f, { 0.21f, 0.40f, 0.26f } },
        { "Cherry & Spring Blossom", 11.5f, 0.60f, { 0.88f, 0.61f, 0.71f } },
        { "Autumn Gold & Crimson",   12.5f, 0.65f, { 0.80f, 0.42f, 0.16f } },
        { "Young Saplings & Shrubs",  4.5f, 0.80f, { 0.33f, 0.56f, 0.27f } },
    };
    return DEFS[clampTreePreset(preset)];
}

std::string WolfTerrainPaint::normaliseTint(const std::string& hex)
{
    if (hex.size() != 7 || hex[0] != '#') return "";
    std::string out = "#";
    for (size_t i = 1; i < 7; ++i)
    {
        char c = hex[i];
        if (c >= '0' && c <= '9') out += c;
        else if (c >= 'a' && c <= 'f') out += c;
        else if (c >= 'A' && c <= 'F') out += (char)(c - 'A' + 'a');
        else return "";
    }
    return out;
}

bool WolfTerrainPaint::parseTintRGB(const std::string& hex, F32 out_rgb[3])
{
    const std::string n = normaliseTint(hex);
    if (n.empty())
    {
        out_rgb[0] = out_rgb[1] = out_rgb[2] = 1.f;
        return false;
    }
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        return 10 + (c - 'a');
    };
    out_rgb[0] = (F32)(nib(n[1]) * 16 + nib(n[2])) / 255.f;
    out_rgb[1] = (F32)(nib(n[3]) * 16 + nib(n[4])) / 255.f;
    out_rgb[2] = (F32)(nib(n[5]) * 16 + nib(n[6])) / 255.f;
    return true;
}

std::string WolfTerrainPaint::colorToHex(const LLColor4& c)
{
    const S32 r = llclamp(ll_round(c.mV[VRED] * 255.f), 0, 255);
    const S32 g = llclamp(ll_round(c.mV[VGREEN] * 255.f), 0, 255);
    const S32 b = llclamp(ll_round(c.mV[VBLUE] * 255.f), 0, 255);
    return llformat("#%02x%02x%02x", r, g, b);
}

bool WolfTerrainPaint::isFineRibbonStroke(const Stroke& s)
{
    return s.mSlot >= 0 && s.mSlot < SLOTS && (clampWidth(s.mWidth) < FINE_RIBBON_MAX_W || !s.mTint.empty());
}

// Source: terrain_paint.js TerrainPaint.strokeKey — the same rounding, so a stroke saved by one
// viewer is "the same stroke" to the other on a 409 merge.
std::string WolfTerrainPaint::strokeKey(const Stroke& s)
{
    const F32 sw = clampWidth(s.mWidth);
    const bool fine = (s.mSlot >= -1 && sw < FINE_RIBBON_MAX_W);
    std::string k = llformat("%d|%.2f|%.2f|", s.mSlot, round2(sw), round2(s.mOpacity));
    for (F32 v : s.mPoints)
    {
        k += fine ? llformat("%.3f,", round3(v)) : llformat("%.2f,", round2(v));
    }
    // [ticket 355] a square stroke is not the same stroke as a round one along the same line; a round stroke's key is unchanged
    // (terrain_paint.js strokeKey and php/terrain_paint.php paint_stroke_key add the shape the same way)
    if (s.mSquare && s.mSlot != -2) k += "|b:square";
    if (s.mSlot >= 0 && !s.mTint.empty()) k += "|c:" + s.mTint;
    if (s.mSlot == -2)
    {
        k += "|z:";
        for (F32 v : s.mZ) k += llformat("%.2f,", round2(v));
        k += llformat("|d:%.2f", round2(s.mDepth));
    }
    else if (s.mSlot == -3)
    {
        k += llformat("|g:%d|h:%.2f|c:%s", clampGrassPreset(s.mGrassPreset), round2(s.mGrassHeight), s.mGrassTint.c_str());
        if (s.mCustomTex.notNull()) k += "|tex:" + s.mCustomTex.asString();
    }
    else if (s.mSlot == -4)
    {
        k += llformat("|k:%d|h:%.2f", clampTreePreset(s.mTreePreset), round2(s.mTreeHeight));
        if (!s.mTreeTint.empty()) k += "|c:" + s.mTreeTint;
        if (s.mCustomTex.notNull()) k += "|tex:" + s.mCustomTex.asString();
        if (s.mCustomBarkTex.notNull()) k += "|btex:" + s.mCustomBarkTex.asString();
    }
    else if (s.mSlot == -5)
    {
        k = llformat("-5|%.3f|%.2f|", round3(sw), round2(s.mOpacity));
        for (size_t i = 0; i < s.mPoints.size() && i < 4; ++i) k += llformat("%.3f,", round3(s.mPoints[i]));
        const std::string tc = normaliseTint(s.mTint);
        k += llformat("|f:%d|h:%.2f|c:%s|txt:%s", clampTextFont(s.mTextFont), round2(clampTextSize(s.mTextSize)),
                      tc.empty() ? "#ffffff" : tc.c_str(), sanitiseText(s.mText).c_str());
    }
    return k;
}

namespace
{
    F32 point_seg_d2(F32 x, F32 y, F32 sx, F32 sy, F32 ex, F32 ey)
    {
        const F32 vx = ex - sx, vy = ey - sy, l2 = vx * vx + vy * vy;
        F32 t = l2 > 1e-9f ? ((x - sx) * vx + (y - sy) * vy) / l2 : 0.f;
        t = llclamp(t, 0.f, 1.f);
        const F32 qx = x - (sx + t * vx), qy = y - (sy + t * vy);
        return qx * qx + qy * qy;
    }
    F32 cross2(F32 ox, F32 oy, F32 px, F32 py, F32 qx, F32 qy) { return (px - ox) * (qy - oy) - (py - oy) * (qx - ox); }
    /** Squared distance between segments a-b and c-d (0 when they cross). terrain_paint_water.js _segDist2. */
    F32 seg_seg_d2(F32 ax, F32 ay, F32 bx, F32 by, F32 cx, F32 cy, F32 dx, F32 dy)
    {
        const F32 d1 = cross2(cx, cy, dx, dy, ax, ay), d2 = cross2(cx, cy, dx, dy, bx, by);
        const F32 d3 = cross2(ax, ay, bx, by, cx, cy), d4 = cross2(ax, ay, bx, by, dx, dy);
        if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) return 0.f;
        return llmin(llmin(point_seg_d2(ax, ay, cx, cy, dx, dy), point_seg_d2(bx, by, cx, cy, dx, dy)),
                     llmin(point_seg_d2(cx, cy, ax, ay, bx, by), point_seg_d2(dx, dy, ax, ay, bx, by)));
    }
    /**
     * [2026-10-29 ticket 355] The square brush: how far (rx, ry) - metres from a segment's start - is from the segment (dx,
     * dy), measured as the larger of the east-west and north-south distances (so a pixel is under a square of half-side R
     * centred on the segment exactly when this is <= R: the square swept along the line). That distance to the point at t
     * along it is max(|rx - t dx|, |ry - t dy|), a convex broken line in t, so its least over t in 0..1 is at an end, where
     * one of the two is 0 (t = rx/dx, ry/dy), or where the two are equal (t = (rx - ry)/(dx - dy), (rx + ry)/(dx + dy)).
     * terrain_paint.js squareSegDist is the same - keep them in step.
     */
    F32 square_seg_dist(F32 rx, F32 ry, F32 dx, F32 dy)
    {
        auto at = [&](F32 t) { return llmax(fabsf(rx - t * dx), fabsf(ry - t * dy)); };
        F32 best = llmin(at(0.f), at(1.f));
        auto consider = [&](F32 num, F32 den)
        {
            if (fabsf(den) <= 1e-9f) return;
            const F32 t = num / den;
            if (t > 0.f && t < 1.f) best = llmin(best, at(t));
        };
        consider(rx, dx);
        consider(ry, dy);
        consider(rx - ry, dx - dy);
        consider(rx + ry, dx + dy);
        return best;
    }

    /** A polyline as segments; a single point is a zero-length segment. */
    void segments_of(const std::vector<F32>& p, std::vector<std::array<F32, 4>>& out)
    {
        out.clear();
        if (p.size() == 2) out.push_back({ p[0], p[1], p[0], p[1] });
        for (size_t k = 2; k + 1 < p.size(); k += 2) out.push_back({ p[k - 2], p[k - 1], p[k], p[k + 1] });
    }
}

// Any water SEGMENT within (we + ww)/2 of any erase segment. Source: terrain_paint_water.js intersects.
bool WolfTerrainPaint::waterIntersects(const Stroke& water, const Stroke& erase)
{
    const F32 r = (clampWidth(water.mWidth) + clampWidth(erase.mWidth)) * 0.5f;
    const F32 r2 = r * r;
    std::vector<std::array<F32, 4>> ws, es;
    segments_of(water.mPoints, ws);
    segments_of(erase.mPoints, es);
    for (const auto& a : ws)
        for (const auto& b : es)
            if (seg_seg_d2(a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]) <= r2) return true;
    return false;
}

namespace
{
    inline F32 safe_ground_z(const LLSurface& land, F32 fallback_z, F32 x, F32 y, F32 rsize)
    {
        const F32 cx = llclamp(x, 0.f, llmax(0.f, rsize - 0.01f));
        const F32 cy = llclamp(y, 0.f, llmax(0.f, rsize - 0.01f));
        const F32 h = land.resolveHeightRegion(cx, cy);
        return std::isfinite(h) ? h : fallback_z;
    }

    void build_water_meshes(LLViewerRegion* regionp, const WolfTerrainPaint::Stroke& s, size_t stroke_idx,
                            std::vector<std::shared_ptr<LLVOWater::ConformingMesh>>& out_meshes, F32& out_flow)
    {
        out_meshes.clear();
        out_flow = 0.18f;
        if (!regionp) return;
        const size_t n = s.mPoints.size() / 2;
        if (n == 0 || s.mZ.size() != n) return;

        const WolfCoreWorldMeshApi* wm = WolfCoreLoader::worldMeshApi();
        if (!wm || !wm->water_build_meshes)
        {
            return;
        }

        struct WaterHeightCtx
        {
            const LLSurface* land;
            F32 fallback;
            F32 rsize;
        } hctx { &regionp->getLand(), regionp->getWaterHeight(), regionp->getWidth() };

        auto height_cb = [](float x, float y, void* user) -> float
        {
            const auto* ctx = static_cast<const WaterHeightCtx*>(user);
            return safe_ground_z(*ctx->land, ctx->fallback, x, y, ctx->rsize);
        };

        auto sink_cb = [](const WolfCoreWmWaterDesc* desc, const WolfCoreWmWaterVert* verts,
                          const uint16_t* indices, void* user)
        {
            if (!desc || !verts || !indices || desc->vert_count == 0 || desc->index_count == 0) return;
            auto* dst_vec = static_cast<std::vector<std::shared_ptr<LLVOWater::ConformingMesh>>*>(user);
            auto mesh = std::make_shared<LLVOWater::ConformingMesh>();
            const size_t nv = desc->vert_count;
            mesh->mVerts.resize(nv);
            mesh->mNormals.resize(nv);
            mesh->mUVs.resize(nv);
            mesh->mLodLift.resize(nv);
            mesh->mCascade.resize(nv);
            mesh->mIndices.assign(indices, indices + desc->index_count);
            mesh->mMin.setVec(desc->min_x, desc->min_y, desc->min_z);
            mesh->mMax.setVec(desc->max_x, desc->max_y, desc->max_z);
            for (size_t i = 0; i < nv; ++i)
            {
                const WolfCoreWmWaterVert& v = verts[i];
                mesh->mVerts[i].setVec(v.px, v.py, v.pz);
                mesh->mNormals[i].setVec(v.nx, v.ny, v.nz);
                mesh->mUVs[i].setVec(v.u, v.v);
                mesh->mLodLift[i].setVec(v.lift4, v.lift16);
                mesh->mCascade[i] = LLColor4U(v.cr, v.cg, v.cb, v.ca);
            }
            dst_vec->push_back(std::move(mesh));
        };

        const F32 mpg = llmax(0.25f, regionp->getLand().getMetersPerGrid());
        const F32 w = WolfTerrainPaint::clampWidth(s.mWidth);
        const F32 z_bias = (F32)(stroke_idx % 16) * 0.0015f;
        out_flow = wm->water_build_meshes(s.mPoints.data(), s.mZ.data(), static_cast<uint32_t>(n),
                                          w, z_bias, mpg, height_cb, &hctx, sink_cb, &out_meshes);
    }
}

void WolfTerrainPaint::simplifyWater(Stroke& s, F32 tol)
{
    const size_t n = s.mPoints.size() / 2;
    if (n <= 2 || s.mZ.size() != n) return;
    const WolfCoreWorldMeshApi* wm = WolfCoreLoader::worldMeshApi();
    if (!wm || !wm->water_simplify_stroke) return;
    std::vector<F32> op(n * 2), oz(n);
    const uint32_t kept = wm->water_simplify_stroke(s.mPoints.data(), s.mZ.data(),
                                                    static_cast<uint32_t>(n), tol,
                                                    op.data(), oz.data(), static_cast<uint32_t>(n));
    if (kept == 0 || kept > n) return;
    op.resize(static_cast<size_t>(kept) * 2);
    oz.resize(kept);
    s.mPoints = std::move(op);
    s.mZ = std::move(oz);
}

F64 WolfTerrainPaint::lastFetchAgeSecs() const
{
    return mLastFetchAt > 0.0 ? (F64)LLFrameTimer::getElapsedSeconds() - mLastFetchAt : 1e9;
}

// ── fetch ──────────────────────────────────────────────────────────────────────────────

std::vector<U64> WolfTerrainPaint::neighbourHandles() const
{
    // <WolfViewer 2026-09-23> The regions the viewer is actually connected to, the agent's own
    // first, nearest next - not a guessed ring of corner offsets, which missed any neighbour
    // not sitting on one of them (wolfnearbyregions.h). 24 = the service's own cap
    // (php/terrain_paint.php PAINT_MAX_HANDLES, "up to 24 regions by handle").
    return WolfNearbyRegions::handles(24);
}

void WolfTerrainPaint::refresh()
{
    // <WolfViewer 2026-09-22> GRID GATE AT THE CHOKE POINT, not only at idle().
    // idle() was gated, but WolfPanelTerrainPaint::refresh() reaches this directly with only a
    // gDisconnected check, so merely showing the paint panel on ANOTHER GRID sent that grid's
    // region handles to the Wolf Territories service. Region handles identify a specific
    // region on a specific grid; we have no business logging Second Life's. wolfwavezones.cpp
    // and wolfregionweather.cpp already gate their panel paths — this one did not.
    // [WOLF GRID GATE 2026-10-17] Confirmed: the lenient answer still says yes for a foreign region in the moments after
    // a hypergrid jump, and this request carries its handles and our session. idle() asks again until it is confirmed.
    // [WOLF VISITOR SEES 2026-10-18] the REGION's own word, whoever's viewer this is: a hypergrid visitor on a Wolf region
    // sees its paint too. The read is public (php/terrain_paint.php "READS are public"); fetchCoro adds our session only
    // for our own residents.
    if (!WolfGrid::isOnWolfRegionConfirmed()) return;
    if (mFetching) return;
    std::vector<U64> handles = neighbourHandles();
    if (handles.empty()) return;
    mFetching = true;
    mRequestedHandles = handles;
    mNextRefresh = LLFrameTimer::getElapsedSeconds() + REFRESH_SECS;
    LLCoros::instance().launch("WolfTerrainPaint fetch", [handles]() { WolfTerrainPaint::instance().fetchCoro(handles); });
}

WolfTerrainPaint::Stroke WolfTerrainPaint::parseStroke(const LLSD& s, bool& ok)
{
    Stroke st;
    ok = false;
    if (!s.isMap() || !s["p"].isArray()) return st;
    st.mSlot = llclamp(s["t"].asInteger(), -2, SLOTS - 1);
    st.mWidth = clampWidth(s.has("w") ? (F32)s["w"].asReal() : 4.f);
    st.mOpacity = clampOpacity(s.has("o") ? (F32)s["o"].asReal() : 1.f);
    const LLSD& p = s["p"];
    for (S32 i = 0; i + 1 < (S32)p.size(); i += 2)
    {
        const F32 x = (F32)p[i].asReal(), y = (F32)p[i + 1].asReal();
        if (!std::isfinite(x) || !std::isfinite(y)) continue;
        st.mPoints.push_back(x);
        st.mPoints.push_back(y);
    }
    ok = st.mPoints.size() >= 2;
    // [ticket 355] "b":"square" (absent in every older record: round). Water has no brush shape.
    st.mSquare = st.mSlot != -2 && s.has("b") && s["b"].asString() == "square";
    if (st.mSlot >= 0 && s.has("c")) st.mTint = normaliseTint(s["c"].asString());
    if (st.mSlot == -2)
    {
        // Water: a surface height per point, the last one repeated where the record is short.
        const LLSD& z = s["z"];
        for (size_t i = 0; i < st.mPoints.size() / 2; ++i)
        {
            F32 zv = (z.isArray() && i < (size_t)z.size()) ? (F32)z[(S32)i].asReal() : (st.mZ.empty() ? 20.f : st.mZ.back());
            if (!std::isfinite(zv)) zv = st.mZ.empty() ? 20.f : st.mZ.back();
            st.mZ.push_back(zv);
        }
        const F32 d = s.has("d") ? (F32)s["d"].asReal() : WATER_DEPTH_DEFAULT;
        st.mDepth = std::isfinite(d) ? llclamp(d, 0.05f, 20.f) : WATER_DEPTH_DEFAULT;
    }
    return st;
}

LLSD WolfTerrainPaint::strokeToLLSD(const Stroke& s)
{
    LLSD out;
    out["t"] = s.mSlot;
    out["w"] = (F64)round2(s.mWidth);
    out["o"] = (F64)round2(s.mOpacity);
    const bool fine = (s.mSlot >= -1 && clampWidth(s.mWidth) < FINE_RIBBON_MAX_W);
    LLSD p = LLSD::emptyArray();
    for (F32 v : s.mPoints) p.append((F64)(fine ? round3(v) : round2(v)));
    out["p"] = p;
    if (s.mSquare && s.mSlot != -2) out["b"] = "square";   // [ticket 355] only when square: a round stroke is written as before
    if (s.mSlot >= 0 && !s.mTint.empty()) out["c"] = normaliseTint(s.mTint);
    if (s.mSlot == -2)
    {
        LLSD z = LLSD::emptyArray();
        for (F32 v : s.mZ) z.append((F64)round2(v));
        out["z"] = z;
        out["d"] = (F64)round2(s.mDepth);
    }
    return out;
}

WolfTerrainPaint::Record WolfTerrainPaint::parseRecord(const LLSD& r)
{
    Record rec;
    rec.mUuid = r["region"].asString();
    rec.mName = r["name"].asString();
    rec.mHandle = std::strtoull(r["handle"].asString().c_str(), nullptr, 10);
    rec.mSizeX = llmax(256, r["sizeX"].asInteger());
    rec.mSizeY = llmax(256, r["sizeY"].asInteger());
    // [ticket 364] the region's own caps (php/terrain_paint.php paint_payload "limits"); a reply without them keeps the fallback
    if (r["limits"].isMap())
    {
        if (r["limits"]["strokes"].asInteger() > 0) rec.mMaxStrokes = r["limits"]["strokes"].asInteger();
        if (r["limits"]["points"].asInteger() > 0) rec.mMaxPoints = r["limits"]["points"].asInteger();
    }
    rec.mVersion = r["version"].asInteger();
    rec.mEnabled = r["enabled"].asBoolean();
    if (r["layout"].isMap())
    {
        rec.mStored = true;
        const LLSD& tex = r["layout"]["textures"];
        for (S32 i = 0; i < SLOTS; ++i)
        {
            if (tex.isArray() && i < (S32)tex.size() && tex[i].isMap() && tex[i].has("id"))
            {
                rec.mTextures[i].mId.set(tex[i]["id"].asString());
                rec.mTextures[i].mScale = clampScale(tex[i].has("scale") ? (F32)tex[i]["scale"].asReal() : 4.f);
                rec.mTextures[i].mWorld = !(tex[i].has("mode") && tex[i]["mode"].asString() == "road");
                if (tex[i].has("c"))
                {
                    const std::string tc = normaliseTint(tex[i]["c"].asString());
                    rec.mTextures[i].mTint = (tc == "#ffffff") ? std::string() : tc;
                }
            }
        }
        for (const LLSD& s : llsd::inArray(r["layout"]["strokes"]))
        {
            bool ok = false;
            Stroke st = parseStroke(s, ok);
            if (ok) rec.mStrokes.push_back(st);
        }
        // [MESH GRASS 2026-12-10], [PAINTED TREES 2026-12-21] & [TYPE ON THE GROUND 2026-12-26]
        // Interleave sibling arrays against the single base_n count of layout.strokes so `at` indices stay exact.
        if (r["layout"]["grass"].isArray() || r["layout"]["trees"].isArray() || r["layout"]["text"].isArray())
        {
            const size_t base_n = rec.mStrokes.size();
            std::vector<std::vector<Stroke>> buckets(base_n + 1);
            bool any_extra = false;
            if (r["layout"]["grass"].isArray())
            {
                for (const LLSD& gs : llsd::inArray(r["layout"]["grass"]))
                {
                    if (!gs.isMap() || !gs["p"].isArray()) continue;
                    Stroke st;
                    st.mSlot = -3;
                    st.mWidth = clampWidth(gs.has("w") ? (F32)gs["w"].asReal() : 4.f);
                    st.mOpacity = clampOpacity(gs.has("o") ? (F32)gs["o"].asReal() : 0.75f);
                    const LLSD& gp = gs["p"];
                    for (S32 i = 0; i + 1 < (S32)gp.size(); i += 2)
                    {
                        const F32 x = (F32)gp[i].asReal(), y = (F32)gp[i + 1].asReal();
                        if (!std::isfinite(x) || !std::isfinite(y)) continue;
                        st.mPoints.push_back(x);
                        st.mPoints.push_back(y);
                    }
                    if (st.mPoints.size() < 2) continue;
                    st.mSquare = gs.has("b") && gs["b"].asString() == "square";
                    st.mGrassPreset = clampGrassPreset(gs.has("g") ? gs["g"].asInteger() : 1);
                    st.mGrassHeight = clampGrassHeight(gs.has("h") ? (F32)gs["h"].asReal() : grassPresetDef(st.mGrassPreset).mDefaultHeight);
                    if (gs.has("c")) st.mGrassTint = normaliseTint(gs["c"].asString());
                    if (gs.has("tex")) st.mCustomTex.set(gs["tex"].asString());
                    const size_t at = (size_t)llclamp(gs.has("at") ? gs["at"].asInteger() : (S32)base_n, 0, (S32)base_n);
                    buckets[at].push_back(std::move(st));
                    any_extra = true;
                }
            }
            if (r["layout"]["trees"].isArray())
            {
                for (const LLSD& ts : llsd::inArray(r["layout"]["trees"]))
                {
                    if (!ts.isMap() || !ts["p"].isArray()) continue;
                    Stroke st;
                    st.mSlot = -4;
                    st.mWidth = clampWidth(ts.has("w") ? (F32)ts["w"].asReal() : 4.f);
                    st.mOpacity = clampOpacity(ts.has("o") ? (F32)ts["o"].asReal() : 0.65f);
                    const LLSD& tp = ts["p"];
                    for (S32 i = 0; i + 1 < (S32)tp.size(); i += 2)
                    {
                        const F32 x = (F32)tp[i].asReal(), y = (F32)tp[i + 1].asReal();
                        if (!std::isfinite(x) || !std::isfinite(y)) continue;
                        st.mPoints.push_back(x);
                        st.mPoints.push_back(y);
                    }
                    if (st.mPoints.size() < 2) continue;
                    st.mSquare = ts.has("b") && ts["b"].asString() == "square";
                    st.mTreePreset = clampTreePreset(ts.has("k") ? ts["k"].asInteger() : 0);
                    st.mTreeHeight = clampTreeHeight(ts.has("h") ? (F32)ts["h"].asReal() : treePresetDef(st.mTreePreset).mDefaultHeight);
                    if (ts.has("c")) st.mTreeTint = normaliseTint(ts["c"].asString());
                    if (ts.has("tex")) st.mCustomTex.set(ts["tex"].asString());
                    if (ts.has("btex")) st.mCustomBarkTex.set(ts["btex"].asString());
                    const size_t at = (size_t)llclamp(ts.has("at") ? ts["at"].asInteger() : (S32)base_n, 0, (S32)base_n);
                    buckets[at].push_back(std::move(st));
                    any_extra = true;
                }
            }
            if (r["layout"]["text"].isArray())
            {
                for (const LLSD& xs : llsd::inArray(r["layout"]["text"]))
                {
                    if (!xs.isMap() || !xs["p"].isArray() || !xs["txt"].isString()) continue;
                    const std::string txt = sanitiseText(xs["txt"].asString());
                    if (txt.empty() || xs["p"].size() < 4) continue;
                    Stroke st;
                    st.mSlot = -5;
                    st.mText = txt;
                    st.mTextFont = clampTextFont(xs.has("f") ? xs["f"].asInteger() : 0);
                    st.mTextSize = clampTextSize(xs.has("h") ? (F32)xs["h"].asReal() : 1.2f);
                    st.mWidth = clampWidth(xs.has("w") ? (F32)xs["w"].asReal() : st.mTextSize);
                    st.mOpacity = clampOpacity(xs.has("o") ? (F32)xs["o"].asReal() : 1.0f);
                    const std::string tc = xs.has("c") ? normaliseTint(xs["c"].asString()) : std::string();
                    st.mTint = tc.empty() ? std::string("#ffffff") : tc;
                    const LLSD& xp = xs["p"];
                    for (S32 i = 0; i < 4; ++i)
                    {
                        const F32 v = (F32)xp[i].asReal();
                        if (!std::isfinite(v)) { st.mPoints.clear(); break; }
                        st.mPoints.push_back(v);
                    }
                    if (st.mPoints.size() != 4) continue;
                    const size_t at = (size_t)llclamp(xs.has("at") ? xs["at"].asInteger() : (S32)base_n, 0, (S32)base_n);
                    buckets[at].push_back(std::move(st));
                    any_extra = true;
                }
            }
            if (any_extra)
            {
                std::vector<Stroke> merged;
                merged.reserve(rec.mStrokes.size() + 16);
                for (size_t i = 0; i <= base_n; ++i)
                {
                    for (Stroke& extra : buckets[i]) merged.push_back(std::move(extra));
                    if (i < base_n) merged.push_back(std::move(rec.mStrokes[i]));
                }
                rec.mStrokes = std::move(merged);
            }
        }
        // [WOLF TERRAIN TEXTURES 2026-10-16] a stored value that does not parse is treated as
        // absent, as php/terrain_paint.php wolf_textures_stored does.
        if (r["layout"].has("wolfTextures"))
        {
            std::string err;
            bool has = false;
            if (WolfTerrainLayers::parse(r["layout"]["wolfTextures"], has, rec.mWolf, err)) rec.mHasWolf = has;
        }
    }
    return rec;
}

const WolfTerrainPaint::Record* WolfTerrainPaint::recordFor(U64 handle) const
{
    auto it = mByHandle.find(handle);
    return it == mByHandle.end() ? nullptr : &it->second;
}

void WolfTerrainPaint::acceptRecord(const LLSD& region_payload)
{
    Record rec = parseRecord(region_payload);
    if (rec.mHandle) mByHandle[rec.mHandle] = rec;
}

// Source: wolfwavezones.cpp fetchCoro — the same adapter shape (getRawAndSuspend, JSON body).
void WolfTerrainPaint::fetchCoro(std::vector<U64> handles)
{
    // <WolfViewer 2026-09-22/> belt and braces: nothing reaches the service off-grid
    if (!WolfGrid::isOnWolfRegionConfirmed()) return;   // [WOLF GRID GATE 2026-10-17/] as refresh() [WOLF VISITOR SEES 2026-10-18/]
    std::string url = std::string(API_URL) + "?handles=";
    for (size_t i = 0; i < handles.size(); ++i)
    {
        if (i) url += ",";
        url += std::to_string(handles[i]);
    }
    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
        std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfTerrainPaint", LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
    // <WolfViewer 2026-09-27> verify the host name too: this request carries the session id.
    LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
    options->setTimeout(20);
    LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
    headers->append(HTTP_OUT_HEADER_ACCEPT, "application/json");
    // <WolfViewer 2026-09-22> Identify ourselves on READS too, not only on writes.
    // wt_authenticate() already validates this pair against the grid presence service
    // (METHOD getagent), so a session from any other grid cannot satisfy it. Reads have
    // always been anonymous, which let anyone pull Wolf Territories' saved layouts.
    // Sending them now costs nothing -- the service ignores headers it does not require
    // -- and is what lets the service START requiring them once enough viewers carry
    // them. Enforcing before then would break every older viewer ON our own grid.
    // [WOLF VISITOR SEES 2026-10-18] Only for our own residents: a hypergrid visitor's session belongs to another grid and is
    // not ours to send anywhere; the read is anonymous for them (as WolfRegionWeather::fetchCoro).
    if (WolfGrid::isOnWolfTerritoriesConfirmed())
    {
        headers->append("X-Wolf-Agent", gAgentID.asString());
        headers->append("X-Wolf-Session", gAgentSessionID.asString());
    }

    LLSD result = adapter->getRawAndSuspend(request, url, options, headers);
    LLSD httpResults = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(httpResults);
    mFetching = false;
    {
        LLViewerRegion* rgn_now = gAgent.getRegion();
        mFetchedForHandle = rgn_now ? rgn_now->getHandle() : 0;
    }
    if (!status)
    {
        mLastError = status.toString();
        LL_WARNS("WolfTerrainPaint") << "fetch failed: " << mLastError << LL_ENDL;
        return;
    }
    LLSD reply;
    if (result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
    {
        reply = json_to_llsd(result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary());
    }
    if (!reply.isMap() || !reply["success"].asBoolean() || !reply["regions"].isArray())
    {
        mLastError = "bad reply";
        LL_WARNS("WolfTerrainPaint") << "fetch: unexpected reply" << LL_ENDL;
        return;
    }
    mByHandle.clear();
    for (const LLSD& r : llsd::inArray(reply["regions"]))
    {
        Record rec = parseRecord(r);
        if (rec.mHandle) mByHandle[rec.mHandle] = rec;
    }
    // A clean working copy must not shadow the newer record; one from a region we have left
    // cannot be saved anywhere (terrain_paint.js refresh, same rule).
    if (mEdit && ((!mEdit->mDirty && !mLiveStroke) || mEdit->mHandle != mFetchedForHandle))
    {
        if (mEdit->mDirty) LL_WARNS("WolfTerrainPaint") << "unsaved ground paint for " << mEdit->mName << " dropped: the region changed" << LL_ENDL;
        mLiveStroke = false;
        mEdit.reset();
    }
    WolfTerrainLayers::instance().onRecordsFetched(mFetchedForHandle);   // [WOLF TERRAIN TEXTURES 2026-10-16]
    mLastError.clear();
    mLastFetchAt = LLFrameTimer::getElapsedSeconds();
    LL_INFOS("WolfTerrainPaint") << "paint records for " << mByHandle.size() << " regions" << LL_ENDL;
}

// [WOLF VISITOR SEES 2026-10-18] The records are keyed by region HANDLE, and a foreign grid's region can have the same
// handle: in the moment after a hypergrid jump, before the new region's features say whose it is, the lenient grid gates
// (wolfgrid.h showsWolfRegion) still answer for the region left behind. A record counts only for the live region it was
// read for (its UUID), so a Wolf layout is never drawn on another grid's region.
static bool wolf_record_is_live_region(const std::string& uuid, U64 handle)
{
    const LLViewerRegion* region = LLWorld::getInstance()->getRegionFromHandle(handle);
    return region && LLUUID(uuid) == region->getRegionID();
}

const WolfTerrainPaint::Record* WolfTerrainPaint::current() const
{
    // [WOLF GRID GATE 2026-10-17] records are keyed by region HANDLE, which a foreign grid's region can share: none off Wolf
    // [WOLF VISITOR SEES 2026-10-18/] off a Wolf REGION (wolfgrid.h showsWolfRegion): a visitor on one sees its paint
    if (!WolfGrid::showsWolfRegion()) return nullptr;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return nullptr;
    auto it = mByHandle.find(rgn->getHandle());
    if (it == mByHandle.end() || !wolf_record_is_live_region(it->second.mUuid, it->first)) return nullptr;   // [WOLF VISITOR SEES 2026-10-18/]
    return &it->second;
}

// ── layers ─────────────────────────────────────────────────────────────────────────────

bool WolfTerrainPaint::layoutFor(U64 handle, const Slot*& textures, const std::vector<Stroke>*& strokes, std::string& key) const
{
    if (mEdit && mEdit->mHandle == handle)
    {
        key = llformat("edit:%u:%d", mEdit->mRev, mEdit->mEnabled ? 1 : 0);
        if (!mEdit->mEnabled) return false;
        textures = mEdit->mTextures;
        strokes = &mEdit->mStrokes;
        return true;
    }
    auto it = mByHandle.find(handle);
    // [WOLF VISITOR SEES 2026-10-18/] a record only for the live region it was read for (wolf_record_is_live_region)
    if (it == mByHandle.end() || !wolf_record_is_live_region(it->second.mUuid, handle)) { key = "none"; return false; }
    const Record& r = it->second;
    key = llformat("v:%d:%d", r.mVersion, r.mEnabled ? 1 : 0);
    if (!r.mStored || !r.mEnabled || r.mStrokes.empty()) return false;
    textures = r.mTextures;
    strokes = &r.mStrokes;
    return true;
}

WolfTerrainPaint::Layer& WolfTerrainPaint::layerFor(LLViewerRegion* regionp)
{
    Layer& L = mLayers[regionp->getHandle()];
    L.mHandle = regionp->getHandle();
    return L;
}

// Source: terrain_paint.js TerrainPaint.cameraIn — the camera in the region's own metres.
bool WolfTerrainPaint::cameraIn(LLViewerRegion* regionp, F32& cx, F32& cy)
{
    if (!regionp) return false;
    const LLVector3 c = LLViewerCamera::getInstance()->getOrigin() - regionp->getOriginAgent();
    if (!c.isFinite()) return false;
    cx = c.mV[VX]; cy = c.mV[VY];
    return true;
}

// Source: terrain_paint.js windowOriginFor — snapped to an eighth of the window so a recentre
// lands on stable texel positions, and held inside the region.
void WolfTerrainPaint::windowOriginFor(const Layer& L, F32 cx, F32 cy, F32& ox, F32& oy)
{
    const F32 gx = L.mWinW / 8.f, gy = L.mWinH / 8.f;
    ox = llclamp(roundf((cx - L.mWinW * 0.5f) / gx) * gx, 0.f, (F32)L.mSizeX - L.mWinW);
    oy = llclamp(roundf((cy - L.mWinH * 0.5f) / gy) * gy, 0.f, (F32)L.mSizeY - L.mWinH);
}

// Source: terrain_paint.js recentre — the camera may roam the inner half before the window
// moves, so a recentre is rare and never oscillates. True = moved, re-bake.
bool WolfTerrainPaint::recentre(Layer& L, F32 cx, F32 cy)
{
    if (!L.mWindowed || L.mMap.empty()) return false;
    const F32 mx = L.mWinX + L.mWinW * 0.5f, my = L.mWinY + L.mWinH * 0.5f;
    if (fabsf(cx - mx) <= L.mWinW * 0.25f && fabsf(cy - my) <= L.mWinH * 0.25f) return false;
    F32 ox, oy;
    windowOriginFor(L, cx, cy, ox, oy);
    if (ox == L.mWinX && oy == L.mWinY) return false;   // pinned against the region edge
    L.mWinX = ox; L.mWinY = oy;
    return true;
}

// Source: terrain_paint.js _fadeWindowEdge — coverage eased to nothing over the outer
// WINDOW_FADE_PX texels, but NOT on a side that is the region's own edge, where a road has to
// meet the neighbour's at full strength. Once per bake; the shader needs no extra uniform.
void WolfTerrainPaint::fadeWindowEdge(Layer& L)
{
    if (!L.mWindowed) return;
    const S32 W = L.mW, H = L.mH, F = WINDOW_FADE_PX;
    const bool west = L.mWinX > 0.f, south = L.mWinY > 0.f;
    const bool east = L.mWinX + L.mWinW < (F32)L.mSizeX, north = L.mWinY + L.mWinH < (F32)L.mSizeY;
    // Captureless on purpose: WINDOW_FADE_PX is a static constant, and Apple clang rejects a
    // capture it does not need (-Werror,-Wunused-lambda-capture) - that failed the w38 mac build.
    auto ease = [](S32 d) { const F32 t = (F32)d / (F32)WINDOW_FADE_PX; return t * t * (3.f - 2.f * t); };
    for (S32 j = 0; j < H; ++j)
    {
        F32 fy = 1.f;
        if (south && j < F) fy = ease(j);
        if (north && H - 1 - j < F) fy = llmin(fy, ease(H - 1 - j));
        const bool in_band_y = fy < 1.f;
        for (S32 i = 0; i < W; ++i)
        {
            // Only the border band is touched: skip the interior of interior rows in one step.
            if (!in_band_y && i == F && W > 2 * F) { i = W - F - 1; continue; }
            F32 f = fy;
            if (west && i < F) f = llmin(f, ease(i));
            if (east && W - 1 - i < F) f = llmin(f, ease(W - 1 - i));
            if (f >= 1.f) continue;
            // [SMOOTH EDGES 2026-10-27] every slot's weight (sections: wolfterrainpaint.h RENDERING)
            for (S32 k = 0; k < SLOTS; ++k)
            {
                U16& a = L.mMap[weightIndex(L, (size_t)j * W + i, k)];
                if (a != 0) a = f32_to_f16(f16_to_f32(a) * f);
            }
        }
    }
    L.mDirtyGL = true;
}

/**
 * Source: terrain_paint.js TerrainPaintLayer.dims + ensureBuffers.
 * <WolfViewer 2026-09-18> One map over the whole region stops working long before a region stops
 * growing: halving px/m to fit 2048 px gives 1 px/m at 2048 m and 1/32 px/m at 51200 m (Wolf
 * Nation), where a 10 m road is a third of a texel - saved, and invisible. Below
 * MAP_MIN_PX_PER_M the map instead becomes a WINDOW at MAP_WINDOW_PX_PER_M that follows the
 * camera (idle -> recentre) and is re-baked from the strokes when the camera nears its edge. A
 * region that fits keeps the whole-region map exactly as before.
 */
void WolfTerrainPaint::ensureBuffers(Layer& L, LLViewerRegion* regionp)
{
    const S32 sx = (S32)regionp->getWidth(), sy = (S32)regionp->getWidth();
    const bool is_main = regionp == gAgent.getRegion();
    const S32 max_side = is_main ? MAP_MAX_PX : MAP_MAX_PX_NEIGHBOUR;
    F32 ppm = MAP_PX_PER_M;
    while ((F32)llmax(sx, sy) * ppm > (F32)max_side) ppm *= 0.5f;
    const bool windowed = ppm < MAP_MIN_PX_PER_M;
    F32 win_w = (F32)sx, win_h = (F32)sy;
    if (windowed)
    {
        ppm = MAP_WINDOW_PX_PER_M;
        win_w = llmin((F32)sx, (F32)max_side / ppm);
        win_h = llmin((F32)sy, (F32)max_side / ppm);
    }
    const S32 w = llmax(1, ll_round(win_w * ppm)), h = llmax(1, ll_round(win_h * ppm));
    if (!L.mMap.empty() && L.mW == w && L.mH == h && L.mSizeX == sx && L.mSizeY == sy) return;
    if (L.mTex) { LLImageGL::deleteTextures(1, &L.mTex); L.mTex = 0; }
    L.mW = w; L.mH = h; L.mPpm = ppm; L.mSizeX = sx; L.mSizeY = sy;
    L.mWindowed = windowed; L.mWinW = win_w; L.mWinH = win_h;
    L.mWinX = 0.f; L.mWinY = 0.f;
    F32 cx, cy;
    if (windowed && cameraIn(regionp, cx, cy)) windowOriginFor(L, cx, cy, L.mWinX, L.mWinY);
    L.mMap.assign((size_t)w * h * 8, 0);   // two RGBA sections (wolfterrainpaint.h RENDERING)
    L.mSDist.clear(); L.mSAlong.clear(); L.mSLat.clear();
    L.mSBoxSet = false;
    L.mLive = false;
    L.mDirtyGL = true;
}

void WolfTerrainPaint::ensureScratch(Layer& L)
{
    const size_t n = (size_t)L.mW * L.mH;
    if (L.mSDist.size() == n) return;
    L.mSDist.assign(n, std::numeric_limits<F32>::infinity());
    L.mSAlong.assign(n, 0.f);
    L.mSLat.assign(n, 0.f);
    L.mSBoxSet = false;
}

void WolfTerrainPaint::clearScratch(Layer& L)
{
    if (!L.mSBoxSet || L.mSDist.empty()) { L.mSBoxSet = false; return; }
    const Box& b = L.mSBox;
    for (S32 j = b.y0; j < b.y1; ++j)
    {
        std::fill(L.mSDist.begin() + (size_t)j * L.mW + b.x0, L.mSDist.begin() + (size_t)j * L.mW + b.x1, std::numeric_limits<F32>::infinity());
    }
    L.mSBoxSet = false;
}

// [SWIM BUBBLES 2026-11-02]
void WolfTerrainPaint::appendWaterPlanes(std::vector<LLVOWater*>& out) const
{
    for (const auto& kv : mLayers)
    {
        for (const LLPointer<LLVOWater>& w : kv.second.mWater)
        {
            if (w.notNull() && !w->isDead()) out.push_back(w.get());
        }
    }
}

bool WolfTerrainPaint::waterAt(const LLVector3& pos_agent, F32& out_surface_agent_z, bool depth_test) const
{
    for (const auto& kv : mLayers)
    {
        const Layer& L = kv.second;
        if (L.mWaterStrokes.empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(kv.first);
        if (!rgn) continue;
        const LLVector3 origin = rgn->getOriginAgent();
        const F32 px = pos_agent.mV[VX] - origin.mV[VX];
        const F32 py = pos_agent.mV[VY] - origin.mV[VY];
        const F32 pz = pos_agent.mV[VZ] - origin.mV[VZ];
        for (const Stroke& s : L.mWaterStrokes)
        {
            const size_t n = s.mPoints.size() / 2;
            if (n == 0 || s.mZ.size() != n) continue;
            const F32 half = clampWidth(s.mWidth) * 0.5f;
            const F32 half2 = half * half;
            const F32 depth = llclamp(s.mDepth, 0.05f, 20.f);
            if (n == 1)
            {
                const F32 dx = px - s.mPoints[0], dy = py - s.mPoints[1];
                if (dx * dx + dy * dy > half2) continue;
                const F32 surf = s.mZ[0];
                if (!depth_test || (pz <= surf && pz >= surf - depth))
                {
                    out_surface_agent_z = origin.mV[VZ] + surf;
                    return true;
                }
                continue;
            }
            for (size_t i = 1; i < n; ++i)
            {
                const F32 ax = s.mPoints[(i - 1) * 2], ay = s.mPoints[(i - 1) * 2 + 1];
                const F32 bx = s.mPoints[i * 2], by = s.mPoints[i * 2 + 1];
                const F32 dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
                const F32 t = l2 > 1e-8f ? llclamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.f, 1.f) : 0.f;
                const F32 qx = ax + dx * t - px, qy = ay + dy * t - py;
                if (qx * qx + qy * qy > half2) continue;
                const F32 surf = s.mZ[i - 1] + (s.mZ[i] - s.mZ[i - 1]) * t;
                if (!depth_test || (pz <= surf && pz >= surf - depth))
                {
                    out_surface_agent_z = origin.mV[VZ] + surf;
                    return true;
                }
            }
        }
    }
    return false;
}

F32 WolfTerrainPaint::waterDistance(const LLVector3& pos_agent, bool& out_inside) const
{
    out_inside = false;
    F32 best = 1e9f;
    for (const auto& kv : mLayers)
    {
        const Layer& L = kv.second;
        if (L.mWaterStrokes.empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(kv.first);
        if (!rgn) continue;
        const LLVector3 origin = rgn->getOriginAgent();
        const F32 px = pos_agent.mV[VX] - origin.mV[VX];
        const F32 py = pos_agent.mV[VY] - origin.mV[VY];
        const F32 pz = pos_agent.mV[VZ] - origin.mV[VZ];
        for (const Stroke& s : L.mWaterStrokes)
        {
            const size_t n = s.mPoints.size() / 2;
            if (n == 0 || s.mZ.size() != n) continue;
            const F32 half = clampWidth(s.mWidth) * 0.5f;
            const F32 depth = llclamp(s.mDepth, 0.05f, 20.f);
            if (n == 1)
            {
                const F32 dxy = llmax(0.f, hypotf(s.mPoints[0] - px, s.mPoints[1] - py) - half);
                const F32 surf = s.mZ[0];
                if (dxy == 0.f && pz <= surf && pz >= surf - depth)
                {
                    out_inside = true;
                    return 0.f;
                }
                const F32 dz = llmax(0.f, pz - surf);
                best = llmin(best, hypotf(dxy, dz));
                continue;
            }
            for (size_t i = 1; i < n; ++i)
            {
                const F32 ax = s.mPoints[(i - 1) * 2], ay = s.mPoints[(i - 1) * 2 + 1];
                const F32 bx = s.mPoints[i * 2], by = s.mPoints[i * 2 + 1];
                const F32 dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
                const F32 t = l2 > 1e-8f ? llclamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.f, 1.f) : 0.f;
                const F32 dxy = llmax(0.f, hypotf(ax + dx * t - px, ay + dy * t - py) - half);
                const F32 surf = s.mZ[i - 1] + (s.mZ[i] - s.mZ[i - 1]) * t;
                if (dxy == 0.f && pz <= surf && pz >= surf - depth)
                {
                    out_inside = true;
                    return 0.f;
                }
                const F32 dz = llmax(0.f, pz - surf);
                best = llmin(best, hypotf(dxy, dz));
            }
        }
    }
    return best;
}

void WolfTerrainPaint::killWater(Layer& L)
{
    for (LLPointer<LLVOWater>& w : L.mWater)
    {
        if (w.notNull() && !w->isDead()) gObjectList.killObject(w);
    }
    L.mWater.clear();
    L.mWaterStrokes.clear();
    L.mWaterKey.clear();
    if (L.mLiveWaterObj.notNull() && !L.mLiveWaterObj->isDead()) gObjectList.killObject(L.mLiveWaterObj);
    L.mLiveWaterObj = nullptr;
    L.mLiveWaterSig.clear();
}

/**
 * The water strokes that survive the erase strokes (and any live erase drag), in order,
 * built as smooth round-capped terrain-conforming LLVOWater ribbon/pond meshes.
 */
void WolfTerrainPaint::rebuildWater(Layer& L, LLViewerRegion* regionp, const std::vector<Stroke>& strokes)
{
    for (LLPointer<LLVOWater>& w : L.mWater)
    {
        if (w.notNull() && !w->isDead()) gObjectList.killObject(w);
    }
    L.mWater.clear();
    L.mWaterStrokes.clear();
    L.mWaterKey.clear();

    std::vector<const Stroke*> water;
    for (const Stroke& s : strokes)
    {
        if (s.mSlot == -2) { water.push_back(&s); continue; }
        if (s.mSlot == -1)
        {
            for (S32 i = (S32)water.size() - 1; i >= 0; --i)
            {
                if (waterIntersects(*water[i], s)) water.erase(water.begin() + i);
            }
        }
    }
    if (L.mLive && L.mLiveStroke.mSlot == -1)
    {
        for (S32 i = (S32)water.size() - 1; i >= 0; --i)
        {
            if (waterIntersects(*water[i], L.mLiveStroke)) water.erase(water.begin() + i);
        }
    }

    size_t stroke_idx = 0;
    for (const Stroke* sp : water)
    {
        const Stroke& s = *sp;
        std::vector<std::shared_ptr<LLVOWater::ConformingMesh>> meshes;
        F32 flow = 0.18f;
        build_water_meshes(regionp, s, stroke_idx++, meshes, flow);
        if (meshes.empty()) continue;
        L.mWaterStrokes.push_back(s);
        for (const auto& mesh : meshes)
        {
            if ((S32)L.mWater.size() >= MAX_WATER_PLANES)
            {
                LL_WARNS("WolfTerrainPaint") << "water: " << MAX_WATER_PLANES << " meshes reached in region " << L.mHandle << " — the remaining water strokes are not drawn" << LL_ENDL;
                return;
            }
            LLVOWater* waterp = (LLVOWater*)gObjectList.createObjectViewer(LLViewerObject::LL_VO_WATER, regionp);
            if (!waterp) return;
            waterp->setConformingMesh(mesh, flow);
            waterp->setBoundedWaterDepth(llclamp(s.mDepth, 0.05f, 20.f));
            waterp->mbCanSelect = false;
            gPipeline.createObject(waterp);
            gObjectList.updateActive(waterp);
            L.mWater.push_back(waterp);
        }
    }
}

void WolfTerrainPaint::updateLiveWater(Layer& L, LLViewerRegion* regionp)
{
    LLViewerRegion* agent_rgn = gAgent.getRegion();
    if (!mLiveStroke || !mLiveIsWater || !regionp || regionp != agent_rgn)
    {
        if (L.mLiveWaterObj.notNull() && !L.mLiveWaterObj->isDead()) gObjectList.killObject(L.mLiveWaterObj);
        L.mLiveWaterObj = nullptr;
        L.mLiveWaterSig.clear();
        return;
    }
    const size_t n = mLiveWater.mPoints.size() / 2;
    if (n == 0 || mLiveWater.mZ.size() != n) return;
    const F32 lx = mLiveWater.mPoints[(n - 1) * 2];
    const F32 ly = mLiveWater.mPoints[(n - 1) * 2 + 1];
    const F32 lz = mLiveWater.mZ[n - 1];
    const std::string sig = llformat("%d:%.2f:%.2f:%.2f:%.2f:%.2f:%.2f",
                                     (S32)n, lx, ly, lz, mLiveWater.mWidth, mLiveWater.mDepth, mLiveWater.mLevel);
    if (sig == L.mLiveWaterSig && L.mLiveWaterObj.notNull() && !L.mLiveWaterObj->isDead()) return;
    L.mLiveWaterSig = sig;

    std::vector<std::shared_ptr<LLVOWater::ConformingMesh>> meshes;
    F32 flow = 0.18f;
    build_water_meshes(regionp, mLiveWater, L.mWaterStrokes.size(), meshes, flow);
    if (meshes.empty()) return;
    if (L.mLiveWaterObj.isNull() || L.mLiveWaterObj->isDead())
    {
        LLVOWater* waterp = (LLVOWater*)gObjectList.createObjectViewer(LLViewerObject::LL_VO_WATER, regionp);
        if (!waterp) return;
        waterp->setConformingMesh(meshes[0], flow);
        waterp->setBoundedWaterDepth(llclamp(mLiveWater.mDepth, 0.05f, 20.f));
        waterp->mbCanSelect = false;
        gPipeline.createObject(waterp);
        gObjectList.updateActive(waterp);
        L.mLiveWaterObj = waterp;
    }
    else
    {
        L.mLiveWaterObj->setConformingMesh(meshes[0], flow);
        L.mLiveWaterObj->setBoundedWaterDepth(llclamp(mLiveWater.mDepth, 0.05f, 20.f));
        gObjectList.updateActive(L.mLiveWaterObj);
    }
}

std::string WolfTerrainPaint::texSig(const std::string& key, const Slot* textures, const std::vector<Stroke>& strokes)
{
    S32 n = 0; size_t pts = 0;
    for (const Stroke& s : strokes)
    {
        if (s.mSlot >= -1 && !isFineRibbonStroke(s)) { ++n; pts += s.mPoints.size(); }
    }
    // The edit REVISION is dropped: it moves on every water/grass stroke, undo and toggle, none of
    // which should rebake the map (the counts and tiles catch the ones that should). terrain_paint.js same.
    std::string base = key;
    if (key.rfind("edit:", 0) == 0) base = "edit:" + key.substr(key.find_last_of(':') + 1);
    std::string sig = base + llformat("|%d|%d|", n, (S32)pts);
    for (S32 i = 0; i < SLOTS; ++i) sig += textures[i].mId.isNull() ? "0," : llformat("%.3f%c,", clampScale(textures[i].mScale), textures[i].mWorld ? 'w' : 'r');
    return sig;
}

void WolfTerrainPaint::releaseLayer(Layer& L)
{
    killWater(L);
    L.mTexSig.clear();
    L.mFineKey.clear();
    L.mFineBatches.clear();
    L.mTextBatches.clear();
    if (L.mTex) { LLImageGL::deleteTextures(1, &L.mTex); L.mTex = 0; }
    L.mMap.clear();
    L.mSDist.clear(); L.mSAlong.clear(); L.mSLat.clear();
    L.mSBoxSet = false;
    L.mHasPaint = false;
    L.mBaking = false;
    L.mPending.clear();
    L.mLive = false;
    L.mDirtyGL = false;
    for (S32 i = 0; i < SLOTS; ++i) { L.mUsed[i] = false; L.mPalette[i] = nullptr; L.mTint[i].clear(); }
    L.mW = L.mH = 0;
}

void WolfTerrainPaint::setPalette(Layer& L, const Slot* textures, bool& bakeChanged)
{
    bakeChanged = false;
    for (S32 i = 0; i < SLOTS; ++i)
    {
        const Slot& s = textures[i];
        const F32 scale = s.mId.isNull() ? 4.f : clampScale(s.mScale);
        const bool world = s.mId.isNull() ? true : s.mWorld;
        L.mTint[i] = s.mId.isNull() ? std::string() : normaliseTint(s.mTint);
        if (scale != L.mScales[i]) { L.mScales[i] = scale; if (L.mUsed[i]) bakeChanged = true; }
        if (world != L.mWorld[i]) { L.mWorld[i] = world; if (L.mUsed[i]) bakeChanged = true; }
        if (s.mId.isNull())
        {
            L.mPalette[i] = nullptr;
            continue;
        }
        if (L.mPalette[i].notNull() && L.mPalette[i]->getID() == s.mId) continue;
        // Source: llvlcomposition.cpp:75 — a terrain texture is fetched at BOOST_TERRAIN so it
        // arrives at full detail and stays resident.
        LLPointer<LLViewerFetchedTexture> tex = LLViewerTextureManager::getFetchedTexture(s.mId, FTT_DEFAULT, true, LLGLTexture::BOOST_TERRAIN);
        if (tex.notNull())
        {
            tex->setBoostLevel(LLGLTexture::BOOST_TERRAIN);
            tex->setAddressMode(LLTexUnit::TAM_WRAP);
        }
        L.mPalette[i] = tex;
    }
}

void WolfTerrainPaint::startBake(Layer& L, const std::vector<Stroke>& strokes)
{
    L.mLive = false;
    std::fill(L.mMap.begin(), L.mMap.end(), 0);
    for (S32 i = 0; i < SLOTS; ++i) L.mUsed[i] = false;
    for (const Stroke& s : strokes)
    {
        if (s.mSlot >= 0 && s.mSlot < SLOTS) L.mUsed[s.mSlot] = true;
    }
    L.mPending.clear();
    for (const Stroke& s : strokes)
    {
        if (s.mSlot >= -1 && !isFineRibbonStroke(s)) L.mPending.push_back(s);
    }
    L.mHasPaint = !L.mPending.empty();
    L.mPendingIndex = 0;
    L.mBaking = !L.mPending.empty();
    L.mDirtyGL = true;
}

// Source: terrain_paint.js rebake — chunked so a long list does not stall the frame.
void WolfTerrainPaint::bakeSlice(Layer& L, F64 budget_secs)
{
    if (!L.mBaking) return;
    ensureScratch(L);
    const F64 t0 = LLFrameTimer::getElapsedSeconds();
    while (L.mPendingIndex < L.mPending.size() && (F64)LLFrameTimer::getElapsedSeconds() - t0 < budget_secs)
    {
        rasterStroke(L, L.mPending[L.mPendingIndex]);
        ++L.mPendingIndex;
    }
    L.mDirtyGL = true;
    if (L.mPendingIndex >= L.mPending.size())
    {
        L.mBaking = false;
        L.mPending.clear();
        fadeWindowEdge(L);   // <WolfViewer 2026-09-18/> Source: terrain_paint.js rebake
        ++mBakes;
        if (L.mHandle != (gAgent.getRegion() ? gAgent.getRegion()->getHandle() : 0))
        {
            // A neighbour is not painted on: its scratch (12 bytes a texel) can go.
            L.mSDist.clear(); L.mSAlong.clear(); L.mSLat.clear();
            L.mSBoxSet = false;
        }
    }
}

WolfTerrainPaint::Box WolfTerrainPaint::bbox(const Layer& L, const F32* pts, size_t n, F32 w) const
{
    Box b;
    F32 minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    for (size_t k = 0; k + 1 < n; k += 2)
    {
        const F32 x = (pts[k] - L.mWinX) * L.mPpm, y = (pts[k + 1] - L.mWinY) * L.mPpm;
        minX = llmin(minX, x); maxX = llmax(maxX, x);
        minY = llmin(minY, y); maxY = llmax(maxY, y);
    }
    if (minX > maxX) return b;
    const F32 pad = w * L.mPpm * 0.5f + 2.f;
    b.x0 = llmax(0, (S32)floorf(minX - pad));
    b.y0 = llmax(0, (S32)floorf(minY - pad));
    b.x1 = llmin(L.mW, (S32)ceilf(maxX + pad));
    b.y1 = llmin(L.mH, (S32)ceilf(maxY + pad));
    return b;
}

void WolfTerrainPaint::unionBox(Box& a, bool& a_set, const Box& b)
{
    if (b.empty()) return;
    if (!a_set) { a = b; a_set = true; return; }
    a.x0 = llmin(a.x0, b.x0); a.y0 = llmin(a.y0, b.y0);
    a.x1 = llmax(a.x1, b.x1); a.y1 = llmax(a.y1, b.y1);
}

/**
 * Source: terrain_paint.js _rasterSegment — every pixel within the round-capped band records the
 * segment it is NEAREST to (distance, metres along the stroke = cum + the projection, and the
 * across-fraction: 0 at the left edge of travel, 1 at the right). Keep in step.
 * [2026-10-29 ticket 355] `square`: the band is a square brush on the region's grid swept along
 * the segment, and the distance is square_seg_dist (the larger of the east-west and north-south
 * distances), so composite()'s feather follows the square's sides. The bounding box needs no
 * change: the square reaches R along each axis, as the round brush does. Along and across are
 * still taken from the line itself (a "road" texture runs along the stroke either way).
 */
bool WolfTerrainPaint::rasterSegment(Layer& L, F32 x0, F32 y0, F32 x1, F32 y1, F32 w, F32 cum, bool square, Box& out)
{
    const F32 seg[4] = { x0, y0, x1, y1 };
    out = bbox(L, seg, 4, w);
    if (out.empty()) return false;
    const F32 ppm = L.mPpm;
    const S32 W = L.mW;
    const F32 dx = x1 - x0, dy = y1 - y0;
    const F32 len2 = dx * dx + dy * dy;
    const F32 len = sqrtf(len2);
    const F32 px = 1.f / ppm;
    const F32 R = w * 0.5f;
    // Narrow strokes: ensure at least a half-texel effective radius plus a half-texel outer AA border so any stroke hits texel centres cleanly.
    const F32 R_eff = llmax(R, 0.5f * px);
    const F32 R_out = R_eff + 0.5f * px;
    for (S32 j = out.y0; j < out.y1; ++j)
    {
        const F32 py = ((F32)j + 0.5f) / ppm + L.mWinY;
        const F32 ry = py - y0;
        for (S32 i = out.x0; i < out.x1; ++i)
        {
            const F32 px_m = ((F32)i + 0.5f) / ppm + L.mWinX;
            const F32 rx = px_m - x0;
            F32 t = 0.f, nx = rx, ny = ry, lateral;
            if (len2 > 1e-9f)
            {
                t = llclamp((rx * dx + ry * dy) / len2, 0.f, 1.f);
                nx = rx - t * dx; ny = ry - t * dy;
                lateral = (dx * ry - dy * rx) / len;   // signed: left of travel positive
            }
            else
            {
                lateral = ry;                           // a dab: no direction, face north
            }
            const F32 dist = square ? square_seg_dist(rx, ry, dx, dy) : sqrtf(nx * nx + ny * ny);
            if (dist >= R_out) continue;
            const size_t p = (size_t)j * W + i;
            // Ties stay with the segment processed first (the earlier one along the stroke).
            if (dist >= L.mSDist[p]) continue;
            L.mSDist[p] = dist;
            L.mSAlong[p] = cum + t * len;
            L.mSLat[p] = lateral;
        }
    }
    unionBox(L.mSBox, L.mSBoxSet, out);
    return true;
}

/**
 * Source: terrain_paint.js _composite — coverage feathers over the outer FEATHER_FRAC of the
 * half-width (at least FEATHER_MIN_PX map texels).
 *
 * [SMOOTH EDGES 2026-10-27, ticket 262] Every texel keeps a WEIGHT per slot instead of one owner.
 * A stroke of slot s with geometric coverage f (1 in the body, eased to 0 over the feather) and
 * opacity o lays itself over what is there: every other slot's weight is scaled by (1 - f) and
 * slot s becomes w_s · (1 - f) + f · o. In the body (f = 1) that is exactly the rule since
 * 2026-09-11 — the brush decides ownership, opacity only how much ground shows through (a 70%
 * road over grass is 70% road and 30% ground) — and across the feather the old paint and the new
 * now cross-fade, where the single owner per texel used to switch in 0.25 m steps along every
 * seam between two textures (the jagged edge of ticket 262). An erase stroke scales every weight
 * by (1 - f · o), as it scaled the coverage. The weights never add up to more than 1.
 *
 * Section 0 (along-phase, across) belongs to the last "road" stroke over the texel; a world-grid
 * stroke and an erase leave it as it is, so a road keeps its texture coordinates under them.
 */
void WolfTerrainPaint::composite(Layer& L, const Box& bb, const Stroke& s, const std::vector<U16>& src, std::vector<U16>& dst)
{
    const S32 W = L.mW;
    const F32 w = clampWidth(s.mWidth);
    const F32 o = clampOpacity(s.mOpacity);
    const F32 px = 1.f / L.mPpm;
    const F32 R = w * 0.5f;
    const F32 R_eff = llmax(R, 0.5f * px);
    const F32 R_out = R_eff + 0.5f * px;
    // Clamp the feather against R_out - 0.5*px so narrow strokes keep a full-opacity core on the centreline.
    const F32 fe = llmin(llmax(FEATHER_MIN_PX * px, R_eff * FEATHER_FRAC + 0.5f * px), R_out - 0.5f * px);
    const bool erase = s.mSlot < 0;
    const F32 tile = erase ? 4.f : L.mScales[s.mSlot];
    const bool world = !erase && L.mWorld[s.mSlot];
    const bool same = &src == &dst;
    const size_t sec1 = (size_t)W * L.mH * 4;   // section 1 starts here
    for (S32 j = bb.y0; j < bb.y1; ++j)
    {
        for (S32 i = bb.x0; i < bb.x1; ++i)
        {
            const size_t p = (size_t)j * W + i, d0 = p * 4, d1 = sec1 + p * 4;
            if (!same)
            {
                for (S32 c4 = 0; c4 < 4; ++c4) { dst[d0 + c4] = src[d0 + c4]; dst[d1 + c4] = src[d1 + c4]; }
            }
            const F32 dist = L.mSDist[p];
            F32 f = 0.f;                        // geometric coverage: 1 in the body, feathered at the edge
            if (dist < R_out)
            {
                f = llmin((R_out - dist) / fe, 1.f);
                f = f * f * (3.f - 2.f * f);    // smoothstep
            }
            const F32 c = f * o;                // what this stroke lays down
            if (c <= 0.002f) continue;
            const F32 keep = erase ? 1.f - c : 1.f - f;   // what is left of the paint already there
            for (S32 k = 0; k < SLOTS; ++k)
            {
                const size_t wi = weightIndex(L, p, k);
                F32 wk = f16_to_f32(src[wi]) * keep;
                if (k == s.mSlot) wk += c;
                dst[wi] = f32_to_f16(llclamp(wk, 0.f, 1.f));
            }
            if (!erase && !world)
            {
                const F32 along = L.mSAlong[p] / tile;
                dst[d0]     = f32_to_f16(along - floorf(along));   // fract: the shader unwraps it
                dst[d0 + 1] = f32_to_f16((R_eff - L.mSLat[p]) / tile); // left edge of travel 0, right edge w/tile
            }
        }
    }
}

bool WolfTerrainPaint::rasterPolyline(Layer& L, const std::vector<F32>& p, F32 w, bool square, Box& out)
{
    bool set = false; Box seg; out = Box();
    F32 cum = 0.f;
    if (p.size() == 2)
    {
        if (rasterSegment(L, p[0], p[1], p[0], p[1], w, 0.f, square, seg)) unionBox(out, set, seg);
        return set;
    }
    for (size_t k = 2; k + 1 < p.size(); k += 2)
    {
        if (rasterSegment(L, p[k - 2], p[k - 1], p[k], p[k + 1], w, cum, square, seg)) unionBox(out, set, seg);
        cum += sqrtf((p[k] - p[k - 2]) * (p[k] - p[k - 2]) + (p[k + 1] - p[k - 1]) * (p[k + 1] - p[k - 1]));
    }
    return set;
}

void WolfTerrainPaint::rasterStroke(Layer& L, const Stroke& s)
{
    if (s.mPoints.size() < 2) return;
    ensureScratch(L);
    clearScratch(L);
    Box box;
    if (rasterPolyline(L, s.mPoints, clampWidth(s.mWidth), s.mSquare, box)) composite(L, box, s, L.mMap, L.mMap);
}

bool WolfTerrainPaint::layerReady(const Layer& L, LLViewerRegion* regionp) const
{
    // A bake in progress still shows (the map fills in stroke by stroke, as terrain_paint.js
    // uploads its live copy every 150 ms); only the palette and the ground gate it.
    if (!L.mHasPaint || L.mMap.empty()) return false;
    for (S32 i = 0; i < SLOTS; ++i)
    {
        if (!L.mUsed[i]) continue;
        if (L.mPalette[i].isNull() || L.mPalette[i]->isMissingAsset() || !L.mPalette[i]->hasGLTexture()) return false;
    }
    // "Drawn after the normal terrain textures have rezzed": the region's own detail textures
    // must be in (lldrawpoolterrain.cpp binds compp->mDetailTextures[i]).
    LLVLComposition* compp = regionp->getComposition();
    if (compp)
    {
        for (S32 i = 0; i < LLVLComposition::ASSET_COUNT; ++i)
        {
            LLViewerFetchedTexture* d = compp->mDetailTextures[i];
            if (d && !d->hasGLTexture()) return false;
        }
    }
    return true;
}

// Source: wolfwaterfield.cpp upload — a raw GL texture through LLImageGL::setManualImage; RGBA16F
// half floats here, no mips (the texels carry a wrapped phase and a coordinate a mip would
// average). [SMOOTH EDGES 2026-10-27] The two sections are stacked: mW x 2·mH. The shader reads
// it with texelFetch only and does its own bilinear blend inside one section, so the filter
// set here never mixes the sections.
void WolfTerrainPaint::upload(Layer& L)
{
    if (L.mMap.empty()) return;
    // [VK S6 2026-11-26] in Vulkan-owned memory when the Vulkan renderer runs (LLImageGL::wolfVkManualImage2D), else as before
    LLImageGL::wolfVkManualImage2D(L.mTex, GL_RGBA16F, L.mW, L.mH * 2, GL_RGBA, GL_HALF_FLOAT, L.mMap.data());
    gGL.getTexUnit(0)->setTextureFilteringOption(LLTexUnit::TFO_BILINEAR);
    gGL.getTexUnit(0)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    L.mDirtyGL = false;
    L.mLastUpload = LLFrameTimer::getElapsedSeconds();
}

void WolfTerrainPaint::bind(LLGLSLShader* shader, LLViewerRegion* regionp)
{
    static LLStaticHashedString s_on("wolf_paint_on");
    static LLStaticHashedString s_size("wolf_paint_size");
    static LLStaticHashedString s_origin("wolf_paint_origin");
    if (!shader || !regionp) return;
    auto it = mLayers.find(regionp->getHandle());
    Layer* L = it == mLayers.end() ? nullptr : &it->second;
    // [WOLF GRID GATE 2026-10-17] a layer is keyed by region HANDLE, which a foreign grid's region can share: off Wolf no
    // paint is drawn (as wolfterrainlayers.cpp bind), whatever is still cached
    if (!L || !WolfGrid::showsWolfRegion() || !layerReady(*L, regionp))   // [WOLF VISITOR SEES 2026-10-18/] visitors too
    {
        shader->uniform1f(s_on, 0.f);
        return;
    }
    // Upload when dirty; while a bake is still running, at most every 150 ms (a 2048² map is 16 MB).
    if (!L->mTex || (L->mDirtyGL && (!L->mBaking || (F64)LLFrameTimer::getElapsedSeconds() - L->mLastUpload > 0.15))) upload(*L);
    S32 unit = shader->enableTexture(LLShaderMgr::WOLF_PAINT_MAP);
    if (unit > -1) gGL.getTexUnit(unit)->bindManual(LLTexUnit::TT_TEXTURE, L->mTex);
    for (S32 i = 0; i < SLOTS; ++i)
    {
        S32 u = shader->enableTexture((S32)LLShaderMgr::WOLF_PAINT_TEX0 + i);
        if (u < 0) continue;
        LLViewerTexture* tex = (L->mPalette[i].notNull() && L->mPalette[i]->hasGLTexture())
            ? (LLViewerTexture*)L->mPalette[i].get() : (LLViewerTexture*)LLViewerFetchedTexture::sDefaultDiffuseImagep.get();
        gGL.getTexUnit(u)->bind(tex);
        gGL.getTexUnit(u)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
    }
    shader->uniform1f(s_on, 1.f);
    // <WolfViewer 2026-09-18> Source: terrain_manager.js _refreshPaintUniforms — the map covers
    // the layer's WINDOW, which is the whole region (origin 0,0) unless the region is too big
    // for one map. World-grid slots tile from region_xy itself here, so they need no correction.
    shader->uniform2f(s_origin, L->mWinX, L->mWinY);
    shader->uniform2f(s_size, L->mWinW, L->mWinH);
    // World-grid slots: tile size and the region-origin phase of each tile so the texture
    // continues across a region border (lldrawpoolterrain.cpp:262-263, as the detail offset).
    static LLStaticHashedString s_mode("wolf_paint_mode");
    static LLStaticHashedString s_tile("wolf_paint_tile");
    static LLStaticHashedString s_offx("wolf_paint_offx");
    static LLStaticHashedString s_offy("wolf_paint_offy");
    static LLStaticHashedString s_tint("wolf_paint_tint");
    const LLVector3d origin = regionp->getOriginGlobal();
    F32 mode[SLOTS], tile[SLOTS], offx[SLOTS], offy[SLOTS], tint[SLOTS * 3];
    for (S32 i = 0; i < SLOTS; ++i)
    {
        const F32 t = llmax(L->mScales[i], 0.01f);
        mode[i] = L->mWorld[i] ? 1.f : 0.f;
        tile[i] = t;
        offx[i] = (F32)fmod(origin.mdV[VX], (F64)t);
        offy[i] = (F32)fmod(origin.mdV[VY], (F64)t);
        F32 rgb[3] = { 1.f, 1.f, 1.f };
        parseTintRGB(L->mTint[i], rgb);
        tint[i * 3 + 0] = rgb[0];
        tint[i * 3 + 1] = rgb[1];
        tint[i * 3 + 2] = rgb[2];
    }
    shader->uniform1fv(s_mode, SLOTS, mode);
    shader->uniform1fv(s_tile, SLOTS, tile);
    shader->uniform1fv(s_offx, SLOTS, offx);
    shader->uniform1fv(s_offy, SLOTS, offy);
    shader->uniform3fv(s_tint, SLOTS, tint);
}

void WolfTerrainPaint::unbind(LLGLSLShader* shader)
{
    if (!shader) return;
    shader->disableTexture(LLShaderMgr::WOLF_PAINT_MAP);
    for (S32 i = 0; i < SLOTS; ++i) shader->disableTexture((S32)LLShaderMgr::WOLF_PAINT_TEX0 + i);
}

void WolfTerrainPaint::rebuildFine(Layer& L, LLViewerRegion* regionp, const std::vector<Stroke>& strokes)
{
    L.mFineBatches.clear();
    L.mTextBatches.clear();
    if (!regionp) return;

    std::vector<const Stroke*> all;
    all.reserve(strokes.size() + 1);
    for (const Stroke& s : strokes) all.push_back(&s);
    const bool is_agent_rgn = gAgent.getRegion() && gAgent.getRegion()->getHandle() == regionp->getHandle();
    if (mLiveStroke && is_agent_rgn)
    {
        if (mLiveIsText)
        {
            all.push_back(&mLiveText);
        }
        else if (!mLiveIsWater && !mLiveIsGrass && !mLiveIsTree && L.mLive
                 && (isFineRibbonStroke(L.mLiveStroke) || L.mLiveStroke.mSlot == -1))
        {
            all.push_back(&L.mLiveStroke);
        }
    }

    bool any_fine = false;
    bool any_text = false;
    for (const Stroke* s : all)
    {
        if (!s) continue;
        if (isFineRibbonStroke(*s)) any_fine = true;
        else if (s->mSlot == -5 && s->mPoints.size() >= 4 && !s->mText.empty()) any_text = true;
        if (any_fine && any_text) break;
    }
    if (!any_fine && !any_text) return;

    const LLSurface& land = regionp->getLand();
    const F32 rsize = regionp->getWidth();
    const F32 water_h = regionp->getWaterHeight();
    const LLVector3d rgn_orig_g = regionp->getOriginGlobal();
    const LLVector3 rgn_orig_a = regionp->getOriginAgent();

    struct Bucket { std::vector<FineVert> mVerts; std::vector<U16> mIndices; };
    std::vector<Bucket> buckets[SLOTS];
    constexpr size_t MAX_VERTS = 56000;

    auto ensure_bucket = [&](S32 slot, size_t need_v) -> Bucket&
    {
        auto& list = buckets[slot];
        if (list.empty() || list.back().mVerts.size() + need_v > MAX_VERTS)
        {
            list.emplace_back();
            list.back().mVerts.reserve(2048);
            list.back().mIndices.reserve(4096);
        }
        return list.back();
    };

    auto push_vert = [&](S32 slot, F32 rx, F32 ry, F32 z_lift, F32 tile, bool world, F32 along, F32 across,
                         const LLColor4U& col) -> U16
    {
        const F32 cx = llclamp(rx, 0.f, llmax(0.f, rsize - 0.01f));
        const F32 cy = llclamp(ry, 0.f, llmax(0.f, rsize - 0.01f));
        const F32 gz = safe_ground_z(land, water_h, cx, cy, rsize);
        const LLVector3 sn = land.resolveNormalGlobal(
            LLVector3d(rgn_orig_g.mdV[VX] + cx, rgn_orig_g.mdV[VY] + cy, gz));
        const F32 u = world ? ((cx + (F32)fmod(rgn_orig_g.mdV[VX], (F64)tile)) / tile) : (across / tile);
        const F32 v = world ? ((cy + (F32)fmod(rgn_orig_g.mdV[VY], (F64)tile)) / tile) : (along / tile);
        Bucket& b = buckets[slot].back();
        const U16 idx = (U16)b.mVerts.size();
        b.mVerts.push_back({
            rgn_orig_a + LLVector3(cx, cy, gz + z_lift),
            sn.isFinite() && sn.lengthSquared() > 0.01f ? sn : LLVector3(0.f, 0.f, 1.f),
            LLVector2(u, v),
            col
        });
        return idx;
    };

    for (size_t si = 0; si < all.size(); ++si)
    {
        const Stroke& s = *all[si];
        if (!isFineRibbonStroke(s) || s.mPoints.size() < 2) continue;
        const S32 slot = s.mSlot;
        const F32 w = clampWidth(s.mWidth);
        const F32 half = w * 0.5f;
        const F32 tile = llmax(L.mScales[slot], 0.01f);
        const bool world = L.mWorld[slot];
        F32 rgb[3] = { 1.f, 1.f, 1.f };
        if (!s.mTint.empty()) parseTintRGB(s.mTint, rgb);
        else parseTintRGB(L.mTint[slot], rgb);
        const LLColor4U col((U8)llclamp(ll_round(rgb[0] * 255.f), 0, 255),
                            (U8)llclamp(ll_round(rgb[1] * 255.f), 0, 255),
                            (U8)llclamp(ll_round(rgb[2] * 255.f), 0, 255),
                            255);
        // Tiny layered lift keeps overlapping fine colours deterministic without floating visibly.
        const F32 z_lift = 0.012f + (F32)(si % 32) * 0.0006f;

        auto erased_at = [&](F32 px, F32 py) -> bool
        {
            for (size_t ei = si + 1; ei < all.size(); ++ei)
            {
                if (all[ei]->mSlot == -1 && pt_covered_by_erase(px, py, *all[ei])) return true;
            }
            return false;
        };

        auto emit_disc = [&](F32 cx, F32 cy, F32 along)
        {
            if (erased_at(cx, cy)) return;
            if (s.mSquare)
            {
                Bucket& b = ensure_bucket(slot, 4);
                const U16 i0 = push_vert(slot, cx - half, cy - half, z_lift, tile, world, along, 0.f, col);
                const U16 i1 = push_vert(slot, cx + half, cy - half, z_lift, tile, world, along, w,   col);
                const U16 i2 = push_vert(slot, cx + half, cy + half, z_lift, tile, world, along, w,   col);
                const U16 i3 = push_vert(slot, cx - half, cy + half, z_lift, tile, world, along, 0.f, col);
                b.mIndices.push_back(i0);
                b.mIndices.push_back(i1);
                b.mIndices.push_back(i2);
                b.mIndices.push_back(i0);
                b.mIndices.push_back(i2);
                b.mIndices.push_back(i3);
                return;
            }
            const S32 segs = (w < 0.25f) ? 8 : 12;
            Bucket& b = ensure_bucket(slot, (size_t)segs + 1);
            const U16 center = push_vert(slot, cx, cy, z_lift, tile, world, along, half, col);
            U16 ring[12];
            for (S32 k = 0; k < segs; ++k)
            {
                const F32 a = (F32)k / (F32)segs * TAU;
                const F32 ox = cosf(a) * half, oy = sinf(a) * half;
                ring[k] = push_vert(slot, cx + ox, cy + oy, z_lift, tile, world, along, half + ox, col);
            }
            for (S32 k = 0; k < segs; ++k)
            {
                b.mIndices.push_back(center);
                b.mIndices.push_back(ring[k]);
                b.mIndices.push_back(ring[(k + 1) % segs]);
            }
        };

        if (s.mPoints.size() == 2)
        {
            emit_disc(s.mPoints[0], s.mPoints[1], 0.f);
            continue;
        }

        F32 along_acc = 0.f;
        const F32 sub_step = llmax(0.15f, llmin(1.0f, w * 2.0f));
        for (size_t k = 2; k + 1 < s.mPoints.size(); k += 2)
        {
            const F32 ax = s.mPoints[k - 2], ay = s.mPoints[k - 1];
            const F32 bx = s.mPoints[k],     by = s.mPoints[k + 1];
            const F32 dx = bx - ax, dy = by - ay;
            const F32 len = sqrtf(dx * dx + dy * dy);
            if (len < 1e-4f) continue;
            const F32 nx = -dy / len, ny = dx / len;
            const S32 steps = llmax(1, (S32)ceilf(len / sub_step));
            for (S32 step = 0; step < steps; ++step)
            {
                const F32 t0 = (F32)step / (F32)steps;
                const F32 t1 = (F32)(step + 1) / (F32)steps;
                const F32 x0 = ax + dx * t0, y0 = ay + dy * t0;
                const F32 x1 = ax + dx * t1, y1 = ay + dy * t1;
                const F32 mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f;
                if (erased_at(mx, my)) continue;
                const F32 a0 = along_acc + len * t0;
                const F32 a1 = along_acc + len * t1;
                Bucket& b = ensure_bucket(slot, 4);
                const U16 i0 = push_vert(slot, x0 + nx * half, y0 + ny * half, z_lift, tile, world, a0, 0.f, col);
                const U16 i1 = push_vert(slot, x0 - nx * half, y0 - ny * half, z_lift, tile, world, a0, w, col);
                const U16 i2 = push_vert(slot, x1 - nx * half, y1 - ny * half, z_lift, tile, world, a1, w, col);
                const U16 i3 = push_vert(slot, x1 + nx * half, y1 + ny * half, z_lift, tile, world, a1, 0.f, col);
                b.mIndices.push_back(i0);
                b.mIndices.push_back(i1);
                b.mIndices.push_back(i2);
                b.mIndices.push_back(i0);
                b.mIndices.push_back(i2);
                b.mIndices.push_back(i3);
            }
            emit_disc(ax, ay, along_acc);
            along_acc += len;
        }
        emit_disc(s.mPoints[s.mPoints.size() - 2], s.mPoints[s.mPoints.size() - 1], along_acc);
    }

    const U32 mask = LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_NORMAL |
                     LLVertexBuffer::MAP_TEXCOORD0 | LLVertexBuffer::MAP_COLOR;
    for (S32 slot = 0; slot < SLOTS; ++slot)
    {
        if (!buckets[slot].empty()) L.mUsed[slot] = true;
        for (const Bucket& b : buckets[slot])
        {
            if (b.mVerts.empty() || b.mIndices.empty()) continue;
            LLPointer<LLVertexBuffer> vb = new LLVertexBuffer(mask);
            const U32 vc = (U32)b.mVerts.size();
            const U32 ic = (U32)b.mIndices.size();
            if (!vb->allocateBuffer(vc, ic)) continue;
            LLStrider<LLVector4a> pos;
            LLStrider<LLVector3> nrm;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> col;
            LLStrider<U16> idx;
            if (!vb->getVertexStrider(pos, 0, vc) || !vb->getNormalStrider(nrm, 0, vc)
                || !vb->getTexCoord0Strider(uv, 0, vc) || !vb->getColorStrider(col, 0, vc)
                || !vb->getIndexStrider(idx, 0, ic))
            {
                vb->unmapBuffer();
                continue;
            }
            for (const FineVert& v : b.mVerts)
            {
                (*pos++).set(v.mP.mV[VX], v.mP.mV[VY], v.mP.mV[VZ], 0.f);
                *nrm++ = v.mN;
                *uv++ = v.mUV;
                *col++ = v.mC;
            }
            std::memcpy(idx.get(), b.mIndices.data(), (size_t)ic * sizeof(U16));
            vb->unmapBuffer();
            L.mFineBatches.push_back({ slot, vb, vc, ic });
        }
    }

    // [TYPE ON THE GROUND 2026-12-26] Terrain-conforming text stamps (slot == -5).
    if (any_text)
    {
        for (size_t si = 0; si < all.size(); ++si)
        {
            const Stroke& s = *all[si];
            if (s.mSlot != -5 || s.mPoints.size() < 4 || s.mText.empty()) continue;
            const TextGlyphTex* g = getOrBuildTextGlyphs(s.mTextFont, s.mText);
            if (!g || g->mTex.isNull()) continue;

            const F32 ax = s.mPoints[0], ay = s.mPoints[1];
            const F32 bx = s.mPoints[2], by = s.mPoints[3];
            const F32 dx = bx - ax, dy = by - ay;
            const F32 strip_len = sqrtf(dx * dx + dy * dy);
            if (strip_len < 0.02f) continue;
            const F32 strip_h = clampWidth(s.mWidth);
            const F32 rx_u = dx / strip_len, ry_u = dy / strip_len;
            const F32 ux_u = -ry_u, uy_u = rx_u;

            F32 rgb[3] = { 1.f, 1.f, 1.f };
            parseTintRGB(s.mTint, rgb);
            // Alpha stays 255 in vertex colour so alpha-mask shader tests only the glyph texture alpha.
            const LLColor4U col((U8)llclamp(ll_round(rgb[0] * 255.f), 0, 255),
                                (U8)llclamp(ll_round(rgb[1] * 255.f), 0, 255),
                                (U8)llclamp(ll_round(rgb[2] * 255.f), 0, 255),
                                255);
            const F32 z_lift = 0.014f + (F32)(si % 32) * 0.0006f;

            auto erased_at = [&](F32 px, F32 py) -> bool
            {
                for (size_t ei = si + 1; ei < all.size(); ++ei)
                {
                    if (all[ei]->mSlot == -1 && pt_covered_by_erase(px, py, *all[ei])) return true;
                }
                return false;
            };

            const F32 cell_m = llclamp(strip_h * 0.25f, 0.18f, 0.75f);
            const S32 cols = llclamp((S32)ceilf(strip_len / cell_m), 1, 160);
            const S32 rows = llclamp((S32)ceilf(strip_h / cell_m), 1, 32);

            std::vector<FineVert> verts;
            std::vector<U16> indices;
            verts.reserve((size_t)cols * (size_t)rows * 4);
            indices.reserve((size_t)cols * (size_t)rows * 6);

            auto push_tvert = [&](F32 local_x, F32 local_y, F32 u, F32 v)
            {
                const F32 cx = llclamp(ax + rx_u * local_x + ux_u * local_y, 0.f, llmax(0.f, rsize - 0.01f));
                const F32 cy = llclamp(ay + ry_u * local_x + uy_u * local_y, 0.f, llmax(0.f, rsize - 0.01f));
                const F32 gz = safe_ground_z(land, water_h, cx, cy, rsize);
                const LLVector3 sn = land.resolveNormalGlobal(
                    LLVector3d(rgn_orig_g.mdV[VX] + cx, rgn_orig_g.mdV[VY] + cy, gz));
                verts.push_back({
                    rgn_orig_a + LLVector3(cx, cy, gz + z_lift),
                    sn.isFinite() && sn.lengthSquared() > 0.01f ? sn : LLVector3(0.f, 0.f, 1.f),
                    LLVector2(u, v),
                    col
                });
            };

            for (S32 r = 0; r < rows; ++r)
            {
                const F32 f0 = (F32)r / (F32)rows;
                const F32 f1 = (F32)(r + 1) / (F32)rows;
                const F32 y0 = (f0 - 0.5f) * strip_h;
                const F32 y1 = (f1 - 0.5f) * strip_h;
                const F32 v0 = f0 * g->mVMax;
                const F32 v1 = f1 * g->mVMax;
                for (S32 c = 0; c < cols; ++c)
                {
                    if (verts.size() + 4 > MAX_VERTS) break;
                    const F32 e0 = (F32)c / (F32)cols;
                    const F32 e1 = (F32)(c + 1) / (F32)cols;
                    const F32 x0 = e0 * strip_len;
                    const F32 x1 = e1 * strip_len;
                    const F32 mx = ax + rx_u * ((x0 + x1) * 0.5f) + ux_u * ((y0 + y1) * 0.5f);
                    const F32 my = ay + ry_u * ((x0 + x1) * 0.5f) + uy_u * ((y0 + y1) * 0.5f);
                    if (erased_at(mx, my)) continue;
                    const F32 u0 = e0 * g->mUMax;
                    const F32 u1 = e1 * g->mUMax;
                    const U16 base = (U16)verts.size();
                    push_tvert(x0, y0, u0, v0);
                    push_tvert(x1, y0, u1, v0);
                    push_tvert(x1, y1, u1, v1);
                    push_tvert(x0, y1, u0, v1);
                    indices.push_back(base);
                    indices.push_back(base + 1);
                    indices.push_back(base + 2);
                    indices.push_back(base);
                    indices.push_back(base + 2);
                    indices.push_back(base + 3);
                }
            }
            if (verts.empty() || indices.empty()) continue;
            LLPointer<LLVertexBuffer> vb = new LLVertexBuffer(mask);
            const U32 vc = (U32)verts.size();
            const U32 ic = (U32)indices.size();
            if (!vb->allocateBuffer(vc, ic)) continue;
            LLStrider<LLVector4a> pos;
            LLStrider<LLVector3> nrm;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> col_s;
            LLStrider<U16> idx;
            if (!vb->getVertexStrider(pos, 0, vc) || !vb->getNormalStrider(nrm, 0, vc)
                || !vb->getTexCoord0Strider(uv, 0, vc) || !vb->getColorStrider(col_s, 0, vc)
                || !vb->getIndexStrider(idx, 0, ic))
            {
                vb->unmapBuffer();
                continue;
            }
            for (const FineVert& v : verts)
            {
                (*pos++).set(v.mP.mV[VX], v.mP.mV[VY], v.mP.mV[VZ], 0.f);
                *nrm++ = v.mN;
                *uv++ = v.mUV;
                *col_s++ = v.mC;
            }
            std::memcpy(idx.get(), indices.data(), (size_t)ic * sizeof(U16));
            vb->unmapBuffer();
            L.mTextBatches.push_back({ g->mTex, vb, vc, ic });
        }
    }
}

void WolfTerrainPaint::renderFineDeferred()
{
    if (!WolfGrid::showsWolfRegion() || mLayers.empty()) return;
    bool any = false;
    for (const auto& kv : mLayers)
    {
        if (!kv.second.mFineBatches.empty() || !kv.second.mTextBatches.empty()) { any = true; break; }
    }
    if (!any) return;

    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLGLDisable blend(GL_BLEND);
    LLGLDisable cull(GL_CULL_FACE);
    LLGLEnable polyOffset(GL_POLYGON_OFFSET_FILL);
    WolfVkState::polygonOffset(-0.15f, -2.0f);

    LLGLSLShader& shader = gDeferredNonIndexedDiffuseAlphaMaskProgram;
    shader.bind();
    shader.setMinimumAlpha(0.35f);
    WolfWeather::instance().bindSnowCover(&shader, gAgent.getRegion());
    const GLint diff_ch = shader.enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    gGLLastMatrix = nullptr;
    gGL.matrixMode(LLRender::MM_TEXTURE0);
    gGL.loadIdentity();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.loadMatrix(gGLModelView);

    for (auto& kv : mLayers)
    {
        Layer& L = kv.second;
        if (L.mFineBatches.empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(kv.first);
        if (!rgn || !rgn->isAlive()) continue;
        for (Layer::FineBatch& fb : L.mFineBatches)
        {
            if (fb.mVB.isNull() || fb.mIndices == 0) continue;
            LLViewerTexture* tex = (fb.mSlot >= 0 && fb.mSlot < SLOTS && L.mPalette[fb.mSlot].notNull() && L.mPalette[fb.mSlot]->hasGLTexture())
                ? (LLViewerTexture*)L.mPalette[fb.mSlot].get()
                : (LLViewerTexture*)LLViewerFetchedTexture::sDefaultDiffuseImagep.get();
            if (diff_ch >= 0)
            {
                gGL.getTexUnit(diff_ch)->bindFast(tex);
                gGL.getTexUnit(diff_ch)->setTextureAddressMode(LLTexUnit::TAM_WRAP);
            }
            fb.mVB->setBuffer();
            fb.mVB->drawRange(LLRender::TRIANGLES, 0, fb.mVerts - 1, fb.mIndices, 0);
        }
    }

    shader.setMinimumAlpha(0.42f);
    for (auto& kv : mLayers)
    {
        Layer& L = kv.second;
        if (L.mTextBatches.empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(kv.first);
        if (!rgn || !rgn->isAlive()) continue;
        for (Layer::TextBatch& tb : L.mTextBatches)
        {
            if (tb.mVB.isNull() || tb.mTex.isNull() || tb.mIndices == 0) continue;
            if (diff_ch >= 0)
            {
                gGL.getTexUnit(diff_ch)->bindFast(tb.mTex);
                gGL.getTexUnit(diff_ch)->setTextureAddressMode(LLTexUnit::TAM_CLAMP);
            }
            tb.mVB->setBuffer();
            tb.mVB->drawRange(LLRender::TRIANGLES, 0, tb.mVerts - 1, tb.mIndices, 0);
        }
    }

    WolfWeather::instance().unbindSnowCover(&shader);
    if (diff_ch >= 0)
    {
        gGL.getTexUnit(diff_ch)->unbindFast(LLTexUnit::TT_TEXTURE);
        shader.disableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    }
    shader.unbind();
    WolfVkState::polygonOffset(0.f, 0.f);
}

void WolfTerrainPaint::idle()
{
    if (!WolfGrid::showsWolfRegion())   // [WOLF VISITOR SEES 2026-10-18/] the region underfoot: visitors on a Wolf region too
    {
        // [WOLF GRID GATE 2026-10-17] leaving Wolf lets the baked layers go (their GL buffers too); the records and any
        // unsaved draft are kept for the way back, where the loop below rebuilds the layers.
        for (auto& kv : mLayers) releaseLayer(kv.second);
        mLayers.clear();
        mTextCache.clear();
        return;
    }
    LLViewerRegion* agent_rgn = gAgent.getRegion();
    if (!agent_rgn) return;
    const F64 now = LLFrameTimer::getElapsedSeconds();
    // <WolfViewer 2026-09-23> ...or when a neighbour connects or drops (wolfwavezones.cpp idle, same
    // rule). The neighbour set is sorted from the whole region list, so it is compared once a second.
    bool neighbours_changed = false;
    if (now >= mNextNeighbourCheck)
    {
        mNextNeighbourCheck = now + 1.0;
        // An empty set (no region yet) makes refresh() return before recording it.
        const std::vector<U64> handles = neighbourHandles();
        neighbours_changed = !handles.empty() && handles != mRequestedHandles;
    }
    if (agent_rgn->getHandle() != mFetchedForHandle || now >= mNextRefresh || neighbours_changed) refresh();
    const bool check_windows = now >= mNextWindowCheck;
    if (check_windows) mNextWindowCheck = now + WINDOW_CHECK_SECS;

    // Every region in the world with a record gets a layer. The paint MAP rebakes (a slice per
    // frame) only when a texture stroke or a tile changed (texSig); the water planes rebuild
    // when anything changed (key); regions that left the world lose theirs.
    std::set<U64> alive;
    for (LLViewerRegion* rgn : LLWorld::getInstance()->getRegionList())
    {
        if (!rgn || !rgn->isAlive()) continue;
        alive.insert(rgn->getHandle());
        const Slot* textures = nullptr;
        const std::vector<Stroke>* strokes = nullptr;
        std::string key;
        const bool has = layoutFor(rgn->getHandle(), textures, strokes, key);
        if (!has)
        {
            auto it = mLayers.find(rgn->getHandle());
            if (it != mLayers.end() && it->second.mKey != key) { releaseLayer(it->second); it->second.mKey = key; }
            continue;
        }
        Layer& L = layerFor(rgn);
        L.mKey = key;
        // <WolfViewer 2026-10-02> A stored record is replaced only whole, from the service, with a
        // new version (fetch / save: mByHandle[...] = parseRecord), so its key names its content
        // and the signature is reused until the key changes. The working copy changes under one
        // key while it is painted, so it is still signed every frame.
        const bool editing = key.rfind("edit:", 0) == 0;
        const std::string sig = (editing || L.mTexSig.empty() || L.mSigKey != key)
                              ? texSig(key, textures, *strokes) : L.mTexSig;
        L.mSigKey = key;
        // <WolfViewer 2026-09-18> Source: terrain_paint.js TerrainPaint.tick — keep a windowed
        // map under the camera; looked at twice a second, never while a brush drag is writing
        // into it. Same strokes, new window: clearing the signature forces the re-bake below.
        F32 cam_x, cam_y;
        if (check_windows && L.mWindowed && !L.mLive && cameraIn(rgn, cam_x, cam_y) && recentre(L, cam_x, cam_y))
        {
            L.mTexSig.clear();
        }
        if (L.mTexSig != sig)
        {
            L.mTexSig = sig;
            ensureBuffers(L, rgn);
            bool scale_changed = false;
            setPalette(L, textures, scale_changed);
            startBake(L, *strokes);
        }
        std::string fine_key = key;
        for (S32 i = 0; i < SLOTS; ++i)
        {
            fine_key += "|" + textures[i].mId.asString() + ":" + textures[i].mTint + llformat(":%.2f:%d", textures[i].mScale, textures[i].mWorld ? 1 : 0);
        }
        if (mLiveStroke && agent_rgn && agent_rgn->getHandle() == rgn->getHandle())
        {
            if (mLiveIsText && mLiveText.mPoints.size() >= 4)
            {
                fine_key += llformat("|lx:%d:%.3f,%.3f,%.3f,%.3f:%.3f:%s:%s",
                                     mLiveText.mTextFont, mLiveText.mPoints[0], mLiveText.mPoints[1],
                                     mLiveText.mPoints[2], mLiveText.mPoints[3], mLiveText.mWidth,
                                     mLiveText.mTint.c_str(), mLiveText.mText.c_str());
            }
            else if (!mLiveIsWater && !mLiveIsGrass && !mLiveIsTree && L.mLive
                     && (isFineRibbonStroke(L.mLiveStroke) || L.mLiveStroke.mSlot == -1))
            {
                fine_key += llformat("|lf:%d:%s:%d", L.mLiveStroke.mSlot, L.mLiveStroke.mTint.c_str(), (S32)L.mLiveStroke.mPoints.size());
                if (!L.mLiveStroke.mPoints.empty())
                {
                    fine_key += llformat(":%.3f,%.3f",
                                         L.mLiveStroke.mPoints[L.mLiveStroke.mPoints.size() - 2],
                                         L.mLiveStroke.mPoints[L.mLiveStroke.mPoints.size() - 1]);
                }
            }
        }
        if (L.mFineKey != fine_key)
        {
            bool dummy = false;
            setPalette(L, textures, dummy);
            rebuildFine(L, rgn, *strokes);
            L.mFineKey = fine_key;
        }
        std::string water_key = key;
        if (L.mLive && L.mLiveStroke.mSlot == -1)
        {
            std::string erase_mask = "|le:";
            for (const Stroke& s : *strokes)
            {
                if (s.mSlot == -2) erase_mask.push_back(waterIntersects(s, L.mLiveStroke) ? '1' : '0');
            }
            water_key += erase_mask;
        }
        if (L.mWaterKey != water_key)
        {
            rebuildWater(L, rgn, *strokes);
            L.mWaterKey = water_key;
        }
        updateLiveWater(L, rgn);
        if (L.mBaking) bakeSlice(L, 0.006);
        // Keep the palette wanted at full detail while it is on the ground.
        for (S32 i = 0; i < SLOTS; ++i)
        {
            if (L.mUsed[i] && L.mPalette[i].notNull()) L.mPalette[i]->addTextureStats(1024.f * 1024.f);
        }
    }
    for (auto it = mLayers.begin(); it != mLayers.end();)
    {
        if (alive.count(it->first) == 0) { releaseLayer(it->second); it = mLayers.erase(it); }
        else ++it;
    }
}

// ── rights (courtesy copy of the service's rule) ───────────────────────────────────────

bool WolfTerrainPaint::canEditAll() const
{
    // Source: llviewerregion.cpp canManageEstate — godlike || estate manager || region owner.
    return gAgent.canManageEstate();
}

// Source: php/terrain_paint.php paint_brush_on_own_land — every land tile the square of half-side w/2
// around the point touches must be the agent's own. [2026-10-12] was nine sample points (centre, axis
// points, corners): a brush is up to 64 m across, so those stepped over whole 4 m tiles inside it.
// [ticket 1021] Group land counts too when the agent's role in one of its groups has "Edit terrain"
// (GP_LAND_ALLOW_EDIT_LAND) - the simulator's own terraform rule (OpenSim PermissionsModule.cs:2062-2064
// CanTerraformLand) and Firestorm's (lltoolbrush.cpp:687 isParcelOwnedByAgent(parcel, GP_LAND_ALLOW_EDIT_LAND)),
// as php/grid_rights.php wt_owned_tiles now applies it. The overlay marks a tile PARCEL_GROUP for any group the
// agent is in (LandManagementModule.cs:1497) without saying which, so "any of my groups" is the courtesy test
// here and the service decides exactly.
static bool wolf_paint_group_power_any()
{
    for (const LLGroupData& g : gAgent.mGroups)
    {
        if ((g.mPowers & GP_LAND_ALLOW_EDIT_LAND) != 0) return true;   // llagent.cpp hasPowerInGroup's test
    }
    return false;
}

bool WolfTerrainPaint::canPaintAt(F32 x, F32 y, F32 w) const
{
    if (canEditAll()) return true;
    LLViewerRegion* rgn = gAgent.getRegion();
    LLViewerParcelOverlay* overlay = rgn ? rgn->getParcelOverlay() : nullptr;
    if (!overlay) return false;
    const bool group_ok = wolf_paint_group_power_any();
    const F32 h = clampWidth(w) * 0.5f;
    const F32 U = 4.f;   // php/grid_rights.php WT_LAND_UNIT_M (OpenSim Constants.LandUnit)
    const S32 tx0 = (S32)floorf((x - h) / U), tx1 = (S32)floorf((x + h) / U);
    const S32 ty0 = (S32)floorf((y - h) / U), ty1 = (S32)floorf((y + h) / U);
    for (S32 ty = ty0; ty <= ty1; ++ty)
    {
        for (S32 tx = tx0; tx <= tx1; ++tx)
        {
            const F32 cx = ((F32)tx + 0.5f) * U, cy = ((F32)ty + 0.5f) * U;   // the tile's centre
            if (cx < 0.f || cy < 0.f || cx >= rgn->getWidth() || cy >= rgn->getWidth()) return false;
            const LLVector3 tile(cx, cy, 0.f);
            if (!overlay->isOwnedSelf(tile) && !(group_ok && overlay->isOwnedGroup(tile))) return false;
        }
    }
    return true;
}

bool WolfTerrainPaint::canPaintSegment(F32 x0, F32 y0, F32 x1, F32 y1, F32 w) const
{
    if (canEditAll()) return true;
    const F32 len = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
    const S32 steps = llmax(1, (S32)ceilf(len / 2.f));   // half a land tile, as the service walks it
    for (S32 i = 1; i <= steps; ++i)
    {
        const F32 f = (F32)i / (F32)steps;
        if (!canPaintAt(x0 + (x1 - x0) * f, y0 + (y1 - y0) * f, w)) return false;
    }
    return true;
}

bool WolfTerrainPaint::canPaintText(F32 x0, F32 y0, F32 x1, F32 y1, F32 strip_h) const
{
    return canPaintAt(x0, y0, strip_h) && canPaintSegment(x0, y0, x1, y1, strip_h);
}

bool WolfTerrainPaint::beginTextStamp(const std::string& text, S32 font_idx, F32 letter_size_m, const std::string& colour_hex,
                                      F32 x0, F32 y0, F32 x1, F32 y1, F32 strip_h)
{
    Edit* ed = beginEdit();
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!ed || !rgn || !ed->mEnabled) return false;
    const std::string clean = sanitiseText(text);
    if (clean.empty()) return false;
    mLiveText = Stroke();
    mLiveText.mSlot = -5;
    mLiveText.mText = clean;
    mLiveText.mTextFont = clampTextFont(font_idx);
    mLiveText.mTextSize = clampTextSize(letter_size_m);
    const std::string c = normaliseTint(colour_hex);
    mLiveText.mTint = c.empty() ? std::string("#ffffff") : c;
    mLiveText.mWidth = clampWidth(strip_h);
    mLiveText.mOpacity = 1.f;
    mLiveText.mPoints = { round3(x0), round3(y0), round3(x1), round3(y1) };
    mLiveIsWater = false;
    mLiveIsGrass = false;
    mLiveIsTree = false;
    mLiveIsText = true;
    mLiveStroke = true;
    return true;
}

void WolfTerrainPaint::updateTextStamp(F32 x0, F32 y0, F32 x1, F32 y1, F32 strip_h)
{
    if (!mLiveStroke || !mLiveIsText) return;
    mLiveText.mWidth = clampWidth(strip_h);
    mLiveText.mPoints = { round3(x0), round3(y0), round3(x1), round3(y1) };
}

// ── editing ────────────────────────────────────────────────────────────────────────────

WolfTerrainPaint::Edit* WolfTerrainPaint::beginEdit()
{
    if (mEdit) return mEdit.get();
    const Record* r = current();
    if (!r) return nullptr;
    std::unique_ptr<Edit> ed(new Edit());
    ed->mHandle = r->mHandle;
    ed->mUuid = r->mUuid;
    ed->mName = r->mName;
    ed->mBaseVersion = r->mVersion;
    for (S32 i = 0; i < SLOTS; ++i) ed->mTextures[i] = r->mTextures[i];
    ed->mStrokes = r->mStrokes;
    for (const Stroke& s : r->mStrokes) ed->mBaseKeys.insert(strokeKey(s));
    ed->mEnabled = r->mEnabled;
    mEdit = std::move(ed);
    return mEdit.get();
}

void WolfTerrainPaint::endEdit()
{
    mLiveStroke = false;
    mEdit.reset();   // idle() sees the key change and rebakes from the stored record
}

void WolfTerrainPaint::editChanged()
{
    if (!mEdit) return;
    mEdit->mDirty = true;
    ++mEdit->mRev;
}

void WolfTerrainPaint::editPaletteChanged()
{
    if (!mEdit) return;
    mEdit->mDirty = true;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return;
    Layer& L = layerFor(rgn);
    bool scale_changed = false;
    setPalette(L, mEdit->mTextures, scale_changed);
    // The along-phase is baked with the tile: a tile change shows up in texSig (idle rebakes).
    ++mEdit->mRev;
}

bool WolfTerrainPaint::activeStrokesFor(U64 handle, std::vector<Stroke>& out_strokes, std::string& out_sig, bool& out_enabled) const
{
    out_strokes.clear();
    out_sig.clear();
    out_enabled = false;
    if (!WolfGrid::showsWolfRegion()) return false;
    if (mEdit && mEdit->mHandle == handle)
    {
        out_enabled = mEdit->mEnabled;
        out_strokes = mEdit->mStrokes;
        std::string live_sig;
        LLViewerRegion* agent_rgn = gAgent.getRegion();
        if (mLiveStroke && agent_rgn && agent_rgn->getHandle() == handle)
        {
            if (mLiveIsGrass)
            {
                out_strokes.push_back(mLiveGrass);
                live_sig = llformat("|lg:%d:%.2f:%.2f:%d:%.2f", (S32)mLiveGrass.mPoints.size(),
                                    mLiveGrass.mWidth, mLiveGrass.mOpacity, mLiveGrass.mGrassPreset, mLiveGrass.mGrassHeight);
                if (!mLiveGrass.mPoints.empty())
                {
                    live_sig += llformat(":%.2f,%.2f", mLiveGrass.mPoints[mLiveGrass.mPoints.size() - 2],
                                         mLiveGrass.mPoints[mLiveGrass.mPoints.size() - 1]);
                }
            }
            else if (mLiveIsTree)
            {
                out_strokes.push_back(mLiveTree);
                live_sig = llformat("|lt:%d:%.2f:%.2f:%d:%.2f", (S32)mLiveTree.mPoints.size(),
                                    mLiveTree.mWidth, mLiveTree.mOpacity, mLiveTree.mTreePreset, mLiveTree.mTreeHeight);
                if (!mLiveTree.mPoints.empty())
                {
                    live_sig += llformat(":%.2f,%.2f", mLiveTree.mPoints[mLiveTree.mPoints.size() - 2],
                                         mLiveTree.mPoints[mLiveTree.mPoints.size() - 1]);
                }
            }
            else if (!mLiveIsWater)
            {
                auto it = mLayers.find(handle);
                if (it != mLayers.end() && it->second.mLive)
                {
                    out_strokes.push_back(it->second.mLiveStroke);
                    live_sig = llformat("|ll:%d:%d", it->second.mLiveStroke.mSlot, (S32)it->second.mLiveStroke.mPoints.size());
                    if (!it->second.mLiveStroke.mPoints.empty())
                    {
                        live_sig += llformat(":%.2f,%.2f",
                                             it->second.mLiveStroke.mPoints[it->second.mLiveStroke.mPoints.size() - 2],
                                             it->second.mLiveStroke.mPoints[it->second.mLiveStroke.mPoints.size() - 1]);
                    }
                }
            }
        }
        out_sig = llformat("edit:%u:%d:%d", mEdit->mRev, out_enabled ? 1 : 0, (S32)out_strokes.size()) + live_sig;
        return true;
    }
    auto it = mByHandle.find(handle);
    if (it == mByHandle.end() || !wolf_record_is_live_region(it->second.mUuid, handle)) return false;
    const Record& r = it->second;
    out_enabled = r.mStored && r.mEnabled;
    out_strokes = r.mStrokes;
    out_sig = llformat("v:%d:%d:%d", r.mVersion, out_enabled ? 1 : 0, (S32)out_strokes.size());
    return true;
}

bool WolfTerrainPaint::beginStroke(S32 slot, F32 w, F32 o, F32 x, F32 y, F32 level, F32 depth, bool square,
                                   S32 grass_preset, F32 grass_height, const std::string& grass_tint,
                                   S32 tree_preset, F32 tree_height,
                                   const std::string& stroke_tint, const std::string& tree_tint,
                                   const LLUUID& custom_tex, const LLUUID& custom_bark_tex)
{
    Edit* ed = beginEdit();
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!ed || !rgn || !ed->mEnabled) return false;
    if (slot >= 0 && ed->mTextures[slot].mId.isNull()) return false;
    if (slot == -2)
    {
        // Water: collect the points with the ground height + level; live preview updates as you drag.
        mLiveWater = Stroke();
        mLiveWater.mSlot = -2;
        mLiveWater.mWidth = clampWidth(w);
        mLiveWater.mOpacity = 1.f;
        mLiveWater.mLevel = llclamp(level, 0.f, 10.f);
        mLiveWater.mDepth = llclamp(depth, 0.05f, 20.f);
        const F32 wx0 = round2(x), wy0 = round2(y);
        const F32 wz0 = round2(safe_ground_z(rgn->getLand(), rgn->getWaterHeight(), x, y, rgn->getWidth()) + mLiveWater.mLevel);
        mLiveWater.mPoints = { wx0, wy0 };
        mLiveWater.mZ = { wz0 };
        mBandAnchors = { wx0, wy0 };
        mBandAnchorZ = { wz0 };
        mBandRaw.clear();
        mBandRawZ.clear();
        mBandHasCursor = false;
        mBandCursorZ = wz0;
        mBandTol = llclamp(clampWidth(w) * 0.04f, 0.18f, 0.55f);
        mLiveIsWater = true;
        mLiveIsGrass = false;
        mLiveIsTree = false;
        mLiveIsText = false;
        mLiveStroke = true;
        return true;
    }
    if (slot == -3)
    {
        // Mesh grass & flowers: rubber-band polyline with preset, height, density, optional colour tint, optional custom texture.
        mLiveGrass = Stroke();
        mLiveGrass.mSlot = -3;
        mLiveGrass.mWidth = clampWidth(w);
        mLiveGrass.mOpacity = clampOpacity(o);
        mLiveGrass.mSquare = square;
        mLiveGrass.mGrassPreset = clampGrassPreset(grass_preset);
        mLiveGrass.mGrassHeight = clampGrassHeight(grass_height);
        mLiveGrass.mGrassTint = normaliseTint(grass_tint);
        mLiveGrass.mCustomTex = custom_tex;
        mLiveGrass.mPoints = { round2(x), round2(y) };
        mBandAnchors = { round2(x), round2(y) };
        mBandRaw.clear();
        mBandHasCursor = false;
        mBandTol = llmax(0.15f, clampWidth(w) * 0.12f);
        mLiveIsWater = false;
        mLiveIsGrass = true;
        mLiveIsTree = false;
        mLiveIsText = false;
        mLiveStroke = true;
        return true;
    }
    if (slot == -4)
    {
        // Painted 3D trees: click to plant one hero tree or drag to scatter woodland.
        mLiveTree = Stroke();
        mLiveTree.mSlot = -4;
        mLiveTree.mWidth = clampWidth(w);
        mLiveTree.mOpacity = clampOpacity(o);
        mLiveTree.mSquare = square;
        mLiveTree.mTreePreset = clampTreePreset(tree_preset);
        mLiveTree.mTreeHeight = clampTreeHeight(tree_height);
        mLiveTree.mTreeTint = normaliseTint(tree_tint);
        mLiveTree.mCustomTex = custom_tex;
        mLiveTree.mCustomBarkTex = custom_bark_tex;
        mLiveTree.mPoints = { round2(x), round2(y) };
        mBandAnchors = { round2(x), round2(y) };
        mBandRaw.clear();
        mBandHasCursor = false;
        mBandTol = llmax(0.2f, clampWidth(w) * 0.12f);
        mLiveIsWater = false;
        mLiveIsGrass = false;
        mLiveIsTree = true;
        mLiveIsText = false;
        mLiveStroke = true;
        return true;
    }
    mLiveIsWater = false;
    mLiveIsGrass = false;
    mLiveIsTree = false;
    mLiveIsText = false;
    const F32 cw = clampWidth(w);
    const std::string norm_tint = (slot >= 0) ? normaliseTint(stroke_tint) : std::string();
    const bool is_fine = (slot >= 0) && (cw < FINE_RIBBON_MAX_W || !norm_tint.empty());
    const F32 x0 = is_fine ? round3(x) : round2(x);
    const F32 y0 = is_fine ? round3(y) : round2(y);
    mBandAnchors = { x0, y0 };
    mBandRaw.clear();
    mBandHasCursor = false;
    mBandTol = is_fine ? llclamp(cw * 0.08f, 0.004f, 0.04f) : llmax(0.20f, cw * 0.12f);
    Layer& L = layerFor(rgn);
    ensureBuffers(L, rgn);
    if (L.mBaking) return false;
    bool scale_changed = false;
    setPalette(L, ed->mTextures, scale_changed);
    if (!is_fine) L.mHasPaint = true;
    if (slot >= 0) L.mUsed[slot] = true;
    L.mLive = true;
    L.mLiveStroke = Stroke();
    L.mLiveStroke.mSlot = slot;
    L.mLiveStroke.mWidth = cw;
    L.mLiveStroke.mOpacity = clampOpacity(o);
    L.mLiveStroke.mSquare = square;   // [ticket 355] (water returned above: never square)
    L.mLiveStroke.mTint = norm_tint;
    L.mLiveStroke.mPoints = { x0, y0 };
    L.mLiveBoxSet = false;
    if (!is_fine)
    {
        ensureScratch(L);
        clearScratch(L);
        L.mLiveBase = L.mMap;
        updateLiveStroke(L);
    }
    mLiveStroke = true;
    return true;
}

/** Re-rasterise the live stroke over the committed picture; pixels it no longer reaches go back. */
void WolfTerrainPaint::updateLiveStroke(Layer& L)
{
    if (!L.mLive || isFineRibbonStroke(L.mLiveStroke)) return;
    ensureScratch(L);
    clearScratch(L);
    Box box; bool set = false;
    const bool has = rasterPolyline(L, L.mLiveStroke.mPoints, clampWidth(L.mLiveStroke.mWidth), L.mLiveStroke.mSquare, box);
    Box redo; bool redo_set = false;
    if (has) unionBox(redo, redo_set, box);
    if (L.mLiveBoxSet) unionBox(redo, redo_set, L.mLiveBox);
    if (redo_set) composite(L, redo, L.mLiveStroke, L.mLiveBase, L.mMap);
    L.mLiveBox = box; L.mLiveBoxSet = has; (void)set;
    L.mDirtyGL = true;
}

bool WolfTerrainPaint::agentLayerBaking() const
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return false;
    auto it = mLayers.find(rgn->getHandle());
    return it != mLayers.end() && it->second.mBaking;
}

// [FIX 2026-09-11] The working copy lives only in memory: a quit with strokes not yet saved
// loses them silently (Paul: painted a road over the grass, logged back in, "only the grass and
// a tiny piece of road" — the record on the service had never received the road).
// LLAppViewer::userQuit asks before the ordinary quit confirmation. Same guard as
// terrain_paint.js beforeunload in WolfStorm. mDirty: endStroke/editChanged; a drag in
// progress counts too.
bool WolfTerrainPaint::hasUnsavedPaint(std::string& region_name) const
{
    if (!mEdit || !(mEdit->mDirty || mLiveStroke)) return false;
    region_name = mEdit->mName;
    return true;
}

/**
 * The hand moved to (x, y). The stroke stays a straight line from its last corner to the
 * cursor; a corner is fixed at the previous cursor position when the hand's path since the
 * last corner has left that line by more than the tolerance — straight, even segments, not
 * the jitter of the mouse. Source: terrain_paint.js extendStroke — keep in step.
 */
void WolfTerrainPaint::extendStroke(F32 x, F32 y)
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || !mLiveStroke) return;
    bool is_fine = false;
    if (!mLiveIsWater && !mLiveIsGrass && !mLiveIsTree)
    {
        auto fit = mLayers.find(rgn->getHandle());
        if (fit != mLayers.end() && fit->second.mLive && isFineRibbonStroke(fit->second.mLiveStroke))
            is_fine = true;
    }
    const F32 cx = is_fine ? round3(x) : round2(x);
    const F32 cy = is_fine ? round3(y) : round2(y);
    const F32 cz = mLiveIsWater
        ? round2(safe_ground_z(rgn->getLand(), rgn->getWaterHeight(), x, y, rgn->getWidth()) + mLiveWater.mLevel)
        : 0.f;
    std::vector<F32>& a = mBandAnchors;
    if (a.size() < 2) return;
    const F32 ax = a[a.size() - 2], ay = a[a.size() - 1];
    const F32 az = (!mBandAnchorZ.empty()) ? mBandAnchorZ.back() : cz;
    F32 max_d = 0.f;
    if (mLiveIsWater && mBandRawZ.size() == mBandRaw.size() / 2)
    {
        const F32 vx = cx - ax, vy = cy - ay, vz = cz - az;
        const F32 l2 = vx * vx + vy * vy + vz * vz;
        for (size_t i = 0; i < mBandRawZ.size(); ++i)
        {
            const F32 rx = mBandRaw[i * 2], ry = mBandRaw[i * 2 + 1], rz = mBandRawZ[i];
            const F32 t = l2 > 1e-9f ? llclamp(((rx - ax) * vx + (ry - ay) * vy + (rz - az) * vz) / l2, 0.f, 1.f) : 0.f;
            const F32 dx = rx - (ax + t * vx), dy = ry - (ay + t * vy), dz = rz - (az + t * vz);
            max_d = llmax(max_d, sqrtf(dx * dx + dy * dy + dz * dz));
        }
    }
    else
    {
        for (size_t k = 0; k + 1 < mBandRaw.size(); k += 2)
        {
            max_d = llmax(max_d, sqrtf(point_seg_d2(mBandRaw[k], mBandRaw[k + 1], ax, ay, cx, cy)));
        }
    }
    if (max_d > mBandTol && mBandHasCursor)
    {
        a.push_back(mBandCursor[0]);
        a.push_back(mBandCursor[1]);
        if (mLiveIsWater) mBandAnchorZ.push_back(mBandCursorZ);
        mBandRaw.clear();
        mBandRawZ.clear();
    }
    mBandRaw.push_back(cx); mBandRaw.push_back(cy);
    if (mLiveIsWater) mBandRawZ.push_back(cz);
    mBandCursor[0] = cx; mBandCursor[1] = cy; mBandCursorZ = cz; mBandHasCursor = true;
    std::vector<F32> pts(a);
    pts.push_back(cx); pts.push_back(cy);
    if (mLiveIsWater)
    {
        mLiveWater.mPoints = pts;
        mLiveWater.mZ = mBandAnchorZ;
        mLiveWater.mZ.push_back(cz);
        return;
    }
    if (mLiveIsGrass)
    {
        mLiveGrass.mPoints = pts;
        return;
    }
    if (mLiveIsTree)
    {
        mLiveTree.mPoints = pts;
        return;
    }
    auto it = mLayers.find(rgn->getHandle());
    if (it == mLayers.end() || !it->second.mLive) return;
    Layer& L = it->second;
    L.mLiveStroke.mPoints = pts;
    updateLiveStroke(L);
}

const WolfTerrainPaint::Stroke* WolfTerrainPaint::endStroke()
{
    const bool was_live = mLiveStroke;
    mLiveStroke = false;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || !mEdit) return nullptr;
    if (mLiveIsText)
    {
        mLiveIsText = false;
        if (!was_live) return nullptr;
        mEdit->mStrokes.push_back(mLiveText);
        editChanged();
        return &mEdit->mStrokes.back();
    }
    if (mLiveIsWater)
    {
        mLiveIsWater = false;
        if (!was_live) return nullptr;
        simplifyWater(mLiveWater, WATER_SIMPLIFY_M);
        mEdit->mStrokes.push_back(mLiveWater);
        editChanged();   // idle rebuilds the water planes; the paint map's texSig is unchanged
        return &mEdit->mStrokes.back();
    }
    if (mLiveIsGrass)
    {
        mLiveIsGrass = false;
        if (!was_live) return nullptr;
        mEdit->mStrokes.push_back(mLiveGrass);
        editChanged();
        return &mEdit->mStrokes.back();
    }
    if (mLiveIsTree)
    {
        mLiveIsTree = false;
        if (!was_live) return nullptr;
        mEdit->mStrokes.push_back(mLiveTree);
        editChanged();
        return &mEdit->mStrokes.back();
    }
    auto it = mLayers.find(rgn->getHandle());
    if (it == mLayers.end() || !it->second.mLive) return nullptr;
    Layer& L = it->second;
    if (isFineRibbonStroke(L.mLiveStroke))
    {
        L.mLive = false;
        L.mLiveBase.clear();
        L.mLiveBase.shrink_to_fit();
        mEdit->mStrokes.push_back(L.mLiveStroke);
        editChanged();
        return &mEdit->mStrokes.back();
    }
    // Final, clean rasterisation of the stroke as it stands over the committed picture.
    updateLiveStroke(L);
    L.mLive = false;
    L.mLiveBase.clear();
    L.mLiveBase.shrink_to_fit();
    if (L.mLiveStroke.mSlot == -1 && !canEditAll())
    {
        // An erase removes every water stroke it crosses (rebuildWater): a parcel owner may
        // only do that to water wholly on their own land — the service refuses otherwise.
        std::vector<const Stroke*> water;
        for (const Stroke& s : mEdit->mStrokes)
        {
            if (s.mSlot == -2) { water.push_back(&s); continue; }
            if (s.mSlot == -1)
                for (S32 i = (S32)water.size() - 1; i >= 0; --i) if (waterIntersects(*water[i], s)) water.erase(water.begin() + i);
        }
        for (const Stroke* ws : water)
        {
            if (!waterIntersects(*ws, L.mLiveStroke)) continue;
            bool own = canPaintAt(ws->mPoints[0], ws->mPoints[1], ws->mWidth);
            for (size_t k = 2; own && k + 1 < ws->mPoints.size(); k += 2)
                own = canPaintSegment(ws->mPoints[k - 2], ws->mPoints[k - 1], ws->mPoints[k], ws->mPoints[k + 1], ws->mWidth);
            if (!own)
            {
                mLastRefusal = "That erase would remove water on land you do not own — nothing erased.";
                editChanged();   // rebake from the strokes as they are: the drag's pixels go
                return nullptr;
            }
        }
    }
    mEdit->mStrokes.push_back(L.mLiveStroke);
    mEdit->mDirty = true;
    // The layer already holds this stroke: advance the revision and stamp the layer with it
    // so idle() does not rebake the lot.
    ++mEdit->mRev;
    L.mKey = llformat("edit:%u:%d", mEdit->mRev, mEdit->mEnabled ? 1 : 0);
    L.mTexSig = texSig(L.mKey, mEdit->mTextures, mEdit->mStrokes);
    L.mDirtyGL = true;
    // idle() still rebuilds the water planes for the new key (an erase may have crossed one).
    return &mEdit->mStrokes.back();
}

// ── save ───────────────────────────────────────────────────────────────────────────────

void WolfTerrainPaint::save()
{
    // [WOLF GRID GATE 2026-10-17] the save posts this login's session to Wolf's paint service: only from a region that has
    // said it is Wolf (the panel is open off Wolf to say why it is empty)
    if (!WolfGrid::isOnWolfTerritoriesConfirmed()) { notify("Sorry, this function is only available on Wolf Territories Grid."); return; }
    if (!mEdit) { notify("Nothing to save."); return; }
    const Record* r = current();
    if (!r || r->mHandle != mEdit->mHandle) { notify("You have left the region this paint belongs to."); return; }
    if (mSaving) return;
    // [ticket 364] this region's caps from the service (r is the record of the region being edited, checked above)
    if ((S32)mEdit->mStrokes.size() > r->mMaxStrokes) { notify(llformat("Too many strokes (%d max in this region) — undo or clear some.", r->mMaxStrokes)); return; }
    size_t points = 0;
    for (const Stroke& s : mEdit->mStrokes) points += s.mPoints.size() / 2;
    if ((S32)points > r->mMaxPoints) { notify(llformat("Too much paint (%d points max in this region) — undo or clear some.", r->mMaxPoints)); return; }
    const LLSD layout = editLayoutLLSD();
    mSaving = true;
    const std::string uuid = mEdit->mUuid;
    const bool enabled = mEdit->mEnabled;
    const S32 version = mEdit->mBaseVersion;
    LLCoros::instance().launch("WolfTerrainPaint save", [uuid, layout, enabled, version]()
    {
        WolfTerrainPaint::instance().saveCoro(uuid, layout, enabled, version, false);
    });
}

LLSD WolfTerrainPaint::editLayoutLLSD() const
{
    LLSD layout;
    LLSD tex = LLSD::emptyArray();
    LLSD strokes = LLSD::emptyArray();
    LLSD grass = LLSD::emptyArray();
    LLSD trees = LLSD::emptyArray();
    LLSD text = LLSD::emptyArray();
    if (mEdit)
    {
        for (S32 i = 0; i < SLOTS; ++i)
        {
            if (mEdit->mTextures[i].mId.isNull()) tex.append(LLSD());
            else
            {
                LLSD slot = LLSD().with("id", mEdit->mTextures[i].mId.asString())
                                  .with("scale", (F64)mEdit->mTextures[i].mScale)
                                  .with("mode", mEdit->mTextures[i].mWorld ? "world" : "road");
                const std::string st = normaliseTint(mEdit->mTextures[i].mTint);
                if (!st.empty() && st != "#ffffff") slot["c"] = st;
                tex.append(slot);
            }
        }
        S32 base_stroke_count = 0;
        for (const Stroke& s : mEdit->mStrokes)
        {
            if (s.mSlot == -3)
            {
                LLSD g;
                g["w"] = (F64)round2(s.mWidth);
                g["o"] = (F64)round2(s.mOpacity);
                LLSD p = LLSD::emptyArray();
                for (F32 v : s.mPoints) p.append((F64)round2(v));
                g["p"] = p;
                if (s.mSquare) g["b"] = "square";
                g["g"] = clampGrassPreset(s.mGrassPreset);
                g["h"] = (F64)round2(s.mGrassHeight);
                if (!s.mGrassTint.empty()) g["c"] = s.mGrassTint;
                if (s.mCustomTex.notNull()) g["tex"] = s.mCustomTex.asString();
                g["at"] = base_stroke_count;
                grass.append(g);
            }
            else if (s.mSlot == -4)
            {
                LLSD t;
                t["w"] = (F64)round2(s.mWidth);
                t["o"] = (F64)round2(s.mOpacity);
                LLSD p = LLSD::emptyArray();
                for (F32 v : s.mPoints) p.append((F64)round2(v));
                t["p"] = p;
                if (s.mSquare) t["b"] = "square";
                t["k"] = clampTreePreset(s.mTreePreset);
                t["h"] = (F64)round2(s.mTreeHeight);
                if (!s.mTreeTint.empty()) t["c"] = s.mTreeTint;
                if (s.mCustomTex.notNull()) t["tex"] = s.mCustomTex.asString();
                if (s.mCustomBarkTex.notNull()) t["btex"] = s.mCustomBarkTex.asString();
                t["at"] = base_stroke_count;
                trees.append(t);
            }
            else if (s.mSlot == -5)
            {
                const std::string clean = sanitiseText(s.mText);
                if (!clean.empty() && s.mPoints.size() >= 4)
                {
                    LLSD x;
                    x["txt"] = clean;
                    LLSD p = LLSD::emptyArray();
                    for (S32 i = 0; i < 4; ++i) p.append((F64)round3(s.mPoints[i]));
                    x["p"] = p;
                    x["w"] = (F64)round3(clampWidth(s.mWidth));
                    x["h"] = (F64)round2(clampTextSize(s.mTextSize));
                    x["f"] = clampTextFont(s.mTextFont);
                    const std::string tc = normaliseTint(s.mTint);
                    x["c"] = tc.empty() ? std::string("#ffffff") : tc;
                    x["o"] = (F64)round2(clampOpacity(s.mOpacity));
                    x["at"] = base_stroke_count;
                    text.append(x);
                }
            }
            else
            {
                strokes.append(strokeToLLSD(s));
                ++base_stroke_count;
            }
        }
    }
    layout["textures"] = tex;
    layout["strokes"] = strokes;
    layout["grass"] = grass;
    layout["trees"] = trees;
    layout["text"] = text;
    // [ticket 355] this viewer writes every stroke's shape: the service takes a stroke without "b" as round. Without this flag
    // (an older viewer) it keeps the shape of a stored square stroke posted back unchanged, which that viewer cannot write.
    layout["shapes"] = 1;
    return layout;
}

// Source: wolfwavezones.cpp saveCoro — agent + session ids the service verifies against the
// grid's presence service; no secret is carried by this (public) viewer.
void WolfTerrainPaint::saveCoro(std::string region_uuid, LLSD layout, bool enabled, S32 version, bool retried)
{
    LLSD body;
    body["region"] = region_uuid;
    body["layout"] = layout;
    body["enabled"] = enabled;
    body["version"] = version;
    const std::string text = boost::json::serialize(LlsdToJson(body));

    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
        std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfTerrainPaint", LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
    // <WolfViewer 2026-09-27> verify the host name too: this request carries the session id.
    LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
    options->setTimeout(30);
    LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
    headers->append(HTTP_OUT_HEADER_CONTENT_TYPE, "application/json");
    headers->append("X-Wolf-Agent", gAgentID.asString());
    headers->append("X-Wolf-Session", gAgentSessionID.asString());
    LLCore::BufferArray::ptr_t raw(new LLCore::BufferArray());
    raw->append(text.data(), text.size());

    LLSD result = adapter->postRawAndSuspend(request, API_URL, raw, options, headers);
    LLSD httpResults = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(httpResults);
    LLSD reply;
    if (result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
    {
        reply = json_to_llsd(result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary());
    }
    // 409: someone saved first. Take their record, put THIS session's added strokes on top of
    // it (mergeOnto, the terrain_paint.js rule) and try once more.
    if (!retried && status.isHttpStatus() && status.getType() == 409 && mEdit)
    {
        LL_INFOS("WolfTerrainPaint") << "save: version conflict, refetching, merging and retrying once" << LL_ENDL;
        mFetching = true;
        // fetchCoro drops a non-dirty edit; ours is dirty (it has changes) so it survives.
        fetchCoro(neighbourHandles());
        const Record* r = current();
        if (r && r->mUuid == region_uuid && mEdit)
        {
            mergeOnto(*r);
            // ONE retry, with retried = true: going through save() would start again at
            // retried = false and two editors saving at once could loop for ever.
            saveCoro(region_uuid, editLayoutLLSD(), mEdit->mEnabled, mEdit->mBaseVersion, true);
            return;
        }
    }
    mSaving = false;
    if (!status || !reply.isMap() || !reply["success"].asBoolean())
    {
        std::string msg = reply.isMap() && reply.has("error") ? reply["error"].asString()
                                                              : (status ? std::string("unexpected reply") : status.toString());
        if (reply.isMap() && reply.has("refusedCount"))
        {
            msg += " (" + std::to_string(reply["refusedCount"].asInteger()) + " refused)";
        }
        mLastError = msg;
        notify("Could not save the ground paint: " + msg);
        return;
    }
    mLastError.clear();
    const LLSD& r = reply["region"];
    Record rec = parseRecord(r);
    if (rec.mHandle) mByHandle[rec.mHandle] = rec;
    mLiveStroke = false;
    mEdit.reset();   // idle() rebakes from the stored record
    notify("Ground paint saved for " + rec.mName + " — everyone in the region now sees it.");
}

// Source: terrain_paint.js _mergeOnto — theirs + our additions − our removals; their palette
// where they set a slot, ours where they left it empty.
void WolfTerrainPaint::mergeOnto(const Record& theirs)
{
    if (!mEdit) return;
    Edit& ed = *mEdit;
    std::set<std::string> our_keys;
    for (const Stroke& s : ed.mStrokes) our_keys.insert(strokeKey(s));
    std::set<std::string> removed_by_us;
    for (const std::string& k : ed.mBaseKeys) if (!our_keys.count(k)) removed_by_us.insert(k);
    std::vector<Stroke> added;
    for (const Stroke& s : ed.mStrokes) if (!ed.mBaseKeys.count(strokeKey(s))) added.push_back(s);
    std::vector<Stroke> merged;
    for (const Stroke& s : theirs.mStrokes) if (!removed_by_us.count(strokeKey(s))) merged.push_back(s);
    for (S32 i = 0; i < SLOTS; ++i)
    {
        if (theirs.mTextures[i].mId.notNull()) ed.mTextures[i] = theirs.mTextures[i];
    }
    const size_t before = merged.size() + added.size();
    for (const Stroke& s : added) merged.push_back(s);
    merged.erase(std::remove_if(merged.begin(), merged.end(), [&](const Stroke& s) { return s.mSlot >= 0 && ed.mTextures[s.mSlot].mId.isNull(); }), merged.end());
    ed.mDropped = (S32)(before - merged.size());
    ed.mStrokes = merged;
    ed.mBaseVersion = theirs.mVersion;
    ed.mBaseKeys.clear();
    for (const Stroke& s : theirs.mStrokes) ed.mBaseKeys.insert(strokeKey(s));
    editChanged();
}

// ═══════════════════════════════════════════════════════════════════════════════════════
// WolfToolTerrainPaint — the brush over the 3-D view
// ═══════════════════════════════════════════════════════════════════════════════════════

WolfToolTerrainPaint::WolfToolTerrainPaint() : LLTool(std::string("TerrainPaint")) {}

F32 WolfToolTerrainPaint::brushWidth() const
{
    static LLCachedControl<F32> width(gSavedSettings, "WolfTerrainPaintBrushWidth", 4.f);
    return WolfTerrainPaint::clampWidth((F32)width);
}

F32 WolfToolTerrainPaint::brushOpacity() const
{
    // The panel's slider is TRANSPARENCY (Paul: "add transparency level"); the stroke stores opacity.
    static LLCachedControl<F32> transparency(gSavedSettings, "WolfTerrainPaintBrushTransparency", 0.f);
    return WolfTerrainPaint::clampOpacity(1.f - llclamp((F32)transparency, 0.f, 90.f) / 100.f);
}

bool WolfToolTerrainPaint::brushSquare() const
{
    static LLCachedControl<std::string> shape(gSavedSettings, "WolfTerrainPaintBrushShape", "round");
    return std::string(shape) == "square";
}

// The ground under the pointer, in the AGENT region's metres (a stroke belongs to one region).
bool WolfToolTerrainPaint::hit(S32 x, S32 y, F32& rx, F32& ry, F32& rz) const
{
    LLVector3d spot;
    if (!gViewerWindow->mousePointOnLandGlobal(x, y, &spot)) return false;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return false;
    const LLVector3 pos = rgn->getPosRegionFromGlobal(spot);
    if (pos.mV[VX] < 0.f || pos.mV[VY] < 0.f || pos.mV[VX] >= rgn->getWidth() || pos.mV[VY] >= rgn->getWidth()) return false;
    rx = pos.mV[VX]; ry = pos.mV[VY]; rz = pos.mV[VZ];
    return true;
}

bool WolfToolTerrainPaint::computeTextPlacement(F32 hit_x, F32 hit_y, F32 anchor_x, F32 anchor_y, bool dragging,
                                                F32& out_x0, F32& out_y0, F32& out_x1, F32& out_y1, F32& out_strip_h,
                                                std::string& out_err) const
{
    out_err.clear();
    const std::string raw = gSavedSettings.getString("WolfTerrainPaintTextString");
    const std::string text = WolfTerrainPaint::sanitiseText(raw);
    if (text.empty())
    {
        out_err = "Type a line of text in the Text box first.";
        return false;
    }
    const S32 font_idx = WolfTerrainPaint::clampTextFont(gSavedSettings.getS32("WolfTerrainPaintTextFont"));
    const F32 letter_h = WolfTerrainPaint::clampTextSize(gSavedSettings.getF32("WolfTerrainPaintTextSize"));
    F32 strip_len = 0.f;
    if (!WolfTerrainPaint::instance().measureTextStrip(font_idx, text, letter_h, strip_len, out_strip_h))
    {
        out_err = "Could not render that text with the selected font.";
        return false;
    }

    F32 rx = 1.f, ry = 0.f;
    const std::string facing = gSavedSettings.getString("WolfTerrainPaintTextFacing");
    if (facing == "east")       { rx = 1.f;  ry = 0.f; }
    else if (facing == "north") { rx = 0.f;  ry = 1.f; }
    else if (facing == "west")  { rx = -1.f; ry = 0.f; }
    else if (facing == "south") { rx = 0.f;  ry = -1.f; }
    else if (facing == "custom")
    {
        const F32 rad = gSavedSettings.getF32("WolfTerrainPaintTextAngle") * DEG_TO_RAD;
        rx = cosf(rad);
        ry = sinf(rad);
    }
    else
    {
        // "camera": right vector on horizontal plane so text reads upright from current viewpoint.
        const LLVector3 fwd = LLViewerCamera::getInstance()->getAtAxis();
        const F32 fx = fwd.mV[VX], fy = fwd.mV[VY];
        const F32 fl = sqrtf(fx * fx + fy * fy);
        if (fl > 1e-4f) { rx = fy / fl; ry = -fx / fl; }
    }

    const F32 aim_thresh = llmax(0.35f, letter_h * 0.35f);
    if (dragging)
    {
        const F32 dx = hit_x - anchor_x, dy = hit_y - anchor_y;
        const F32 dl = sqrtf(dx * dx + dy * dy);
        if (dl >= aim_thresh)
        {
            const F32 drx = dx / dl, dry = dy / dl;
            out_x0 = anchor_x;
            out_y0 = anchor_y;
            out_x1 = anchor_x + drx * strip_len;
            out_y1 = anchor_y + dry * strip_len;
            return true;
        }
        out_x0 = anchor_x - rx * (strip_len * 0.5f);
        out_y0 = anchor_y - ry * (strip_len * 0.5f);
        out_x1 = anchor_x + rx * (strip_len * 0.5f);
        out_y1 = anchor_y + ry * (strip_len * 0.5f);
        return true;
    }

    out_x0 = hit_x - rx * (strip_len * 0.5f);
    out_y0 = hit_y - ry * (strip_len * 0.5f);
    out_x1 = hit_x + rx * (strip_len * 0.5f);
    out_y1 = hit_y + ry * (strip_len * 0.5f);
    return true;
}

bool WolfToolTerrainPaint::handleMouseDown(S32 x, S32 y, MASK mask)
{
    gFocusMgr.setKeyboardFocus(nullptr);
    F32 rx, ry, rz;
    if (!hit(x, y, rx, ry, rz)) return false;
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    const S32 slot = mErase ? -1 : mSlot;
    if (slot == -5)
    {
        F32 x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f, strip_h = 0.f;
        std::string err;
        if (!computeTextPlacement(rx, ry, rx, ry, false, x0, y0, x1, y1, strip_h, err))
        {
            mMessage = err;
            return true;
        }
        if (!tp.canPaintText(x0, y0, x1, y1, strip_h))
        {
            mMessage = "The whole text must fit on land you own (or group land with Edit Terrain).";
            return true;
        }
        const std::string text = gSavedSettings.getString("WolfTerrainPaintTextString");
        const S32 font_idx = WolfTerrainPaint::clampTextFont(gSavedSettings.getS32("WolfTerrainPaintTextFont"));
        const F32 letter_h = WolfTerrainPaint::clampTextSize(gSavedSettings.getF32("WolfTerrainPaintTextSize"));
        const std::string col = gSavedSettings.getString("WolfTerrainPaintTextColour");
        if (!tp.beginTextStamp(text, font_idx, letter_h, col, x0, y0, x1, y1, strip_h))
        {
            WolfTerrainPaint::Edit* ed = tp.edit();
            if (ed && !ed->mEnabled) mMessage = "Tick \"Show ground paint in region\" before painting.";
            else mMessage = "Could not place text — the region record is not ready.";
            return true;
        }
        mDragging = true;
        mStoppedOnce = false;
        mLastX = rx; mLastY = ry;
        mMouseX = x; mMouseY = y;
        setMouseCapture(true);
        return true;
    }
    const F32 w = brushWidth();
    if (!tp.canPaintAt(rx, ry, w))
    {
        mMessage = "You can only paint on land you own, or group land where your group role has \"Always allow Edit Terrain\".";
        return true;
    }
    static LLCachedControl<F32> water_level(gSavedSettings, "WolfTerrainPaintWaterLevel", WolfTerrainPaint::WATER_LEVEL_DEFAULT);
    static LLCachedControl<F32> water_depth(gSavedSettings, "WolfTerrainPaintWaterDepth", WolfTerrainPaint::WATER_DEPTH_DEFAULT);
    static LLCachedControl<S32> grass_preset(gSavedSettings, "WolfTerrainPaintGrassPreset", 1);
    static LLCachedControl<F32> grass_height(gSavedSettings, "WolfTerrainPaintGrassHeight", 0.42f);
    static LLCachedControl<F32> grass_density(gSavedSettings, "WolfTerrainPaintGrassDensity", 0.75f);
    static LLCachedControl<std::string> grass_tint(gSavedSettings, "WolfTerrainPaintGrassTint", "");
    static LLCachedControl<std::string> grass_tex(gSavedSettings, "WolfTerrainPaintGrassTex", "");
    static LLCachedControl<std::string> stroke_tint(gSavedSettings, "WolfTerrainPaintStrokeTint", "");
    static LLCachedControl<S32> tree_preset(gSavedSettings, "WolfTerrainPaintTreePreset", 0);
    static LLCachedControl<F32> tree_height(gSavedSettings, "WolfTerrainPaintTreeHeight", 11.5f);
    static LLCachedControl<F32> tree_density(gSavedSettings, "WolfTerrainPaintTreeDensity", 0.65f);
    static LLCachedControl<std::string> tree_tint(gSavedSettings, "WolfTerrainPaintTreeTint", "");
    static LLCachedControl<std::string> tree_tex(gSavedSettings, "WolfTerrainPaintTreeTex", "");
    static LLCachedControl<std::string> tree_bark_tex(gSavedSettings, "WolfTerrainPaintTreeBarkTex", "");
    const F32 opacity = (slot == -1) ? 1.f
                      : ((slot == -3) ? WolfTerrainPaint::clampOpacity((F32)grass_density)
                      : ((slot == -4) ? WolfTerrainPaint::clampOpacity((F32)tree_density) : brushOpacity()));
    const LLUUID custom_tex = (slot == -3) ? LLUUID(std::string(grass_tex))
                            : ((slot == -4) ? LLUUID(std::string(tree_tex)) : LLUUID::null);
    const LLUUID custom_bark = (slot == -4) ? LLUUID(std::string(tree_bark_tex)) : LLUUID::null;
    if (!tp.beginStroke(slot, w, opacity, rx, ry, (F32)water_level, (F32)water_depth, slot != -2 && brushSquare(),
                        (S32)grass_preset, (F32)grass_height, std::string(grass_tint),
                        (S32)tree_preset, (F32)tree_height,
                        std::string(stroke_tint), std::string(tree_tint),
                        custom_tex, custom_bark))
    {
        WolfTerrainPaint::Edit* ed = tp.edit();
        if (tp.agentLayerBaking()) mMessage = "The region's paint is still loading — try again in a moment.";
        else if (ed && !ed->mEnabled) mMessage = "Tick \"Use this paint\" before painting.";
        else if (slot >= 0 && ed && ed->mTextures[slot].mId.isNull()) mMessage = llformat("Choose a texture for slot %d first.", slot + 1);
        else mMessage = "Could not start the stroke — the region record is not ready.";
        return true;
    }
    mDragging = true;
    mStoppedOnce = false;
    mLastX = rx; mLastY = ry;
    mMouseX = x; mMouseY = y;
    setMouseCapture(true);
    return true;
}

bool WolfToolTerrainPaint::handleHover(S32 x, S32 y, MASK mask)
{
    mMouseX = x; mMouseY = y;
    mGotHover = true;
    gViewerWindow->setCursor(UI_CURSOR_TOOLLAND);
    if (!mDragging || !hasMouseCapture()) return true;
    F32 rx, ry, rz;
    if (!hit(x, y, rx, ry, rz)) return true;
    if (!mErase && mSlot == -5)
    {
        F32 x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f, strip_h = 0.f;
        std::string err;
        if (computeTextPlacement(rx, ry, mLastX, mLastY, true, x0, y0, x1, y1, strip_h, err))
        {
            if (WolfTerrainPaint::instance().canPaintText(x0, y0, x1, y1, strip_h))
            {
                WolfTerrainPaint::instance().updateTextStamp(x0, y0, x1, y1, strip_h);
            }
        }
        return true;
    }
    const F32 w = brushWidth();
    // Sample the drag no closer than a fraction of the brush (tighter for smooth water streams & fine calligraphy).
    const F32 step = (!mErase && mSlot == -2) ? llclamp(w * 0.06f, 0.20f, 0.65f)
                   : ((!mErase && mSlot >= 0 && w < WolfTerrainPaint::FINE_RIBBON_MAX_W) ? llclamp(w * 0.18f, 0.015f, 0.10f)
                   : llmax(0.25f, w * 0.15f));
    if (sqrtf((rx - mLastX) * (rx - mLastX) + (ry - mLastY) * (ry - mLastY)) < step) return true;
    if (!WolfTerrainPaint::instance().canPaintSegment(mLastX, mLastY, rx, ry, w))
    {
        // The brush stops at the edge of the caller's land: end the stroke here.
        if (!mStoppedOnce) { mStoppedOnce = true; mMessage = "The stroke stopped at land you do not own."; }
        finishStroke();
        return true;
    }
    mLastX = rx; mLastY = ry;
    WolfTerrainPaint::instance().extendStroke(rx, ry);
    return true;
}

void WolfToolTerrainPaint::finishStroke()
{
    if (!mDragging) return;
    mDragging = false;
    const WolfTerrainPaint::Stroke* s = WolfTerrainPaint::instance().endStroke();
    if (!s)
    {
        const std::string refusal = WolfTerrainPaint::instance().takeRefusal();
        if (!refusal.empty()) mMessage = refusal;
    }
    if (s)
    {
        const WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().edit();
        if (s->mSlot == -5)
        {
            mMessage = llformat("Text \"%s\" stamped — %d in all. Undo removes the whole line. Save to keep it.",
                                s->mText.c_str(), ed ? (S32)ed->mStrokes.size() : 0);
        }
        else
        {
            const char* what = s->mSlot == -2 ? "Water" : (s->mSlot == -3 ? "Grass/flowers" : (s->mSlot == -4 ? "Trees" : "Stroke"));
            mMessage = llformat("%s of %d point%s laid — %d in all. Save to keep it.", what,
                                (S32)(s->mPoints.size() / 2), s->mPoints.size() == 2 ? "" : "s", ed ? (S32)ed->mStrokes.size() : 0);
        }
    }
    if (hasMouseCapture()) setMouseCapture(false);
}

bool WolfToolTerrainPaint::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (!hasMouseCapture()) return false;
    finishStroke();
    return true;
}

void WolfToolTerrainPaint::onMouseCaptureLost()
{
    mDragging = false;
    WolfTerrainPaint::instance().endStroke();
}

bool WolfToolTerrainPaint::handleKey(KEY key, MASK mask)
{
    if (key == KEY_ESCAPE)
    {
        finishStroke();
        LLToolset* ts = LLToolMgr::getInstance()->getCurrentToolset();
        if (ts) ts->selectTool(LLToolCompTranslate::getInstance());
        return true;
    }
    return LLTool::handleKey(key, mask);
}

void WolfToolTerrainPaint::handleSelect()
{
    if (gFloaterTools) gFloaterTools->setStatusText("paintland");
}

void WolfToolTerrainPaint::handleDeselect()
{
    finishStroke();
    mGotHover = false;
}

// A ring on the ground the width of the brush, in the paint colour (Source: lltoolbrush.cpp
// render/renderOverlay for the gGL line-drawing shape; no shader bind of its own).
// [ticket 355] A square on the region's grid for the square brush (water is always the ring: it
// is drawn along its line whatever the brush).
void WolfToolTerrainPaint::render()
{
    if (!mGotHover) return;
    mGotHover = false;
    F32 rx, ry, rz;
    if (!hit(mMouseX, mMouseY, rx, ry, rz)) return;
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return;
    const LLSurface& land = rgn->getLand();
    if (!mErase && mSlot == -5)
    {
        F32 x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f, strip_h = 0.f;
        std::string err;
        if (!computeTextPlacement(rx, ry, mDragging ? mLastX : rx, mDragging ? mLastY : ry, mDragging,
                                  x0, y0, x1, y1, strip_h, err))
        {
            return;
        }
        const F32 dx = x1 - x0, dy = y1 - y0;
        const F32 len = sqrtf(dx * dx + dy * dy);
        if (len < 0.02f) return;
        const F32 rx_u = dx / len, ry_u = dy / len;
        const F32 ux_u = -ry_u, uy_u = rx_u;
        const F32 hh = strip_h * 0.5f;
        const bool ok = WolfTerrainPaint::instance().canPaintText(x0, y0, x1, y1, strip_h);
        F32 rgb[3] = { 0.96f, 0.94f, 0.90f };
        if (ok) WolfTerrainPaint::parseTintRGB(gSavedSettings.getString("WolfTerrainPaintTextColour"), rgb);
        else { rgb[0] = 1.00f; rgb[1] = 0.34f; rgb[2] = 0.36f; }

        gGL.matrixMode(LLRender::MM_MODELVIEW);
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        LLGLDepthTest depth(GL_TRUE);
        gGL.color4f(rgb[0], rgb[1], rgb[2], mDragging ? 1.f : 0.88f);
        auto emit_pt = [&](F32 lx, F32 ly)
        {
            const F32 px = llclamp(lx, 0.f, rgn->getWidth() - 0.01f);
            const F32 py = llclamp(ly, 0.f, rgn->getWidth() - 0.01f);
            const F32 pz = land.resolveHeightRegion(px, py) + 0.14f;
            const LLVector3 agent = rgn->getPosAgentFromRegion(LLVector3(px, py, pz));
            gGL.vertex3fv(agent.mV);
        };
        auto emit_seg = [&](F32 ax, F32 ay, F32 bx, F32 by, S32 segs)
        {
            for (S32 k = 0; k < segs; ++k)
            {
                const F32 t0 = (F32)k / (F32)segs;
                const F32 t1 = (F32)(k + 1) / (F32)segs;
                emit_pt(ax + (bx - ax) * t0, ay + (by - ay) * t0);
                emit_pt(ax + (bx - ax) * t1, ay + (by - ay) * t1);
            }
        };
        gGL.begin(LLRender::LINES);
        const F32 c0x = x0 - ux_u * hh, c0y = y0 - uy_u * hh;
        const F32 c1x = x1 - ux_u * hh, c1y = y1 - uy_u * hh;
        const F32 c2x = x1 + ux_u * hh, c2y = y1 + uy_u * hh;
        const F32 c3x = x0 + ux_u * hh, c3y = y0 + uy_u * hh;
        const S32 hsegs = llclamp((S32)ceilf(len / 0.8f), 2, 24);
        const S32 vsegs = llclamp((S32)ceilf(strip_h / 0.8f), 1, 8);
        emit_seg(c0x, c0y, c1x, c1y, hsegs);
        emit_seg(c1x, c1y, c2x, c2y, vsegs);
        emit_seg(c2x, c2y, c3x, c3y, hsegs);
        emit_seg(c3x, c3y, c0x, c0y, vsegs);
        // Reading direction chevron arrow along the bottom edge
        const F32 tip_x = x1, tip_y = y1;
        const F32 ar = llclamp(strip_h * 0.25f, 0.12f, 0.8f);
        emit_seg(tip_x, tip_y, tip_x - rx_u * ar + ux_u * ar * 0.6f, tip_y - ry_u * ar + uy_u * ar * 0.6f, 1);
        emit_seg(tip_x, tip_y, tip_x - rx_u * ar - ux_u * ar * 0.6f, tip_y - ry_u * ar - uy_u * ar * 0.6f, 1);
        gGL.end();
        return;
    }
    const F32 r = brushWidth() * 0.5f;
    const bool square = brushSquare() && (mErase || mSlot != -2);
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    LLGLDepthTest depth(GL_TRUE);
    if (mErase) gGL.color4f(1.00f, 0.34f, 0.36f, mDragging ? 1.f : 0.88f);
    else if (mSlot == -2) gGL.color4f(0.32f, 0.78f, 1.00f, mDragging ? 1.f : 0.88f);
    else if (mSlot == -3)
    {
        const S32 gp = WolfTerrainPaint::clampGrassPreset(gSavedSettings.getS32("WolfTerrainPaintGrassPreset"));
        if (gp >= 5) gGL.color4f(0.96f, 0.46f, 0.78f, mDragging ? 1.f : 0.88f);
        else gGL.color4f(0.38f, 0.88f, 0.42f, mDragging ? 1.f : 0.88f);
    }
    else if (mSlot == -4) gGL.color4f(0.18f, 0.74f, 0.34f, mDragging ? 1.f : 0.88f);
    else
    {
        F32 rgb[3] = { 1.f, 0.70f, 0.28f };
        const std::string st = WolfTerrainPaint::normaliseTint(gSavedSettings.getString("WolfTerrainPaintStrokeTint"));
        if (!st.empty()) WolfTerrainPaint::parseTintRGB(st, rgb);
        else if (const WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().edit())
        {
            if (mSlot >= 0 && mSlot < WolfTerrainPaint::SLOTS && !ed->mTextures[mSlot].mTint.empty())
                WolfTerrainPaint::parseTintRGB(ed->mTextures[mSlot].mTint, rgb);
        }
        gGL.color4f(rgb[0], rgb[1], rgb[2], mDragging ? 1.f : 0.88f);
    }
    gGL.begin(LLRender::LINES);
    const S32 N = 48;
    for (S32 k = 0; k < N; ++k)
    {
        for (S32 e = 0; e < 2; ++e)
        {
            F32 ox, oy;
            if (square)
            {
                // round the square's edge in N equal steps (N / 4 a side), from its south-west corner anticlockwise, so it
                // follows the ground as the ring does
                const F32 u = (F32)(k + e) / (F32)N * 4.f;
                const S32 side = llmin((S32)u, 3);
                const F32 f = u - (F32)side;
                const F32 cx[5] = { -r, r, r, -r, -r }, cy[5] = { -r, -r, r, r, -r };
                ox = cx[side] + (cx[side + 1] - cx[side]) * f;
                oy = cy[side] + (cy[side + 1] - cy[side]) * f;
            }
            else
            {
                const F32 a = (F32)(k + e) / (F32)N * TAU;
                ox = r * cosf(a);
                oy = r * sinf(a);
            }
            const F32 px = llclamp(rx + ox, 0.f, rgn->getWidth() - 0.01f);
            const F32 py = llclamp(ry + oy, 0.f, rgn->getWidth() - 0.01f);
            const F32 pz = land.resolveHeightRegion(px, py) + 0.15f;
            const LLVector3 agent = rgn->getPosAgentFromRegion(LLVector3(px, py, pz));
            gGL.vertex3fv(agent.mV);
        }
    }
    gGL.end();
}

// ═══════════════════════════════════════════════════════════════════════════════════════
// WolfPanelTerrainPaint — Paint the Ground Studio (2026-12-21 Redesign)
// ═══════════════════════════════════════════════════════════════════════════════════════

namespace
{
    const char* const PAINT_MODE_NAMES[WolfPanelTerrainPaint::MODE_COUNT] = {
        "textures", "text", "grass", "flowers", "trees", "water", "erase"
    };
}

WolfPanelTerrainPaint::WolfPanelTerrainPaint() : LLPanel() {}

bool WolfPanelTerrainPaint::postBuild()
{
    mRegionHdr = getChild<LLTextBox>("paint_region_hdr");
    mNote      = getChild<LLTextBox>("paint_note");
    mStatus    = getChild<LLTextBox>("paint_status");
    mCount     = getChild<LLTextBox>("paint_count");

    for (S32 m = 0; m < MODE_COUNT; ++m)
    {
        mModeBtn[m]   = getChild<LLButton>(llformat("mode_btn_%s", PAINT_MODE_NAMES[m]));
        mModeCnt[m]   = getChild<LLTextBox>(llformat("mode_cnt_%s", PAINT_MODE_NAMES[m]));
        mModePanel[m] = getChild<LLPanel>(llformat("panel_mode_%s", PAINT_MODE_NAMES[m]));
        if (mModeBtn[m])
        {
            mModeBtn[m]->setCommitCallback([this, m](LLUICtrl*, const LLSD&) { setMode((Mode)m, true); });
        }
    }

    // Textures mode (6 slot cards + selected slot tiling bar)
    for (S32 i = 0; i < WolfTerrainPaint::SLOTS; ++i)
    {
        mTex[i]       = getChild<LLTextureCtrl>(llformat("paint_tex_%d", i));
        mUse[i]       = getChild<LLButton>(llformat("paint_use_%d", i));
        mClearSlot[i] = getChild<LLButton>(llformat("paint_clear_%d", i));
        mSlotMeta[i]  = getChild<LLTextBox>(llformat("slot_meta_%d", i));
        mSlotUsed[i]  = getChild<LLTextBox>(llformat("slot_used_%d", i));
        if (mTex[i])
        {
            mTex[i]->setAllowNoTexture(true);
            mTex[i]->setCommitCallback(boost::bind(&WolfPanelTerrainPaint::onTexture, this, i));
        }
        if (mUse[i])       mUse[i]->setCommitCallback(boost::bind(&WolfPanelTerrainPaint::onSelectTexSlot, this, i));
        if (mClearSlot[i]) mClearSlot[i]->setCommitCallback(boost::bind(&WolfPanelTerrainPaint::onClearSlot, this, i));
    }
    mActiveSlotLbl  = getChild<LLTextBox>("active_slot_lbl");
    mActiveTexScale = getChild<LLSpinCtrl>("active_tex_scale");
    mTexModeGrid    = getChild<LLButton>("tex_mode_grid");
    mTexModePath    = getChild<LLButton>("tex_mode_path");
    if (mActiveTexScale) mActiveTexScale->setCommitCallback([this](LLUICtrl*, const LLSD&) { onActiveTexScale(); });
    if (mTexModeGrid)    mTexModeGrid->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTexMode(true); });
    if (mTexModePath)    mTexModePath->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTexMode(false); });
    mSlotTint        = getChild<LLColorSwatchCtrl>("slot_tint_swatch");
    mSlotTintReset   = getChild<LLButton>("slot_tint_reset");
    mSlotSolidBtn    = getChild<LLButton>("slot_solid_btn");
    mStrokeTint      = getChild<LLColorSwatchCtrl>("paint_stroke_tint_swatch");
    mStrokeTintReset = getChild<LLButton>("paint_stroke_tint_reset");
    if (mSlotTint)        mSlotTint->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSlotTint(); });
    if (mSlotTintReset)   mSlotTintReset->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSlotTintReset(); });
    if (mSlotSolidBtn)    mSlotSolidBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSolidColourSlot(); });
    if (mStrokeTint)      mStrokeTint->setCommitCallback([this](LLUICtrl*, const LLSD&) { onStrokeTint(); });
    if (mStrokeTintReset) mStrokeTintReset->setCommitCallback([this](LLUICtrl*, const LLSD&) { onStrokeTintReset(); });

    // Text mode (Type on the Ground)
    mTextInput    = getChild<LLLineEditor>("paint_text_input");
    mTextChars    = getChild<LLTextBox>("paint_text_chars");
    mTextFont     = getChild<LLComboBox>("paint_text_font");
    mTextColour   = getChild<LLColorSwatchCtrl>("paint_text_colour");
    mTextSizeSpin = getChild<LLSpinCtrl>("paint_text_size_spin");
    mTextSize     = getChild<LLSliderCtrl>("paint_text_size");
    mTextFacing   = getChild<LLComboBox>("paint_text_facing");
    mTextAngle    = getChild<LLSpinCtrl>("paint_text_angle");
    if (mTextInput)
    {
        mTextInput->setText(gSavedSettings.getString("WolfTerrainPaintTextString"));
        mTextInput->setCommitOnFocusLost(true);
        mTextInput->setKeystrokeCallback([this](LLLineEditor*, void*) { onTextInputChanged(); }, nullptr);
        mTextInput->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextInputChanged(); });
    }
    if (mTextFont)
    {
        mTextFont->setValue(WolfTerrainPaint::clampTextFont(gSavedSettings.getS32("WolfTerrainPaintTextFont")));
        mTextFont->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextFontChanged(); });
    }
    if (mTextColour)
    {
        F32 trgb[3] = { 0.96f, 0.94f, 0.90f };
        WolfTerrainPaint::parseTintRGB(gSavedSettings.getString("WolfTerrainPaintTextColour"), trgb);
        mTextColour->set(LLColor4(trgb[0], trgb[1], trgb[2], 1.f), false, true);
        mTextColour->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextColourChanged(); });
    }
    getChild<LLButton>("paint_text_colour_white")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextColourPreset("#f5f0e6"); });
    getChild<LLButton>("paint_text_colour_gold")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextColourPreset("#f5d061"); });
    if (mTextSizeSpin)
    {
        mTextSizeSpin->set(WolfTerrainPaint::clampTextSize(gSavedSettings.getF32("WolfTerrainPaintTextSize")));
        mTextSizeSpin->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextSizeSpin(); });
    }
    if (mTextSize)
    {
        mTextSize->setValue(llmin(WolfTerrainPaint::clampTextSize(gSavedSettings.getF32("WolfTerrainPaintTextSize")), 16.f));
        mTextSize->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextSizeSlider(); });
    }
    getChild<LLButton>("text_size_chip_020")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextSizeChip(0.20f); });
    getChild<LLButton>("text_size_chip_050")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextSizeChip(0.50f); });
    getChild<LLButton>("text_size_chip_120")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextSizeChip(1.20f); });
    getChild<LLButton>("text_size_chip_300")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextSizeChip(3.00f); });
    getChild<LLButton>("text_size_chip_800")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextSizeChip(8.00f); });
    getChild<LLButton>("text_size_chip_1600")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextSizeChip(16.00f); });
    if (mTextFacing)
    {
        mTextFacing->setValue(gSavedSettings.getString("WolfTerrainPaintTextFacing"));
        mTextFacing->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextFacingChanged(); });
    }
    if (mTextAngle)
    {
        mTextAngle->set(llclamp(gSavedSettings.getF32("WolfTerrainPaintTextAngle"), 0.f, 359.f));
        mTextAngle->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTextAngleChanged(); });
    }

    // Grass mode (presets 0..4)
    const S32 saved_gp = WolfTerrainPaint::clampGrassPreset(gSavedSettings.getS32("WolfTerrainPaintGrassPreset"));
    if (saved_gp < 5) mLastGrassPreset = saved_gp;
    else mLastFlowerPreset = saved_gp;

    for (S32 g = 0; g < 5; ++g)
    {
        mGrassCard[g] = getChild<LLButton>(llformat("grass_card_%d", g));
        if (mGrassCard[g]) mGrassCard[g]->setCommitCallback([this, g](LLUICtrl*, const LLSD&) { onGrassPresetCard(g); });
    }
    mGrassHeight  = getChild<LLSpinCtrl>("paint_grass_height");
    mGrassDensity = getChild<LLSliderCtrl>("paint_grass_density");
    if (mGrassHeight)
    {
        mGrassHeight->set(WolfTerrainPaint::clampGrassHeight(gSavedSettings.getF32("WolfTerrainPaintGrassHeight")));
        mGrassHeight->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassParam(false); });
    }
    if (mGrassDensity)
    {
        mGrassDensity->setValue(WolfTerrainPaint::clampOpacity(gSavedSettings.getF32("WolfTerrainPaintGrassDensity")));
        mGrassDensity->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassParam(false); });
    }
    mGrassTint = getChild<LLColorSwatchCtrl>("paint_grass_tint");
    mGrassTex  = getChild<LLTextureCtrl>("paint_grass_tex");
    if (mGrassTint) mGrassTint->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassTint(false); });
    if (mGrassTex)  { mGrassTex->setAllowNoTexture(true); mGrassTex->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassTex(false); }); }
    getChild<LLButton>("paint_grass_tint_reset")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassTintReset(); });
    getChild<LLButton>("paint_grass_tex_reset")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassTexReset(); });

    // Flowers mode (presets 5..12)
    for (S32 f = 0; f < 8; ++f)
    {
        const S32 preset = 5 + f;
        mFlowerCard[f] = getChild<LLButton>(llformat("flower_card_%d", preset));
        if (mFlowerCard[f]) mFlowerCard[f]->setCommitCallback([this, preset](LLUICtrl*, const LLSD&) { onGrassPresetCard(preset); });
    }
    mFlowerHeight  = getChild<LLSpinCtrl>("paint_flower_height");
    mFlowerDensity = getChild<LLSliderCtrl>("paint_flower_density");
    if (mFlowerHeight)
    {
        mFlowerHeight->set(WolfTerrainPaint::clampGrassHeight(gSavedSettings.getF32("WolfTerrainPaintGrassHeight")));
        mFlowerHeight->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassParam(true); });
    }
    if (mFlowerDensity)
    {
        mFlowerDensity->setValue(WolfTerrainPaint::clampOpacity(gSavedSettings.getF32("WolfTerrainPaintGrassDensity")));
        mFlowerDensity->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassParam(true); });
    }
    mFlowerTint = getChild<LLColorSwatchCtrl>("paint_flower_tint");
    mFlowerTex  = getChild<LLTextureCtrl>("paint_flower_tex");
    if (mFlowerTint) mFlowerTint->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassTint(true); });
    if (mFlowerTex)  { mFlowerTex->setAllowNoTexture(true); mFlowerTex->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassTex(true); }); }
    getChild<LLButton>("paint_flower_tint_reset")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassTintReset(); });
    getChild<LLButton>("paint_flower_tex_reset")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onGrassTexReset(); });

    // Trees mode (presets 0..7)
    for (S32 t = 0; t < WolfTerrainPaint::TREE_PRESETS; ++t)
    {
        mTreeCard[t] = getChild<LLButton>(llformat("tree_card_%d", t));
        if (mTreeCard[t]) mTreeCard[t]->setCommitCallback([this, t](LLUICtrl*, const LLSD&) { onTreePresetCard(t); });
    }
    mTreeHeight  = getChild<LLSpinCtrl>("paint_tree_height");
    mTreeDensity = getChild<LLSliderCtrl>("paint_tree_density");
    if (mTreeHeight)
    {
        mTreeHeight->set(WolfTerrainPaint::clampTreeHeight(gSavedSettings.getF32("WolfTerrainPaintTreeHeight")));
        mTreeHeight->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeParam(); });
    }
    if (mTreeDensity)
    {
        mTreeDensity->setValue(WolfTerrainPaint::clampOpacity(gSavedSettings.getF32("WolfTerrainPaintTreeDensity")));
        mTreeDensity->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeParam(); });
    }
    mTreeTint    = getChild<LLColorSwatchCtrl>("paint_tree_tint");
    mTreeTex     = getChild<LLTextureCtrl>("paint_tree_tex");
    mTreeBarkTex = getChild<LLTextureCtrl>("paint_tree_bark_tex");
    if (mTreeTint)    mTreeTint->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeTint(); });
    if (mTreeTex)     { mTreeTex->setAllowNoTexture(true); mTreeTex->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeTex(); }); }
    if (mTreeBarkTex) { mTreeBarkTex->setAllowNoTexture(true); mTreeBarkTex->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeBarkTex(); }); }
    getChild<LLButton>("paint_tree_tint_reset")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeTintReset(); });
    getChild<LLButton>("paint_tree_tex_reset")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTreeTexReset(); });

    // Water mode
    mWaterLevel = getChild<LLSpinCtrl>("paint_water_level");
    mWaterDepth = getChild<LLSpinCtrl>("paint_water_depth");
    if (mWaterLevel)
    {
        mWaterLevel->set(gSavedSettings.getF32("WolfTerrainPaintWaterLevel"));
        mWaterLevel->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterParam(); });
    }
    if (mWaterDepth)
    {
        mWaterDepth->set(gSavedSettings.getF32("WolfTerrainPaintWaterDepth"));
        mWaterDepth->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterParam(); });
    }
    getChild<LLButton>("water_preset_brook")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterPreset(0.2f, 0.4f, "Shallow Brook"); });
    getChild<LLButton>("water_preset_pond")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterPreset(0.3f, 1.2f, "Garden Pond"); });
    getChild<LLButton>("water_preset_river")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWaterPreset(0.6f, 3.0f, "Deep River"); });

    // Erase mode
    mEraseSummary = getChild<LLTextBox>("erase_summary_text");

    // Brush controls
    mWidth           = getChild<LLSliderCtrl>("paint_width");
    mWidthSpin       = getChild<LLSpinCtrl>("paint_width_spin");
    mShapeRound      = getChild<LLButton>("shape_btn_round");
    mShapeSquare     = getChild<LLButton>("shape_btn_square");
    mTransparencyLbl = getChild<LLTextBox>("paint_transparency_lbl");
    mTransparency    = getChild<LLSliderCtrl>("paint_transparency");
    mBrushContextTip = getChild<LLTextBox>("brush_context_tip");
    if (mWidth)
    {
        mWidth->setValue(WolfTerrainPaint::clampWidth(gSavedSettings.getF32("WolfTerrainPaintBrushWidth")));
        mWidth->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidth(); });
    }
    if (mWidthSpin)
    {
        mWidthSpin->set(WolfTerrainPaint::clampWidth(gSavedSettings.getF32("WolfTerrainPaintBrushWidth")));
        mWidthSpin->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthSpin(); });
    }
    getChild<LLButton>("width_chip_005")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(0.05f); });
    getChild<LLButton>("width_chip_025")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(0.25f); });
    getChild<LLButton>("width_chip_2")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(2.f); });
    getChild<LLButton>("width_chip_5")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(5.f); });
    getChild<LLButton>("width_chip_10")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(10.f); });
    getChild<LLButton>("width_chip_20")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWidthChip(20.f); });
    if (mShapeRound)  mShapeRound->setCommitCallback([this](LLUICtrl*, const LLSD&) { onShapeBtn(false); });
    if (mShapeSquare) mShapeSquare->setCommitCallback([this](LLUICtrl*, const LLSD&) { onShapeBtn(true); });
    if (mTransparency)
    {
        mTransparency->setValue(gSavedSettings.getF32("WolfTerrainPaintBrushTransparency"));
        mTransparency->setCommitCallback([this](LLUICtrl*, const LLSD&) { onTransparency(); });
    }

    // Actions & utility strip
    mArm     = getChild<LLButton>("paint_arm");
    mEnabled = getChild<LLCheckBoxCtrl>("paint_enabled");
    mUndo    = getChild<LLButton>("paint_undo");
    mClear   = getChild<LLButton>("paint_clear");
    mSave    = getChild<LLButton>("paint_save");
    mCaves   = getChild<LLButton>("paint_caves");
    if (mArm)     mArm->setCommitCallback([this](LLUICtrl*, const LLSD&) { onArm(); });
    if (mEnabled) mEnabled->setCommitCallback([this](LLUICtrl*, const LLSD&) { onEnabled(); });
    if (mUndo)    mUndo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onUndo(); });
    if (mClear)   mClear->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClear(); });
    getChild<LLButton>("paint_revert")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRevert(); });
    if (mSave)    mSave->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSave(); });
    if (mCaves)
    {
        mCaves->setCommitCallback([this](LLUICtrl*, const LLSD&)
        {
            if (!WolfCaves::onWolf()) { setStatus("Sorry, this function is only available on Wolf Territories Grid.", true); return; }
            if (armed())
            {
                LLToolset* ts = LLToolMgr::getInstance()->getCurrentToolset();
                if (ts) ts->selectTool(LLToolCompTranslate::getInstance());
            }
            LLFloaterReg::showInstance("wolf_caves");
        });
    }

    // Match the last-used flora preset if already selected, otherwise update cleanly on first rebuild()
    setMode(MODE_FLOWERS, false);
    return true;
}

bool WolfPanelTerrainPaint::armed() const
{
    return LLToolMgr::getInstance()->getCurrentTool() == WolfToolTerrainPaint::getInstance();
}

std::string WolfPanelTerrainPaint::activeBrushName() const
{
    switch (mMode)
    {
        case MODE_TEXTURES:
            return llformat("Texture Slot %d", mActiveTexSlot + 1);
        case MODE_TEXT:
            return "Text";
        case MODE_GRASS:
            return WolfTerrainPaint::grassPresetDef(mLastGrassPreset).mName;
        case MODE_FLOWERS:
            return WolfTerrainPaint::grassPresetDef(mLastFlowerPreset).mName;
        case MODE_TREES:
        {
            const S32 tp = WolfTerrainPaint::clampTreePreset(gSavedSettings.getS32("WolfTerrainPaintTreePreset"));
            return WolfTerrainPaint::treePresetDef(tp).mName;
        }
        case MODE_WATER:
            return "Water";
        case MODE_ERASE:
            return "Eraser";
        default:
            return "Paint";
    }
}

void WolfPanelTerrainPaint::updateModeVisibility()
{
    for (S32 m = 0; m < MODE_COUNT; ++m)
    {
        if (mModeBtn[m])   mModeBtn[m]->setToggleState(m == (S32)mMode);
        if (mModePanel[m]) mModePanel[m]->setVisible(m == (S32)mMode);
    }
    const bool is_tex = (mMode == MODE_TEXTURES);
    if (mTransparencyLbl) mTransparencyLbl->setVisible(is_tex);
    if (mTransparency)    mTransparency->setVisible(is_tex);
    if (mBrushContextTip)
    {
        mBrushContextTip->setVisible(!is_tex);
        if (mMode == MODE_TREES)
            mBrushContextTip->setText(std::string("Click once to plant a hero tree. Drag to grow a woodland. Alt+drag orbits camera."));
        else if (mMode == MODE_TEXT)
            mBrushContextTip->setText(std::string("Click once to stamp centred text. Drag to aim along a path or dune. Alt+drag orbits camera."));
        else if (mMode == MODE_ERASE)
            mBrushContextTip->setText(std::string("Eraser removes textures, text, grass, flowers, trees & water. Alt+drag orbits camera."));
        else
            mBrushContextTip->setText(std::string("Tip: Alt+drag orbits the camera while painting. Press Esc any time to stop."));
    }
}

void WolfPanelTerrainPaint::setMode(Mode mode, bool announce)
{
    mMode = mode;
    WolfToolTerrainPaint* tool = WolfToolTerrainPaint::getInstance();
    switch (mode)
    {
        case MODE_TEXTURES:
            tool->setErase(false);
            tool->setSlot(mActiveTexSlot);
            break;
        case MODE_TEXT:
            tool->setErase(false);
            tool->setSlot(-5);
            break;
        case MODE_GRASS:
            tool->setErase(false);
            tool->setSlot(-3);
            gSavedSettings.setS32("WolfTerrainPaintGrassPreset", WolfTerrainPaint::clampGrassPreset(mLastGrassPreset));
            break;
        case MODE_FLOWERS:
            tool->setErase(false);
            tool->setSlot(-3);
            gSavedSettings.setS32("WolfTerrainPaintGrassPreset", llclamp(mLastFlowerPreset, 5, WolfTerrainPaint::GRASS_PRESETS - 1));
            break;
        case MODE_TREES:
            tool->setErase(false);
            tool->setSlot(-4);
            break;
        case MODE_WATER:
            tool->setErase(false);
            tool->setSlot(-2);
            break;
        case MODE_ERASE:
            tool->setErase(true);
            break;
        default:
            break;
    }
    updateModeVisibility();
    if (mArm)
    {
        const bool is_armed = armed();
        if (mMode == MODE_ERASE)
            mArm->setLabel(is_armed ? "Eraser Active — Drag on Ground (Esc to Stop)" : "Start Erasing on Ground");
        else
            mArm->setLabel(is_armed ? llformat("Painting Active: %s (Esc to Stop)", activeBrushName().c_str())
                                    : llformat("Start Painting — %s", activeBrushName().c_str()));
    }
    if (announce)
    {
        if (mMode == MODE_TREES)
            setStatus(llformat("Ready: %s. Click once for a single tree, or drag for a woodland.", activeBrushName().c_str()), false);
        else if (mMode == MODE_TEXT)
            setStatus(std::string("Type your text, pick a font & size, then click the ground to stamp (or drag to aim)."), false);
        else if (mMode == MODE_ERASE)
            setStatus(std::string("Eraser ready — drag across the ground to remove paint inside your brush."), false);
        else
            setStatus(llformat("Tool selected: %s.", activeBrushName().c_str()), false);
    }
}

void WolfPanelTerrainPaint::setStatus(const std::string& msg, bool error)
{
    if (!mStatus) return;
    mStatus->setText(msg);
    mStatus->setColor(error ? LLColor4(1.f, 0.54f, 0.54f, 1.f) : LLColor4(0.80f, 0.84f, 0.90f, 1.f));
}

void WolfPanelTerrainPaint::draw()
{
    if (!mFitted) { mFitted = true; WolfGrid::fitFloaterToContents(this); }
    if (mCaves) mCaves->setVisible(WolfCaves::onWolf());
    if (!WolfGrid::isOnWolfTerritories())
    {
        setStatus("Sorry, this function is only available on Wolf Territories Grid.", true);
        LLPanel::draw();
        return;
    }
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (now >= mNextPoll)
    {
        mNextPoll = now + 0.25;
        WolfTerrainPaint& tp = WolfTerrainPaint::instance();
        WolfToolTerrainPaint* tool = WolfToolTerrainPaint::getInstance();
        const std::string msg = tool->takeMessage();
        if (!msg.empty())
        {
            if (msg.find("laid —") != std::string::npos) mClearedStrokes.clear();
            setStatus(msg, msg.find("Save to keep") == std::string::npos);
        }
        LLViewerRegion* rgn = gAgent.getRegion();
        const U64 handle = rgn ? rgn->getHandle() : 0;
        const WolfTerrainPaint::Record* r = tp.current();
        const WolfTerrainPaint::Edit* ed = tp.edit();
        const bool fetching = tp.fetching();
        const bool is_armed = armed();
        if ((mWasSaving && !tp.saving()) || (r && (handle != mShownHandle || r->mVersion != mShownVersion))
            || (!r && mShownHandle != 0) || fetching != mShownFetching || is_armed != mShownArmed
            || (ed && ed->mRev != mShownRev) || (!ed && mShownRev != 0xffffffff))
        {
            if (handle != mShownHandle) { mClearedStrokes.clear(); mModeInitialized = false; }
            mShownFetching = fetching;
            mShownArmed = is_armed;
            refresh();
        }
    }
    LLPanel::draw();
}

void WolfPanelTerrainPaint::refresh()
{
    if (gDisconnected) return;
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    const WolfTerrainPaint::Record* r = tp.current();
    LLViewerRegion* rgn = gAgent.getRegion();
    const U64 handle = rgn ? rgn->getHandle() : 0;
    if (mWasSaving && !tp.saving())
    {
        mWasSaving = false;
        if (tp.lastError().empty())
        {
            mClearedStrokes.clear();
            setStatus(getString("str_saved"), false);
            mShownVersion = -1;
        }
        else setStatus(getString("str_save_failed") + " " + tp.lastError(), true);
    }
    const bool is_armed = armed();
    if (mArm)
    {
        mArm->setToggleState(is_armed);
        if (mMode == MODE_ERASE)
            mArm->setLabel(is_armed ? "Eraser Active — Drag on Ground (Esc to Stop)" : "Start Erasing on Ground");
        else
            mArm->setLabel(is_armed ? llformat("Painting Active: %s (Esc to Stop)", activeBrushName().c_str())
                                    : llformat("Start Painting — %s", activeBrushName().c_str()));
    }
    if (!r)
    {
        if (mRegionHdr) mRegionHdr->setText(std::string("Paint the Ground"));
        if (mNote) mNote->setText(getString(tp.fetching() ? "str_fetching" : "str_off_grid"));
        for (S32 m = 0; m < MODE_COUNT; ++m) if (mModeBtn[m]) mModeBtn[m]->setEnabled(false);
        for (S32 i = 0; i < WolfTerrainPaint::SLOTS; ++i)
        {
            if (mTex[i])       mTex[i]->setEnabled(false);
            if (mUse[i])       mUse[i]->setEnabled(false);
            if (mClearSlot[i]) mClearSlot[i]->setEnabled(false);
        }
        if (mArm)     mArm->setEnabled(false);
        if (mSave)    mSave->setEnabled(false);
        if (mUndo)    mUndo->setEnabled(false);
        if (mClear)   mClear->setEnabled(false);
        if (mEnabled) mEnabled->setEnabled(false);
        if (mCount)   mCount->setText(LLStringUtil::null);
        mShownHandle = 0; mShownVersion = -1; mShownRev = 0xffffffff;
        if (!tp.fetching() && tp.fetchedFor() != handle) tp.refresh();
        return;
    }
    if (handle != mShownHandle && !tp.fetching() && tp.lastFetchAgeSecs() > 10.0) tp.refresh();
    rebuild();
    mShownHandle = handle;
    mShownVersion = r->mVersion;
    mShownRev = tp.edit() ? tp.edit()->mRev : 0xffffffff;
}

void WolfPanelTerrainPaint::rebuild()
{
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    const WolfTerrainPaint::Record* r = tp.current();
    WolfTerrainPaint::Edit* ed = tp.beginEdit();
    if (!r || !ed) return;

    if (!mModeInitialized)
    {
        mModeInitialized = true;
        // Start on Textures if slot 1 already holds a texture; otherwise showcase Flowers cards
        setMode(ed->mTextures[0].mId.notNull() ? MODE_TEXTURES : MODE_FLOWERS, false);
    }

    const bool all = tp.canEditAll();
    LLViewerRegion* rgn = gAgent.getRegion();
    const bool overlay_known = rgn && rgn->getParcelOverlay();

    if (mRegionHdr) mRegionHdr->setText(r->mName);
    for (S32 m = 0; m < MODE_COUNT; ++m) if (mModeBtn[m]) mModeBtn[m]->setEnabled(true);

    S32 n_tex = 0, n_text = 0, n_grass = 0, n_flowers = 0, n_trees = 0, n_water = 0, n_erase = 0;
    for (const WolfTerrainPaint::Stroke& st : ed->mStrokes)
    {
        if (st.mSlot >= 0) ++n_tex;
        else if (st.mSlot == -1) ++n_erase;
        else if (st.mSlot == -2) ++n_water;
        else if (st.mSlot == -3)
        {
            if (st.mGrassPreset >= 5) ++n_flowers;
            else ++n_grass;
        }
        else if (st.mSlot == -4) ++n_trees;
        else if (st.mSlot == -5) ++n_text;
    }
    auto set_cnt = [](LLTextBox* tb, S32 n)
    {
        if (tb) tb->setText(n > 0 ? llformat("%d", n) : std::string());
    };
    set_cnt(mModeCnt[MODE_TEXTURES], n_tex);
    set_cnt(mModeCnt[MODE_TEXT], n_text);
    set_cnt(mModeCnt[MODE_GRASS], n_grass);
    set_cnt(mModeCnt[MODE_FLOWERS], n_flowers);
    set_cnt(mModeCnt[MODE_TREES], n_trees);
    set_cnt(mModeCnt[MODE_WATER], n_water);
    set_cnt(mModeCnt[MODE_ERASE], n_erase);

    // Texture slot cards
    for (S32 i = 0; i < WolfTerrainPaint::SLOTS; ++i)
    {
        const WolfTerrainPaint::Slot& s = ed->mTextures[i];
        const bool has_tex = s.mId.notNull();
        if (mTex[i]) { mTex[i]->setEnabled(true); mTex[i]->setImageAssetID(s.mId); }
        if (mUse[i]) { mUse[i]->setEnabled(true); mUse[i]->setToggleState(i == mActiveTexSlot); }
        if (mClearSlot[i]) mClearSlot[i]->setEnabled(has_tex);
        if (mSlotMeta[i])
        {
            if (!has_tex) mSlotMeta[i]->setText(std::string("Empty"));
            else if (s.mId == IMG_WHITE) mSlotMeta[i]->setText(s.mTint.empty() ? std::string("Solid #ffffff") : ("Solid " + s.mTint));
            else mSlotMeta[i]->setText(llformat("%.1fm • %s%s", s.mScale, s.mWorld ? "Grid" : "Path", s.mTint.empty() ? "" : " • Tinted"));
        }
        if (mSlotUsed[i])
        {
            S32 used = 0;
            for (const WolfTerrainPaint::Stroke& st : ed->mStrokes) if (st.mSlot == i) ++used;
            mSlotUsed[i]->setText(used ? llformat("%d stroke%s", used, used == 1 ? "" : "s") : std::string());
        }
    }
    const WolfTerrainPaint::Slot& active_s = ed->mTextures[mActiveTexSlot];
    const bool active_has_tex = active_s.mId.notNull();
    if (mActiveSlotLbl)  mActiveSlotLbl->setText(llformat("Slot %d Tiling", mActiveTexSlot + 1));
    if (mActiveTexScale) { mActiveTexScale->setEnabled(active_has_tex); mActiveTexScale->set(active_has_tex ? active_s.mScale : 4.f); }
    if (mTexModeGrid)    { mTexModeGrid->setEnabled(active_has_tex); mTexModeGrid->setToggleState(active_has_tex && active_s.mWorld); }
    if (mTexModePath)    { mTexModePath->setEnabled(active_has_tex); mTexModePath->setToggleState(active_has_tex && !active_s.mWorld); }
    {
        F32 srgb[3] = { 1.f, 1.f, 1.f };
        WolfTerrainPaint::parseTintRGB(active_s.mTint, srgb);
        if (mSlotTint)      { mSlotTint->setEnabled(active_has_tex); mSlotTint->set(LLColor4(srgb[0], srgb[1], srgb[2], 1.f), false, true); }
        if (mSlotTintReset) mSlotTintReset->setEnabled(active_has_tex && !active_s.mTint.empty());
        if (mSlotSolidBtn)  mSlotSolidBtn->setEnabled(true);
        F32 brgb[3] = { 1.f, 1.f, 1.f };
        const std::string bhex = WolfTerrainPaint::normaliseTint(gSavedSettings.getString("WolfTerrainPaintStrokeTint"));
        if (!bhex.empty()) WolfTerrainPaint::parseTintRGB(bhex, brgb);
        else { brgb[0] = srgb[0]; brgb[1] = srgb[1]; brgb[2] = srgb[2]; }
        if (mStrokeTint)      mStrokeTint->set(LLColor4(brgb[0], brgb[1], brgb[2], 1.f), false, true);
        if (mStrokeTintReset) mStrokeTintReset->setEnabled(!bhex.empty());
    }

    // Sync text mode controls
    {
        const std::string tstr = gSavedSettings.getString("WolfTerrainPaintTextString");
        const S32 tlen = (S32)utf8str_to_wstring(WolfTerrainPaint::sanitiseText(tstr)).size();
        if (mTextChars) mTextChars->setText(llformat("%d / %d chars", tlen, WolfTerrainPaint::TEXT_MAX_CHARS));
        if (mTextFont) mTextFont->setValue(WolfTerrainPaint::clampTextFont(gSavedSettings.getS32("WolfTerrainPaintTextFont")));
        F32 trgb[3] = { 0.96f, 0.94f, 0.90f };
        WolfTerrainPaint::parseTintRGB(gSavedSettings.getString("WolfTerrainPaintTextColour"), trgb);
        if (mTextColour) mTextColour->set(LLColor4(trgb[0], trgb[1], trgb[2], 1.f), false, true);
        const F32 th = WolfTerrainPaint::clampTextSize(gSavedSettings.getF32("WolfTerrainPaintTextSize"));
        if (mTextSizeSpin) mTextSizeSpin->set(th);
        if (mTextSize) mTextSize->setValue(llmin(th, 16.f));
        const std::string tfacing = gSavedSettings.getString("WolfTerrainPaintTextFacing");
        if (mTextFacing) mTextFacing->setValue(tfacing.empty() ? std::string("camera") : tfacing);
        if (mTextAngle)
        {
            mTextAngle->set(llclamp(gSavedSettings.getF32("WolfTerrainPaintTextAngle"), 0.f, 359.f));
            mTextAngle->setEnabled(tfacing == "custom");
        }
    }

    // Highlight active grass / flower / tree cards
    const S32 cur_gp = WolfTerrainPaint::clampGrassPreset(gSavedSettings.getS32("WolfTerrainPaintGrassPreset"));
    for (S32 g = 0; g < 5; ++g)
    {
        if (mGrassCard[g]) mGrassCard[g]->setToggleState(g == (mMode == MODE_GRASS ? cur_gp : mLastGrassPreset));
    }
    for (S32 f = 0; f < 8; ++f)
    {
        const S32 p = 5 + f;
        if (mFlowerCard[f]) mFlowerCard[f]->setToggleState(p == (mMode == MODE_FLOWERS ? cur_gp : mLastFlowerPreset));
    }
    const F32 gh = WolfTerrainPaint::clampGrassHeight(gSavedSettings.getF32("WolfTerrainPaintGrassHeight"));
    const F32 gd = WolfTerrainPaint::clampOpacity(gSavedSettings.getF32("WolfTerrainPaintGrassDensity"));
    if (mGrassHeight)   mGrassHeight->set(gh);
    if (mGrassDensity)  mGrassDensity->setValue(gd);
    if (mFlowerHeight)  mFlowerHeight->set(gh);
    if (mFlowerDensity) mFlowerDensity->setValue(gd);
    {
        F32 grgb[3] = { 1.f, 1.f, 1.f };
        WolfTerrainPaint::parseTintRGB(gSavedSettings.getString("WolfTerrainPaintGrassTint"), grgb);
        const LLColor4 gcol(grgb[0], grgb[1], grgb[2], 1.f);
        const LLUUID gtex(gSavedSettings.getString("WolfTerrainPaintGrassTex"));
        if (mGrassTint)  mGrassTint->set(gcol, false, true);
        if (mFlowerTint) mFlowerTint->set(gcol, false, true);
        if (mGrassTex)   mGrassTex->setImageAssetID(gtex);
        if (mFlowerTex)  mFlowerTex->setImageAssetID(gtex);
    }

    const S32 cur_tp = WolfTerrainPaint::clampTreePreset(gSavedSettings.getS32("WolfTerrainPaintTreePreset"));
    for (S32 t = 0; t < WolfTerrainPaint::TREE_PRESETS; ++t)
    {
        if (mTreeCard[t]) mTreeCard[t]->setToggleState(t == cur_tp);
    }
    {
        F32 trgb[3] = { 1.f, 1.f, 1.f };
        WolfTerrainPaint::parseTintRGB(gSavedSettings.getString("WolfTerrainPaintTreeTint"), trgb);
        if (mTreeTint)    mTreeTint->set(LLColor4(trgb[0], trgb[1], trgb[2], 1.f), false, true);
        if (mTreeTex)     mTreeTex->setImageAssetID(LLUUID(gSavedSettings.getString("WolfTerrainPaintTreeTex")));
        if (mTreeBarkTex) mTreeBarkTex->setImageAssetID(LLUUID(gSavedSettings.getString("WolfTerrainPaintTreeBarkTex")));
    }
    {
        const F32 bw = WolfTerrainPaint::clampWidth(gSavedSettings.getF32("WolfTerrainPaintBrushWidth"));
        if (mWidth)     mWidth->setValue(llmin(bw, 32.f));
        if (mWidthSpin) mWidthSpin->set(bw);
    }

    // Brush shape buttons
    const bool sq = gSavedSettings.getString("WolfTerrainPaintBrushShape") == "square";
    if (mShapeRound)  mShapeRound->setToggleState(!sq);
    if (mShapeSquare) mShapeSquare->setToggleState(sq);

    // Erase mode summary
    if (mEraseSummary)
    {
        if (ed->mStrokes.empty())
            mEraseSummary->setText(std::string("Nothing is painted in this region yet. Pick Textures, Grass, Flowers, Trees or Water above to start."));
        else
            mEraseSummary->setText(llformat("Current paint on %s:\n  • %d texture stroke%s  •  %d text stamp%s\n  • %d grass & %d flower bed%s\n  • %d tree stroke%s  •  %d water stream%s",
                                            r->mName.c_str(), n_tex, n_tex == 1 ? "" : "s",
                                            n_text, n_text == 1 ? "" : "s",
                                            n_grass, n_flowers, n_flowers == 1 ? "" : "s",
                                            n_trees, n_trees == 1 ? "" : "s",
                                            n_water, n_water == 1 ? "" : "s"));
    }

    updateModeVisibility();
    if (mEnabled) { mEnabled->set(ed->mEnabled); mEnabled->setEnabled(all); }
    if (mArm)
    {
        const bool is_armed = armed();
        mArm->setEnabled(ed->mEnabled);
        mArm->setToggleState(is_armed);
        if (mMode == MODE_ERASE)
            mArm->setLabel(is_armed ? "Eraser Active — Drag on Ground (Esc to Stop)" : "Start Erasing on Ground");
        else
            mArm->setLabel(is_armed ? llformat("Painting Active: %s (Esc to Stop)", activeBrushName().c_str())
                                    : llformat("Start Painting — %s", activeBrushName().c_str()));
    }
    if (mUndo)  mUndo->setEnabled(!ed->mStrokes.empty() || !mClearedStrokes.empty());
    if (mClear) mClear->setEnabled(!ed->mStrokes.empty());
    if (mSave)
    {
        mSave->setEnabled(!tp.saving());
        mSave->setLabel(ed->mDirty ? "Save to Region *" : "Save to Region");
    }
    if (mCount)
    {
        mCount->setText(llformat("%d stroke%s%s", (S32)ed->mStrokes.size(), ed->mStrokes.size() == 1 ? "" : "s", ed->mDirty ? " • Unsaved" : ""));
    }
    LLStringUtil::format_map_t args;
    args["[REGION]"] = r->mName;
    args["[STATE]"] = r->mStored ? llformat("v%d", r->mVersion) : std::string("unsaved region");
    if (mNote) mNote->setText(getString(all ? "str_note_all" : (overlay_known ? "str_note_parcel" : "str_note_no_overlay"), args));
}

void WolfPanelTerrainPaint::onTexture(S32 slot)
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed) return;
    const LLUUID id = mTex[slot]->getImageAssetID();
    if (id.isNull()) { onClearSlot(slot); return; }
    ed->mTextures[slot].mId = id;
    if (ed->mTextures[slot].mScale <= 0.f) ed->mTextures[slot].mScale = 4.f;
    mActiveTexSlot = slot;
    WolfTerrainPaint::instance().editPaletteChanged();
    setMode(MODE_TEXTURES, false);
    setStatus(llformat("Texture Slot %d set — ready to paint.", slot + 1), false);
    rebuild();
}

void WolfPanelTerrainPaint::onActiveTexScale()
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed || !mActiveTexScale || ed->mTextures[mActiveTexSlot].mId.isNull()) return;
    ed->mTextures[mActiveTexSlot].mScale = WolfTerrainPaint::clampScale(mActiveTexScale->get());
    mActiveTexScale->set(ed->mTextures[mActiveTexSlot].mScale);
    WolfTerrainPaint::instance().editPaletteChanged();
    rebuild();
}

void WolfPanelTerrainPaint::onClearSlot(S32 slot)
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed) return;
    S32 used = 0;
    for (const WolfTerrainPaint::Stroke& st : ed->mStrokes) if (st.mSlot == slot) ++used;
    if (used)
    {
        setStatus(llformat("Slot %d is under %d stroke%s — erase or undo them first.", slot + 1, used, used == 1 ? "" : "s"), true);
        if (mTex[slot]) mTex[slot]->setImageAssetID(ed->mTextures[slot].mId);
        return;
    }
    ed->mTextures[slot] = WolfTerrainPaint::Slot();
    WolfTerrainPaint::instance().editPaletteChanged();
    rebuild();
}

void WolfPanelTerrainPaint::onTexMode(bool world)
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed || ed->mTextures[mActiveTexSlot].mId.isNull()) { rebuild(); return; }
    ed->mTextures[mActiveTexSlot].mWorld = world;
    WolfTerrainPaint::instance().editPaletteChanged();
    setStatus(llformat("Slot %d now tiles %s.", mActiveTexSlot + 1, world ? "on the World Grid" : "along the Path"), false);
    rebuild();
}

void WolfPanelTerrainPaint::onSlotTint()
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed || !mSlotTint || ed->mTextures[mActiveTexSlot].mId.isNull()) return;
    const std::string hex = WolfTerrainPaint::colorToHex(mSlotTint->get());
    ed->mTextures[mActiveTexSlot].mTint = (hex == "#ffffff") ? std::string() : hex;
    WolfTerrainPaint::instance().editPaletteChanged();
    setStatus(llformat("Slot %d tint set to %s.", mActiveTexSlot + 1, hex.c_str()), false);
    rebuild();
}

void WolfPanelTerrainPaint::onSlotTintReset()
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed || ed->mTextures[mActiveTexSlot].mId.isNull()) return;
    ed->mTextures[mActiveTexSlot].mTint.clear();
    WolfTerrainPaint::instance().editPaletteChanged();
    setStatus(llformat("Slot %d tint reset to natural texture colour.", mActiveTexSlot + 1), false);
    rebuild();
}

void WolfPanelTerrainPaint::onSolidColourSlot()
{
    WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
    if (!ed) return;
    ed->mTextures[mActiveTexSlot].mId = IMG_WHITE;
    if (ed->mTextures[mActiveTexSlot].mScale <= 0.f) ed->mTextures[mActiveTexSlot].mScale = 4.f;
    if (ed->mTextures[mActiveTexSlot].mTint.empty())
    {
        const std::string cur = WolfTerrainPaint::normaliseTint(gSavedSettings.getString("WolfTerrainPaintStrokeTint"));
        if (!cur.empty() && cur != "#ffffff") ed->mTextures[mActiveTexSlot].mTint = cur;
    }
    WolfTerrainPaint::instance().editPaletteChanged();
    setMode(MODE_TEXTURES, false);
    setStatus(llformat("Slot %d set to Solid Colour — pick any colour with Slot Tint or Brush Colour!", mActiveTexSlot + 1), false);
    rebuild();
}

void WolfPanelTerrainPaint::onStrokeTint()
{
    if (!mStrokeTint) return;
    const std::string hex = WolfTerrainPaint::colorToHex(mStrokeTint->get());
    gSavedSettings.setString("WolfTerrainPaintStrokeTint", hex);
    setStatus(llformat("Brush colour set to %s (new strokes paint in this colour).", hex.c_str()), false);
    rebuild();
}

void WolfPanelTerrainPaint::onStrokeTintReset()
{
    gSavedSettings.setString("WolfTerrainPaintStrokeTint", "");
    setStatus("Brush colour reset to use the selected slot's colour.", false);
    rebuild();
}

void WolfPanelTerrainPaint::onSelectTexSlot(S32 slot)
{
    mActiveTexSlot = llclamp(slot, 0, WolfTerrainPaint::SLOTS - 1);
    setMode(MODE_TEXTURES, false);
    rebuild();
}

void WolfPanelTerrainPaint::onTextInputChanged()
{
    if (!mTextInput) return;
    const std::string raw = mTextInput->getText();
    gSavedSettings.setString("WolfTerrainPaintTextString", raw);
    if (mTextChars)
    {
        const S32 len = (S32)utf8str_to_wstring(WolfTerrainPaint::sanitiseText(raw)).size();
        mTextChars->setText(llformat("%d / %d chars", len, WolfTerrainPaint::TEXT_MAX_CHARS));
    }
}

void WolfPanelTerrainPaint::onTextFontChanged()
{
    if (!mTextFont) return;
    const S32 fi = WolfTerrainPaint::clampTextFont(mTextFont->getValue().asInteger());
    gSavedSettings.setS32("WolfTerrainPaintTextFont", fi);
    setStatus(llformat("Font set to %s.", WolfTerrainPaint::textFontDef(fi).mLabel), false);
}

void WolfPanelTerrainPaint::onTextSizeSlider()
{
    if (!mTextSize) return;
    const F32 h = WolfTerrainPaint::clampTextSize(mTextSize->getValueF32());
    gSavedSettings.setF32("WolfTerrainPaintTextSize", h);
    if (mTextSizeSpin) mTextSizeSpin->set(h);
}

void WolfPanelTerrainPaint::onTextSizeSpin()
{
    if (!mTextSizeSpin) return;
    const F32 h = WolfTerrainPaint::clampTextSize(mTextSizeSpin->get());
    gSavedSettings.setF32("WolfTerrainPaintTextSize", h);
    if (mTextSize) mTextSize->setValue(llmin(h, 16.f));
}

void WolfPanelTerrainPaint::onTextSizeChip(F32 h)
{
    const F32 ch = WolfTerrainPaint::clampTextSize(h);
    gSavedSettings.setF32("WolfTerrainPaintTextSize", ch);
    if (mTextSizeSpin) mTextSizeSpin->set(ch);
    if (mTextSize) mTextSize->setValue(llmin(ch, 16.f));
    setStatus(llformat("Letter height set to %.2f m.", ch), false);
}

void WolfPanelTerrainPaint::onTextColourChanged()
{
    if (!mTextColour) return;
    const std::string hex = WolfTerrainPaint::colorToHex(mTextColour->get());
    gSavedSettings.setString("WolfTerrainPaintTextColour", hex);
    setStatus(llformat("Text colour set to %s.", hex.c_str()), false);
}

void WolfPanelTerrainPaint::onTextColourPreset(const std::string& hex)
{
    const std::string norm = WolfTerrainPaint::normaliseTint(hex);
    if (norm.empty()) return;
    gSavedSettings.setString("WolfTerrainPaintTextColour", norm);
    F32 rgb[3] = { 1.f, 1.f, 1.f };
    WolfTerrainPaint::parseTintRGB(norm, rgb);
    if (mTextColour) mTextColour->set(LLColor4(rgb[0], rgb[1], rgb[2], 1.f), false, true);
    setStatus(llformat("Text colour set to %s.", norm.c_str()), false);
}

void WolfPanelTerrainPaint::onTextFacingChanged()
{
    if (!mTextFacing) return;
    const std::string facing = mTextFacing->getValue().asString();
    gSavedSettings.setString("WolfTerrainPaintTextFacing", facing.empty() ? std::string("camera") : facing);
    if (mTextAngle) mTextAngle->setEnabled(facing == "custom");
}

void WolfPanelTerrainPaint::onTextAngleChanged()
{
    if (!mTextAngle) return;
    const F32 deg = llclamp(mTextAngle->get(), 0.f, 359.f);
    gSavedSettings.setF32("WolfTerrainPaintTextAngle", deg);
}

void WolfPanelTerrainPaint::onWaterParam()
{
    if (mWaterLevel) gSavedSettings.setF32("WolfTerrainPaintWaterLevel", llclamp(mWaterLevel->get(), 0.f, 10.f));
    if (mWaterDepth) gSavedSettings.setF32("WolfTerrainPaintWaterDepth", llclamp(mWaterDepth->get(), 0.05f, 20.f));
}

void WolfPanelTerrainPaint::onWaterPreset(F32 level, F32 depth, const char* name)
{
    gSavedSettings.setF32("WolfTerrainPaintWaterLevel", level);
    gSavedSettings.setF32("WolfTerrainPaintWaterDepth", depth);
    if (mWaterLevel) mWaterLevel->set(level);
    if (mWaterDepth) mWaterDepth->set(depth);
    setMode(MODE_WATER, false);
    setStatus(llformat("Water preset: %s (height %.1f m, depth %.1f m).", name, level, depth), false);
}

void WolfPanelTerrainPaint::onGrassPresetCard(S32 preset)
{
    const S32 p = WolfTerrainPaint::clampGrassPreset(preset);
    const WolfTerrainPaint::GrassPresetDef& def = WolfTerrainPaint::grassPresetDef(p);
    if (p < 5) mLastGrassPreset = p;
    else mLastFlowerPreset = p;
    gSavedSettings.setS32("WolfTerrainPaintGrassPreset", p);
    gSavedSettings.setF32("WolfTerrainPaintGrassHeight", def.mDefaultHeight);
    gSavedSettings.setF32("WolfTerrainPaintGrassDensity", def.mDefaultDensity);
    if (mGrassHeight)   mGrassHeight->set(def.mDefaultHeight);
    if (mGrassDensity)  mGrassDensity->setValue(def.mDefaultDensity);
    if (mFlowerHeight)  mFlowerHeight->set(def.mDefaultHeight);
    if (mFlowerDensity) mFlowerDensity->setValue(def.mDefaultDensity);
    setMode(p < 5 ? MODE_GRASS : MODE_FLOWERS, false);
    rebuild();
    setStatus(llformat("%s selected (height %.2f m, density %d%%).", def.mName, def.mDefaultHeight, ll_round(def.mDefaultDensity * 100.f)), false);
}

void WolfPanelTerrainPaint::onGrassParam(bool from_flower)
{
    LLSpinCtrl* h = from_flower ? mFlowerHeight : mGrassHeight;
    LLSliderCtrl* d = from_flower ? mFlowerDensity : mGrassDensity;
    if (h)
    {
        const F32 hv = WolfTerrainPaint::clampGrassHeight(h->get());
        gSavedSettings.setF32("WolfTerrainPaintGrassHeight", hv);
        if (mGrassHeight)  mGrassHeight->set(hv);
        if (mFlowerHeight) mFlowerHeight->set(hv);
    }
    if (d)
    {
        const F32 dv = WolfTerrainPaint::clampOpacity(d->getValueF32());
        gSavedSettings.setF32("WolfTerrainPaintGrassDensity", dv);
        if (mGrassDensity)  mGrassDensity->setValue(dv);
        if (mFlowerDensity) mFlowerDensity->setValue(dv);
    }
}

void WolfPanelTerrainPaint::onGrassTint(bool from_flower)
{
    LLColorSwatchCtrl* sw = from_flower ? mFlowerTint : mGrassTint;
    if (!sw) return;
    const std::string hex = WolfTerrainPaint::colorToHex(sw->get());
    gSavedSettings.setString("WolfTerrainPaintGrassTint", (hex == "#ffffff") ? std::string() : hex);
    const LLColor4 c = sw->get();
    if (mGrassTint)  mGrassTint->set(c, false, true);
    if (mFlowerTint) mFlowerTint->set(c, false, true);
    setStatus(llformat("Grass/flower colour tint set to %s.", hex.c_str()), false);
}

void WolfPanelTerrainPaint::onGrassTintReset()
{
    gSavedSettings.setString("WolfTerrainPaintGrassTint", "");
    if (mGrassTint)  mGrassTint->set(LLColor4::white, false, true);
    if (mFlowerTint) mFlowerTint->set(LLColor4::white, false, true);
    setStatus("Grass/flower tint reset to natural preset colour.", false);
}

void WolfPanelTerrainPaint::onGrassTex(bool from_flower)
{
    LLTextureCtrl* tc = from_flower ? mFlowerTex : mGrassTex;
    if (!tc) return;
    const LLUUID id = tc->getImageAssetID();
    gSavedSettings.setString("WolfTerrainPaintGrassTex", id.notNull() ? id.asString() : std::string());
    if (mGrassTex)  mGrassTex->setImageAssetID(id);
    if (mFlowerTex) mFlowerTex->setImageAssetID(id);
    setStatus(id.notNull() ? "Custom grass/flower texture set." : "Using preset grass/flower atlas.", false);
}

void WolfPanelTerrainPaint::onGrassTexReset()
{
    gSavedSettings.setString("WolfTerrainPaintGrassTex", "");
    if (mGrassTex)  mGrassTex->setImageAssetID(LLUUID::null);
    if (mFlowerTex) mFlowerTex->setImageAssetID(LLUUID::null);
    setStatus("Using preset grass/flower atlas.", false);
}

void WolfPanelTerrainPaint::onTreePresetCard(S32 preset)
{
    const S32 p = WolfTerrainPaint::clampTreePreset(preset);
    const WolfTerrainPaint::TreePresetDef& def = WolfTerrainPaint::treePresetDef(p);
    gSavedSettings.setS32("WolfTerrainPaintTreePreset", p);
    gSavedSettings.setF32("WolfTerrainPaintTreeHeight", def.mDefaultHeight);
    gSavedSettings.setF32("WolfTerrainPaintTreeDensity", def.mDefaultDensity);
    if (mTreeHeight)  mTreeHeight->set(def.mDefaultHeight);
    if (mTreeDensity) mTreeDensity->setValue(def.mDefaultDensity);
    setMode(MODE_TREES, false);
    rebuild();
    setStatus(llformat("%s selected (height %.1f m, density %d%%). Click once for 1 tree, or drag for woodland.",
                       def.mName, def.mDefaultHeight, ll_round(def.mDefaultDensity * 100.f)), false);
}

void WolfPanelTerrainPaint::onTreeParam()
{
    if (mTreeHeight) gSavedSettings.setF32("WolfTerrainPaintTreeHeight", WolfTerrainPaint::clampTreeHeight(mTreeHeight->get()));
    if (mTreeDensity) gSavedSettings.setF32("WolfTerrainPaintTreeDensity", WolfTerrainPaint::clampOpacity(mTreeDensity->getValueF32()));
}

void WolfPanelTerrainPaint::onTreeTint()
{
    if (!mTreeTint) return;
    const std::string hex = WolfTerrainPaint::colorToHex(mTreeTint->get());
    gSavedSettings.setString("WolfTerrainPaintTreeTint", (hex == "#ffffff") ? std::string() : hex);
    setStatus(llformat("Tree canopy tint set to %s.", hex.c_str()), false);
}

void WolfPanelTerrainPaint::onTreeTintReset()
{
    gSavedSettings.setString("WolfTerrainPaintTreeTint", "");
    if (mTreeTint) mTreeTint->set(LLColor4::white, false, true);
    setStatus("Tree canopy tint reset to natural preset colour.", false);
}

void WolfPanelTerrainPaint::onTreeTex()
{
    if (!mTreeTex) return;
    const LLUUID id = mTreeTex->getImageAssetID();
    gSavedSettings.setString("WolfTerrainPaintTreeTex", id.notNull() ? id.asString() : std::string());
    setStatus(id.notNull() ? "Custom tree leaf texture set." : "Using preset tree leaf atlas.", false);
}

void WolfPanelTerrainPaint::onTreeBarkTex()
{
    if (!mTreeBarkTex) return;
    const LLUUID id = mTreeBarkTex->getImageAssetID();
    gSavedSettings.setString("WolfTerrainPaintTreeBarkTex", id.notNull() ? id.asString() : std::string());
    setStatus(id.notNull() ? "Custom tree bark texture set." : "Using preset bark textures.", false);
}

void WolfPanelTerrainPaint::onTreeTexReset()
{
    gSavedSettings.setString("WolfTerrainPaintTreeTex", "");
    gSavedSettings.setString("WolfTerrainPaintTreeBarkTex", "");
    if (mTreeTex)     mTreeTex->setImageAssetID(LLUUID::null);
    if (mTreeBarkTex) mTreeBarkTex->setImageAssetID(LLUUID::null);
    setStatus("Using preset tree leaf and bark textures.", false);
}

void WolfPanelTerrainPaint::onWidth()
{
    if (!mWidth) return;
    const F32 cw = WolfTerrainPaint::clampWidth(mWidth->getValueF32());
    gSavedSettings.setF32("WolfTerrainPaintBrushWidth", cw);
    if (mWidthSpin) mWidthSpin->set(cw);
}

void WolfPanelTerrainPaint::onWidthSpin()
{
    if (!mWidthSpin) return;
    const F32 cw = WolfTerrainPaint::clampWidth(mWidthSpin->get());
    gSavedSettings.setF32("WolfTerrainPaintBrushWidth", cw);
    if (mWidth) mWidth->setValue(llmin(cw, 32.f));
}

void WolfPanelTerrainPaint::onWidthChip(F32 w)
{
    const F32 cw = WolfTerrainPaint::clampWidth(w);
    gSavedSettings.setF32("WolfTerrainPaintBrushWidth", cw);
    if (mWidth)     mWidth->setValue(llmin(cw, 32.f));
    if (mWidthSpin) mWidthSpin->set(cw);
    setStatus(cw < 1.f ? llformat("Brush width set to %.2f m (fine detail).", cw) : llformat("Brush width set to %.0f m.", cw), false);
}

void WolfPanelTerrainPaint::onShapeBtn(bool square)
{
    gSavedSettings.setString("WolfTerrainPaintBrushShape", square ? "square" : "round");
    if (mShapeRound)  mShapeRound->setToggleState(!square);
    if (mShapeSquare) mShapeSquare->setToggleState(square);
    setStatus(square ? "Square brush: north-aligned square matching the region grid. Water still follows your line."
                     : "Round brush: smooth circle as wide as the brush.", false);
}

void WolfPanelTerrainPaint::onTransparency()
{
    if (mTransparency) gSavedSettings.setF32("WolfTerrainPaintBrushTransparency", llclamp(mTransparency->getValueF32(), 0.f, 90.f));
}

void WolfPanelTerrainPaint::onArm()
{
    LLToolset* ts = LLToolMgr::getInstance()->getCurrentToolset();
    if (!ts) return;
    if (armed())
    {
        ts->selectTool(LLToolCompTranslate::getInstance());
        setStatus("", false);
    }
    else
    {
        WolfTerrainPaint::Edit* ed = WolfTerrainPaint::instance().beginEdit();
        if (!ed) { setStatus(getString("str_off_grid"), true); return; }
        if (!ed->mEnabled) { setStatus("Tick \"Show ground paint in region\" before painting.", true); return; }
        ts->selectTool(WolfToolTerrainPaint::getInstance());
        setStatus(getString("str_armed"), false);
    }
    refresh();
}

void WolfPanelTerrainPaint::onEnabled()
{
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    WolfTerrainPaint::Edit* ed = tp.beginEdit();
    if (!ed) return;
    ed->mEnabled = mEnabled->get();
    if (!ed->mEnabled && armed()) onArm();
    tp.editChanged();
    setStatus(ed->mEnabled ? "Showing ground paint — Save to keep it." : "Ground paint hidden (kept, not shown) — Save to keep it.", false);
    rebuild();
}

void WolfPanelTerrainPaint::onUndo()
{
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    WolfTerrainPaint::Edit* ed = tp.edit();
    if (!ed) return;
    if (!ed->mStrokes.empty())
    {
        ed->mStrokes.pop_back();
        tp.editChanged();
        setStatus("Last stroke removed.", false);
        rebuild();
    }
    else if (!mClearedStrokes.empty())
    {
        const S32 n = (S32)mClearedStrokes.size();
        ed->mStrokes = std::move(mClearedStrokes);
        mClearedStrokes.clear();
        tp.editChanged();
        setStatus(llformat("Restored %d cleared stroke%s.", n, n == 1 ? "" : "s"), false);
        rebuild();
    }
}

void WolfPanelTerrainPaint::onClear()
{
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    WolfTerrainPaint::Edit* ed = tp.edit();
    if (!ed || ed->mStrokes.empty()) return;
    const S32 n = (S32)ed->mStrokes.size();
    mClearedStrokes = ed->mStrokes;
    ed->mStrokes.clear();
    tp.editChanged();
    setStatus(llformat("Cleared %d stroke%s — press Undo to bring them back, or Save to keep.", n, n == 1 ? "" : "s"), false);
    rebuild();
}

void WolfPanelTerrainPaint::onRevert()
{
    if (armed()) onArm();
    mClearedStrokes.clear();
    WolfTerrainPaint::instance().endEdit();
    mShownVersion = -1;
    refresh();
    setStatus("Reverted to the saved paint.", false);
}

void WolfPanelTerrainPaint::onSave()
{
    if (armed()) onArm();
    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    setStatus(getString("str_saving"), false);
    mWasSaving = true;
    if (mSave) mSave->setEnabled(false);
    tp.save();
}
