/**
 * @file wolfterraingrass.cpp
 * @brief WolfViewer: painted photorealistic 3D photogrammetry mesh grass on terrain strokes (WolfTerrainPaint t = -3).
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
#include "wolfterraingrass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <set>

#include "llagent.h"
#include "llagentcamera.h"
#include "llcharacter.h"
#include "lldir.h"
#include "llenvironment.h"
#include "llframetimer.h"
#include "llgl.h"
#include "llglslshader.h"
#include "llimage.h"
#include "llrender.h"
#include "llsurface.h"
#include "llsurfacepatch.h"
#include "lltimer.h"
#include "llvertexbuffer.h"
#include "llviewercamera.h"
#include "llviewerregion.h"
#include "llviewershadermgr.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include "llvoavatar.h"
#include "llwind.h"
#include "llworld.h"
#include "wolfdryvolumes.h"
#include "wolfgrid.h"
#include "wolfhurricane.h"
#include "wolfregionweather.h"
#include "wolfweather.h"

namespace
{
    constexpr F32 TAU = 6.2831853f;
    constexpr U32 BATCH_MAX_VERTS = 58000;

    inline F32 smoothstepf(F32 a, F32 b, F32 x)
    {
        const F32 t = llclamp((x - a) / (b - a), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    }

    // Splitmix64 finalizer matching wolfundersea.cpp & terrain_paint_grass.js
    inline U64 mix64(U64 x)
    {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    }

    inline U64 hash2(S64 a, S64 b, U64 salt)
    {
        return mix64((U64)a ^ mix64((U64)b ^ mix64(salt)));
    }

    inline F32 unit(U64 h)
    {
        return (F32)((h >> 40) & 0xFFFFFFULL) / 16777216.f;
    }

    inline F32 value_noise2(F32 x, F32 y, U64 salt)
    {
        const F32 fx = floorf(x), fy = floorf(y);
        const S64 ix = (S64)fx, iy = (S64)fy;
        F32 tx = x - fx, ty = y - fy;
        tx = tx * tx * (3.f - 2.f * tx);
        ty = ty * ty * (3.f - 2.f * ty);
        const F32 v00 = unit(hash2(ix,     iy,     salt));
        const F32 v10 = unit(hash2(ix + 1, iy,     salt));
        const F32 v01 = unit(hash2(ix,     iy + 1, salt));
        const F32 v11 = unit(hash2(ix + 1, iy + 1, salt));
        const F32 nx0 = v00 + (v10 - v00) * tx;
        const F32 nx1 = v01 + (v11 - v01) * tx;
        return nx0 + (nx1 - nx0) * ty;
    }

    struct Rng
    {
        U64 mS = 0;
        explicit Rng(U64 seed) : mS(seed) {}
        F32 next() { mS = mix64(mS); return unit(mS); }
        F32 range(F32 lo, F32 hi) { return lo + (hi - lo) * next(); }
        S32 irange(S32 lo, S32 hi) { return lo + llmin(hi - lo, (S32)(next() * (F32)(hi - lo + 1))); }
    };

    inline F32 point_seg_d2(F32 x, F32 y, F32 sx, F32 sy, F32 ex, F32 ey)
    {
        const F32 vx = ex - sx, vy = ey - sy, l2 = vx * vx + vy * vy;
        F32 t = l2 > 1e-9f ? ((x - sx) * vx + (y - sy) * vy) / l2 : 0.f;
        t = llclamp(t, 0.f, 1.f);
        const F32 qx = x - (sx + t * vx), qy = y - (sy + t * vy);
        return qx * qx + qy * qy;
    }

    inline F32 square_seg_dist(F32 rx, F32 ry, F32 dx, F32 dy)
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

    /** Distance from region point (x,y) to a stroke polyline, matching WolfTerrainPaint raster rules. */
    F32 stroke_dist(const WolfTerrainPaint::Stroke& s, F32 x, F32 y, bool force_round)
    {
        const size_t n = s.mPoints.size();
        if (n < 2) return 1e9f;
        const bool sq = !force_round && s.mSquare;
        if (n == 2)
        {
            const F32 rx = x - s.mPoints[0], ry = y - s.mPoints[1];
            return sq ? llmax(fabsf(rx), fabsf(ry)) : sqrtf(rx * rx + ry * ry);
        }
        F32 best = 1e9f;
        for (size_t k = 2; k + 1 < n; k += 2)
        {
            const F32 x0 = s.mPoints[k - 2], y0 = s.mPoints[k - 1];
            const F32 x1 = s.mPoints[k],     y1 = s.mPoints[k + 1];
            const F32 d = sq ? square_seg_dist(x - x0, y - y0, x1 - x0, y1 - y0)
                             : sqrtf(point_seg_d2(x, y, x0, y0, x1, y1));
            if (d < best) best = d;
        }
        return best;
    }

    bool read_file_bytes(const std::string& path, std::vector<U8>& out)
    {
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f.is_open()) return false;
        const std::streamsize sz = f.tellg();
        if (sz <= 0 || sz > 64 * 1024 * 1024) return false;
        out.resize((size_t)sz);
        f.seekg(0, std::ios::beg);
        return (bool)f.read(reinterpret_cast<char*>(out.data()), sz);
    }

    LLPointer<LLViewerTexture> load_texture(const std::string& path, const std::string& mime, bool require_alpha)
    {
        std::vector<U8> bytes;
        if (!read_file_bytes(path, bytes))
        {
            LL_WARNS("WolfTerrainGrass") << "could not read grass texture: " << path << LL_ENDL;
            return nullptr;
        }
        LLPointer<LLImageFormatted> img = LLImageFormatted::loadFromMemory(bytes.data(), (U32)bytes.size(), mime);
        if (img.isNull() || img->getWidth() <= 0 || img->getHeight() <= 0)
        {
            LL_WARNS("WolfTerrainGrass") << "could not parse grass image header: " << path << LL_ENDL;
            return nullptr;
        }
        LLPointer<LLImageRaw> raw = new LLImageRaw;
        if (!img->decode(raw, 0.f) || raw->isBufferInvalid() || raw->getWidth() <= 0 || raw->getHeight() <= 0)
        {
            LL_WARNS("WolfTerrainGrass") << "could not decode grass image: " << path << LL_ENDL;
            return nullptr;
        }
        if (require_alpha && raw->getComponents() != 4)
        {
            LL_WARNS("WolfTerrainGrass") << "expected 4-component RGBA grass atlas, got " << (S32)raw->getComponents() << LL_ENDL;
            return nullptr;
        }
        LLPointer<LLViewerTexture> tex = LLViewerTextureManager::getLocalTexture(raw.get(), true);
        if (tex.notNull())
        {
            tex->setAddressMode(LLTexUnit::TAM_CLAMP);
        }
        return tex;
    }

    struct GV
    {
        LLVector3 mP, mN;
        LLVector4a mT;
        LLVector2 mUV, mSway;
        LLColor4U mC;
    };

    inline LLColor4U to_col(F32 r, F32 g, F32 b, U8 a)
    {
        return LLColor4U((U8)(llclamp(r, 0.f, 1.f) * 255.f),
                         (U8)(llclamp(g, 0.f, 1.f) * 255.f),
                         (U8)(llclamp(b, 0.f, 1.f) * 255.f),
                         a);
    }

    inline LLVector2 encode_sway(F32 flex_m, F32 tip01, F32 phase01)
    {
        const S32 pct = llclamp((S32)roundf(tip01 * 100.f), 0, 100);
        return LLVector2(llmax(0.f, flex_m), (F32)pct + llclamp(phase01, 0.f, 0.995f));
    }

    // Multiplicative tints over calibrated Poly Haven photographic diffuse textures
    struct PresetVis
    {
        F32 mBase[3];
        F32 mTip[3];
        S32 mMaxClumpsPerSqM;
        F32 mXyScale;
        F32 mTurfThresh;
        F32 mSwayScale;
        U8 mGloss;
    };

    const PresetVis PRESET_VIS[WolfTerrainPaint::GRASS_PRESETS] = {
        // 0: Lawn — stationary manicured Grass005 turf core + dense upright 3D mowed blade fringe
        { {1.08f, 1.08f, 1.08f}, {1.26f, 1.26f, 1.26f}, 10, 1.00f, 0.30f, 0.0f,   56 },
        // 1: Meadow — dense interlocking 3D green tufts + whisper-gentle breeze (no flat carpet edges)
        { {1.08f, 1.08f, 1.08f}, {1.26f, 1.26f, 1.26f}, 22, 1.35f, 2.00f, 0.012f, 52 },
        // 2: Tall Wild — mixed green/dry 3D tufts + gentle sway (no flat carpet edges)
        { {1.08f, 1.08f, 1.08f}, {1.26f, 1.26f, 1.26f}, 18, 0.95f, 2.00f, 0.020f, 48 },
        // 3: Wildflowers (Mixed) — lush 3D meadow tufts + multi-species wildflowers
        { {1.08f, 1.08f, 1.08f}, {1.26f, 1.26f, 1.26f}, 20, 1.25f, 2.00f, 0.012f, 54 },
        // 4: Dry Reeds — bare earth + tall sunlit golden dry tufts & stalks
        { {1.08f, 1.08f, 1.08f}, {1.26f, 1.26f, 1.26f}, 16, 0.80f, 2.00f, 0.024f, 40 },
        // 5: Dandelions & Puffballs
        { {1.02f, 1.06f, 0.98f}, {1.14f, 1.16f, 1.12f}, 12, 1.32f, 2.00f, 0.014f, 54 },
        // 6: Flame Gazanias
        { {1.04f, 1.02f, 0.98f}, {1.16f, 1.12f, 1.08f}, 12, 1.34f, 2.00f, 0.012f, 56 },
        // 7: Periwinkle & Bluebells
        { {1.00f, 1.04f, 1.06f}, {1.10f, 1.14f, 1.20f}, 12, 1.36f, 2.00f, 0.014f, 58 },
        // 8: Lavender & Heather
        { {1.02f, 1.02f, 1.06f}, {1.12f, 1.10f, 1.18f}, 12, 1.28f, 2.00f, 0.016f, 52 },
        // 9: Poppies & Daisies
        { {1.04f, 1.02f, 1.02f}, {1.18f, 1.12f, 1.12f}, 12, 1.30f, 2.00f, 0.018f, 54 },
        // 10: Roses & Garden Blooms
        { {1.04f, 1.04f, 1.04f}, {1.16f, 1.14f, 1.16f}, 12, 1.30f, 2.00f, 0.012f, 58 },
        // 11: Spring Tulips & Lilies
        { {1.04f, 1.04f, 1.04f}, {1.18f, 1.16f, 1.16f}, 12, 1.28f, 2.00f, 0.013f, 58 },
        // 12: Tall Sunflowers
        { {1.04f, 1.04f, 0.98f}, {1.18f, 1.16f, 1.08f}, 9,  1.05f, 2.00f, 0.022f, 52 },
    };

    struct StrokeBox
    {
        const WolfTerrainPaint::Stroke* mS = nullptr;
        F32 mMinX = 0.f, mMinY = 0.f, mMaxX = 0.f, mMaxY = 0.f;
    };

    /** Evaluate chronological paint/erase coverage and active grass preset at region (px, py). */
    void eval_paint_at(F32 px, F32 py, const std::vector<StrokeBox>& local,
                       F32& cov, S32& preset, F32& height_m, F32& density, std::string& tint)
    {
        cov = 0.f;
        preset = 1;
        height_m = 0.42f;
        density = 0.75f;
        tint.clear();

        for (const auto& sb : local)
        {
            if (px < sb.mMinX || px > sb.mMaxX || py < sb.mMinY || py > sb.mMaxY) continue;
            const WolfTerrainPaint::Stroke& s = *sb.mS;
            const F32 R = WolfTerrainPaint::clampWidth(s.mWidth) * 0.5f;
            const F32 fe = llclamp(R * 0.20f, 0.25f, 1.5f);
            const F32 d = stroke_dist(s, px, py, s.mSlot == -2);
            if (d >= R) continue;
            const F32 f = smoothstepf(R, R - fe, d);

            if (s.mSlot == -3)
            {
                preset = WolfTerrainPaint::clampGrassPreset(s.mGrassPreset);
                height_m = WolfTerrainPaint::clampGrassHeight(s.mGrassHeight);
                density = WolfTerrainPaint::clampOpacity(s.mOpacity);
                tint = s.mGrassTint;
                cov = llmax(cov * (1.f - f), f);
            }
            else if (s.mSlot == -1)
            {
                cov *= (1.f - f * WolfTerrainPaint::clampOpacity(s.mOpacity));
            }
            else if (s.mSlot == -2)
            {
                if (d <= R - 0.1f) cov = 0.f;
            }
            else if (s.mSlot == -4)
            {
                continue;   // painted trees live in their own layer and do not cut grass underneath
            }
            else
            {
                const F32 cut = f * WolfTerrainPaint::clampOpacity(s.mOpacity);
                if (cut > 0.35f) cov *= (1.f - cut);
            }
        }
    }

    StrokeBox make_stroke_box(const WolfTerrainPaint::Stroke& s)
    {
        StrokeBox sb;
        sb.mS = &s;
        const F32 pad = WolfTerrainPaint::clampWidth(s.mWidth) * 0.5f + 0.5f;
        F32 x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (size_t k = 0; k + 1 < s.mPoints.size(); k += 2)
        {
            x0 = llmin(x0, s.mPoints[k]);     x1 = llmax(x1, s.mPoints[k]);
            y0 = llmin(y0, s.mPoints[k + 1]); y1 = llmax(y1, s.mPoints[k + 1]);
        }
        sb.mMinX = x0 - pad; sb.mMinY = y0 - pad;
        sb.mMaxX = x1 + pad; sb.mMaxY = y1 + pad;
        return sb;
    }

    struct MeshBatchData
    {
        std::vector<GV> mVerts;
        std::vector<U16> mIndices;
    };

    /** Stamp a real Z-up photogrammetry clump prototype into a batch with slope alignment, Root AO & tangents. */
    void stamp_proto(std::vector<MeshBatchData>& batches,
                     const WolfTerrainGrass::MeshProto& proto,
                     const LLVector3& root,
                     F32 yaw,
                     F32 xy_scale,
                     F32 z_scale,
                     const LLVector3& surf_normal,
                     F32 phase,
                     const F32 base_rgb[3],
                     const F32 tip_rgb[3],
                     F32 shade_var,
                     F32 sway_scale,
                     U8 gloss_u8)
    {
        if (proto.mVerts.empty() || proto.mIndices.empty()) return;
        if (batches.empty() || (batches.back().mVerts.size() + proto.mVerts.size()) > BATCH_MAX_VERTS)
        {
            batches.emplace_back();
            batches.back().mVerts.reserve(16384);
            batches.back().mIndices.reserve(24576);
        }
        MeshBatchData& b = batches.back();
        const U32 vbase = (U32)b.mVerts.size();

        // Terrain-blended clump basis (right-handed: fwd = X, right = up x fwd = Y, up = Z)
        LLVector3 up(surf_normal.mV[VX] * 0.35f, surf_normal.mV[VY] * 0.35f, surf_normal.mV[VZ] * 0.35f + 0.65f);
        up.normVec();
        LLVector3 fwd(cosf(yaw), sinf(yaw), 0.f);
        fwd = fwd - up * (fwd * up);
        if (fwd.lengthSquared() < 1e-4f) fwd.set(1.f, 0.f, 0.f);
        fwd.normVec();
        const LLVector3 right = up % fwd;

        const F32 inv_xy = 1.f / llmax(xy_scale, 0.05f);
        const F32 inv_z  = 1.f / llmax(z_scale, 0.05f);

        for (const auto& pv : proto.mVerts)
        {
            const F32 px = pv.mPx * xy_scale;
            const F32 py = pv.mPy * xy_scale;
            const F32 pz = pv.mPz * z_scale;
            const LLVector3 wp = root + fwd * px + right * py + up * pz;

            // Normal transforms by inverse-transpose of anisotropic scale
            LLVector3 wn = fwd * (pv.mNx * inv_xy) + right * (pv.mNy * inv_xy) + up * (pv.mNz * inv_z);
            if (wn.lengthSquared() > 1e-6f) wn.normVec();
            else wn = up;

            // Tangent transforms directly, then Gram-Schmidt orthogonalized to wn
            LLVector3 wt = fwd * (pv.mTx * xy_scale) + right * (pv.mTy * xy_scale) + up * (pv.mTz * z_scale);
            wt = wt - wn * (wn * wt);
            if (wt.lengthSquared() > 1e-6f) wt.normVec();
            else
            {
                wt = (fabsf(wn.mV[VX]) < 0.8f ? LLVector3::x_axis : LLVector3::y_axis) % wn;
                wt.normVec();
            }
            LLVector4a tan4;
            tan4.set(wt.mV[VX], wt.mV[VY], wt.mV[VZ], pv.mTw);

            const F32 tip01 = llclamp(pv.mPz, 0.f, 1.f);
            // Gentle Root AO grounds clumps without crushing brightness
            const F32 ao = (0.72f + 0.32f * smoothstepf(0.f, 0.35f, tip01)) * shade_var;
            const LLColor4U col = to_col(
                (base_rgb[0] + (tip_rgb[0] - base_rgb[0]) * tip01) * ao,
                (base_rgb[1] + (tip_rgb[1] - base_rgb[1]) * tip01) * ao,
                (base_rgb[2] + (tip_rgb[2] - base_rgb[2]) * tip01) * ao,
                gloss_u8);

            const F32 flex_m = pz * tip01 * sway_scale;
            b.mVerts.push_back({ wp, wn, tan4, LLVector2(pv.mU, pv.mV), encode_sway(flex_m, tip01, phase), col });
        }
        for (U16 idx : proto.mIndices)
        {
            b.mIndices.push_back((U16)(vbase + idx));
        }
    }
}

