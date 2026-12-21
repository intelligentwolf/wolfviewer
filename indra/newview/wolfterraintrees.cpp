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
#include "wolfdryvolumes.h"
#include "wolfgrid.h"
#include "wolfhurricane.h"
#include "wolfregionweather.h"
#include "wolfweather.h"

namespace
{
    constexpr F32 TAU = 6.2831853f;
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

    inline U32 mix32(U32 x)
    {
        x = (x ^ (x >> 16)) * 0x45d9f3bU;
        x = (x ^ (x >> 16)) * 0x45d9f3bU;
        return x ^ (x >> 16);
    }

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

    F32 stroke_len(const WolfTerrainPaint::Stroke& s)
    {
        F32 total = 0.f;
        for (size_t k = 2; k + 1 < s.mPoints.size(); k += 2)
        {
            const F32 dx = s.mPoints[k] - s.mPoints[k - 2];
            const F32 dy = s.mPoints[k + 1] - s.mPoints[k - 1];
            total += sqrtf(dx * dx + dy * dy);
        }
        return total;
    }

    void stroke_mid(const WolfTerrainPaint::Stroke& s, F32& mx, F32& my)
    {
        F32 sx = 0.f, sy = 0.f;
        S32 n = 0;
        for (size_t k = 0; k + 1 < s.mPoints.size(); k += 2)
        {
            sx += s.mPoints[k];
            sy += s.mPoints[k + 1];
            ++n;
        }
        if (n > 0) { mx = sx / (F32)n; my = sy / (F32)n; }
        else { mx = 0.f; my = 0.f; }
    }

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

    struct StrokeBox
    {
        size_t mIdx = 0;
        const WolfTerrainPaint::Stroke* mS = nullptr;
        F32 mHalf = 2.f;
        F32 mMinX = 0.f, mMinY = 0.f, mMaxX = 0.f, mMaxY = 0.f;
    };

    StrokeBox make_stroke_box(size_t idx, const WolfTerrainPaint::Stroke& s)
    {
        StrokeBox sb;
        sb.mIdx = idx;
        sb.mS = &s;
        sb.mHalf = WolfTerrainPaint::clampWidth(s.mWidth) * 0.5f;
        F32 x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (size_t k = 0; k + 1 < s.mPoints.size(); k += 2)
        {
            x0 = llmin(x0, s.mPoints[k]);     x1 = llmax(x1, s.mPoints[k]);
            y0 = llmin(y0, s.mPoints[k + 1]); y1 = llmax(y1, s.mPoints[k + 1]);
        }
        sb.mMinX = x0 - sb.mHalf;
        sb.mMinY = y0 - sb.mHalf;
        sb.mMaxX = x1 + sb.mHalf;
        sb.mMaxY = y1 + sb.mHalf;
        return sb;
    }

    struct BatchData
    {
        std::vector<TV> mVerts;
        std::vector<U16> mIndices;
    };

    struct TreePlacement
    {
        F32 mX = 0.f, mY = 0.f, mZ = 0.f;
        F32 mH = 11.5f;
        F32 mYaw = 0.f;
        F32 mPhase = 0.f;
        F32 mShade = 1.f;
        S32 mProtoId = 0;
    };

