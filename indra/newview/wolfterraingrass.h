/**
 * @file wolfterraingrass.h
 * @brief WolfViewer: painted 3D mesh grass on terrain strokes (WolfTerrainPaint t = -3).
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

#ifndef WOLF_TERRAIN_GRASS_H
#define WOLF_TERRAIN_GRASS_H

#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "llpointer.h"
#include "llsingleton.h"
#include "v3dmath.h"
#include "v3math.h"
#include "wolfterrainpaint.h"

class LLCamera;
class LLImageRaw;
class LLVertexBuffer;
class LLViewerRegion;
class LLViewerTexture;

/**
 * [MESH GRASS 2026-12-10] 3D curved mesh grass grown on WolfTerrainPaint grass strokes (slot -3).
 *
 * Chunked deterministically in 16 m x 16 m cells round the camera out to BUILD_R (76 m), rendered
 * into the deferred G-buffer alongside WolfUnderSea via gWolfPaintGrassProgram (with wind /
 * hurricane sway, snow cover frost/weight, rain darkening, avatar trampling, and smooth far-ring
 * sink fade). Clipping against steep cliffs, water level, erase strokes (-1), painted water
 * ribbons (-2), and opaque painted road/ground textures (0..5) happens during chunk build so grass
 * behaves naturally around paths and water.
 */
class WolfTerrainGrass : public LLSingleton<WolfTerrainGrass>
{
    LLSINGLETON(WolfTerrainGrass);
    ~WolfTerrainGrass();

public:
    static constexpr F32 CHUNK_M = 16.f;
    static constexpr F32 BUILD_R = 76.f;
    static constexpr F32 KEEP_R = 104.f;
    static constexpr F32 FADE_START_M = 58.f;
    static constexpr F32 FADE_END_M = 76.f;
    static constexpr F32 TELEPORT_M = 200.f;
    static constexpr F64 IDLE_RELEASE_S = 20.0;
    static constexpr F64 INCOMPLETE_RETRY_S = 3.0;
    static constexpr S32 MAX_CHUNK_VERTS = 600000;

    /** Called every frame from LLAppViewer::idle() right after WolfTerrainPaint::idle(). */
    void idle();
    /** Called every frame from LLPipeline::renderDeferred() right beside WolfUnderSea::renderDeferred(). */
    void renderDeferred();
    /** Called every frame from LLPipeline::renderShadow() inside cascade 0 beside WolfFarProxy. */
    void renderShadow(LLCamera& shadow_cam);
    /** Drop all cached chunks and loaded asset state (e.g. teleport or leaving Wolf grid). */
    void reset();

    /** Diagnostics: active non-empty chunk count and drawn vertices. */
    S32 chunkCount() const { return (S32)mChunks.size(); }

    struct ProtoVert
    {
        F32 mPx, mPy, mPz;
        F32 mNx, mNy, mNz;
        F32 mTx, mTy, mTz, mTw;
        F32 mU, mV;
    };

    struct MeshProto
    {
        U32 mGroup = 0;
        F32 mNaturalH = 0.25f;
        F32 mNaturalR = 0.40f;
        std::vector<ProtoVert> mVerts;
        std::vector<U16> mIndices;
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

    struct Chunk
    {
        struct Batch
        {
            LLPointer<LLVertexBuffer> mVB;
            U32 mVerts = 0;
            U32 mIndices = 0;
            LLUUID mCustomTex;
        };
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
        U32 mTotalVerts = 0;
        std::vector<Batch> mBatches;
    };

    struct RegionStrokes
    {
        std::string mSig;
        bool mEnabled = false;
        bool mHasGrass = false;
        std::vector<WolfTerrainPaint::Stroke> mStrokes;
    };

    bool loadAssets();
    bool buildChunk(Chunk& c, LLViewerRegion* rgn, const RegionStrokes& rs);
    void computeWind(LLViewerRegion* rgn, const LLVector3& cam, F32& out_wx, F32& out_wy, F32& out_freq) const;

    std::unordered_map<ChunkKey, Chunk, ChunkKeyHash> mChunks;
    std::map<U64, RegionStrokes> mRegionStrokes;
    static constexpr S32 GROUP_COUNT = 12;
    std::vector<MeshProto> mProtos;
    std::vector<U32> mGroupProtos[GROUP_COUNT];
    LLPointer<LLViewerTexture> mDiffAtlas;
    LLPointer<LLViewerTexture> mNormAtlas;
    bool mAssetsTried = false;
    bool mAssetsReady = false;
    LLVector3 mLastCam;
    bool mHasLastCam = false;
    bool mActive = false;
};

#endif // WOLF_TERRAIN_GRASS_H