size_t WolfTerrainGrass::ChunkKeyHash::operator()(const ChunkKey& k) const
{
    return (size_t)(k.mHandle ^ hash2((S64)k.mCx, (S64)k.mCy, 0x67A5501ULL));
}

WolfTerrainGrass::WolfTerrainGrass() {}
WolfTerrainGrass::~WolfTerrainGrass() {}

void WolfTerrainGrass::reset()
{
    mChunks.clear();
    mRegionStrokes.clear();
    mActive = false;
}

bool WolfTerrainGrass::loadAssets()
{
    if (mAssetsReady) return true;
    if (mAssetsTried) return false;
    mAssetsTried = true;

    const std::string bin_path  = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "wolfgrass", "grass_meshes.bin");
    const std::string diff_path = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "wolfgrass", "grass_diff.png");
    const std::string norm_path = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "wolfgrass", "grass_norm.jpg");

    std::vector<U8> bin;
    if (!read_file_bytes(bin_path, bin) || bin.size() < 16)
    {
        LL_WARNS("WolfTerrainGrass") << "could not read grass_meshes.bin: " << bin_path << LL_ENDL;
        return false;
    }

    auto rd_u32 = [&](size_t& off) -> U32
    {
        U32 v = 0;
        std::memcpy(&v, bin.data() + off, 4);
        off += 4;
        return v;
    };
    auto rd_f32 = [&](size_t& off) -> F32
    {
        F32 v = 0.f;
        std::memcpy(&v, bin.data() + off, 4);
        off += 4;
        return v;
    };

    if (std::memcmp(bin.data(), "WGR1", 4) != 0)
    {
        LL_WARNS("WolfTerrainGrass") << "bad WGR1 magic in " << bin_path << LL_ENDL;
        return false;
    }
    size_t off = 4;
    const U32 ver = rd_u32(off);
    const U32 count = rd_u32(off);
    off += 4;   // reserved
    if (ver != 1 || count == 0 || count > 64)
    {
        LL_WARNS("WolfTerrainGrass") << "invalid WGR1 header ver=" << ver << " count=" << count << LL_ENDL;
        return false;
    }

    mProtos.clear();
    for (auto& gp : mGroupProtos) gp.clear();

    for (U32 i = 0; i < count; ++i)
    {
        if (off + 20 > bin.size()) { mProtos.clear(); return false; }
        MeshProto mp;
        mp.mGroup    = rd_u32(off);
        const U32 vc = rd_u32(off);
        const U32 ic = rd_u32(off);
        mp.mNaturalH = rd_f32(off);
        mp.mNaturalR = rd_f32(off);

        const size_t vbytes = (size_t)vc * sizeof(ProtoVert);
        const size_t ibytes = (size_t)ic * sizeof(U16);
        const size_t pad = (ic & 1) ? 2 : 0;
        if (off + vbytes + ibytes + pad > bin.size() || vc == 0 || ic == 0)
        {
            mProtos.clear();
            return false;
        }
        mp.mVerts.resize(vc);
        std::memcpy(mp.mVerts.data(), bin.data() + off, vbytes);
        off += vbytes;
        mp.mIndices.resize(ic);
        std::memcpy(mp.mIndices.data(), bin.data() + off, ibytes);
        off += ibytes + pad;

        const U32 idx = (U32)mProtos.size();
        if (mp.mGroup < (U32)GROUP_COUNT) mGroupProtos[mp.mGroup].push_back(idx);
        mProtos.push_back(std::move(mp));
    }

    mDiffAtlas = load_texture(diff_path, "image/png", true);
    mNormAtlas = load_texture(norm_path, "image/jpeg", false);
    mAssetsReady = !mProtos.empty() && mDiffAtlas.notNull() && mNormAtlas.notNull();
    if (mAssetsReady)
    {
        LL_INFOS("WolfTerrainGrass") << "loaded " << mProtos.size() << " CC0 Poly Haven grass mesh prototypes" << LL_ENDL;
    }
    return mAssetsReady;
}

