/**
 * @file wolfterraintrees.cpp
 * @brief WolfViewer: painted CC0 Poly Haven 3D trees & woodlands on terrain strokes (WolfTerrainPaint t = -4).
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
#include "wolfterraintrees.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <set>

#include "llagent.h"
#include "llagentcamera.h"
#include "lldir.h"
#include "llenvironment.h"
#include "llframetimer.h"
#include "llgl.h"
#include "llglslshader.h"
#include "llimage.h"
#include "llrender.h"
#include "llsurface.h"
#include "llsurfacepatch.h"
#include "llvertexbuffer.h"
#include "llviewercamera.h"
#include "llviewerregion.h"
#include "llviewershadermgr.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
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

    const S32 PRESET_PROTOS[WolfTerrainPaint::TREE_PRESETS][3] = {
        { 0, 1, 2 },   // 0: Mixed Woodland
        { 0, 1, 0 },   // 1: Parkland Oak & Canopy
        { 2, 1, 2 },   // 2: Birch & Light Grove
        { 3, 4, 7 },   // 3: Alpine Fir Forest
        { 5, 6, 5 },   // 4: Scots Pine Woodland
        { 9, 10, 9 },  // 5: Cherry & Spring Blossom
        { 11, 12, 1 }, // 6: Autumn Gold & Crimson
        { 7, 8, 1 },   // 7: Young Saplings & Shrubs
    };

    inline F32 smoothstepf(F32 a, F32 b, F32 x)
    {
        const F32 t = llclamp((x - a) / (b - a), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    }

    static_assert(sizeof(WolfTerrainTrees::ProtoVert) == sizeof(WolfCoreWmTreeProtoVert),
                  "WolfTerrainTrees::ProtoVert layout must match WolfCoreWmTreeProtoVert");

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

    LLPointer<LLViewerTexture> load_texture(const std::string& path, const std::string& mime,
                                            bool require_alpha, LLTexUnit::eTextureAddressMode mode)
    {
        std::vector<U8> bytes;
        if (!read_file_bytes(path, bytes))
        {
            LL_WARNS("WolfTerrainTrees") << "could not read tree texture: " << path << LL_ENDL;
            return nullptr;
        }
        LLPointer<LLImageFormatted> img = LLImageFormatted::loadFromMemory(bytes.data(), (U32)bytes.size(), mime);
        if (img.isNull() || img->getWidth() <= 0 || img->getHeight() <= 0)
        {
            LL_WARNS("WolfTerrainTrees") << "could not parse tree image header: " << path << LL_ENDL;
            return nullptr;
        }
        LLPointer<LLImageRaw> raw = new LLImageRaw;
        if (!img->decode(raw, 0.f) || raw->isBufferInvalid() || raw->getWidth() <= 0 || raw->getHeight() <= 0)
        {
            LL_WARNS("WolfTerrainTrees") << "could not decode tree image: " << path << LL_ENDL;
            return nullptr;
        }
        if (require_alpha && raw->getComponents() != 4)
        {
            LL_WARNS("WolfTerrainTrees") << "expected 4-component RGBA leaf atlas, got " << (S32)raw->getComponents() << LL_ENDL;
            return nullptr;
        }
        LLPointer<LLViewerTexture> tex = LLViewerTextureManager::getLocalTexture(raw.get(), true);
        if (tex.notNull())
        {
            tex->setAddressMode(mode);
        }
        return tex;
    }

    struct TV
    {
        LLVector3 mP, mN;
        LLVector4a mT;
        LLVector2 mUV, mSway;
        LLColor4U mC;
    };

    struct BatchData
    {
        std::vector<TV> mVerts;
        std::vector<U16> mIndices;
        LLUUID mCustomTex;
    };

    struct TreeTintRGB
    {
        bool mHas = false;
        F32 mR = 1.f, mG = 1.f, mB = 1.f;
    };

    LLPointer<LLViewerTexture> tree_flat_normal_tex()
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

    void append_submesh(const WolfCoreWorldMeshApi* wm,
                        std::vector<BatchData>& batches, const WolfTerrainTrees::SubMesh& sm,
                        const WolfCoreWmTreePlacement& pl, bool is_leaf, S32& total_verts,
                        F32& zmin, F32& zmax, const TreeTintRGB& leaf_tint, const LLUUID& custom_tex)
    {
        if (!wm || !wm->tree_transform_submesh || sm.mVerts.empty() || sm.mIndices.empty()) return;
        if (total_verts + (S32)sm.mVerts.size() > WolfTerrainTrees::MAX_CHUNK_VERTS) return;
        if (batches.empty() || batches.back().mCustomTex != custom_tex
            || (batches.back().mVerts.size() + sm.mVerts.size()) > BATCH_MAX_VERTS)
        {
            batches.emplace_back();
            batches.back().mCustomTex = custom_tex;
            batches.back().mVerts.reserve(llmin((size_t)BATCH_MAX_VERTS, sm.mVerts.size() * 4));
            batches.back().mIndices.reserve(llmin((size_t)BATCH_MAX_VERTS * 2, sm.mIndices.size() * 4));
        }
        BatchData& bd = batches.back();
        const U32 vbase = (U32)bd.mVerts.size();
        const uint32_t vc = static_cast<uint32_t>(sm.mVerts.size());
        std::vector<WolfCoreWmTreeOutVert> out_v(vc);
        wm->tree_transform_submesh(
            reinterpret_cast<const WolfCoreWmTreeProtoVert*>(sm.mVerts.data()),
            vc, &pl, is_leaf ? 1u : 0u, out_v.data(), &zmin, &zmax);

        for (uint32_t i = 0; i < vc; ++i)
        {
            const WolfCoreWmTreeOutVert& ov = out_v[i];
            U8 r = ov.r, g = ov.g, b = ov.b;
            if (is_leaf && leaf_tint.mHas)
            {
                r = (U8)llclamp(ll_round((F32)r * leaf_tint.mR), 0, 255);
                g = (U8)llclamp(ll_round((F32)g * leaf_tint.mG), 0, 255);
                b = (U8)llclamp(ll_round((F32)b * leaf_tint.mB), 0, 255);
            }
            bd.mVerts.push_back({
                LLVector3(ov.px, ov.py, ov.pz),
                LLVector3(ov.nx, ov.ny, ov.nz),
                LLVector4a(ov.tx, ov.ty, ov.tz, ov.tw),
                LLVector2(ov.u, ov.v),
                LLVector2(ov.s0, ov.s1),
                LLColor4U(r, g, b, ov.a)
            });
        }
        for (U16 idx : sm.mIndices)
        {
            bd.mIndices.push_back((U16)(vbase + idx));
        }
        total_verts += (S32)sm.mVerts.size();
    }

    void upload_batches(std::vector<BatchData>& src, std::vector<WolfTerrainTrees::Batch>& dst)
    {
        const U32 data_mask = LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_NORMAL |
                              LLVertexBuffer::MAP_TANGENT | LLVertexBuffer::MAP_TEXCOORD0 |
                              LLVertexBuffer::MAP_TEXCOORD1 | LLVertexBuffer::MAP_COLOR;
        for (BatchData& bd : src)
        {
            if (bd.mVerts.empty() || bd.mIndices.empty()) continue;
            const U32 vc = (U32)bd.mVerts.size();
            const U32 ic = (U32)bd.mIndices.size();
            LLPointer<LLVertexBuffer> vb = new LLVertexBuffer(data_mask);
            if (!vb->allocateBuffer(vc, ic)) continue;

            LLStrider<LLVector3> vpos, vnrm;
            LLStrider<LLVector4a> vtan;
            LLStrider<LLVector2> vuv, vsway;
            LLStrider<LLColor4U> vcol;
            LLStrider<U16> vidx;

            vb->getVertexStrider(vpos);
            vb->getNormalStrider(vnrm);
            vb->getTangentStrider(vtan);
            vb->getTexCoord0Strider(vuv);
            vb->getTexCoord1Strider(vsway);
            vb->getColorStrider(vcol);
            vb->getIndexStrider(vidx);

            for (U32 i = 0; i < vc; ++i)
            {
                const TV& v = bd.mVerts[i];
                vpos[i]  = v.mP;
                vnrm[i]  = v.mN;
                vtan[i]  = v.mT;
                vuv[i]   = v.mUV;
                vsway[i] = v.mSway;
                vcol[i]  = v.mC;
            }
            for (U32 i = 0; i < ic; ++i)
            {
                vidx[i] = bd.mIndices[i];
            }
            vb->unmapBuffer();
            dst.push_back({ vb, vc, ic, bd.mCustomTex });
        }
    }
}

size_t WolfTerrainTrees::ChunkKeyHash::operator()(const ChunkKey& k) const
{
    size_t h = (size_t)k.mHandle;
    h ^= (size_t)(U32)k.mCx * 0x9e3779b9U + (h << 6) + (h >> 2);
    h ^= (size_t)(U32)k.mCy * 0x85ebca6bU + (h << 6) + (h >> 2);
    return h;
}

WolfTerrainTrees::WolfTerrainTrees() {}
WolfTerrainTrees::~WolfTerrainTrees() {}

void WolfTerrainTrees::reset()
{
    mChunks.clear();
    mRegionStrokes.clear();
    mHasLastCam = false;
    mActive = false;
}

bool WolfTerrainTrees::loadAssets()
{
    if (mAssetsTried) return mAssetsReady;
    mAssetsTried = true;

    const std::string dir = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "wolftrees");
    const std::string bin_path = dir + gDirUtilp->getDirDelimiter() + "tree_meshes.bin";
    std::vector<U8> bin;
    if (!read_file_bytes(bin_path, bin) || bin.size() < 16)
    {
        LL_WARNS("WolfTerrainTrees") << "could not read tree_meshes.bin: " << bin_path << LL_ENDL;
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

    if (std::memcmp(bin.data(), "WTR1", 4) != 0)
    {
        LL_WARNS("WolfTerrainTrees") << "bad WTR1 magic in " << bin_path << LL_ENDL;
        return false;
    }
    size_t off = 4;
    const U32 ver = rd_u32(off);
    const U32 count = rd_u32(off);
    off += 4;   // reserved
    if (ver != 1 || count == 0 || count > 64)
    {
        LL_WARNS("WolfTerrainTrees") << "invalid WTR1 header ver=" << ver << " count=" << count << LL_ENDL;
        return false;
    }

    auto rd_sub = [&](SubMesh& sm) -> bool
    {
        if (off + 8 > bin.size()) return false;
        const U32 vc = rd_u32(off);
        const U32 ic = rd_u32(off);
        const size_t vbytes = (size_t)vc * sizeof(ProtoVert);
        const size_t ibytes = (size_t)ic * sizeof(U16);
        const size_t pad = (ic & 1) ? 2 : 0;
        if (off + vbytes + ibytes + pad > bin.size()) return false;
        sm.mVerts.resize(vc);
        if (vbytes > 0) std::memcpy(sm.mVerts.data(), bin.data() + off, vbytes);
        off += vbytes;
        sm.mIndices.resize(ic);
        if (ibytes > 0) std::memcpy(sm.mIndices.data(), bin.data() + off, ibytes);
        off += ibytes + pad;
        return true;
    };

    mProtos.clear();
    mProtos.reserve(count);
    for (U32 i = 0; i < count; ++i)
    {
        if (off + 16 > bin.size()) { mProtos.clear(); return false; }
        TreeProto tp;
        tp.mBarkId = llmin(rd_u32(off), (U32)(BARK_COUNT - 1));
        off += 4;   // reserved
        tp.mNaturalH = rd_f32(off);
        tp.mCrownR = rd_f32(off);
        if (!rd_sub(tp.mLod[0].mWood) || !rd_sub(tp.mLod[0].mLeaf) ||
            !rd_sub(tp.mLod[1].mWood) || !rd_sub(tp.mLod[1].mLeaf))
        {
            mProtos.clear();
            return false;
        }
        mProtos.push_back(std::move(tp));
    }

    static const char* BARK_NAMES[BARK_COUNT] = { "bark_broad", "bark_pine", "bark_fir" };
    bool barks_ok = true;
    for (S32 b = 0; b < BARK_COUNT; ++b)
    {
        const std::string dp = dir + gDirUtilp->getDirDelimiter() + BARK_NAMES[b] + "_diff.jpg";
        const std::string np = dir + gDirUtilp->getDirDelimiter() + BARK_NAMES[b] + "_norm.jpg";
        mBarkDiff[b] = load_texture(dp, "image/jpeg", false, LLTexUnit::TAM_WRAP);
        mBarkNorm[b] = load_texture(np, "image/jpeg", false, LLTexUnit::TAM_WRAP);
        if (mBarkDiff[b].isNull() || mBarkNorm[b].isNull()) barks_ok = false;
    }
    const std::string ldp = dir + gDirUtilp->getDirDelimiter() + "tree_leaves_diff.png";
    const std::string lnp = dir + gDirUtilp->getDirDelimiter() + "tree_leaves_norm.jpg";
    mLeafDiff = load_texture(ldp, "image/png", true, LLTexUnit::TAM_CLAMP);
    mLeafNorm = load_texture(lnp, "image/jpeg", false, LLTexUnit::TAM_CLAMP);

    mAssetsReady = !mProtos.empty() && barks_ok && mLeafDiff.notNull() && mLeafNorm.notNull();
    if (mAssetsReady)
    {
        LL_INFOS("WolfTerrainTrees") << "loaded " << mProtos.size() << " CC0 Poly Haven 3D tree prototypes" << LL_ENDL;
    }
    return mAssetsReady;
}

void WolfTerrainTrees::idle()
{
    if (!WolfGrid::isOnWolfTerritories())
    {
        if (mActive || !mChunks.empty()) reset();
        return;
    }

    mActive = true;
    const F64 now = LLFrameTimer::getElapsedSeconds();
    const LLVector3 cam = LLViewerCamera::getInstance()->getOrigin();
    if (mHasLastCam && (cam - mLastCam).lengthSquared() > TELEPORT_M * TELEPORT_M)
    {
        mChunks.clear();
    }
    mLastCam = cam;
    mHasLastCam = true;

    WolfTerrainPaint& tp = WolfTerrainPaint::instance();
    bool any_trees = false;
    std::set<U64> live_handles;

    for (LLViewerRegion* rgn : LLWorld::getInstance()->getRegionList())
    {
        if (!rgn || !rgn->isAlive()) continue;
        const U64 handle = rgn->getHandle();
        live_handles.insert(handle);

        std::vector<WolfTerrainPaint::Stroke> strokes;
        std::string sig;
        bool enabled = false;
        if (!tp.activeStrokesFor(handle, strokes, sig, enabled) || !enabled)
        {
            mRegionStrokes.erase(handle);
            continue;
        }
        bool has_trees = false;
        for (const auto& s : strokes)
        {
            if (s.mSlot == -4) { has_trees = true; break; }
        }
        if (!has_trees)
        {
            mRegionStrokes.erase(handle);
            continue;
        }
        any_trees = true;

        auto& rs = mRegionStrokes[handle];
        if (rs.mSig != sig)
        {
            rs.mSig = sig;
            rs.mEnabled = enabled;
            rs.mHasTrees = has_trees;
            rs.mStrokes = std::move(strokes);
            for (auto& kv : mChunks)
            {
                if (kv.second.mHandle == handle) kv.second.mDirty = true;
            }
        }
    }

    for (auto it = mRegionStrokes.begin(); it != mRegionStrokes.end(); )
    {
        if (live_handles.find(it->first) == live_handles.end()) it = mRegionStrokes.erase(it);
        else ++it;
    }

    if (!any_trees)
    {
        mChunks.clear();
        return;
    }

    if (!loadAssets()) return;

    S32 built_this_frame = 0;
    for (const auto& rkv : mRegionStrokes)
    {
        const U64 handle = rkv.first;
        const RegionStrokes& rs = rkv.second;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(handle);
        if (!rgn || !rgn->isAlive()) continue;
        const LLVector3 rorig = rgn->getOriginAgent();
        const F32 rsize = rgn->getWidth();

        const S32 cx0 = llmax(0, (S32)floorf((cam.mV[VX] - BUILD_R - rorig.mV[VX]) / CHUNK_M));
        const S32 cy0 = llmax(0, (S32)floorf((cam.mV[VY] - BUILD_R - rorig.mV[VY]) / CHUNK_M));
        const S32 cx1 = llmin((S32)ceilf(rsize / CHUNK_M) - 1, (S32)floorf((cam.mV[VX] + BUILD_R - rorig.mV[VX]) / CHUNK_M));
        const S32 cy1 = llmin((S32)ceilf(rsize / CHUNK_M) - 1, (S32)floorf((cam.mV[VY] + BUILD_R - rorig.mV[VY]) / CHUNK_M));

        for (S32 cy = cy0; cy <= cy1; ++cy)
        {
            for (S32 cx = cx0; cx <= cx1; ++cx)
            {
                const F32 mx = rorig.mV[VX] + ((F32)cx + 0.5f) * CHUNK_M;
                const F32 my = rorig.mV[VY] + ((F32)cy + 0.5f) * CHUNK_M;
                const F32 d2 = (mx - cam.mV[VX]) * (mx - cam.mV[VX]) + (my - cam.mV[VY]) * (my - cam.mV[VY]);
                if (d2 > BUILD_R * BUILD_R) continue;

                ChunkKey key { handle, cx, cy };
                Chunk& c = mChunks[key];
                c.mHandle = handle;
                c.mCx = cx;
                c.mCy = cy;
                c.mLastWanted = now;

                const bool need_retry = (c.mRetryAt > 0.0 && now >= c.mRetryAt);
                if ((c.mDirty || need_retry || c.mSig != rs.mSig) && built_this_frame < 2)
                {
                    buildChunk(c, rgn, rs);
                    ++built_this_frame;
                }
            }
        }
    }

    for (auto it = mChunks.begin(); it != mChunks.end(); )
    {
        Chunk& c = it->second;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(c.mHandle);
        if (!rgn || !rgn->isAlive() || mRegionStrokes.find(c.mHandle) == mRegionStrokes.end())
        {
            it = mChunks.erase(it);
            continue;
        }
        const LLVector3 rorig = rgn->getOriginAgent();
        const F32 mx = rorig.mV[VX] + ((F32)c.mCx + 0.5f) * CHUNK_M;
        const F32 my = rorig.mV[VY] + ((F32)c.mCy + 0.5f) * CHUNK_M;
        const F32 d2 = (mx - cam.mV[VX]) * (mx - cam.mV[VX]) + (my - cam.mV[VY]) * (my - cam.mV[VY]);
        if (d2 > KEEP_R * KEEP_R || (now - c.mLastWanted) > IDLE_RELEASE_S)
        {
            it = mChunks.erase(it);
            continue;
        }
        ++it;
    }
}

bool WolfTerrainTrees::buildChunk(Chunk& c, LLViewerRegion* rgn, const RegionStrokes& rs)
{
    for (S32 l = 0; l < 2; ++l)
    {
        for (S32 b = 0; b < BARK_COUNT; ++b) c.mLod[l].mWood[b].clear();
        c.mLod[l].mLeaf.clear();
    }
    c.mDirty = false;
    c.mRetryAt = 0.0;
    c.mSig = rs.mSig;

    const WolfCoreWorldMeshApi* wm = WolfCoreLoader::worldMeshApi();
    if (!wm || !wm->tree_scatter_chunk || !wm->tree_transform_submesh || mProtos.empty())
    {
        return true;
    }

    const F32 rx0 = (F32)c.mCx * CHUNK_M;
    const F32 ry0 = (F32)c.mCy * CHUNK_M;
    const F32 rsize = rgn->getWidth();

    struct TreeGroup
    {
        std::string mTintHex;
        LLUUID mLeafTex;
        LLUUID mBarkTex;
        std::vector<WolfCoreWmTreeStroke> mStrokes;
    };
    std::vector<TreeGroup> groups;
    for (const auto& s : rs.mStrokes)
    {
        if (s.mPoints.size() < 2) continue;
        WolfCoreWmTreeStroke ws{};
        ws.pts_xy = s.mPoints.data();
        ws.pt_count = static_cast<uint32_t>(s.mPoints.size() / 2);
        ws.width_m = WolfTerrainPaint::clampWidth(s.mWidth);
        ws.opacity = WolfTerrainPaint::clampOpacity(s.mOpacity);
        ws.height_m = WolfTerrainPaint::clampTreeHeight(s.mTreeHeight);
        ws.slot = s.mSlot;
        ws.preset = WolfTerrainPaint::clampTreePreset(s.mTreePreset);
        ws.is_water = 0u;
        ws.is_square = s.mSquare ? 1u : 0u;
        if (s.mSlot == -4)
        {
            const std::string tnorm = WolfTerrainPaint::normaliseTint(s.mTreeTint);
            TreeGroup* dst = nullptr;
            for (auto& g : groups)
            {
                if (g.mTintHex == tnorm && g.mLeafTex == s.mCustomTex && g.mBarkTex == s.mCustomBarkTex) { dst = &g; break; }
            }
            if (!dst)
            {
                groups.push_back({ tnorm, s.mCustomTex, s.mCustomBarkTex, {} });
                dst = &groups.back();
            }
            dst->mStrokes.push_back(ws);
        }
    }
    if (groups.empty()) return true;
    for (const auto& s : rs.mStrokes)
    {
        if (s.mPoints.size() < 2 || s.mSlot == -4) continue;
        WolfCoreWmTreeStroke ws{};
        ws.pts_xy = s.mPoints.data();
        ws.pt_count = static_cast<uint32_t>(s.mPoints.size() / 2);
        ws.width_m = WolfTerrainPaint::clampWidth(s.mWidth);
        ws.opacity = WolfTerrainPaint::clampOpacity(s.mOpacity);
        ws.height_m = WolfTerrainPaint::clampTreeHeight(s.mTreeHeight);
        ws.slot = s.mSlot;
        ws.preset = WolfTerrainPaint::clampTreePreset(s.mTreePreset);
        ws.is_water = 0u;
        ws.is_square = s.mSquare ? 1u : 0u;
        for (auto& g : groups) g.mStrokes.push_back(ws);
    }

    const LLSurface& land = rgn->getLand();
    const F32 water_h = rgn->getWaterHeight();
    const LLVector3d rgn_orig_g = rgn->getOriginGlobal();
    const LLVector3 rgn_orig_a = rgn->getOriginAgent();
    const F32 mid_z = land.resolveHeightRegion(llclamp(rx0 + CHUNK_M * 0.5f, 0.f, rsize - 0.1f),
                                               llclamp(ry0 + CHUNK_M * 0.5f, 0.f, rsize - 0.1f));
    c.mZBase = std::isfinite(mid_z) ? mid_z : 20.f;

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

    struct StyledTreePlacements
    {
        TreeTintRGB mTint;
        LLUUID mLeafTex;
        LLUUID mBarkTex;
        std::vector<WolfCoreWmTreePlacement> mItems;
    };
    std::vector<StyledTreePlacements> all_groups;
    bool any_incomplete = false;
    bool any_placements = false;

    for (const TreeGroup& grp : groups)
    {
        struct SinkCtx
        {
            std::vector<WolfCoreWmTreePlacement> placements;
            bool incomplete = false;
        } sink_ctx;

        auto sink_cb = [](const WolfCoreWmTreePlacement* items, uint32_t count, uint8_t incomplete, void* user)
        {
            auto* ctx = static_cast<SinkCtx*>(user);
            if (incomplete) ctx->incomplete = true;
            if (items && count > 0) ctx->placements.assign(items, items + count);
        };

        wm->tree_scatter_chunk(rx0, ry0, CHUNK_M, rsize, water_h, c.mZBase,
                               grp.mStrokes.data(), static_cast<uint32_t>(grp.mStrokes.size()),
                               &PRESET_PROTOS[0][0], WolfTerrainPaint::TREE_PRESETS,
                               static_cast<uint32_t>(mProtos.size()),
                               sample_cb, &sctx, sink_cb, &sink_ctx);
        if (sink_ctx.incomplete) any_incomplete = true;
        if (!sink_ctx.placements.empty())
        {
            any_placements = true;
            TreeTintRGB tint;
            F32 rgb[3] = { 1.f, 1.f, 1.f };
            if (!grp.mTintHex.empty() && WolfTerrainPaint::parseTintRGB(grp.mTintHex, rgb))
            {
                tint = { true, rgb[0], rgb[1], rgb[2] };
            }
            all_groups.push_back({ tint, grp.mLeafTex, grp.mBarkTex, std::move(sink_ctx.placements) });
        }
    }

    if (any_incomplete) c.mRetryAt = LLFrameTimer::getElapsedSeconds() + INCOMPLETE_RETRY_S;
    if (!any_placements) return true;

    F32 zmin = 1e9f, zmax = -1e9f;
    for (S32 lod = 0; lod < 2; ++lod)
    {
        std::vector<BatchData> wood_data[BARK_COUNT];
        std::vector<BatchData> leaf_data;
        S32 total_verts = 0;
        for (const StyledTreePlacements& gp : all_groups)
        {
            for (const WolfCoreWmTreePlacement& pl : gp.mItems)
            {
                const S32 pid = llclamp(pl.proto_id, 0, (S32)mProtos.size() - 1);
                const TreeProto& pr = mProtos[pid];
                append_submesh(wm, wood_data[pr.mBarkId], pr.mLod[lod].mWood, pl, false, total_verts, zmin, zmax, TreeTintRGB{}, gp.mBarkTex);
                append_submesh(wm, leaf_data, pr.mLod[lod].mLeaf, pl, true, total_verts, zmin, zmax, gp.mTint, gp.mLeafTex);
            }
        }
        for (S32 b = 0; b < BARK_COUNT; ++b)
        {
            upload_batches(wood_data[b], c.mLod[lod].mWood[b]);
        }
        upload_batches(leaf_data, c.mLod[lod].mLeaf);
    }

    if (zmin <= zmax) { c.mZMin = zmin; c.mZMax = zmax; }
    else { c.mZMin = 0.f; c.mZMax = 12.f; }
    return true;
}

void WolfTerrainTrees::computeWind(LLViewerRegion* rgn, const LLVector3& cam, F32& out_wx, F32& out_wy, F32& out_freq) const
{
    F32 wx = 0.16f, wy = 0.06f;
    out_freq = 0.25f;

    if (rgn)
    {
        const LLVector3 sim_w = rgn->mWind.getAverage();
        if (sim_w.isFinite() && sim_w.lengthSquared() > 0.04f)
        {
            wx = sim_w.mV[VX] * 0.03f;
            wy = sim_w.mV[VY] * 0.03f;
            const F32 wlen = sqrtf(wx * wx + wy * wy);
            if (wlen > 0.25f)
            {
                const F32 cap = 0.25f / wlen;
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
            wx += (F32)(hwx * 0.02);
            wy += (F32)(hwy * 0.02);
            out_freq = llmax(out_freq, 0.90f);
        }
    }
    out_wx = wx;
    out_wy = wy;
}

void WolfTerrainTrees::renderDeferred()
{
    if (!mActive || !mAssetsReady || mChunks.empty() || mLeafDiff.isNull() || mLeafNorm.isNull()) return;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;

    LLGLDisable blend(GL_BLEND);

    LLViewerCamera* camera = LLViewerCamera::getInstance();
    const LLVector3 cam = camera->getOrigin();
    const bool shader_ok = gWolfPaintGrassProgram.isComplete();
    LLGLSLShader& shader = shader_ok ? gWolfPaintGrassProgram : gDeferredBumpProgram;
    shader.bind();

    static LLStaticHashedString s_chunk_orig("wolf_grass_chunk_origin");
    static LLStaticHashedString s_cam("wolf_grass_cam");
    static LLStaticHashedString s_wind("wolf_grass_wind");
    static LLStaticHashedString s_weather("wolf_grass_weather");
    static LLStaticHashedString s_sun("wolf_grass_sun");
    static LLStaticHashedString s_trample("wolf_grass_trample");

    const F32 draw_r = llmin(BUILD_R, gAgentCamera.mDrawDistance);
    if (shader_ok)
    {
        const F64 t = LLFrameTimer::getElapsedSeconds();
        F32 wx = 0.4f, wy = 0.15f, wfreq = 0.9f;
        computeWind(gAgent.getRegion(), cam, wx, wy, wfreq);
        const F32 rain_wet = WolfWeather::instance().rainWetness();

        LLVector3 sun_dir = LLEnvironment::instance().getSunDirection();
        if (!sun_dir.isFinite() || sun_dir.lengthSquared() < 0.01f) sun_dir.set(0.4f, 0.3f, 0.85f);
        sun_dir.normVec();
        const F32 sun_int = smoothstepf(-0.04f, 0.22f, sun_dir.mV[VZ]) * (1.f - 0.55f * llclamp(rain_wet, 0.f, 1.f));

        shader.uniform4f(s_cam, cam.mV[VX], cam.mV[VY], cam.mV[VZ], 0.f);
        shader.uniform4f(s_wind, wx, wy, (F32)fmod(t, 60.0), wfreq);
        // Set fade start/end past draw_r so trees never undergo grass Z-sinking.
        shader.uniform4f(s_weather,
                         WolfWeather::instance().snowCover(),
                         rain_wet,
                         draw_r + 100.f,
                         draw_r + 120.f);
        shader.uniform4f(s_sun, sun_dir.mV[VX], sun_dir.mV[VY], sun_dir.mV[VZ], sun_int);
        F32 zero_trample[32] = {};
        shader.uniform4fv(s_trample, 8, zero_trample);
    }

    const GLint diff_ch = shader.enableTexture(LLViewerShaderMgr::DIFFUSE_MAP);
    const GLint bump_ch = shader.enableTexture(LLViewerShaderMgr::BUMP_MAP);
    WolfWeather::instance().bindSnowCover(&shader, gAgent.getRegion());

    gGLLastMatrix = nullptr;
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.loadMatrix(gGLModelView);

    struct DrawChunk { Chunk* mC; LLVector3 mOrig; S32 mLod; };
    std::vector<DrawChunk> vis;
    const F32 half = CHUNK_M * 0.5f;
    for (auto& kv : mChunks)
    {
        Chunk& c = kv.second;
        if (c.mLod[0].empty() && c.mLod[1].empty()) continue;
        LLViewerRegion* rgn = LLWorld::getInstance()->getRegionFromHandle(c.mHandle);
        if (!rgn || !rgn->isAlive()) continue;
        const LLVector3 rorig = rgn->getOriginAgent();
        const LLVector3 o(rorig.mV[VX] + (F32)c.mCx * CHUNK_M,
                          rorig.mV[VY] + (F32)c.mCy * CHUNK_M,
                          c.mZBase);
        const LLVector3 centre(o.mV[VX] + half, o.mV[VY] + half, o.mV[VZ] + (c.mZMin + c.mZMax) * 0.5f);
        const F32 dz = (c.mZMax - c.mZMin) * 0.5f;
        const F32 radius = sqrtf(2.f * half * half + dz * dz) + 12.f;
        const F32 flat = sqrtf((centre.mV[VX] - cam.mV[VX]) * (centre.mV[VX] - cam.mV[VX])
                             + (centre.mV[VY] - cam.mV[VY]) * (centre.mV[VY] - cam.mV[VY]));
        if (flat - half * 1.415f > draw_r) continue;
        if (!camera->sphereInFrustum(centre, radius)) continue;
        vis.push_back({ &c, o, flat <= LOD0_R ? 0 : 1 });
    }

    // Pass A: solid bark trunks & branches (backface culled, TAM_WRAP)
    shader.setMinimumAlpha(0.01f);
    for (S32 b = 0; b < BARK_COUNT; ++b)
    {
        if (mBarkDiff[b].isNull() || mBarkNorm[b].isNull()) continue;
        if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mBarkDiff[b]);
        if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mBarkNorm[b]);
        for (DrawChunk& dc : vis)
        {
            auto& list = dc.mC->mLod[dc.mLod].mWood[b];
            if (list.empty()) continue;
            if (shader_ok) shader.uniform4f(s_chunk_orig, dc.mOrig.mV[VX], dc.mOrig.mV[VY], dc.mOrig.mV[VZ], 0.f);
            gGL.pushMatrix();
            gGL.translatef(dc.mOrig.mV[VX], dc.mOrig.mV[VY], dc.mOrig.mV[VZ]);
            for (Batch& bt : list)
            {
                if (bt.mVB.isNull() || bt.mIndices == 0) continue;
                if (bt.mCustomTex.notNull())
                {
                    LLViewerFetchedTexture* ct = LLViewerTextureManager::getFetchedTexture(bt.mCustomTex, FTT_DEFAULT, true, LLGLTexture::BOOST_TERRAIN);
                    if (ct && ct->hasGLTexture())
                    {
                        if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(ct);
                        if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(tree_flat_normal_tex());
                    }
                    else
                    {
                        if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mBarkDiff[b]);
                        if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mBarkNorm[b]);
                    }
                }
                else
                {
                    if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mBarkDiff[b]);
                    if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mBarkNorm[b]);
                }
                bt.mVB->setBuffer();
                bt.mVB->drawRange(LLRender::TRIANGLES, 0, bt.mVerts - 1, bt.mIndices, 0);
            }
            gGL.popMatrix();
        }
    }

    // Pass B: two-sided alpha-cutout canopy foliage & blossom cards (TAM_CLAMP)
    {
        LLGLDisable cull(GL_CULL_FACE);
        shader.setMinimumAlpha(0.42f);
        if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mLeafDiff);
        if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mLeafNorm);
        for (DrawChunk& dc : vis)
        {
            auto& list = dc.mC->mLod[dc.mLod].mLeaf;
            if (list.empty()) continue;
            if (shader_ok) shader.uniform4f(s_chunk_orig, dc.mOrig.mV[VX], dc.mOrig.mV[VY], dc.mOrig.mV[VZ], 0.f);
            gGL.pushMatrix();
            gGL.translatef(dc.mOrig.mV[VX], dc.mOrig.mV[VY], dc.mOrig.mV[VZ]);
            for (Batch& bt : list)
            {
                if (bt.mVB.isNull() || bt.mIndices == 0) continue;
                if (bt.mCustomTex.notNull())
                {
                    LLViewerFetchedTexture* ct = LLViewerTextureManager::getFetchedTexture(bt.mCustomTex, FTT_DEFAULT, true, LLGLTexture::BOOST_TERRAIN);
                    if (ct && ct->hasGLTexture())
                    {
                        if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(ct);
                        if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(tree_flat_normal_tex());
                    }
                    else
                    {
                        if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mLeafDiff);
                        if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mLeafNorm);
                    }
                }
                else
                {
                    if (diff_ch >= 0) gGL.getTexUnit(diff_ch)->bindFast(mLeafDiff);
                    if (bump_ch >= 0) gGL.getTexUnit(bump_ch)->bindFast(mLeafNorm);
                }
                bt.mVB->setBuffer();
                bt.mVB->drawRange(LLRender::TRIANGLES, 0, bt.mVerts - 1, bt.mIndices, 0);
            }
            gGL.popMatrix();
        }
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

void WolfTerrainTrees::renderShadow(LLCamera& shadow_cam)
{
    if (!mActive || !mAssetsReady || mChunks.empty() || mLeafDiff.isNull()) return;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;

    const LLVector3 cam = LLViewerCamera::getInstance()->getOrigin();
    const F32 half = CHUNK_M * 0.5f;
    gGL.matrixMode(LLRender::MM_MODELVIEW);

    struct ShChunk { Chunk* mC; LLVector3 mOrig; S32 mLod; };
    std::vector<ShChunk> vis;
    for (auto& kv : mChunks)
    {
        Chunk& c = kv.second;
        if (c.mLod[0].empty() && c.mLod[1].empty()) continue;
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
        half_box.set(half + 10.f, half + 10.f, (c.mZMax - c.mZMin) * 0.5f + 2.f);
        if (!shadow_cam.AABBInFrustumNoFarClip(centre, half_box)) continue;
        vis.push_back({ &c, o, flat <= 56.f ? 0 : 1 });
    }
    if (vis.empty()) return;

    // Trunks & branches (opaque shadow)
    if (LLGLSLShader::sCurBoundShaderPtr) LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(0.01f);
    if (mBarkDiff[0].notNull()) gGL.getTexUnit(0)->bindFast(mBarkDiff[0]);
    for (ShChunk& sc : vis)
    {
        gGL.pushMatrix();
        gGL.loadMatrix(gGLModelView);
        gGL.translatef(sc.mOrig.mV[VX], sc.mOrig.mV[VY], sc.mOrig.mV[VZ]);
        for (S32 b = 0; b < BARK_COUNT; ++b)
        {
            for (Batch& bt : sc.mC->mLod[sc.mLod].mWood[b])
            {
                if (bt.mVB.isNull() || bt.mIndices == 0) continue;
                if (bt.mCustomTex.notNull())
                {
                    LLViewerFetchedTexture* ct = LLViewerTextureManager::getFetchedTexture(bt.mCustomTex, FTT_DEFAULT, true, LLGLTexture::BOOST_TERRAIN);
                    gGL.getTexUnit(0)->bindFast((ct && ct->hasGLTexture()) ? (LLViewerTexture*)ct : (LLViewerTexture*)mBarkDiff[b].get());
                }
                else if (mBarkDiff[b].notNull())
                {
                    gGL.getTexUnit(0)->bindFast(mBarkDiff[b]);
                }
                bt.mVB->setBuffer();
                bt.mVB->drawRange(LLRender::TRIANGLES, 0, bt.mVerts - 1, bt.mIndices, 0);
            }
        }
        gGL.popMatrix();
    }

    // Two-sided alpha-cutout canopy shadow
    {
        LLGLDisable cull(GL_CULL_FACE);
        if (LLGLSLShader::sCurBoundShaderPtr) LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(0.42f);
        gGL.getTexUnit(0)->bindFast(mLeafDiff);
        for (ShChunk& sc : vis)
        {
            auto& list = sc.mC->mLod[sc.mLod].mLeaf;
            if (list.empty()) continue;
            gGL.pushMatrix();
            gGL.loadMatrix(gGLModelView);
            gGL.translatef(sc.mOrig.mV[VX], sc.mOrig.mV[VY], sc.mOrig.mV[VZ]);
            for (Batch& bt : list)
            {
                if (bt.mVB.isNull() || bt.mIndices == 0) continue;
                if (bt.mCustomTex.notNull())
                {
                    LLViewerFetchedTexture* ct = LLViewerTextureManager::getFetchedTexture(bt.mCustomTex, FTT_DEFAULT, true, LLGLTexture::BOOST_TERRAIN);
                    gGL.getTexUnit(0)->bindFast((ct && ct->hasGLTexture()) ? (LLViewerTexture*)ct : (LLViewerTexture*)mLeafDiff.get());
                }
                else
                {
                    gGL.getTexUnit(0)->bindFast(mLeafDiff);
                }
                bt.mVB->setBuffer();
                bt.mVB->drawRange(LLRender::TRIANGLES, 0, bt.mVerts - 1, bt.mIndices, 0);
            }
            gGL.popMatrix();
        }
    }
}