    void append_submesh(std::vector<BatchData>& batches, const WolfTerrainTrees::SubMesh& sm,
                        const TreePlacement& pl, bool is_leaf, S32& total_verts,
                        F32& zmin, F32& zmax)
    {
        if (sm.mVerts.empty() || sm.mIndices.empty()) return;
        if (total_verts + (S32)sm.mVerts.size() > WolfTerrainTrees::MAX_CHUNK_VERTS) return;
        if (batches.empty() || (batches.back().mVerts.size() + sm.mVerts.size()) > BATCH_MAX_VERTS)
        {
            batches.emplace_back();
            batches.back().mVerts.reserve(llmin((size_t)BATCH_MAX_VERTS, sm.mVerts.size() * 4));
            batches.back().mIndices.reserve(llmin((size_t)BATCH_MAX_VERTS * 2, sm.mIndices.size() * 4));
        }
        BatchData& bd = batches.back();
        const U32 vbase = (U32)bd.mVerts.size();
        const F32 ca = cosf(pl.mYaw), sa = sinf(pl.mYaw);
        const U8 gloss = is_leaf ? 38 : 18;

        for (const WolfTerrainTrees::ProtoVert& pv : sm.mVerts)
        {
            const F32 lx = pv.mPx * pl.mH;
            const F32 ly = pv.mPy * pl.mH;
            const F32 lz = pv.mPz * pl.mH;
            const LLVector3 p(pl.mX + ca * lx - sa * ly,
                              pl.mY + sa * lx + ca * ly,
                              pl.mZ + lz);
            const LLVector3 n(ca * pv.mNx - sa * pv.mNy,
                              sa * pv.mNx + ca * pv.mNy,
                              pv.mNz);
            LLVector4a t(ca * pv.mTx - sa * pv.mTy,
                         sa * pv.mTx + ca * pv.mTy,
                         pv.mTz,
                         pv.mTw);
            const F32 flex_m = pv.mSway * pl.mH * 0.032f;
            const F32 ao = is_leaf ? (0.86f + 0.16f * llclamp(pv.mPz, 0.f, 1.f))
                                   : (0.78f + 0.24f * smoothstepf(0.f, 0.45f, pv.mPz));
            const F32 sh = pl.mShade * ao;
            bd.mVerts.push_back({ p, n, t, LLVector2(pv.mU, pv.mV), encode_sway(flex_m, pv.mTip, pl.mPhase), to_col(sh, sh, sh, gloss) });
            zmin = llmin(zmin, p.mV[VZ]);
            zmax = llmax(zmax, p.mV[VZ]);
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
            dst.push_back({ vb, vc, ic });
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

    const F32 rx0 = (F32)c.mCx * CHUNK_M;
    const F32 ry0 = (F32)c.mCy * CHUNK_M;
    const F32 rx1 = rx0 + CHUNK_M;
    const F32 ry1 = ry0 + CHUNK_M;
    const F32 rsize = rgn->getWidth();

    struct HeroTree { size_t mIdx; F32 mX; F32 mY; const WolfTerrainPaint::Stroke* mS; };
    std::vector<HeroTree> heroes;
    std::vector<StrokeBox> local;

    for (size_t i = 0; i < rs.mStrokes.size(); ++i)
    {
        const WolfTerrainPaint::Stroke& s = rs.mStrokes[i];
        if (s.mPoints.size() < 2) continue;
        if (s.mSlot == -4 && stroke_len(s) < 1.25f)
        {
            F32 mx = 0.f, my = 0.f;
            stroke_mid(s, mx, my);
            heroes.push_back({ i, mx, my, &s });
        }
        StrokeBox sb = make_stroke_box(i, s);
        if (sb.mMaxX < rx0 - 10.f || sb.mMinX > rx1 + 10.f || sb.mMaxY < ry0 - 10.f || sb.mMinY > ry1 + 10.f) continue;
        local.push_back(sb);
    }
    if (local.empty()) return true;

    auto cleared_after = [&](F32 x, F32 y, size_t after_idx) -> bool
    {
        for (const StrokeBox& sb : local)
        {
            if (sb.mIdx <= after_idx || sb.mS->mSlot == -3 || sb.mS->mSlot == -4) continue;
            if (x < sb.mMinX || x > sb.mMaxX || y < sb.mMinY || y > sb.mMaxY) continue;
            const F32 d = stroke_dist(*sb.mS, x, y, sb.mS->mSlot == -2);
            if (d <= sb.mHalf && (sb.mS->mSlot == -2 || sb.mS->mOpacity >= 0.45f)) return true;
        }
        return false;
    };

    const LLSurface& land = rgn->getLand();
    const F32 water_h = rgn->getWaterHeight();
    const LLVector3d rgn_orig_g = rgn->getOriginGlobal();
    const LLVector3 rgn_orig_a = rgn->getOriginAgent();
    const F32 mid_z = land.resolveHeightRegion(llclamp(rx0 + CHUNK_M * 0.5f, 0.f, rsize - 0.1f),
                                               llclamp(ry0 + CHUNK_M * 0.5f, 0.f, rsize - 0.1f));
    c.mZBase = std::isfinite(mid_z) ? mid_z : 20.f;

    bool incomplete = false;
    std::vector<TreePlacement> placements;

    auto add_tree = [&](F32 x, F32 y, S32 preset, F32 height_m, U32 seed)
    {
        if (x < rx0 || x >= rx1 || y < ry0 || y >= ry1 || x < 0.f || y < 0.f || x >= rsize || y >= rsize) return;
        const LLSurfacePatch* patch = land.getPatchesPerEdge() > 0
            ? land.resolvePatchRegion(LLVector3(x, y, 0.f)) : nullptr;
        if (!patch || !patch->getHasReceivedData()) { incomplete = true; return; }
        const F32 gz = land.resolveHeightRegion(x, y);
        if (!std::isfinite(gz) || (gz < water_h - 0.08f && !WolfDryVolumes::instance().contains(rgn_orig_a + LLVector3(x, y, gz)))) return;
        const LLVector3 sn = land.resolveNormalGlobal(
            LLVector3d(rgn_orig_g.mdV[VX] + x, rgn_orig_g.mdV[VY] + y, gz));
        if (sn.mV[VZ] < 0.42f) return;

        const S32 p_idx = WolfTerrainPaint::clampTreePreset(preset);
        const U32 hA = mix32(seed);
        const U32 hB = mix32(hA ^ 0x9e3779b9U);
        const S32 proto_id = PRESET_PROTOS[p_idx][hA % 3U];
        const F32 scale_jit = 0.84f + ((F32)(hB & 0xffffU) / 65535.f) * 0.34f;
        const F32 h_final = llclamp(height_m * scale_jit, 1.8f, 30.f);
        TreePlacement pl;
        pl.mX = x - rx0;
        pl.mY = y - ry0;
        pl.mZ = gz - c.mZBase - h_final * 0.04f;
        pl.mH = h_final;
        pl.mYaw = ((F32)((hA >> 8) & 0xffffU) / 65535.f) * TAU;
        pl.mPhase = (F32)((hB >> 16) & 0xffffU) / 65535.f;
        pl.mShade = 0.90f + ((F32)(hB & 0xffU) / 255.f) * 0.18f;
        pl.mProtoId = llclamp(proto_id, 0, (S32)mProtos.size() - 1);
        placements.push_back(pl);
    };

    // 1. Click-planted hero trees
    std::vector<HeroTree> kept_heroes;
    for (const HeroTree& ht : heroes)
    {
        if (cleared_after(ht.mX, ht.mY, ht.mIdx)) continue;
        kept_heroes.push_back(ht);
        if (ht.mX >= rx0 && ht.mX < rx1 && ht.mY >= ry0 && ht.mY < ry1)
        {
            const U32 seed = (U32)(ht.mIdx + 1) * 2654435761U ^ (U32)(S32)(ht.mX * 13.f);
            add_tree(ht.mX, ht.mY, ht.mS->mTreePreset, ht.mS->mTreeHeight, seed);
        }
    }

    // 2. Dragged woodland scatter (deterministic jittered grid)
    constexpr F32 CELL = 4.5f;
    const S32 gx0 = (S32)floorf(rx0 / CELL);
    const S32 gx1 = (S32)ceilf(rx1 / CELL);
    const S32 gy0 = (S32)floorf(ry0 / CELL);
    const S32 gy1 = (S32)ceilf(ry1 / CELL);
    for (S32 gy = gy0; gy < gy1; ++gy)
    {
        for (S32 gx = gx0; gx < gx1; ++gx)
        {
            const U32 seed = mix32((U32)gx * 73856093U ^ (U32)gy * 19349663U ^ 0x51a3c9U);
            const F32 r1 = (F32)(seed & 0xffffU) / 65535.f;
            const F32 r2 = (F32)((seed >> 16) & 0xffffU) / 65535.f;
            const F32 px = ((F32)gx + 0.18f + 0.64f * r1) * CELL;
            const F32 py = ((F32)gy + 0.18f + 0.64f * r2) * CELL;
            if (px < rx0 || px >= rx1 || py < ry0 || py >= ry1) continue;

            const StrokeBox* best = nullptr;
            for (const StrokeBox& sb : local)
            {
                if (sb.mS->mSlot != -4) continue;
                if (stroke_len(*sb.mS) < 1.25f) continue;
                if (px < sb.mMinX || px > sb.mMaxX || py < sb.mMinY || py > sb.mMaxY) continue;
                if (stroke_dist(*sb.mS, px, py, false) <= sb.mHalf) best = &sb;
            }
            if (!best || cleared_after(px, py, best->mIdx)) continue;

            const F32 th = WolfTerrainPaint::clampTreeHeight(best->mS->mTreeHeight);
            const F32 dens = WolfTerrainPaint::clampOpacity(best->mS->mOpacity);
            const F32 spacing = llclamp((th * 0.42f) / sqrtf(dens), 3.2f, 15.0f);
            const F32 prob = llmin(1.0f, (CELL * CELL) / (spacing * spacing));
            const F32 roll = (F32)(mix32(seed ^ 0x27d4eb2dU) & 0xffffU) / 65535.f;
            if (roll > prob) continue;

            bool near_hero = false;
            for (const HeroTree& ht : kept_heroes)
            {
                const F32 dx = px - ht.mX, dy = py - ht.mY;
                const F32 hero_r = llmin(2.2f, spacing * 0.30f);
                if (dx * dx + dy * dy < hero_r * hero_r) { near_hero = true; break; }
            }
            if (near_hero) continue;
            add_tree(px, py, best->mS->mTreePreset, th, seed ^ 0x85ebca6bU);
        }
    }

    if (incomplete) c.mRetryAt = LLFrameTimer::getElapsedSeconds() + INCOMPLETE_RETRY_S;
    if (placements.empty()) return true;

    F32 zmin = 1e9f, zmax = -1e9f;
    for (S32 lod = 0; lod < 2; ++lod)
    {
        std::vector<BatchData> wood_data[BARK_COUNT];
        std::vector<BatchData> leaf_data;
        S32 total_verts = 0;
        for (const TreePlacement& pl : placements)
        {
            const TreeProto& pr = mProtos[pl.mProtoId];
            append_submesh(wood_data[pr.mBarkId], pr.mLod[lod].mWood, pl, false, total_verts, zmin, zmax);
            append_submesh(leaf_data, pr.mLod[lod].mLeaf, pl, true, total_verts, zmin, zmax);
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
                bt.mVB->setBuffer();
                bt.mVB->drawRange(LLRender::TRIANGLES, 0, bt.mVerts - 1, bt.mIndices, 0);
            }
            gGL.popMatrix();
        }
    }
}