void WolfTerrainGrass::idle()
{
    if (!WolfGrid::showsWolfRegion())
    {
        if (!mChunks.empty() || !mRegionStrokes.empty()) reset();
        return;
    }
    LLViewerRegion* agent_rgn = gAgent.getRegion();
    if (!agent_rgn) return;

    const F64 now = LLFrameTimer::getElapsedSeconds();
    const LLVector3 cam = LLViewerCamera::getInstance()->getOrigin();
    if (mHasLastCam && (cam - mLastCam).length() > TELEPORT_M)
    {
        mChunks.clear();
    }
    mLastCam = cam;
    mHasLastCam = true;

    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    bool any_grass_world = false;
    std::set<U64> alive;
    for (LLViewerRegion* rgn : LLWorld::getInstance()->getRegionList())
    {
        if (!rgn || !rgn->isAlive()) continue;
        const U64 h = rgn->getHandle();
        alive.insert(h);
        std::vector<WolfTerrainPaint::Stroke> strokes;
        std::string sig;
        bool enabled = false;
        const bool ok = tp.activeStrokesFor(h, strokes, sig, enabled);
        bool has_grass = false;
        if (ok && enabled)
        {
            for (const auto& s : strokes)
            {
                if (s.mSlot == -3) { has_grass = true; break; }
            }
        }
        RegionStrokes& rs = mRegionStrokes[h];
        if (rs.mSig != sig || rs.mEnabled != enabled || rs.mHasGrass != has_grass)
        {
            rs.mSig = sig;
            rs.mEnabled = enabled;
            rs.mHasGrass = has_grass;
            rs.mStrokes = has_grass ? std::move(strokes) : std::vector<WolfTerrainPaint::Stroke>();
            for (auto& kv : mChunks)
            {
                if (kv.first.mHandle == h) kv.second.mDirty = true;
            }
        }
        if (rs.mHasGrass) any_grass_world = true;
    }
    for (auto it = mRegionStrokes.begin(); it != mRegionStrokes.end();)
    {
        if (alive.count(it->first) == 0) it = mRegionStrokes.erase(it);
        else ++it;
    }

    // Evict chunks from vanished regions, beyond KEEP_R, or stale
    for (auto it = mChunks.begin(); it != mChunks.end();)
    {
        const Chunk& c = it->second;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(c.mHandle);
        if (!rgn || !rgn->isAlive() || !mRegionStrokes[c.mHandle].mHasGrass)
        {
            it = mChunks.erase(it);
            continue;
        }
        const LLVector3 orig = rgn->getOriginAgent();
        const F32 x0 = orig.mV[VX] + (F32)c.mCx * CHUNK_M;
        const F32 y0 = orig.mV[VY] + (F32)c.mCy * CHUNK_M;
        const F32 dx = llmax(0.f, llmax(x0 - cam.mV[VX], cam.mV[VX] - (x0 + CHUNK_M)));
        const F32 dy = llmax(0.f, llmax(y0 - cam.mV[VY], cam.mV[VY] - (y0 + CHUNK_M)));
        if (sqrtf(dx * dx + dy * dy) > KEEP_R || (now - c.mLastWanted > IDLE_RELEASE_S))
        {
            it = mChunks.erase(it);
        }
        else
        {
            ++it;
        }
    }

    mActive = any_grass_world;
    if (!mActive) return;
    if (!loadAssets()) return;

    // Collect missing / dirty chunks within BUILD_R sorted nearest camera first
    struct Candidate
    {
        ChunkKey mKey;
        LLViewerRegion* mRgn;
        F32 mDist2;
    };
    std::vector<Candidate> todo;
    const F32 build_r = llmin(BUILD_R, gAgentCamera.mDrawDistance + CHUNK_M);

    for (LLViewerRegion* rgn : LLWorld::getInstance()->getRegionList())
    {
        if (!rgn || !rgn->isAlive()) continue;
        const U64 h = rgn->getHandle();
        auto rs_it = mRegionStrokes.find(h);
        if (rs_it == mRegionStrokes.end() || !rs_it->second.mHasGrass) continue;

        const LLVector3 orig = rgn->getOriginAgent();
        const F32 rsize = rgn->getWidth();
        const S32 nchunks = llmax(1, (S32)ceilf(rsize / CHUNK_M));
        const S32 c0x = llmax(0, (S32)floorf((cam.mV[VX] - orig.mV[VX] - build_r) / CHUNK_M));
        const S32 c1x = llmin(nchunks - 1, (S32)floorf((cam.mV[VX] - orig.mV[VX] + build_r) / CHUNK_M));
        const S32 c0y = llmax(0, (S32)floorf((cam.mV[VY] - orig.mV[VY] - build_r) / CHUNK_M));
        const S32 c1y = llmin(nchunks - 1, (S32)floorf((cam.mV[VY] - orig.mV[VY] + build_r) / CHUNK_M));

        for (S32 cy = c0y; cy <= c1y; ++cy)
        {
            for (S32 cx = c0x; cx <= c1x; ++cx)
            {
                const F32 rx0 = (F32)cx * CHUNK_M, ry0 = (F32)cy * CHUNK_M;
                const F32 ax = orig.mV[VX] + rx0 + CHUNK_M * 0.5f;
                const F32 ay = orig.mV[VY] + ry0 + CHUNK_M * 0.5f;
                const F32 ddx = llmax(0.f, fabsf(ax - cam.mV[VX]) - CHUNK_M * 0.5f);
                const F32 ddy = llmax(0.f, fabsf(ay - cam.mV[VY]) - CHUNK_M * 0.5f);
                const F32 d2 = ddx * ddx + ddy * ddy;
                if (d2 > build_r * build_r) continue;

                const ChunkKey key{ h, cx, cy };
                auto cit = mChunks.find(key);
                if (cit == mChunks.end())
                {
                    Chunk& nc = mChunks[key];
                    nc.mHandle = h;
                    nc.mCx = cx;
                    nc.mCy = cy;
                    nc.mLastWanted = now;
                    nc.mDirty = true;
                    todo.push_back({ key, rgn, d2 });
                }
                else
                {
                    cit->second.mLastWanted = now;
                    if (cit->second.mDirty || (cit->second.mRetryAt > 0.0 && now >= cit->second.mRetryAt))
                    {
                        todo.push_back({ key, rgn, d2 });
                    }
                }
            }
        }
    }

    if (todo.empty()) return;
    std::sort(todo.begin(), todo.end(), [](const Candidate& a, const Candidate& b) { return a.mDist2 < b.mDist2; });

    const F64 t0 = LLFrameTimer::getElapsedSeconds();
    const F64 budget = WolfTerrainPaint::instance().strokeInProgress() ? 0.012 : 0.004;
    S32 built = 0;
    for (const Candidate& cand : todo)
    {
        if (built > 0 && (LLFrameTimer::getElapsedSeconds() - t0) > budget) break;
        auto cit = mChunks.find(cand.mKey);
        auto rit = mRegionStrokes.find(cand.mKey.mHandle);
        if (cit == mChunks.end() || rit == mRegionStrokes.end()) continue;
        buildChunk(cit->second, cand.mRgn, rit->second);
        ++built;
    }
}

