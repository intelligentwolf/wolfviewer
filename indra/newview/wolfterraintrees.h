/**
 * @file wolfterraintrees.h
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

#ifndef WOLF_TERRAIN_TREES_H
#define WOLF_TERRAIN_TREES_H

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "llpointer.h"
#include "llsingleton.h"
#include "v3math.h"
#include "wolfterrainpaint.h"

class LLCamera;
class LLVertexBuffer;
class LLViewerRegion;
class LLViewerTexture;

/**
 * [PAINTED TREES 2026-12-21] Zero-Land-Impact 3D CC0 Poly Haven trees painted via WolfTerrainPaint
 * (slot -4). Short clicks plant a single hero tree directly under the cursor; dragged strokes
 * scatter deterministic jittered woodland groves. Reuses precompiled gWolfPaintGrassProgram
 * (zero shader changes, full Vulkan SPIR-V compatibility) with wind sway, snow frost on upper
 * canopies only (vertical bark stays clear), rain darkening, and cascaded sun/moon shadows.
 */
class WolfTerrainTrees : public LLSingleton<WolfTerrainTrees>
{
    LLSINGLETON(WolfTerrainTrees);
    ~WolfTerrainTrees();

public:
    static constexpr F32 CHUNK_M = 32.f;
    static constexpr F32 BUILD_R = 256.f;
    static constexpr F32 KEEP_R = 304.f;
    static constexpr F32 LOD0_R = 76.f;
    static constexpr F32 SHADOW_R = 96.f;
    static constexpr F32 TELEPORT_M = 200.f;
    static constexpr F64 IDLE_RELEASE_S = 20.0;
    static constexpr F64 INCOMPLETE_RETRY_S = 3.0;
    static constexpr S32 MAX_CHUNK_VERTS = 180000;
    static constexpr S32 BARK_COUNT = 3;

    void idle();
    void renderDeferred();
    void renderShadow(LLCamera& shadow_cam);
    void reset();

    S32 chunkCount() const { return (S32)mChunks.size(); }

    struct ProtoVert
    {
        F32 mPx, mPy, mPz;
        F32 mNx, mNy, mNz;
        F32 mTx, mTy, mTz, mTw;
        F32 mU, mV;
        F32 mSway, mTip;
    };

    struct SubMesh
    {
        std::vector<ProtoVert> mVerts;
        std::vector<U16> mIndices;
    };

    struct TreeLod
    {
        SubMesh mWood;
        SubMesh mLeaf;
    };

    struct TreeProto
    {
        U32 mBarkId = 0;
        F32 mNaturalH = 12.f;
        F32 mCrownR = 0.4f;
        TreeLod mLod[2];
    };

    struct Batch
    {
        LLPointer<LLVertexBuffer> mVB;
        U32 mVerts = 0;
        U32 mIndices = 0;
        LLUUID mCustomTex;
    };

private:
    struct ChunkKey
    {
        U64 mHandle = 0;
        S32 mCx = 0;
        S32 mCy = 0;
        bool operator==(const ChunkKey& o) const { return mHandle == o.mHandle && mCx == o.mCx && mCy == o.mCy; }
    };
    struct ChunkKeyHash
    {
        size_t operator()(const ChunkKey& k) const;
    };

    struct ChunkLod
    {
        std::vector<Batch> mWood[BARK_COUNT];
        std::vector<Batch> mLeaf;
        bool empty() const
        {
            if (!mLeaf.empty()) return false;
            for (S32 b = 0; b < BARK_COUNT; ++b) if (!mWood[b].empty()) return false;
            return true;
        }
    };

    struct Chunk
    {
        U64 mHandle = 0;
        S32 mCx = 0;
        S32 mCy = 0;
        F32 mZBase = 0.f;
        F32 mZMin = 0.f;
        F32 mZMax = 0.f;
        std::string mSig;
        F64 mLastWanted = 0.0;
        F64 mRetryAt = 0.0;
        bool mDirty = true;
        ChunkLod mLod[2];
    };

    struct RegionStrokes
    {
        std::string mSig;
        bool mEnabled = false;
        bool mHasTrees = false;
        std::vector<WolfTerrainPaint::Stroke> mStrokes;
    };

    bool loadAssets();
    bool buildChunk(Chunk& c, LLViewerRegion* rgn, const RegionStrokes& rs);
    void computeWind(LLViewerRegion* rgn, const LLVector3& cam, F32& out_wx, F32& out_wy, F32& out_freq) const;

    std::unordered_map<ChunkKey, Chunk, ChunkKeyHash> mChunks;
    std::map<U64, RegionStrokes> mRegionStrokes;
    std::vector<TreeProto> mProtos;
    LLPointer<LLViewerTexture> mBarkDiff[BARK_COUNT];
    LLPointer<LLViewerTexture> mBarkNorm[BARK_COUNT];
    LLPointer<LLViewerTexture> mLeafDiff;
    LLPointer<LLViewerTexture> mLeafNorm;
    bool mAssetsTried = false;
    bool mAssetsReady = false;
    LLVector3 mLastCam;
    bool mHasLastCam = false;
    bool mActive = false;
};

#endif // WOLF_TERRAIN_TREES_H
