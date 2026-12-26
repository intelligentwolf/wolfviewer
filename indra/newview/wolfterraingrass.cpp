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
#include "vk/wolfcoreloader.h"
#include "wolfdryvolumes.h"
#include "wolfgrid.h"
#include "wolfhurricane.h"
#include "wolfregionweather.h"
#include "wolfweather.h"

namespace
{
    constexpr U32 BATCH_MAX_VERTS = 58000;

    inline F32 smoothstepf(F32 a, F32 b, F32 x)
    {
        const F32 t = llclamp((x - a) / (b - a), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    }

    // Splitmix64 finalizer matching chunk key hash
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

    static_assert(sizeof(WolfTerrainGrass::ProtoVert) == sizeof(WolfCoreWmGrassProtoVert),
                  "WolfTerrainGrass::ProtoVert layout must match WolfCoreWmGrassProtoVert");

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

    struct MeshBatchData
    {
        std::vector<GV> mVerts;
        std::vector<U16> mIndices;
    };

    struct TintRGB
    {
        bool mHas = false;
        F32 mR = 1.f, mG = 1.f, mB = 1.f;
    };

    void remap_uv_unit(std::vector<GV>& verts, size_t start_idx, F32 u0, F32 u1, F32 v0, F32 v1)
    {
        const F32 du = u1 - u0;
        const F32 dv = v1 - v0;
        if (du < 1e-4f || dv < 1e-4f) return;
        for (size_t i = start_idx; i < verts.size(); ++i)
        {
            verts[i].mUV.mV[VX] = llclamp((verts[i].mUV.mV[VX] - u0) / du, 0.f, 1.f);
            verts[i].mUV.mV[VY] = llclamp((verts[i].mUV.mV[VY] - v0) / dv, 0.f, 1.f);
        }
    }

    void apply_tint_verts(std::vector<GV>& verts, size_t start_idx, const TintRGB& t)
    {
        if (!t.mHas) return;
        for (size_t i = start_idx; i < verts.size(); ++i)
        {
            LLColor4U& c = verts[i].mC;
            c.mV[0] = (U8)llclamp(ll_round((F32)c.mV[0] * t.mR), 0, 255);
            c.mV[1] = (U8)llclamp(ll_round((F32)c.mV[1] * t.mG), 0, 255);
            c.mV[2] = (U8)llclamp(ll_round((F32)c.mV[2] * t.mB), 0, 255);
        }
    }

    void stamp_proto(const WolfCoreWorldMeshApi* wm,
                     std::vector<MeshBatchData>& batches,
                     const WolfTerrainGrass::MeshProto& proto,
                     const WolfCoreWmGrassPlacement& pl,
                     const TintRGB& tint,
                     bool remap_unit_uv)
    {
        if (!wm || !wm->grass_transform_proto || proto.mVerts.empty() || proto.mIndices.empty()) return;
        if (batches.empty() || (batches.back().mVerts.size() + proto.mVerts.size()) > BATCH_MAX_VERTS)
        {
            batches.emplace_back();
            batches.back().mVerts.reserve(16384);
            batches.back().mIndices.reserve(24576);
        }
        MeshBatchData& b = batches.back();
        const U32 vbase = (U32)b.mVerts.size();
        const uint32_t vc = static_cast<uint32_t>(proto.mVerts.size());
        std::vector<WolfCoreWmTreeOutVert> out_v(vc);
        wm->grass_transform_proto(
            reinterpret_cast<const WolfCoreWmGrassProtoVert*>(proto.mVerts.data()),
            vc, &pl, out_v.data());
        F32 u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
        for (uint32_t i = 0; i < vc; ++i)
        {
            const WolfCoreWmTreeOutVert& ov = out_v[i];
            if (remap_unit_uv)
            {
                u0 = llmin(u0, ov.u); u1 = llmax(u1, ov.u);
                v0 = llmin(v0, ov.v); v1 = llmax(v1, ov.v);
            }
            b.mVerts.push_back({
                LLVector3(ov.px, ov.py, ov.pz),
                LLVector3(ov.nx, ov.ny, ov.nz),
                LLVector4a(ov.tx, ov.ty, ov.tz, ov.tw),
                LLVector2(ov.u, ov.v),
                LLVector2(ov.s0, ov.s1),
                LLColor4U(ov.r, ov.g, ov.b, ov.a)
            });
        }
        if (remap_unit_uv) remap_uv_unit(b.mVerts, vbase, u0, u1, v0, v1);
        apply_tint_verts(b.mVerts, vbase, tint);
        for (U16 idx : proto.mIndices)
        {
            b.mIndices.push_back((U16)(vbase + idx));
        }
    }

    LLPointer<LLViewerTexture> flat_normal_tex()
    {
        static LLPointer<LLViewerTexture> s_flat;
        if (s_flat.isNull())
        {
            LLPointer<LLImageRaw> raw = new LLImageRaw(4, 4, 3);
            U8* d = raw->getData();
            for (int i = 0; i < 4 * 4; ++i) { d[i * 3 + 0] = 128; d[i * 3 + 1] = 128; d[i * 3 + 2] = 255; }
            s_flat = LLViewerTextureManager::getLocalTexture(raw.get(), false);
        }
        return s_flat;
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

    const WolfCoreWorldMeshApi* wm = WolfCoreLoader::worldMeshApi();
    if (!wm || !wm->grass_build_turf_chunk || !wm->grass_scatter_chunk || !wm->grass_transform_proto || !mAssetsReady)
    {
        return true;
    }

    const F32 rx0 = (F32)c.mCx * CHUNK_M;
    const F32 ry0 = (F32)c.mCy * CHUNK_M;
    const F32 rsize = rgn->getWidth();

    struct StyleGroup
    {
        std::string mTintHex;
        LLUUID mCustomTex;
        std::vector<WolfCoreWmGrassStroke> mStrokes;
        bool mHasGrass = false;
    };
    std::vector<StyleGroup> groups;
    for (const auto& s : rs.mStrokes)
    {
        if (s.mPoints.size() < 2) continue;
        WolfCoreWmGrassStroke ws{};
        ws.pts_xy = s.mPoints.data();
        ws.pt_count = static_cast<uint32_t>(s.mPoints.size() / 2);
        ws.width_m = WolfTerrainPaint::clampWidth(s.mWidth);
        ws.opacity = WolfTerrainPaint::clampOpacity(s.mOpacity);
        ws.height_m = WolfTerrainPaint::clampGrassHeight(s.mGrassHeight);
        ws.density = ws.opacity;
        ws.slot = s.mSlot;
        ws.preset = WolfTerrainPaint::clampGrassPreset(s.mGrassPreset);
        ws.is_square = s.mSquare ? 1u : 0u;
        if (s.mSlot == -3)
        {
            const std::string tnorm = WolfTerrainPaint::normaliseTint(s.mGrassTint);
            StyleGroup* dst = nullptr;
            for (auto& g : groups)
            {
                if (g.mTintHex == tnorm && g.mCustomTex == s.mCustomTex) { dst = &g; break; }
            }
            if (!dst)
            {
                groups.push_back({ tnorm, s.mCustomTex, {}, true });
                dst = &groups.back();
            }
            dst->mStrokes.push_back(ws);
        }
    }
    if (groups.empty()) return true;

    // Include erase strokes in every group so erasing cuts across tinted/custom strokes properly.
    for (const auto& s : rs.mStrokes)
    {
        if (s.mPoints.size() < 2 || s.mSlot == -3) continue;
        WolfCoreWmGrassStroke ws{};
        ws.pts_xy = s.mPoints.data();
        ws.pt_count = static_cast<uint32_t>(s.mPoints.size() / 2);
        ws.width_m = WolfTerrainPaint::clampWidth(s.mWidth);
        ws.opacity = WolfTerrainPaint::clampOpacity(s.mOpacity);
        ws.height_m = WolfTerrainPaint::clampGrassHeight(s.mGrassHeight);
        ws.density = ws.opacity;
        ws.slot = s.mSlot;
        ws.preset = WolfTerrainPaint::clampGrassPreset(s.mGrassPreset);
        ws.is_square = s.mSquare ? 1u : 0u;
        for (auto& g : groups) g.mStrokes.push_back(ws);
    }

    const LLSurface& land = rgn->getLand();
    const F32 water_h = rgn->getWaterHeight();
    const LLVector3d rgn_orig_g = rgn->getOriginGlobal();
    const LLVector3 rgn_orig_a = rgn->getOriginAgent();

    const F32 z_base = land.resolveHeightRegion(llclamp(rx0 + CHUNK_M * 0.5f, 0.f, rsize - 0.1f),
                                                llclamp(ry0 + CHUNK_M * 0.5f, 0.f, rsize - 0.1f));
    c.mZBase = std::isfinite(z_base) ? z_base : 20.f;
    F32 zmin = 1e9f, zmax = -1e9f;

    struct StyledBatch { LLUUID mCustomTex; MeshBatchData mData; };
    std::vector<StyledBatch> all_batches;
    S32 total_verts = 0;
    uint8_t incomplete_turf = 0u, incomplete_scatter = 0u;

    struct SampleCtx
    {
        const LLSurface* land;
        LLVector3d rgn_orig_g;
        LLVector3 rgn_orig_a;
    } sctx { &land, rgn_orig_g, rgn_orig_a };

    auto sample_cb = [](float x, float y, float* out_z, float out_n[3], uint8_t* out_dry, void* user) -> uint8_t
    {
        const auto* ctx = static_cast<const SampleCtx*>(user);
        const LLSurfacePatch* patch = ctx->land->getPatchesPerEdge() > 0
            ? ctx->land->resolvePatchRegion(LLVector3(x, y, 0.f)) : nullptr;
        if (!patch || !patch->getHasReceivedData()) return 0u;
        const F32 gz = ctx->land->resolveHeightRegion(x, y);
        *out_z = gz;
        if (std::isfinite(gz))
        {
            const LLVector3 sn = ctx->land->resolveNormalGlobal(
                LLVector3d(ctx->rgn_orig_g.mdV[VX] + x, ctx->rgn_orig_g.mdV[VY] + y, gz));
            out_n[0] = sn.mV[VX];
            out_n[1] = sn.mV[VY];
            out_n[2] = sn.mV[VZ];
            *out_dry = WolfDryVolumes::instance().contains(ctx->rgn_orig_a + LLVector3(x, y, gz)) ? 1u : 0u;
        }
        else
        {
            out_n[0] = 0.f;
            out_n[1] = 0.f;
            out_n[2] = 0.f;
            *out_dry = 0u;
        }
        return 1u;
    };

    auto pick_proto = [&](S32 grp, F32 proto_u, S32 sub_lo, S32 sub_hi) -> const MeshProto*
    {
        const auto& list = mGroupProtos[llclamp(grp, 0, GROUP_COUNT - 1)];
        if (list.empty()) return mProtos.empty() ? nullptr : &mProtos[0];
        const S32 lo = llclamp(sub_lo, 0, (S32)list.size() - 1);
        const S32 hi = llclamp(sub_hi, lo, (S32)list.size() - 1);
        const S32 pick = llclamp(lo + (S32)floorf(proto_u * (F32)(hi - lo + 1)), lo, hi);
        return &mProtos[list[pick]];
    };

    for (const StyleGroup& grp : groups)
    {
        if (total_verts >= MAX_CHUNK_VERTS) break;
        TintRGB tint;
        F32 rgb[3] = { 1.f, 1.f, 1.f };
        if (!grp.mTintHex.empty() && WolfTerrainPaint::parseTintRGB(grp.mTintHex, rgb))
        {
            tint = { true, rgb[0], rgb[1], rgb[2] };
        }
        const bool is_custom = grp.mCustomTex.notNull();
        std::vector<MeshBatchData> batches;

        struct TurfSinkCtx
        {
            std::vector<MeshBatchData>* batches;
            S32* total_verts;
            F32* zmin;
            F32* zmax;
            TintRGB tint;
            bool is_custom;
        } turf_ctx { &batches, &total_verts, &zmin, &zmax, tint, is_custom };

        auto turf_cb = [](const WolfCoreWmTreeOutVert* verts, uint32_t vcount,
                          const uint16_t* idxs, uint32_t icount, void* user)
        {
            if (!verts || !idxs || vcount == 0 || icount == 0) return;
            auto* ctx = static_cast<TurfSinkCtx*>(user);
            for (uint32_t off = 0; off + 3 < vcount && *ctx->total_verts < MAX_CHUNK_VERTS; off += 4)
            {
                const uint32_t ioff = (off / 4u) * 6u;
                if (ioff + 5 >= icount) break;
                if (ctx->batches->empty() || (ctx->batches->back().mVerts.size() + 4) > BATCH_MAX_VERTS)
                {
                    ctx->batches->emplace_back();
                    ctx->batches->back().mVerts.reserve(16384);
                    ctx->batches->back().mIndices.reserve(24576);
                }
                MeshBatchData& mb = ctx->batches->back();
                const U32 vbase = (U32)mb.mVerts.size();
                F32 u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
                for (uint32_t ci = 0; ci < 4; ++ci)
                {
                    const WolfCoreWmTreeOutVert& ov = verts[off + ci];
                    if (ctx->is_custom)
                    {
                        u0 = llmin(u0, ov.u); u1 = llmax(u1, ov.u);
                        v0 = llmin(v0, ov.v); v1 = llmax(v1, ov.v);
                    }
                    mb.mVerts.push_back({
                        LLVector3(ov.px, ov.py, ov.pz),
                        LLVector3(ov.nx, ov.ny, ov.nz),
                        LLVector4a(ov.tx, ov.ty, ov.tz, ov.tw),
                        LLVector2(ov.u, ov.v),
                        LLVector2(ov.s0, ov.s1),
                        LLColor4U(ov.r, ov.g, ov.b, ov.a)
                    });
                    *ctx->zmin = llmin(*ctx->zmin, ov.pz);
                    *ctx->zmax = llmax(*ctx->zmax, ov.pz + 0.05f);
                }
                if (ctx->is_custom) remap_uv_unit(mb.mVerts, vbase, u0, u1, v0, v1);
                apply_tint_verts(mb.mVerts, vbase, ctx->tint);
                mb.mIndices.push_back((U16)(vbase + 0));
                mb.mIndices.push_back((U16)(vbase + 1));
                mb.mIndices.push_back((U16)(vbase + 2));
                mb.mIndices.push_back((U16)(vbase + 0));
                mb.mIndices.push_back((U16)(vbase + 2));
                mb.mIndices.push_back((U16)(vbase + 3));
                *ctx->total_verts += 4;
            }
        };

        wm->grass_build_turf_chunk(rx0, ry0, CHUNK_M, rsize, water_h, c.mZBase,
                                   grp.mStrokes.data(), static_cast<uint32_t>(grp.mStrokes.size()),
                                   sample_cb, &sctx, turf_cb, &turf_ctx, &incomplete_turf);

        std::vector<WolfCoreWmGrassPlacement> placements;
        auto scatter_cb = [](const WolfCoreWmGrassPlacement* items, uint32_t count, void* user)
        {
            if (!items || count == 0) return;
            auto* dst = static_cast<std::vector<WolfCoreWmGrassPlacement>*>(user);
            dst->assign(items, items + count);
        };

        wm->grass_scatter_chunk(rx0, ry0, CHUNK_M, rsize, water_h, c.mZBase,
                                grp.mStrokes.data(), static_cast<uint32_t>(grp.mStrokes.size()),
                                sample_cb, &sctx, scatter_cb, &placements, &incomplete_scatter);

        for (const WolfCoreWmGrassPlacement& pl : placements)
        {
            if (total_verts >= MAX_CHUNK_VERTS) break;
            const MeshProto* mp = pick_proto(pl.group_id, pl.proto_u, pl.variant_lo, pl.variant_hi);
            if (mp && (total_verts + (S32)mp->mVerts.size()) <= MAX_CHUNK_VERTS)
            {
                stamp_proto(wm, batches, *mp, pl, tint, is_custom);
                total_verts += (S32)mp->mVerts.size();
            }
            zmin = llmin(zmin, pl.pz);
            zmax = llmax(zmax, pl.pz + pl.draw_h * 1.45f);
        }

        for (auto& mb : batches)
        {
            if (!mb.mVerts.empty() && !mb.mIndices.empty())
            {
                all_batches.push_back({ grp.mCustomTex, std::move(mb) });
            }
        }
    }

    if (incomplete_turf || incomplete_scatter) c.mRetryAt = LLFrameTimer::getElapsedSeconds() + INCOMPLETE_RETRY_S;
    if (all_batches.empty()) return true;

    c.mZMin = zmin;
    c.mZMax = zmax;

    const U32 data_mask = LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_NORMAL |
                          LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD0 |
                          LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_COLOR;

    for (const auto& sb : all_batches)
    {
        const auto& mb = sb.mData;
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
        cb.mCustomTex = sb.mCustomTex;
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
            if (b.mCustomTex.notNull())
            {
                LLViewerFetchedTexture* ct = LLViewerTextureManager::getFetchedTexture(b.mCustomTex, FTT_DEFAULT, true, LLGLTexture::BOOST_TERRAIN);
                if (ct && ct->hasGLTexture())
                {
                    if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(ct);
                    if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(flat_normal_tex());
                }
                else
                {
                    if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mDiffAtlas);
                    if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mNormAtlas);
                }
            }
            else
            {
                if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mDiffAtlas);
                if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mNormAtlas);
            }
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
            if (b.mCustomTex.notNull())
            {
                LLViewerFetchedTexture* ct = LLViewerTextureManager::getFetchedTexture(b.mCustomTex, FTT_DEFAULT, true, LLGLTexture::BOOST_TERRAIN);
                gGL.getTexUnit(0)->bindFast((ct && ct->hasGLTexture()) ? (LLViewerTexture*)ct : (LLViewerTexture*)mDiffAtlas.get());
            }
            else
            {
                gGL.getTexUnit(0)->bindFast(mDiffAtlas);
            }
            b.mVB->setBuffer();
            b.mVB->drawRange(LLRender::TRIANGLES, 0, b.mVerts - 1, b.mIndices, 0);
        }
        gGL.popMatrix();
    }
}