bool WolfTerrainGrass::buildChunk(Chunk& c, LLViewerRegion* rgn, const RegionStrokes& rs)
{
    c.mDirty = false;
    c.mRetryAt = 0.0;
    c.mSig = rs.mSig;
    c.mBatches.clear();
    c.mTotalVerts = 0;

    const F32 rx0 = (F32)c.mCx * CHUNK_M;
    const F32 ry0 = (F32)c.mCy * CHUNK_M;
    const F32 rsize = rgn->getWidth();
    const F32 rx1 = llmin(rx0 + CHUNK_M, rsize);
    const F32 ry1 = llmin(ry0 + CHUNK_M, rsize);

    std::vector<StrokeBox> local;
    bool has_grass = false;
    for (const auto& s : rs.mStrokes)
    {
        StrokeBox sb = make_stroke_box(s);
        if (sb.mMaxX < rx0 || sb.mMinX > rx1 || sb.mMaxY < ry0 || sb.mMinY > ry1) continue;
        if (s.mSlot == -3) has_grass = true;
        local.push_back(sb);
    }

    if (!has_grass || !mAssetsReady) return true;

    const LLSurface& land = rgn->getLand();
    const F32 water_h = rgn->getWaterHeight();
    const LLVector3d rgn_orig_g = rgn->getOriginGlobal();
    const LLVector3 rgn_orig_a = rgn->getOriginAgent();

    const F32 z_base = land.resolveHeightRegion(llclamp(rx0 + CHUNK_M * 0.5f, 0.f, rsize - 0.1f),
                                                llclamp(ry0 + CHUNK_M * 0.5f, 0.f, rsize - 0.1f));
    c.mZBase = std::isfinite(z_base) ? z_base : 20.f;
    F32 zmin = 1e9f, zmax = -1e9f;

    std::vector<MeshBatchData> batches;
    S32 total_verts = 0;
    bool incomplete = false;

    const S32 x_start = (S32)floorf(rx0);
    const S32 y_start = (S32)floorf(ry0);
    const S32 x_end = (S32)ceilf(rx1);
    const S32 y_end = (S32)ceilf(ry1);

    auto pick_proto = [&](U32 grp, Rng& rng, S32 sub_lo = 0, S32 sub_hi = 99) -> const MeshProto*
    {
        const auto& list = mGroupProtos[llclamp((S32)grp, 0, GROUP_COUNT - 1)];
        if (list.empty()) return mProtos.empty() ? nullptr : &mProtos[0];
        const S32 lo = llclamp(sub_lo, 0, (S32)list.size() - 1);
        const S32 hi = llclamp(sub_hi, lo, (S32)list.size() - 1);
        return &mProtos[list[rng.irange(lo, hi)]];
    };

    // Pass 1: Ground-conforming feathered turf carpet (0.5 m grid) beneath lawns and meadows
    {
        struct TurfCorner
        {
            bool mOk = false;
            F32 mPx = 0.f, mPy = 0.f, mZ = 0.f, mCov = 0.f;
            S32 mPreset = 1;
            LLVector3 mN;
            LLColor4U mCol;
        };
        constexpr S32 GN = 33;
        std::vector<TurfCorner> grid(GN * GN);
        const F32 step = 0.5f;

        for (S32 iy = 0; iy < GN; ++iy)
        {
            const F32 py = ry0 + (F32)iy * step;
            for (S32 ix = 0; ix < GN; ++ix)
            {
                const F32 px = rx0 + (F32)ix * step;
                TurfCorner& tc = grid[iy * GN + ix];
                if (px < 0.f || py < 0.f || px > rsize || py > rsize) continue;
                const F32 sx = llmin(px, rsize - 0.05f), sy = llmin(py, rsize - 0.05f);
                const LLSurfacePatch* patch = land.getPatchesPerEdge() > 0
                    ? land.resolvePatchRegion(LLVector3(sx, sy, 0.f)) : nullptr;
                if (!patch || !patch->getHasReceivedData()) { incomplete = true; continue; }

                F32 cov = 0.f, hm = 0.42f, dens = 0.75f;
                S32 preset = 1;
                std::string tint;
                eval_paint_at(px, py, local, cov, preset, hm, dens, tint);

                const F32 gz = land.resolveHeightRegion(sx, sy);
                if (!std::isfinite(gz)) continue;
                const F32 min_z = (preset == 4) ? (water_h - 0.45f) : (water_h - 0.08f);
                if (gz < min_z && !WolfDryVolumes::instance().contains(rgn_orig_a + LLVector3(px, py, gz))) continue;

                const LLVector3 sn = land.resolveNormalGlobal(
                    LLVector3d(rgn_orig_g.mdV[VX] + sx, rgn_orig_g.mdV[VY] + sy, gz));
                if (sn.mV[VZ] < 0.42f) continue;

                tc.mOk = true;
                tc.mPx = px;
                tc.mPy = py;
                tc.mZ = gz;
                tc.mCov = cov;
                tc.mPreset = preset;
                tc.mN = sn;

                const F32 macro_patch = value_noise2(px * 0.14f, py * 0.14f, 0xB07A41CULL) - 0.5f;
                const F32 w_mod = 1.12f * (1.f + 0.08f * macro_patch);
                tc.mCol = to_col(w_mod, w_mod, w_mod, 28);
            }
        }

        auto pingpong_q2 = [](F32 coord) -> F32
        {
            F32 t = fmodf(fabsf(coord) * 0.55f, 2.f);
            if (t > 1.f) t = 2.f - t;
            return 0.02f + t * 0.46f;
        };

        for (S32 iy = 0; iy < GN - 1 && total_verts < MAX_CHUNK_VERTS; ++iy)
        {
            for (S32 ix = 0; ix < GN - 1 && total_verts < MAX_CHUNK_VERTS; ++ix)
            {
                const TurfCorner& c00 = grid[iy * GN + ix];
                const TurfCorner& c10 = grid[iy * GN + ix + 1];
                const TurfCorner& c01 = grid[(iy + 1) * GN + ix];
                const TurfCorner& c11 = grid[(iy + 1) * GN + ix + 1];
                if (!c00.mOk || !c10.mOk || !c01.mOk || !c11.mOk) continue;

                const TurfCorner* corners[4] = { &c00, &c10, &c11, &c01 };
                const TurfCorner* dom = corners[0];
                F32 avg_cov = 0.f;
                for (S32 ci = 0; ci < 4; ++ci)
                {
                    avg_cov += corners[ci]->mCov;
                    if (corners[ci]->mCov > dom->mCov) dom = corners[ci];
                }
                avg_cov *= 0.25f;
                const F32 thresh = PRESET_VIS[dom->mPreset].mTurfThresh;
                S32 inside_corners = 0;
                for (S32 ci = 0; ci < 4; ++ci)
                {
                    if (corners[ci]->mCov >= thresh * 0.55f) ++inside_corners;
                }
                if (avg_cov < thresh || inside_corners < 3) continue;

                if (batches.empty() || (batches.back().mVerts.size() + 4) > BATCH_MAX_VERTS)
                {
                    batches.emplace_back();
                    batches.back().mVerts.reserve(16384);
                    batches.back().mIndices.reserve(24576);
                }
                MeshBatchData& mb = batches.back();
                const U32 vbase = (U32)mb.mVerts.size();
                const LLVector4a turf_tan(1.f, 0.f, 0.f, 1.f);
                const LLVector2 turf_sway = encode_sway(0.f, 0.25f, 0.f);

                for (S32 ci = 0; ci < 4; ++ci)
                {
                    const TurfCorner& tc = *corners[ci];
                    const F32 feather = smoothstepf(thresh * 0.5f, 0.68f, tc.mCov);
                    const F32 undul = (value_noise2(tc.mPx * 3.5f, tc.mPy * 3.5f, 0x7E12F1ULL) - 0.5f) * 0.016f;
                    const F32 z_off = -0.085f + 0.100f * feather + undul * (1.f - 0.6f * feather);
                    const LLVector3 p(tc.mPx - rx0, tc.mPy - ry0, tc.mZ - c.mZBase + z_off);
                    const LLVector2 uv(pingpong_q2(tc.mPx), pingpong_q2(tc.mPy));
                    mb.mVerts.push_back({ p, tc.mN, turf_tan, uv, turf_sway, tc.mCol });
                    zmin = llmin(zmin, p.mV[VZ]);
                    zmax = llmax(zmax, p.mV[VZ] + 0.05f);
                }
                mb.mIndices.push_back((U16)(vbase + 0));
                mb.mIndices.push_back((U16)(vbase + 1));
                mb.mIndices.push_back((U16)(vbase + 2));
                mb.mIndices.push_back((U16)(vbase + 0));
                mb.mIndices.push_back((U16)(vbase + 2));
                mb.mIndices.push_back((U16)(vbase + 3));
                total_verts += 4;
            }
        }
    }

    // Pass 2: Dense interlocking photographed tufts & 3D hero flora
    for (S32 gy = y_start; gy < y_end && total_verts < MAX_CHUNK_VERTS; ++gy)
    {
        for (S32 gx = x_start; gx < x_end && total_verts < MAX_CHUNK_VERTS; ++gx)
        {
            if (gx < 0 || gy < 0 || (F32)gx >= rsize || (F32)gy >= rsize) continue;
            const F32 cx = (F32)gx + 0.5f;
            const F32 cy = (F32)gy + 0.5f;
            const LLSurfacePatch* patch = land.getPatchesPerEdge() > 0
                ? land.resolvePatchRegion(LLVector3(cx, cy, 0.f)) : nullptr;
            if (!patch || !patch->getHasReceivedData())
            {
                incomplete = true;
                continue;
            }

            bool cell_touched = false;
            for (const auto& sb : local)
            {
                if (sb.mS->mSlot != -3) continue;
                if (cx + 0.8f >= sb.mMinX && cx - 0.8f <= sb.mMaxX && cy + 0.8f >= sb.mMinY && cy - 0.8f <= sb.mMaxY)
                {
                    cell_touched = true;
                    break;
                }
            }
            if (!cell_touched) continue;

            Rng cell_rng(hash2((S64)gx, (S64)gy, 0x67A55EEDULL));
            const S32 max_slots = 24;
            for (S32 k = 0; k < max_slots && total_verts < MAX_CHUNK_VERTS; ++k)
            {
                const F32 px = (F32)gx + cell_rng.range(0.03f, 0.97f);
                const F32 py = (F32)gy + cell_rng.range(0.03f, 0.97f);
                const F32 phase = cell_rng.next();
                const F32 h_raw = cell_rng.next();
                const F32 c_jitter = cell_rng.range(0.88f, 1.12f);
                const F32 dens_roll = cell_rng.next();

                F32 cov = 0.f, height_m = 0.42f, density = 0.75f;
                S32 preset = 1;
                std::string tint;
                eval_paint_at(px, py, local, cov, preset, height_m, density, tint);

                const F32 min_cov = (preset == 0) ? 0.06f : 0.08f;
                if (cov < min_cov) continue;

                const PresetVis& pv = PRESET_VIS[preset];
                if (k >= pv.mMaxClumpsPerSqM) continue;
                const F32 eff_cov = (preset == 0) ? smoothstepf(0.05f, 0.36f, cov) : cov;
                const F32 spawn_prob = llclamp(density * eff_cov * 1.18f, 0.f, 1.f);
                if (dens_roll > spawn_prob) continue;

                const F32 gz = land.resolveHeightRegion(px, py);
                if (!std::isfinite(gz)) continue;
                const F32 min_z = (preset == 4) ? (water_h - 0.45f) : (water_h - 0.08f);
                if (gz < min_z && !WolfDryVolumes::instance().contains(rgn_orig_a + LLVector3(px, py, gz))) continue;

                const LLVector3 surf_n = land.resolveNormalGlobal(
                    LLVector3d(rgn_orig_g.mdV[VX] + px, rgn_orig_g.mdV[VY] + py, gz));
                if (surf_n.mV[VZ] < 0.42f) continue;

                const LLVector3 clump_root(px - rx0, py - ry0, gz - c.mZBase - 0.020f);
                const F32 h_jitter = (preset == 0) ? (0.88f + 0.24f * h_raw) : (0.76f + 0.48f * h_raw);
                const F32 edge_scale = 0.68f + 0.32f * cov;
                const F32 macro_h = (preset == 0)
                    ? (0.90f + 0.20f * value_noise2(px * 0.22f, py * 0.22f, 0xA11CE5EEDULL))
                    : (0.78f + 0.46f * value_noise2(px * 0.22f, py * 0.22f, 0xA11CE5EEDULL));
                const F32 clump_h = llmax(0.06f, height_m * h_jitter * edge_scale * macro_h);

                const F32 macro_patch = value_noise2(px * 0.14f, py * 0.14f, 0xB07A41CULL) - 0.5f;
                const F32 mod = 1.f + 0.08f * macro_patch;
                const F32 base_rgb[3] = { pv.mBase[0] * mod, pv.mBase[1] * mod, pv.mBase[2] * mod };
                const F32 tip_rgb[3]  = { pv.mTip[0]  * mod, pv.mTip[1]  * mod, pv.mTip[2]  * mod };

                const F32 mix_roll = cell_rng.next();
                const MeshProto* gp = nullptr;
                bool is_hero_blade = false;
                F32 draw_h = clump_h;
                F32 xy_scale = 0.f;
                if (preset == 0)
                {
                    gp = pick_proto(2, cell_rng, 4, 6);
                    draw_h = llclamp(clump_h * 0.56f, 0.055f, 0.13f);
                    xy_scale = cell_rng.range(0.56f, 0.68f);
                }
                else if (preset == 1)
                {
                    is_hero_blade = (mix_roll < 0.14f);
                    gp = is_hero_blade ? pick_proto(2, cell_rng, 0, 2) : pick_proto(0, cell_rng);
                }
                else if (preset == 2)
                {
                    if (mix_roll < 0.18f) { gp = pick_proto(2, cell_rng, 0, 3); is_hero_blade = true; }
                    else if (mix_roll < 0.53f) gp = pick_proto(1, cell_rng);
                    else gp = pick_proto(0, cell_rng);
                }
                else if (preset == 3)
                {
                    gp = pick_proto(0, cell_rng);
                }
                else if (preset == 4)
                {
                    if (mix_roll < 0.18f) { gp = pick_proto(2, cell_rng, 3, 3); is_hero_blade = true; }
                    else gp = pick_proto(1, cell_rng);
                }
                else
                {
                    // Presets 5..12 pair lush 3D grass base tufts with their distinct flower species group (4..11)
                    gp = pick_proto(0, cell_rng);
                }

                const F32 yaw = cell_rng.range(0.f, TAU);
                if (preset != 0)
                {
                    const F32 xy_base = is_hero_blade ? llmax(0.75f, pv.mXyScale * 0.85f) : pv.mXyScale;
                    xy_scale = draw_h * xy_base * cell_rng.range(0.90f, 1.15f);
                }
                if (gp && (total_verts + (S32)gp->mVerts.size()) <= MAX_CHUNK_VERTS)
                {
                    stamp_proto(batches, *gp, clump_root, yaw, xy_scale, draw_h, surf_n,
                                phase, base_rgb, tip_rgb, c_jitter, pv.mSwayScale, pv.mGloss);
                    total_verts += (S32)gp->mVerts.size();
                }

                // Wildflowers (3) & dedicated CC0 3D flower presets (5..12)
                if (preset == 3 && cell_rng.next() < 0.50f)
                {
                    const MeshProto* fp = pick_proto(3, cell_rng, 0, 3);
                    const F32 fl_base[3] = { 0.98f, 1.00f, 0.96f };
                    const F32 fl_tip[3]  = { 1.14f, 1.14f, 1.12f };
                    if (fp && (total_verts + (S32)fp->mVerts.size()) <= MAX_CHUNK_VERTS)
                    {
                        const F32 fyaw = cell_rng.range(0.f, TAU);
                        const F32 fh = clump_h * cell_rng.range(1.12f, 1.38f);
                        stamp_proto(batches, *fp, clump_root, fyaw, fh * 0.90f, fh, surf_n,
                                    fmodf(phase + 0.31f, 1.f), fl_base, fl_tip, c_jitter,
                                    pv.mSwayScale * 1.05f, 60);
                        total_verts += (S32)fp->mVerts.size();
                    }
                }
                else if (preset >= 5 && cell_rng.next() < (preset == 12 ? 0.52f : 0.68f))
                {
                    const S32 f_grp = llclamp(preset - 1, 4, GROUP_COUNT - 1);
                    const MeshProto* fp = pick_proto(f_grp, cell_rng, 0, 3);
                    const F32 fl_base[3] = { 0.96f, 0.98f, 0.96f };
                    const F32 fl_tip[3]  = { 1.12f, 1.12f, 1.10f };
                    if (fp && (total_verts + (S32)fp->mVerts.size()) <= MAX_CHUNK_VERTS)
                    {
                        const F32 fyaw = cell_rng.range(0.f, TAU);
                        const F32 fh = clump_h * cell_rng.range(preset == 12 ? 0.95f : 1.06f, preset == 12 ? 1.28f : 1.32f);
                        const F32 f_xy = fh * (preset == 12 ? 0.78f : 0.94f);
                        stamp_proto(batches, *fp, clump_root, fyaw, f_xy, fh, surf_n,
                                    fmodf(phase + 0.27f, 1.f), fl_base, fl_tip, c_jitter,
                                    pv.mSwayScale * 1.04f, 60);
                        total_verts += (S32)fp->mVerts.size();
                    }
                }

                zmin = llmin(zmin, clump_root.mV[VZ]);
                zmax = llmax(zmax, clump_root.mV[VZ] + clump_h * 1.45f);
            }
        }
    }

    if (incomplete) c.mRetryAt = LLFrameTimer::getElapsedSeconds() + INCOMPLETE_RETRY_S;
    if (batches.empty()) return true;

    c.mZMin = zmin;
    c.mZMax = zmax;

    const U32 data_mask = LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_NORMAL |
                          LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD0 |
                          LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_COLOR;

    for (const auto& mb : batches)
    {
        if (mb.mVerts.empty() || mb.mIndices.empty()) continue;
        LLPointer<LLVertexBuffer> vb = new LLVertexBuffer(data_mask);
        const U32 vcount = (U32)mb.mVerts.size();
        const U32 icount = (U32)mb.mIndices.size();
        if (!vb->allocateBuffer(vcount, icount))
        {
            LL_WARNS("WolfTerrainGrass") << "could not allocate grass batch v=" << vcount << " i=" << icount << LL_ENDL;
            continue;
        }
        LLStrider<LLVector4a> pos, tan;
        LLStrider<LLVector3> norm;
        LLStrider<LLVector2> uv, sw;
        LLStrider<LLColor4U> col;
        LLStrider<U16> idx;
        if (!vb->getVertexStrider(pos, 0, vcount) || !vb->getNormalStrider(norm, 0, vcount)
            || !vb->getTangentStrider(tan, 0, vcount)
            || !vb->getTexCoord0Strider(uv, 0, vcount) || !vb->getTexCoord1Strider(sw, 0, vcount)
            || !vb->getColorStrider(col, 0, vcount) || !vb->getIndexStrider(idx, 0, icount))
        {
            vb->unmapBuffer();
            continue;
        }
        for (const GV& v : mb.mVerts)
        {
            (*pos++).set(v.mP.mV[VX], v.mP.mV[VY], v.mP.mV[VZ], 0.f);
            *norm++ = v.mN;
            *tan++ = v.mT;
            *uv++ = v.mUV;
            *sw++ = v.mSway;
            *col++ = v.mC;
        }
        std::memcpy(idx.get(), mb.mIndices.data(), (size_t)icount * sizeof(U16));
        vb->unmapBuffer();

        Chunk::Batch cb;
        cb.mVB = vb;
        cb.mVerts = vcount;
        cb.mIndices = icount;
        c.mBatches.push_back(std::move(cb));
        c.mTotalVerts += vcount;
    }
    return true;
}

void WolfTerrainGrass::computeWind(LLViewerRegion* rgn, const LLVector3& cam, F32& out_wx, F32& out_wy, F32& out_freq) const
{
    F32 wx = 0.10f, wy = 0.04f;
    out_freq = 0.20f;

    if (rgn)
    {
        const LLVector3 sim_w = rgn->mWind.getAverage();
        if (sim_w.isFinite() && sim_w.lengthSquared() > 0.04f)
        {
            wx = sim_w.mV[VX] * 0.025f;
            wy = sim_w.mV[VY] * 0.025f;
            const F32 wlen = sqrtf(wx * wx + wy * wy);
            if (wlen > 0.18f)
            {
                const F32 cap = 0.18f / wlen;
                wx *= cap;
                wy *= cap;
            }
        }
    }

    const WolfWeatherProfile& wp = WolfWeather::instance().activeProfile();
    if (wp.mKind != WolfWeatherProfile::CLEAR)
    {
        const F32 scale = 1.0f + 0.35f * (F32)wp.mLevel;
        wx *= scale;
        wy *= scale;
        out_freq = 0.35f + 0.15f * (F32)(wp.mLevel - 1);
    }

    const WolfHurricane* hurr = WolfRegionWeather::instance().hurricane();
    if (hurr && rgn)
    {
        const F64 now_unix = LLDate::now().secondsSinceEpoch();
        const WolfHurricane::Time T = hurr->timeAt(now_unix);
        if (T.active())
        {
            F64 cx = 0.0, cy = 0.0;
            hurr->centre(now_unix, cx, cy);
            const LLVector3 cam_reg = cam - rgn->getOriginAgent();
            F64 hwx = 0.0, hwy = 0.0;
            hurr->windAt(cam_reg.mV[VX], cam_reg.mV[VY], cx, cy, T, hwx, hwy);
            const F32 mag = (F32)hypot(hwx, hwy);
            if (mag > 1.f)
            {
                const F32 k = llclamp(mag / 18.f, 0.4f, 2.5f);
                wx = (F32)(hwx / mag) * k;
                wy = (F32)(hwy / mag) * k;
                out_freq = llclamp(0.85f + mag / 35.f, 0.85f, 1.8f);
            }
        }
    }

    out_wx = wx;
    out_wy = wy;
}

void WolfTerrainGrass::renderDeferred()
{
    if (!mActive || !mAssetsReady || mChunks.empty() || mDiffAtlas.isNull() || mNormAtlas.isNull()) return;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;

    LLGLDisable blend(GL_BLEND);
    LLGLDisable cull(GL_CULL_FACE);

    LLViewerCamera* camera = LLViewerCamera::getInstance();
    const LLVector3 cam = camera->getOrigin();
    const bool shader_ok = gWolfPaintGrassProgram.isComplete();
    LLGLSLShader& shader = shader_ok ? gWolfPaintGrassProgram : gDeferredBumpProgram;
    shader.bind();
    shader.setMinimumAlpha(0.35f);

    static LLStaticHashedString s_chunk_orig("wolf_grass_chunk_origin");
    static LLStaticHashedString s_cam("wolf_grass_cam");
    static LLStaticHashedString s_wind("wolf_grass_wind");
    static LLStaticHashedString s_weather("wolf_grass_weather");
    static LLStaticHashedString s_sun("wolf_grass_sun");
    static LLStaticHashedString s_trample("wolf_grass_trample");

    if (shader_ok)
    {
        const F64 t = LLFrameTimer::getElapsedSeconds();
        F32 wx = 1.f, wy = 0.4f, wfreq = 1.f;
        computeWind(gAgent.getRegion(), cam, wx, wy, wfreq);

        const F32 fade_end = llmin(FADE_END_M, gAgentCamera.mDrawDistance);
        const F32 fade_start = llmin(FADE_START_M, fade_end * 0.78f);
        const F32 rain_wet = WolfWeather::instance().rainWetness();

        LLVector3 sun_dir = LLEnvironment::instance().getSunDirection();
        if (!sun_dir.isFinite() || sun_dir.lengthSquared() < 0.01f)
        {
            sun_dir.set(0.4f, 0.3f, 0.85f);
        }
        sun_dir.normVec();
        const F32 sun_int = smoothstepf(-0.04f, 0.22f, sun_dir.mV[VZ]) * (1.f - 0.55f * llclamp(rain_wet, 0.f, 1.f));

        shader.uniform4f(s_cam, cam.mV[VX], cam.mV[VY], cam.mV[VZ], 0.f);
        shader.uniform4f(s_wind, wx, wy, (F32)fmod(t, 60.0), wfreq);
        shader.uniform4f(s_weather,
                         WolfWeather::instance().snowCover(),
                         rain_wet,
                         fade_start,
                         llmax(fade_end, fade_start + 1.f));
        shader.uniform4f(s_sun, sun_dir.mV[VX], sun_dir.mV[VY], sun_dir.mV[VZ], sun_int);

        // Gather up to 8 nearest visible avatars for trampling
        struct AvCand { F32 d2; LLVector4 v; };
        std::vector<AvCand> avs;
        for (LLCharacter* ch : LLCharacter::sInstances)
        {
            LLVOAvatar* av = static_cast<LLVOAvatar*>(ch);
            if (!av || av->isDead() || av->isControlAvatar() || av->isUIAvatar()) continue;
            if (av->getOverallAppearance() == LLVOAvatar::AOA_INVISIBLE || av->isInMuteList()) continue;
            const LLVector3 p = av->getPositionAgent();
            const F32 p2f = av->getPelvisToFoot() > 0.1f ? av->getPelvisToFoot() : 0.85f;
            const F32 foot_z = p.mV[VZ] - p2f;
            const F32 dx = p.mV[VX] - cam.mV[VX], dy = p.mV[VY] - cam.mV[VY];
            const F32 d2 = dx * dx + dy * dy;
            if (d2 > fade_end * fade_end) continue;
            avs.push_back({ d2, LLVector4(p.mV[VX], p.mV[VY], foot_z, 0.80f) });
        }
        if (avs.size() > 8)
        {
            std::partial_sort(avs.begin(), avs.begin() + 8, avs.end(),
                              [](const AvCand& a, const AvCand& b) { return a.d2 < b.d2; });
            avs.resize(8);
        }
        F32 trample[32] = {};
        for (size_t i = 0; i < 8 && i < avs.size(); ++i)
        {
            trample[i * 4 + 0] = avs[i].v.mV[VX];
            trample[i * 4 + 1] = avs[i].v.mV[VY];
            trample[i * 4 + 2] = avs[i].v.mV[VZ];
            trample[i * 4 + 3] = avs[i].v.mV[VW];
        }
        shader.uniform4fv(s_trample, 8, trample);
    }

    const GLint diff_ch = shader.enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    const GLint bump_ch = shader.enableTexture(LLViewerShaderMgr::BUMP_MAP);
    if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mDiffAtlas);
    if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mNormAtlas);
    WolfWeather::instance().bindSnowCover(&shader, gAgent.getRegion());

    gGLLastMatrix = nullptr;
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.loadMatrix(gGLModelView);

    const F32 draw_r = llmin(BUILD_R, gAgentCamera.mDrawDistance);
    const F32 half = CHUNK_M * 0.5f;
    for (auto& kv : mChunks)
    {
        Chunk& c = kv.second;
        if (c.mBatches.empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(c.mHandle);
        if (!rgn || !rgn->isAlive()) continue;

        const LLVector3 rorig = rgn->getOriginAgent();
        const LLVector3 o(rorig.mV[VX] + (F32)c.mCx * CHUNK_M,
                          rorig.mV[VY] + (F32)c.mCy * CHUNK_M,
                          c.mZBase);
        const LLVector3 centre(o.mV[VX] + half, o.mV[VY] + half, o.mV[VZ] + (c.mZMin + c.mZMax) * 0.5f);
        const F32 dz = (c.mZMax - c.mZMin) * 0.5f;
        const F32 radius = sqrtf(2.f * half * half + dz * dz) + 1.5f;
        const F32 flat = sqrtf((centre.mV[VX] - cam.mV[VX]) * (centre.mV[VX] - cam.mV[VX])
                             + (centre.mV[VY] - cam.mV[VY]) * (centre.mV[VY] - cam.mV[VY]));
        if (flat - half * 1.415f > draw_r) continue;
        if (!camera->sphereInFrustum(centre, radius)) continue;

        if (shader_ok) shader.uniform4f(s_chunk_orig, o.mV[VX], o.mV[VY], o.mV[VZ], 0.f);
        gGL.pushMatrix();
        gGL.translatef(o.mV[VX], o.mV[VY], o.mV[VZ]);
        for (auto& b : c.mBatches)
        {
            if (b.mVB.isNull() || b.mIndices == 0) continue;
            b.mVB->setBuffer();
            b.mVB->drawRange(LLRender::TRIANGLES, 0, b.mVerts - 1, b.mIndices, 0);
        }
        gGL.popMatrix();
    }

    WolfWeather::instance().unbindSnowCover(&shader);
    if (bump_ch >= 0)
    {
        gGL.getTexUnit(bump_ch)->unbindFast(LLTexUnit::TT_TEXTURE);
        shader.disableTexture(LLViewerShaderMgr::BUMP_MAP);
    }
    if (diff_ch >= 0)
    {
        gGL.getTexUnit(diff_ch)->unbindFast(LLTexUnit::TT_TEXTURE);
        shader.disableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    }
    shader.unbind();
}

void WolfTerrainGrass::renderShadow(LLCamera& shadow_cam)
{
    if (!mActive || !mAssetsReady || mChunks.empty() || mDiffAtlas.isNull()) return;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;

    LLGLDisable cull(GL_CULL_FACE);
    if (LLGLSLShader::sCurBoundShaderPtr) LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(0.35f);
    gGL.getTexUnit(0)->bindFast(mDiffAtlas);
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    const LLVector3 cam = LLViewerCamera::getInstance()->getOrigin();
    constexpr F32 SHADOW_R = 34.f;
    const F32 half = CHUNK_M * 0.5f;

    for (auto& kv : mChunks)
    {
        Chunk& c = kv.second;
        if (c.mBatches.empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(c.mHandle);
        if (!rgn || !rgn->isAlive()) continue;

        const LLVector3 rorig = rgn->getOriginAgent();
        const LLVector3 o(rorig.mV[VX] + (F32)c.mCx * CHUNK_M,
                          rorig.mV[VY] + (F32)c.mCy * CHUNK_M,
                          c.mZBase);
        const F32 cx = o.mV[VX] + half, cy = o.mV[VY] + half;
        const F32 flat = sqrtf((cx - cam.mV[VX]) * (cx - cam.mV[VX]) + (cy - cam.mV[VY]) * (cy - cam.mV[VY]));
        if (flat - half * 1.415f > SHADOW_R) continue;

        LLVector4a centre, half_box;
        centre.set(cx, cy, o.mV[VZ] + (c.mZMin + c.mZMax) * 0.5f);
        half_box.set(half + 0.5f, half + 0.5f, (c.mZMax - c.mZMin) * 0.5f + 0.5f);
        if (!shadow_cam.AABBInFrustumNoFarClip(centre, half_box)) continue;

        gGL.pushMatrix();
        gGL.loadMatrix(gGLModelView);
        gGL.translatef(o.mV[VX], o.mV[VY], o.mV[VZ]);
        for (auto& b : c.mBatches)
        {
            if (b.mVB.isNull() || b.mIndices == 0) continue;
            b.mVB->setBuffer();
            b.mVB->drawRange(LLRender::TRIANGLES, 0, b.mVerts - 1, b.mIndices, 0);
        }
        gGL.popMatrix();
    }
}
