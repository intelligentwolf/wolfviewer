/**
 * @file wolfroadsgen.h
 * @brief WolfViewer: prim layout & terrain-cutout specification builder shared by WolfFloaterRoads and offline tests.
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

#ifndef WOLF_ROADS_GEN_H
#define WOLF_ROADS_GEN_H

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "linden_common.h"
#include "indra_constants.h"
#include "llmath.h"
#include "llquaternion.h"
#include "lluuid.h"
#include "material_codes.h"
#include "v2math.h"
#include "v3math.h"
#include "v4color.h"
#include "wolfroadsmath.h"

namespace WolfRoadsGen
{
    // Verified OpenSim / Wolf Territories library textures in robust.fsassets
    inline const LLUUID& imgWhite()
    {
        static const LLUUID id("5748decc-f629-461c-9a36-a35a221fe21f"); // IMG_WHITE (llviewerobject.h / indra_constants.cpp)
        return id;
    }
    inline const LLUUID& texFarmGrass()
    {
        static const LLUUID id("abb783e6-3e93-26c0-248a-247666855da3"); // Terrain Grass
        return id;
    }
    inline const LLUUID& texFarmGravel()
    {
        static const LLUUID id("00000000-0000-2222-3333-100000001014"); // gravel
        return id;
    }
    inline const LLUUID& texFarmWood()
    {
        static const LLUUID id("00000000-0000-2222-3333-100000001043"); // wood1
        return id;
    }
    inline const LLUUID& texFarmStone()
    {
        static const LLUUID id("00000000-0000-2222-3333-100000001028"); // rockwallbig
        return id;
    }

    struct PrimSpec
    {
        enum EShape { SHAPE_BOX = 0, SHAPE_ARCH = 1, SHAPE_CYLINDER = 2, SHAPE_DISC_SECTOR = 3 };
        EShape mShape = SHAPE_BOX;
        LLVector3 mCentre;
        LLVector3 mScale;
        LLQuaternion mRot;
        U8 mMaterial = LL_MCODE_STONE;
        F32 mHollow = 0.f;
        F32 mBeginS = 0.f;
        F32 mEndS = 1.f;
        F32 mRatioX = 1.f;
        F32 mRatioY = 1.f;
        LLColor4 mColor = LLColor4::white;
        LLUUID mTexture = imgWhite();
        U8 mShiny = 0;
        bool mFullbright = false;
        F32 mGlow = 0.f;
        LLVector2 mRepeat = LLVector2(1.f, 1.f);
        bool mLight = false;
        LLColor4 mLightColor = LLColor4(1.0f, 0.88f, 0.68f, 1.f);
        F32 mLightRadius = 12.f;
        F32 mLightIntensity = 1.f;
        std::string mName = "Wolf Road";
    };

    struct CutoutBoxSpec
    {
        LLVector3 mCentre;
        LLVector3 mSize;
        F32 mYawDeg = 0.f;
    };

    struct StylePalette
    {
        LLColor4 mDeck;
        LLColor4 mKerb;
        LLColor4 mBridgeWall;
        LLColor4 mPier;
        LLColor4 mTunnelArch;
        LLColor4 mTunnelPortal;
        U8 mDeckMaterial = LL_MCODE_STONE;
        U8 mWallMaterial = LL_MCODE_STONE;
        U8 mDeckShiny = 0;
    };

    inline StylePalette paletteFor(WolfRoadsMath::EStyle style)
    {
        StylePalette p;
        switch (style)
        {
        case WolfRoadsMath::STYLE_COBBLE:
            p.mDeck         = LLColor4(0.46f, 0.44f, 0.42f, 1.f);
            p.mKerb         = LLColor4(0.64f, 0.61f, 0.57f, 1.f);
            p.mBridgeWall   = LLColor4(0.58f, 0.55f, 0.50f, 1.f);
            p.mPier         = LLColor4(0.48f, 0.45f, 0.41f, 1.f);
            p.mTunnelArch   = LLColor4(0.36f, 0.34f, 0.32f, 1.f);
            p.mTunnelPortal = LLColor4(0.55f, 0.52f, 0.48f, 1.f);
            p.mDeckMaterial = LL_MCODE_STONE;
            p.mWallMaterial = LL_MCODE_STONE;
            p.mDeckShiny    = 0;
            break;
        case WolfRoadsMath::STYLE_TIMBER:
            p.mDeck         = LLColor4(0.43f, 0.30f, 0.19f, 1.f);
            p.mKerb         = LLColor4(0.54f, 0.39f, 0.24f, 1.f);
            p.mBridgeWall   = LLColor4(0.38f, 0.25f, 0.15f, 1.f);
            p.mPier         = LLColor4(0.32f, 0.22f, 0.14f, 1.f);
            p.mTunnelArch   = LLColor4(0.34f, 0.24f, 0.16f, 1.f);
            p.mTunnelPortal = LLColor4(0.42f, 0.31f, 0.20f, 1.f);
            p.mDeckMaterial = LL_MCODE_WOOD;
            p.mWallMaterial = LL_MCODE_WOOD;
            p.mDeckShiny    = 0;
            break;
        case WolfRoadsMath::STYLE_GRAVEL:
            p.mDeck         = LLColor4(0.49f, 0.46f, 0.39f, 1.f);
            p.mKerb         = LLColor4(0.56f, 0.53f, 0.47f, 1.f);
            p.mBridgeWall   = LLColor4(0.50f, 0.47f, 0.42f, 1.f);
            p.mPier         = LLColor4(0.44f, 0.42f, 0.38f, 1.f);
            p.mTunnelArch   = LLColor4(0.38f, 0.36f, 0.33f, 1.f);
            p.mTunnelPortal = LLColor4(0.50f, 0.47f, 0.42f, 1.f);
            p.mDeckMaterial = LL_MCODE_STONE;
            p.mWallMaterial = LL_MCODE_STONE;
            p.mDeckShiny    = 0;
            break;
        case WolfRoadsMath::STYLE_FARM_TRACK:
            p.mDeck         = LLColor4(0.54f, 0.48f, 0.40f, 1.f);
            p.mKerb         = LLColor4(0.58f, 0.63f, 0.43f, 1.f);
            p.mBridgeWall   = LLColor4(0.46f, 0.36f, 0.25f, 1.f);
            p.mPier         = LLColor4(0.48f, 0.45f, 0.40f, 1.f);
            p.mTunnelArch   = LLColor4(0.46f, 0.43f, 0.39f, 1.f);
            p.mTunnelPortal = LLColor4(0.54f, 0.50f, 0.45f, 1.f);
            p.mDeckMaterial = LL_MCODE_STONE;
            p.mWallMaterial = LL_MCODE_WOOD;
            p.mDeckShiny    = 0;
            break;
        case WolfRoadsMath::STYLE_SPACE_ROAD:
            p.mDeck         = LLColor4(0.10f, 0.13f, 0.19f, 1.f);
            p.mKerb         = LLColor4(0.18f, 0.92f, 1.00f, 1.f);
            p.mBridgeWall   = LLColor4(0.18f, 0.92f, 1.00f, 1.f);
            p.mPier         = LLColor4(0.15f, 0.18f, 0.25f, 1.f);
            p.mTunnelArch   = LLColor4(0.12f, 0.15f, 0.22f, 1.f);
            p.mTunnelPortal = LLColor4(0.18f, 0.22f, 0.31f, 1.f);
            p.mDeckMaterial = LL_MCODE_METAL;
            p.mWallMaterial = LL_MCODE_METAL;
            p.mDeckShiny    = 2;
            break;
        case WolfRoadsMath::STYLE_ASPHALT:
        default:
            p.mDeck         = LLColor4(0.20f, 0.21f, 0.24f, 1.f);
            p.mKerb         = LLColor4(0.66f, 0.67f, 0.69f, 1.f);
            p.mBridgeWall   = LLColor4(0.62f, 0.64f, 0.67f, 1.f);
            p.mPier         = LLColor4(0.54f, 0.56f, 0.59f, 1.f);
            p.mTunnelArch   = LLColor4(0.33f, 0.35f, 0.39f, 1.f);
            p.mTunnelPortal = LLColor4(0.56f, 0.58f, 0.62f, 1.f);
            p.mDeckMaterial = LL_MCODE_STONE;
            p.mWallMaterial = LL_MCODE_STONE;
            p.mDeckShiny    = 1;
            break;
        }
        return p;
    }

    inline bool isDeckName(const std::string& name)
    {
        return name == "Wolf Road Deck" || name == "Wolf Bridge Deck"
            || name == "Wolf Tunnel Roadbed" || name == "Wolf Space Deck";
    }

    inline bool isTrimmableRoadDetailName(const std::string& name)
    {
        return name == "Wolf Sidewalk Kerb" || name == "Wolf Bridge Parapet"
            || name == "Wolf Road Marking" || name == "Wolf Track Rut"
            || name == "Wolf Track Crown" || name == "Wolf Track Verge"
            || name == "Wolf Space Edge" || name == "Wolf Space Guide"
            || name == "Wolf Tunnel Wall";
    }

    inline std::vector<std::vector<PrimSpec>> partitionIntoLinkChunks(const std::vector<PrimSpec>& specs)
    {
        std::vector<std::vector<PrimSpec>> chunks;
        std::vector<PrimSpec> chunk;
        LLVector3 chunkMin, chunkMax;
        auto flush = [&]()
        {
            if (chunk.empty()) return;
            for (size_t i = 0; i < chunk.size(); ++i)
            {
                if (isDeckName(chunk[i].mName))
                {
                    if (i > 0) std::swap(chunk[0], chunk[i]);
                    break;
                }
            }
            chunks.push_back(std::move(chunk));
            chunk.clear();
        };
        for (const PrimSpec& s : specs)
        {
            const LLVector3& p = s.mCentre;
            if (chunk.empty())
            {
                chunkMin = chunkMax = p;
                chunk.push_back(s);
                continue;
            }
            LLVector3 nextMin(llmin(chunkMin.mV[VX], p.mV[VX]), llmin(chunkMin.mV[VY], p.mV[VY]), llmin(chunkMin.mV[VZ], p.mV[VZ]));
            LLVector3 nextMax(llmax(chunkMax.mV[VX], p.mV[VX]), llmax(chunkMax.mV[VY], p.mV[VY]), llmax(chunkMax.mV[VZ], p.mV[VZ]));
            if (chunk.size() >= 64 || (nextMax - nextMin).magVec() > 40.f)
            {
                flush();
                chunkMin = chunkMax = p;
            }
            else
            {
                chunkMin = nextMin;
                chunkMax = nextMax;
            }
            chunk.push_back(s);
        }
        flush();
        return chunks;
    }

    inline LLQuaternion makeTiltedDiscRot(const WolfRoadsMath::Vec2& startDirXY, const LLVector3& upUnit)
    {
        LLVector3 zAxis = upUnit;
        if (zAxis.normVec() < 1e-4f) zAxis = LLVector3::z_axis;
        LLVector3 xAxis(startDirXY.x, startDirXY.y, 0.f);
        xAxis -= zAxis * (xAxis * zAxis);
        if (xAxis.normVec() < 1e-4f) xAxis = LLVector3::x_axis;
        LLVector3 yAxis = zAxis % xAxis;
        yAxis.normVec();
        return LLQuaternion(xAxis, yAxis, zAxis);
    }

    // Build right-handed rotation aligning local +Z along zDir and local +Y near rightHint.
    inline LLQuaternion rotFromZAndRight(const LLVector3& zDir, const LLVector3& rightHint)
    {
        LLVector3 z = zDir;
        if (z.normVec() < 1e-4f) z = LLVector3::z_axis;
        LLVector3 y = rightHint - z * (rightHint * z);
        if (y.normVec() < 1e-4f)
        {
            y = (fabsf(z * LLVector3::y_axis) < 0.9f) ? (z % LLVector3::y_axis) : (z % LLVector3::x_axis);
            if (y.normVec() < 1e-4f) y = LLVector3::y_axis;
        }
        LLVector3 x = y % z;
        x.normVec();
        return LLQuaternion(x, y, z);
    }

    // Sweep mitred cylindrical luminous edge rail chords around a bend or junction corner arc.
    inline void addSpaceEdgeArcChords(std::vector<PrimSpec>& specs,
                                      const LLVector3& arcCenterTop,
                                      const LLVector3& upUnit,
                                      const WolfRoadsMath::Vec2& startRadialXY,
                                      F32 sweepRad,
                                      F32 radiusM,
                                      F32 diamM,
                                      const LLColor4& glowCol)
    {
        if (sweepRad < 0.04f || radiusM < 0.15f) return;
        LLVector3 zUp = upUnit;
        if (zUp.normVec() < 1e-4f) zUp = LLVector3::z_axis;
        LLVector3 xRad(startRadialXY.x, startRadialXY.y, 0.f);
        xRad -= zUp * (xRad * zUp);
        if (xRad.normVec() < 1e-4f) return;
        LLVector3 yRad = zUp % xRad;
        yRad.normVec();

        const S32 steps = llclamp((S32)ceilf(sweepRad / 0.24f), 2, 10);
        const F32 subAng = sweepRad / (F32)steps;
        const F32 mitrePad = diamM * 0.5f * tanf(llmin(0.45f, subAng * 0.5f));
        const LLVector3 railCenter = arcCenterTop - zUp * 0.06f;
        for (S32 s = 0; s < steps; ++s)
        {
            const F32 a0 = (F32)s * subAng;
            const F32 a1 = (F32)(s + 1) * subAng;
            const LLVector3 p0 = railCenter + (xRad * cosf(a0) + yRad * sinf(a0)) * radiusM;
            const LLVector3 p1 = railCenter + (xRad * cosf(a1) + yRad * sinf(a1)) * radiusM;
            const LLVector3 chord = p1 - p0;
            const F32 len = chord.magVec();
            if (len < 0.04f) continue;
            const LLVector3 rMid = (xRad * cosf(0.5f * (a0 + a1)) + yRad * sinf(0.5f * (a0 + a1)));
            PrimSpec rail;
            rail.mShape = PrimSpec::SHAPE_CYLINDER;
            rail.mCentre = (p0 + p1) * 0.5f;
            rail.mScale = LLVector3(diamM, diamM, len + mitrePad * 2.f + 0.02f);
            rail.mRot = rotFromZAndRight(chord, rMid);
            rail.mMaterial = LL_MCODE_LIGHT;
            rail.mColor = glowCol;
            rail.mShiny = 2;
            rail.mFullbright = true;
            rail.mGlow = 0.32f;
            rail.mName = "Wolf Space Edge";
            specs.push_back(rail);
        }
    }

    inline void addSpaceSupport(std::vector<PrimSpec>& specs,
                                const LLVector3& bPt,
                                const LLQuaternion& yawRot,
                                F32 roadWidthM,
                                F32 pierBottomZ,
                                bool floatingPod,
                                const LLColor4& cyanCol,
                                const LLColor4& hullCol)
    {
        const LLVector3 fwd = LLVector3::x_axis * yawRot;
        const LLVector3 right(fwd.mV[VY], -fwd.mV[VX], 0.f);
        const F32 deckUnderZ = bPt.mV[VZ] - 0.34f;
        const F32 wingY = llmax(2.6f, roadWidthM + 0.52f);

        PrimSpec cradle;
        cradle.mShape = PrimSpec::SHAPE_BOX;
        cradle.mCentre = LLVector3(bPt.mV[VX], bPt.mV[VY], deckUnderZ - 0.20f);
        cradle.mScale = LLVector3(1.18f, wingY, 0.42f);
        cradle.mRatioX = 0.85f;
        cradle.mRatioY = 0.62f;
        cradle.mRot = yawRot;
        cradle.mMaterial = LL_MCODE_METAL;
        cradle.mColor = hullCol;
        cradle.mShiny = 3;
        cradle.mName = "Wolf Space Support";
        specs.push_back(cradle);

        PrimSpec coreRing;
        coreRing.mShape = PrimSpec::SHAPE_CYLINDER;
        coreRing.mCentre = LLVector3(bPt.mV[VX], bPt.mV[VY], deckUnderZ - 0.42f);
        coreRing.mScale = LLVector3(llclamp(roadWidthM * 0.24f, 1.15f, 1.80f),
                                    llclamp(roadWidthM * 0.24f, 1.15f, 1.80f), 0.14f);
        coreRing.mRot = yawRot;
        coreRing.mMaterial = LL_MCODE_LIGHT;
        coreRing.mColor = cyanCol;
        coreRing.mFullbright = true;
        coreRing.mGlow = 0.30f;
        coreRing.mName = "Wolf Space Support";
        specs.push_back(coreRing);

        const F32 wingOff = llmax(1.1f, roadWidthM * 0.35f);
        if (floatingPod)
        {
            for (F32 side : { -1.f, 1.f })
            {
                const LLVector3 podBase(bPt.mV[VX] + right.mV[VX] * (side * wingOff),
                                        bPt.mV[VY] + right.mV[VY] * (side * wingOff),
                                        deckUnderZ - 0.40f);
                PrimSpec bell;
                bell.mShape = PrimSpec::SHAPE_CYLINDER;
                bell.mCentre = podBase - LLVector3(0.f, 0.f, 0.56f);
                bell.mScale = LLVector3(1.36f, 1.36f, 1.12f);
                bell.mRatioX = 0.58f;
                bell.mRatioY = 0.58f;
                bell.mRot = yawRot;
                bell.mMaterial = LL_MCODE_METAL;
                bell.mColor = hullCol;
                bell.mShiny = 3;
                bell.mName = "Wolf Space Support";
                specs.push_back(bell);

                PrimSpec emitter;
                emitter.mShape = PrimSpec::SHAPE_CYLINDER;
                emitter.mCentre = podBase - LLVector3(0.f, 0.f, 1.14f);
                emitter.mScale = LLVector3(0.92f, 0.92f, 0.16f);
                emitter.mRot = yawRot;
                emitter.mMaterial = LL_MCODE_LIGHT;
                emitter.mColor = cyanCol;
                emitter.mFullbright = true;
                emitter.mGlow = 0.42f;
                if (side > 0.f)
                {
                    emitter.mLight = true;
                    emitter.mLightColor = cyanCol;
                    emitter.mLightRadius = 11.f;
                    emitter.mLightIntensity = 0.85f;
                }
                emitter.mName = "Wolf Space Support";
                specs.push_back(emitter);

                PrimSpec hoverRing;
                hoverRing.mShape = PrimSpec::SHAPE_CYLINDER;
                hoverRing.mCentre = podBase - LLVector3(0.f, 0.f, 1.56f);
                hoverRing.mScale = LLVector3(1.44f, 1.44f, 0.10f);
                hoverRing.mHollow = 0.74f;
                hoverRing.mRot = yawRot;
                hoverRing.mMaterial = LL_MCODE_LIGHT;
                hoverRing.mColor = cyanCol;
                hoverRing.mFullbright = true;
                hoverRing.mGlow = 0.36f;
                hoverRing.mName = "Wolf Space Support";
                specs.push_back(hoverRing);
            }
            return;
        }

        const F32 pierTopZ = deckUnderZ - 0.36f;
        const F32 footZ = llmax(pierBottomZ, pierTopZ - 62.0f);
        const F32 footDiam = llclamp(roadWidthM * 0.52f, 2.2f, 5.2f);
        if (pierTopZ <= footZ + 0.6f) return;

        PrimSpec pad;
        pad.mShape = PrimSpec::SHAPE_CYLINDER;
        pad.mCentre = LLVector3(bPt.mV[VX], bPt.mV[VY], footZ + 0.28f);
        pad.mScale = LLVector3(footDiam, footDiam, 0.56f);
        pad.mRatioX = 0.72f;
        pad.mRatioY = 0.72f;
        pad.mRot = yawRot;
        pad.mMaterial = LL_MCODE_METAL;
        pad.mColor = hullCol;
        pad.mShiny = 2;
        pad.mName = "Wolf Space Support";
        specs.push_back(pad);

        PrimSpec collar;
        collar.mShape = PrimSpec::SHAPE_CYLINDER;
        collar.mCentre = LLVector3(bPt.mV[VX], bPt.mV[VY], footZ + 0.62f);
        collar.mScale = LLVector3(footDiam * 0.78f, footDiam * 0.78f, 0.14f);
        collar.mRot = yawRot;
        collar.mMaterial = LL_MCODE_LIGHT;
        collar.mColor = cyanCol;
        collar.mFullbright = true;
        collar.mGlow = 0.28f;
        collar.mName = "Wolf Space Support";
        specs.push_back(collar);

        const F32 botOff = llmax(0.35f, roadWidthM * 0.14f);
        const F32 topOff = llmax(0.95f, roadWidthM * 0.36f);
        for (F32 side : { -1.f, 1.f })
        {
            const LLVector3 botPt(bPt.mV[VX] + right.mV[VX] * (side * botOff),
                                  bPt.mV[VY] + right.mV[VY] * (side * botOff),
                                  footZ + 0.50f);
            const LLVector3 topPt(bPt.mV[VX] + right.mV[VX] * (side * topOff),
                                  bPt.mV[VY] + right.mV[VY] * (side * topOff),
                                  pierTopZ);
            const LLVector3 dv = topPt - botPt;
            const F32 len = llclamp(dv.magVec(), 0.8f, 64.0f);
            PrimSpec strut;
            strut.mShape = PrimSpec::SHAPE_BOX;
            strut.mCentre = (botPt + topPt) * 0.5f;
            strut.mScale = LLVector3(0.76f, 0.54f, len + 0.22f);
            strut.mRatioX = 0.74f;
            strut.mRot = rotFromZAndRight(dv, right);
            strut.mMaterial = LL_MCODE_METAL;
            strut.mColor = hullCol;
            strut.mShiny = 3;
            strut.mName = "Wolf Space Support";
            specs.push_back(strut);
        }

        if (pierTopZ - footZ >= 7.5f)
        {
            PrimSpec midTie;
            midTie.mShape = PrimSpec::SHAPE_BOX;
            midTie.mCentre = LLVector3(bPt.mV[VX], bPt.mV[VY], 0.5f * (footZ + 0.50f + pierTopZ));
            midTie.mScale = LLVector3(0.32f, (botOff + topOff) + 0.35f, 0.18f);
            midTie.mRot = yawRot;
            midTie.mMaterial = LL_MCODE_LIGHT;
            midTie.mColor = cyanCol;
            midTie.mFullbright = true;
            midTie.mGlow = 0.26f;
            midTie.mName = "Wolf Space Support";
            specs.push_back(midTie);
        }
    }

    inline std::vector<PrimSpec> generatePrims(const WolfRoadsMath::Plan& plan,
                                               const WolfRoadsMath::Params& params,
                                               const std::vector<WolfRoadsMath::ExistingRoadSeg>& existingRoads = {})
    {
        std::vector<PrimSpec> specs;
        const StylePalette pal = paletteFor(params.style);
        const bool isFarm = (params.style == WolfRoadsMath::STYLE_FARM_TRACK);
        const bool isSpace = (params.style == WolfRoadsMath::STYLE_SPACE_ROAD);
        const F32 deckThick = isFarm ? 0.22f : (isSpace ? 0.34f : 0.36f);
        const F32 farmRutDrop = isFarm ? 0.036f : 0.f;
        const F32 halfW = params.widthM * 0.5f;
        const F32 swWidth = 1.15f;
        const F32 swThick = 0.54f;
        const F32 swOffset = halfW + swWidth * 0.5f - 0.05f;
        const F32 swOuterOffset = halfW + swWidth - 0.05f;
        constexpr F32 SPACE_EDGE_DIAM = 0.40f;
        const LLColor4 SPACE_CYAN(0.18f, 0.92f, 1.00f, 1.f);
        const LLColor4 SPACE_GUIDE_CYAN(0.12f, 0.80f, 1.00f, 1.f);
        const LLColor4 SPACE_SIDEWALK(0.16f, 0.20f, 0.28f, 1.f);
        const F32 spaceEdgeOffset = halfW + (params.sidewalks ? (swWidth - 0.02f) : 0.04f);
        const F32 spaceEdgeTopZ = params.sidewalks ? 0.18f : 0.f;

        struct FarmTrackDims
        {
            F32 rutOff = 0.80f;
            F32 rutW = 0.66f;
            F32 crownW = 1.04f;
            F32 vergeInner = 1.08f;
            F32 vergeOuter = 1.89f;
            F32 vergeW = 0.81f;
            F32 vergeOff = 1.485f;
        };
        const FarmTrackDims farmDims = [&]()
        {
            FarmTrackDims d;
            d.rutOff = llclamp(params.widthM * 0.23f, 0.68f, 1.10f);
            d.rutW   = llclamp(params.widthM * 0.19f, 0.56f, 0.88f);
            d.crownW = llmax(0.44f, 2.f * d.rutOff - d.rutW + 0.10f);
            d.vergeInner = d.rutOff + d.rutW * 0.5f - 0.05f;
            d.vergeOuter = halfW + 0.14f;
            d.vergeW = llmax(0.32f, d.vergeOuter - d.vergeInner);
            d.vergeOff = 0.5f * (d.vergeInner + d.vergeOuter);
            return d;
        }();

        auto wrapAng = [](F32 a) -> F32
        {
            while (a > F_PI) a -= F_TWO_PI;
            while (a < -F_PI) a += F_TWO_PI;
            return a;
        };

        auto nearJunctionVertex = [&](const WolfRoadsMath::Vec3& v) -> bool
        {
            for (const WolfRoadsMath::Junction& j : plan.junctions)
            {
                const F32 dPos = hypotf(v.x - j.pos.x, v.y - j.pos.y);
                const F32 dEdge = hypotf(v.x - j.edgePos.x, v.y - j.edgePos.y);
                if (dPos < 1.5f || dEdge < 1.5f) return true;
            }
            return false;
        };

        const size_t segN = plan.segments.size();
        std::vector<F32> innerLeftTrimStart(segN, 0.f), innerRightTrimStart(segN, 0.f);
        std::vector<F32> innerLeftTrimEnd(segN, 0.f), innerRightTrimEnd(segN, 0.f);

        for (size_t i = 1; i < segN; ++i)
        {
            const WolfRoadsMath::Segment& s0 = plan.segments[i - 1];
            const WolfRoadsMath::Segment& s1 = plan.segments[i];
            const bool anyTunnel = (s0.kind == WolfRoadsMath::SPAN_TUNNEL || s1.kind == WolfRoadsMath::SPAN_TUNNEL);
            const bool bothTunnel = (s0.kind == WolfRoadsMath::SPAN_TUNNEL && s1.kind == WolfRoadsMath::SPAN_TUNNEL);
            const F32 dYaw = wrapAng(s1.yawRad - s0.yawRad);
            const F32 theta = fabsf(dYaw);
            if (theta < (bothTunnel ? 0.08f : 0.13f) || theta > F_PI - 0.20f) continue;

            const LLVector3 u0(cosf(s0.yawRad) * cosf(s0.pitchRad), sinf(s0.yawRad) * cosf(s0.pitchRad), sinf(s0.pitchRad));
            const LLVector3 u1(cosf(s1.yawRad) * cosf(s1.pitchRad), sinf(s1.yawRad) * cosf(s1.pitchRad), sinf(s1.pitchRad));
            const LLVector3 r0(sinf(s0.yawRad), -cosf(s0.yawRad), 0.f);
            const LLVector3 r1(sinf(s1.yawRad), -cosf(s1.yawRad), 0.f);
            const LLVector3 up0 = r0 % u0;
            const LLVector3 up1 = r1 % u1;
            LLVector3 upAvg = up0 + up1;
            if (upAvg.normVec() < 1e-4f) upAvg = LLVector3::z_axis;

            const LLVector3 vPt(s1.a.x, s1.a.y, s1.a.z);
            const WolfRoadsMath::Vec2 outStartDir = (dYaw > 0.f)
                                                        ? WolfRoadsMath::Vec2(r0.mV[VX], r0.mV[VY])
                                                        : WolfRoadsMath::Vec2(-r1.mV[VX], -r1.mV[VY]);
            const F32 endS = llclamp(theta / F_TWO_PI, 0.02f, 0.98f);
            const LLQuaternion bendRot = makeTiltedDiscRot(outStartDir, upAvg);

            constexpr F32 DECK_PAD_ANG = 0.08f;
            const F32 csPad = cosf(DECK_PAD_ANG), snPad = sinf(DECK_PAD_ANG);
            const WolfRoadsMath::Vec2 deckStartDir(outStartDir.x * csPad + outStartDir.y * snPad,
                                                   -outStartDir.x * snPad + outStartDir.y * csPad);
            const bool farmBridge = (isFarm && s0.kind == WolfRoadsMath::SPAN_BRIDGE);
            const bool farmGround = (isFarm && s0.kind == WolfRoadsMath::SPAN_GROUND);
            const F32 pieHalfW = bothTunnel ? ((params.widthM + 2.30f) * 0.5f) : halfW;
            PrimSpec deckPie;
            deckPie.mShape = PrimSpec::SHAPE_DISC_SECTOR;
            deckPie.mCentre = vPt - upAvg * ((farmGround ? farmRutDrop : 0.f) + deckThick * 0.5f + 0.001f);
            deckPie.mScale = LLVector3(pieHalfW * 2.f, pieHalfW * 2.f, deckThick);
            deckPie.mRot = makeTiltedDiscRot(deckStartDir, upAvg);
            deckPie.mBeginS = 0.f;
            deckPie.mEndS = llclamp((theta + 2.f * DECK_PAD_ANG) / F_TWO_PI, 0.02f, 0.98f);
            deckPie.mMaterial = farmBridge ? LL_MCODE_WOOD : pal.mDeckMaterial;
            deckPie.mColor = farmBridge ? LLColor4(0.50f, 0.39f, 0.27f, 1.f) : pal.mDeck;
            deckPie.mTexture = farmBridge ? texFarmWood() : (isFarm ? texFarmGravel() : imgWhite());
            if (isFarm) deckPie.mRepeat = LLVector2(llmax(1.f, pieHalfW * 0.9f), llmax(1.f, pieHalfW * 0.9f));
            deckPie.mShiny = pal.mDeckShiny;
            deckPie.mName = isSpace ? "Wolf Space Junction" : "Wolf Road Junction";
            specs.push_back(deckPie);

            if (anyTunnel)
            {
                if (isSpace && bothTunnel && !nearJunctionVertex(s1.a))
                {
                    addSpaceEdgeArcChords(specs,
                                          vPt + upAvg * spaceEdgeTopZ,
                                          upAvg,
                                          outStartDir,
                                          theta,
                                          halfW + 0.04f,
                                          SPACE_EDGE_DIAM,
                                          SPACE_CYAN);
                }
                continue;
            }

            if (farmGround)
            {
                const F32 rIn = llmax(0.15f, farmDims.vergeInner);
                const F32 rOut = farmDims.vergeOuter;
                const auto vArcSpans = WolfRoadsMath::trimCurvedKerbSectorAgainstJunctions(
                    0.f, endS, rIn, rOut,
                    { vPt.mV[VX], vPt.mV[VY] },
                    outStartDir,
                    { -outStartDir.y, outStartDir.x },
                    plan.junctions,
                    false);
                const F32 vergeThick = 0.072f;
                for (const WolfRoadsMath::SubSpan& sp : vArcSpans)
                {
                    PrimSpec vArc;
                    vArc.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                    vArc.mCentre = vPt + upAvg * (-0.008f - vergeThick * 0.5f);
                    vArc.mScale = LLVector3(rOut * 2.f, rOut * 2.f, vergeThick);
                    vArc.mRot = bendRot;
                    vArc.mBeginS = sp.startM;
                    vArc.mEndS = sp.endM;
                    vArc.mHollow = llclamp(rIn / rOut, 0.05f, 0.95f);
                    vArc.mMaterial = LL_MCODE_STONE;
                    vArc.mTexture = texFarmGrass();
                    vArc.mColor = LLColor4(0.58f, 0.63f, 0.43f, 1.f);
                    vArc.mRepeat = LLVector2(llmax(1.f, rOut), llmax(0.5f, farmDims.vergeW));
                    vArc.mName = "Wolf Track Verge";
                    specs.push_back(vArc);
                }
                if (theta < 0.75f && !WolfRoadsMath::isPointInJunctionCorridor({ vPt.mV[VX], vPt.mV[VY] }, plan.junctions, 0.5f))
                {
                    const F32 crownR = llmax(0.24f, farmDims.crownW * 0.44f);
                    const F32 crownThick = 0.068f;
                    PrimSpec cArc;
                    cArc.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                    cArc.mCentre = vPt - upAvg * (0.002f + crownThick * 0.5f);
                    cArc.mScale = LLVector3(crownR * 2.f, crownR * 2.f, crownThick);
                    cArc.mRot = bendRot;
                    cArc.mBeginS = 0.f;
                    cArc.mEndS = endS;
                    cArc.mMaterial = LL_MCODE_STONE;
                    cArc.mTexture = texFarmGrass();
                    cArc.mColor = LLColor4(0.64f, 0.70f, 0.48f, 1.f);
                    cArc.mRepeat = LLVector2(1.f, 1.f);
                    cArc.mName = "Wolf Track Crown";
                    specs.push_back(cArc);
                }
            }

            if (params.sidewalks || isSpace)
            {
                if (params.sidewalks)
                {
                    const F32 rIn = llmax(0.1f, halfW - 0.05f);
                    const F32 rOut = rIn + swWidth;
                    const auto swArcSpans = WolfRoadsMath::trimCurvedKerbSectorAgainstJunctions(
                        0.f, endS, rIn, rOut,
                        { vPt.mV[VX], vPt.mV[VY] },
                        outStartDir,
                        { -outStartDir.y, outStartDir.x },
                        plan.junctions,
                        true);
                    for (const WolfRoadsMath::SubSpan& sp : swArcSpans)
                    {
                        PrimSpec swArc;
                        swArc.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                        swArc.mCentre = vPt + upAvg * (0.18f - swThick * 0.5f);
                        swArc.mScale = LLVector3(rOut * 2.f, rOut * 2.f, swThick);
                        swArc.mRot = bendRot;
                        swArc.mBeginS = sp.startM;
                        swArc.mEndS = sp.endM;
                        swArc.mHollow = llclamp(rIn / rOut, 0.05f, 0.95f);
                        swArc.mMaterial = pal.mWallMaterial;
                        swArc.mColor = isSpace ? SPACE_SIDEWALK : pal.mKerb;
                        swArc.mShiny = isSpace ? pal.mDeckShiny : 0;
                        swArc.mName = "Wolf Sidewalk Kerb";
                        specs.push_back(swArc);
                    }
                }
                if (isSpace && !nearJunctionVertex(s1.a))
                {
                    addSpaceEdgeArcChords(specs,
                                          vPt + upAvg * spaceEdgeTopZ,
                                          upAvg,
                                          outStartDir,
                                          theta,
                                          spaceEdgeOffset,
                                          SPACE_EDGE_DIAM,
                                          SPACE_CYAN);
                }

                const F32 trimOuterOff = isSpace ? spaceEdgeOffset : swOuterOffset;
                const F32 dTrim = trimOuterOff * tanf(theta * 0.5f);
                if (!nearJunctionVertex(s1.a) && s0.lengthM + s0.padStartM > dTrim + 0.18f && s1.lengthM + s1.padEndM > dTrim + 0.18f)
                {
                    if (dYaw > 0.f)
                    {
                        innerLeftTrimEnd[i - 1] = llmax(innerLeftTrimEnd[i - 1], dTrim);
                        innerLeftTrimStart[i]   = llmax(innerLeftTrimStart[i],   dTrim);
                    }
                    else
                    {
                        innerRightTrimEnd[i - 1] = llmax(innerRightTrimEnd[i - 1], dTrim);
                        innerRightTrimStart[i]   = llmax(innerRightTrimStart[i],   dTrim);
                    }

                    if (params.sidewalks)
                    {
                        const WolfRoadsMath::Vec2 v2(vPt.mV[VX], vPt.mV[VY]);
                        const WolfRoadsMath::Vec2 in0 = (dYaw > 0.f)
                                                            ? WolfRoadsMath::Vec2(-r0.mV[VX], -r0.mV[VY])
                                                            : WolfRoadsMath::Vec2( r0.mV[VX],  r0.mV[VY]);
                        const WolfRoadsMath::Vec2 in1 = (dYaw > 0.f)
                                                            ? WolfRoadsMath::Vec2(-r1.mV[VX], -r1.mV[VY])
                                                            : WolfRoadsMath::Vec2( r1.mV[VX],  r1.mV[VY]);
                        const WolfRoadsMath::Vec2 bIn = WolfRoadsMath::norm2D(in0 + in1);
                        const WolfRoadsMath::Vec2 cIn = v2 + bIn * (swOuterOffset / llmax(0.20f, cosf(theta * 0.5f)));
                        const WolfRoadsMath::Vec2 inStartDir = (dYaw > 0.f) ? (in0 * -1.f) : (in1 * -1.f);
                        const LLQuaternion innerRot = makeTiltedDiscRot(inStartDir, upAvg);

                        PrimSpec innerPie;
                        innerPie.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                        innerPie.mCentre = LLVector3(cIn.x, cIn.y, s1.a.z) + upAvg * (0.18f - swThick * 0.5f);
                        innerPie.mScale = LLVector3(swWidth * 2.f, swWidth * 2.f, swThick);
                        innerPie.mRot = innerRot;
                        innerPie.mBeginS = 0.f;
                        innerPie.mEndS = endS;
                        innerPie.mMaterial = pal.mWallMaterial;
                        innerPie.mColor = isSpace ? SPACE_SIDEWALK : pal.mKerb;
                        innerPie.mShiny = isSpace ? pal.mDeckShiny : 0;
                        innerPie.mName = "Wolf Sidewalk Kerb";
                        specs.push_back(innerPie);
                    }
                }
            }
        }

        F32 dashArcCursor = 0.f;
        for (size_t i = 0; i < segN; ++i)
        {
            const WolfRoadsMath::Segment& s = plan.segments[i];
            const F32 segLen = s.lengthM + s.padStartM + s.padEndM;
            const LLVector3 u(cosf(s.yawRad) * cosf(s.pitchRad),
                              sinf(s.yawRad) * cosf(s.pitchRad),
                              sinf(s.pitchRad));
            const LLVector3 right(sinf(s.yawRad), -cosf(s.yawRad), 0.f);
            const LLVector3 aPt(s.a.x, s.a.y, s.a.z);
            const LLVector3 bPt(s.b.x, s.b.y, s.b.z);
            const LLVector3 segStart = aPt - u * s.padStartM;
            const LLVector3 segEnd   = bPt + u * s.padEndM;
            const LLVector3 midPt = (aPt + bPt) * 0.5f + u * (0.5f * (s.padEndM - s.padStartM));
            const LLQuaternion boxRot = LLQuaternion(-s.pitchRad, LLVector3::y_axis) * LLQuaternion(s.yawRad, LLVector3::z_axis);
            const LLQuaternion yawRot(s.yawRad, LLVector3::z_axis);
            const LLVector3 upSlope = right % u;

            // 1. Carriageway slab
            {
                const bool farmGround = (isFarm && s.kind == WolfRoadsMath::SPAN_GROUND);
                const bool farmBridge = (isFarm && s.kind == WolfRoadsMath::SPAN_BRIDGE);
                PrimSpec deck;
                deck.mShape = PrimSpec::SHAPE_BOX;
                deck.mCentre = midPt - upSlope * ((farmGround ? farmRutDrop : 0.f) + deckThick * 0.5f);
                const F32 deckW = (s.kind == WolfRoadsMath::SPAN_TUNNEL) ? (params.widthM + 2.30f) : params.widthM;
                deck.mScale = LLVector3(segLen, deckW, deckThick);
                deck.mRot = boxRot;
                deck.mMaterial = pal.mDeckMaterial;
                deck.mColor = pal.mDeck;
                deck.mShiny = pal.mDeckShiny;
                if (isFarm)
                {
                    if (farmBridge)
                    {
                        deck.mMaterial = LL_MCODE_WOOD;
                        deck.mTexture = texFarmWood();
                        deck.mColor = LLColor4(0.50f, 0.39f, 0.27f, 1.f);
                        deck.mRepeat = LLVector2(llmax(0.5f, segLen / 2.0f), llmax(0.5f, params.widthM / 1.5f));
                    }
                    else
                    {
                        deck.mTexture = texFarmGravel();
                        deck.mColor = (s.kind == WolfRoadsMath::SPAN_TUNNEL)
                                          ? LLColor4(0.45f, 0.40f, 0.33f, 1.f)
                                          : pal.mDeck;
                        deck.mRepeat = LLVector2(llmax(0.5f, segLen / 2.2f), llmax(0.5f, params.widthM / 2.2f));
                    }
                }
                if (isSpace)
                {
                    deck.mName = "Wolf Space Deck";
                }
                else
                {
                    deck.mName = (s.kind == WolfRoadsMath::SPAN_BRIDGE) ? "Wolf Bridge Deck"
                               : (s.kind == WolfRoadsMath::SPAN_TUNNEL) ? "Wolf Tunnel Roadbed"
                                                                        : "Wolf Road Deck";
                }
                specs.push_back(deck);
            }

            // 2a. Space center guide & luminous edges
            if (isSpace)
            {
                const LLVector3 gStart = segStart - u * 0.01f;
                const LLVector3 gEnd   = segEnd   + u * 0.01f;
                const F32 gLen = segLen + 0.02f;
                const auto guideSpans = WolfRoadsMath::trimIntervalAgainstJunctions(
                    gLen,
                    { gStart.mV[VX], gStart.mV[VY] },
                    { gEnd.mV[VX],   gEnd.mV[VY] },
                    plan.junctions,
                    1.10f,
                    0.35f,
                    0.07f);
                for (const WolfRoadsMath::SubSpan& sp : guideSpans)
                {
                    const F32 spLen = sp.endM - sp.startM;
                    const F32 tMid = (0.5f * (sp.startM + sp.endM)) / gLen;
                    PrimSpec guide;
                    guide.mShape = PrimSpec::SHAPE_BOX;
                    guide.mCentre = gStart * (1.f - tMid) + gEnd * tMid + upSlope * 0.012f;
                    guide.mScale = LLVector3(spLen, 0.14f, 0.024f);
                    guide.mRot = boxRot;
                    guide.mMaterial = LL_MCODE_LIGHT;
                    guide.mColor = SPACE_GUIDE_CYAN;
                    guide.mFullbright = true;
                    guide.mGlow = 0.22f;
                    guide.mName = "Wolf Space Guide";
                    specs.push_back(guide);
                }

                const LLQuaternion edgeRot = rotFromZAndRight(u, right);
                const F32 trimSwM = params.sidewalks ? swWidth : (0.75f + 0.09f);
                const F32 segSpaceEdgeOff = (s.kind == WolfRoadsMath::SPAN_TUNNEL) ? (halfW + 0.04f) : spaceEdgeOffset;
                for (F32 side : { -1.f, 1.f })
                {
                    const F32 trimA = (side < 0.f) ? innerLeftTrimStart[i] : innerRightTrimStart[i];
                    const F32 trimB = (side < 0.f) ? innerLeftTrimEnd[i]   : innerRightTrimEnd[i];
                    if (trimA + trimB + 0.22f >= gLen) continue;
                    const LLVector3 eS = gStart + u * trimA;
                    const LLVector3 eE = gEnd   - u * trimB;
                    const F32 eLen = gLen - trimA - trimB;
                    const LLVector3 sideOff = right * (side * segSpaceEdgeOff);
                    auto edgeSpans = WolfRoadsMath::trimKerbOuterEdgeAgainstJunctions(
                        eLen,
                        { eS.mV[VX] + sideOff.mV[VX], eS.mV[VY] + sideOff.mV[VY] },
                        { eE.mV[VX] + sideOff.mV[VX], eE.mV[VY] + sideOff.mV[VY] },
                        { eS.mV[VX] + sideOff.mV[VX], eS.mV[VY] + sideOff.mV[VY] },
                        { eE.mV[VX] + sideOff.mV[VX], eE.mV[VY] + sideOff.mV[VY] },
                        trimSwM,
                        plan.junctions,
                        true,
                        0.22f);
                    WolfRoadsMath::trimLineAgainstSegmentsCarriageway(
                        edgeSpans,
                        eLen,
                        { eS.mV[VX] + sideOff.mV[VX], eS.mV[VY] + sideOff.mV[VY] },
                        { eE.mV[VX] + sideOff.mV[VX], eE.mV[VY] + sideOff.mV[VY] },
                        midPt.mV[VZ] + spaceEdgeTopZ,
                        SPACE_EDGE_DIAM * 0.5f,
                        plan.segments,
                        i,
                        params.widthM,
                        0.22f,
                        existingRoads);
                    for (const WolfRoadsMath::SubSpan& sp : edgeSpans)
                    {
                        const F32 tMid = (0.5f * (sp.startM + sp.endM)) / eLen;
                        PrimSpec edge;
                        edge.mShape = PrimSpec::SHAPE_CYLINDER;
                        edge.mCentre = eS * (1.f - tMid) + eE * tMid + sideOff + upSlope * (spaceEdgeTopZ - 0.06f);
                        edge.mScale = LLVector3(SPACE_EDGE_DIAM, SPACE_EDGE_DIAM, (sp.endM - sp.startM) + 0.03f);
                        edge.mRot = edgeRot;
                        edge.mMaterial = LL_MCODE_LIGHT;
                        edge.mColor = SPACE_CYAN;
                        edge.mShiny = 2;
                        edge.mFullbright = true;
                        edge.mGlow = 0.32f;
                        edge.mName = "Wolf Space Edge";
                        specs.push_back(edge);
                    }
                }
            }

            // 2. Dashed center line on asphalt roads
            if (params.style == WolfRoadsMath::STYLE_ASPHALT)
            {
                constexpr F32 DASH_PERIOD = 7.2f;
                constexpr F32 DASH_LEN = 2.4f;
                const F32 s0 = dashArcCursor;
                const F32 s1 = dashArcCursor + s.lengthM;
                const S32 kMin = (S32)floorf((s0 - DASH_LEN) / DASH_PERIOD);
                const S32 kMax = (S32)ceilf(s1 / DASH_PERIOD);
                for (S32 k = llmax(0, kMin); k <= kMax; ++k)
                {
                    const F32 d0 = (F32)k * DASH_PERIOD + 0.8f;
                    const F32 d1 = d0 + DASH_LEN;
                    const F32 c0 = llmax(s0, d0);
                    const F32 c1 = llmin(s1, d1);
                    const F32 cLen = c1 - c0;
                    if (cLen < 1.5f) continue;

                    const F32 t0 = (c0 - s0) / llmax(0.05f, s.lengthM);
                    const F32 t1 = (c1 - s0) / llmax(0.05f, s.lengthM);
                    const LLVector3 p0 = aPt * (1.f - t0) + bPt * t0;
                    const LLVector3 p1 = aPt * (1.f - t1) + bPt * t1;
                    const auto stripeSpans = WolfRoadsMath::trimIntervalAgainstJunctions(
                        cLen,
                        { p0.mV[VX], p0.mV[VY] },
                        { p1.mV[VX], p1.mV[VY] },
                        plan.junctions,
                        1.10f,
                        1.4f,
                        0.07f);
                    if (stripeSpans.size() == 1 && (stripeSpans[0].endM - stripeSpans[0].startM) >= cLen - 0.1f)
                    {
                        PrimSpec stripe;
                        stripe.mShape = PrimSpec::SHAPE_BOX;
                        stripe.mCentre = (p0 + p1) * 0.5f + upSlope * 0.012f;
                        stripe.mScale = LLVector3(cLen, 0.14f, 0.024f);
                        stripe.mRot = boxRot;
                        stripe.mMaterial = LL_MCODE_STONE;
                        stripe.mColor = LLColor4(0.92f, 0.86f, 0.45f, 1.f);
                        stripe.mName = "Wolf Road Marking";
                        specs.push_back(stripe);
                    }
                }
            }
            dashArcCursor += s.lengthM;

            // 2b. Farm Track grass crown & outer verges
            if (isFarm && s.kind == WolfRoadsMath::SPAN_GROUND)
            {
                const LLVector3 rStart = segStart - u * 0.02f;
                const LLVector3 rEnd   = segEnd   + u * 0.02f;
                const F32 rLen = segLen + 0.04f;

                {
                    const F32 crownThick = 0.068f;
                    const auto crownSpans = WolfRoadsMath::trimIntervalAgainstJunctions(
                        rLen,
                        { rStart.mV[VX], rStart.mV[VY] },
                        { rEnd.mV[VX],   rEnd.mV[VY] },
                        plan.junctions,
                        0.20f,
                        0.45f,
                        farmDims.crownW * 0.5f);
                    for (const WolfRoadsMath::SubSpan& sp : crownSpans)
                    {
                        const F32 spanLen = sp.endM - sp.startM;
                        if (spanLen < 0.25f) continue;
                        const F32 tMid = (0.5f * (sp.startM + sp.endM)) / rLen;
                        PrimSpec crown;
                        crown.mShape = PrimSpec::SHAPE_BOX;
                        crown.mCentre = rStart * (1.f - tMid) + rEnd * tMid - upSlope * (crownThick * 0.5f);
                        crown.mScale = LLVector3(spanLen, farmDims.crownW, crownThick);
                        crown.mRatioX = 1.f;
                        crown.mRatioY = 0.52f;
                        crown.mRot = boxRot;
                        crown.mMaterial = LL_MCODE_STONE;
                        crown.mTexture = texFarmGrass();
                        crown.mColor = LLColor4(0.64f, 0.70f, 0.48f, 1.f);
                        crown.mRepeat = LLVector2(llmax(0.5f, spanLen / 2.4f), 0.6f);
                        crown.mName = "Wolf Track Crown";
                        specs.push_back(crown);
                    }
                }

                {
                    const F32 vergeThick = 0.072f;
                    for (F32 side : { -1.f, 1.f })
                    {
                        const LLVector3 sideOff = right * (side * farmDims.vergeOff);
                        auto spans = WolfRoadsMath::trimIntervalAgainstJunctions(
                            rLen,
                            { rStart.mV[VX] + sideOff.mV[VX], rStart.mV[VY] + sideOff.mV[VY] },
                            { rEnd.mV[VX]   + sideOff.mV[VX], rEnd.mV[VY]   + sideOff.mV[VY] },
                            plan.junctions,
                            0.12f,
                            0.35f,
                            farmDims.vergeW * 0.5f);
                        for (const WolfRoadsMath::SubSpan& sp : spans)
                        {
                            const F32 spanLen = sp.endM - sp.startM;
                            if (spanLen < 0.25f) continue;
                            const F32 tMid = (0.5f * (sp.startM + sp.endM)) / rLen;
                            PrimSpec verge;
                            verge.mShape = PrimSpec::SHAPE_BOX;
                            verge.mCentre = rStart * (1.f - tMid) + rEnd * tMid + sideOff + upSlope * (-0.008f - vergeThick * 0.5f);
                            verge.mScale = LLVector3(spanLen, farmDims.vergeW, vergeThick);
                            verge.mRatioX = 1.f;
                            verge.mRatioY = 0.46f;
                            verge.mRot = boxRot;
                            verge.mMaterial = LL_MCODE_STONE;
                            verge.mTexture = texFarmGrass();
                            verge.mColor = LLColor4(0.58f, 0.63f, 0.43f, 1.f);
                            verge.mRepeat = LLVector2(llmax(0.5f, spanLen / 2.4f), 0.5f);
                            verge.mName = "Wolf Track Verge";
                            specs.push_back(verge);
                        }
                    }
                }
            }

            // 3. Sidewalks / raised kerbs
            if (params.sidewalks && s.kind != WolfRoadsMath::SPAN_TUNNEL)
            {
                const LLVector3 kerbStart = segStart - u * 0.01f;
                const LLVector3 kerbEnd   = segEnd   + u * 0.01f;
                const F32 kerbLen = segLen + 0.02f;
                for (F32 side : { -1.f, 1.f })
                {
                    const F32 trimA = (side < 0.f) ? innerLeftTrimStart[i] : innerRightTrimStart[i];
                    const F32 trimB = (side < 0.f) ? innerLeftTrimEnd[i]   : innerRightTrimEnd[i];
                    if (trimA + trimB + 0.18f >= kerbLen) continue;

                    const LLVector3 kS = kerbStart + u * trimA;
                    const LLVector3 kE = kerbEnd   - u * trimB;
                    const F32 kLen = kerbLen - trimA - trimB;
                    const LLVector3 sideOff = right * (side * swOffset);
                    const LLVector3 outerOff = right * (side * swOuterOffset);
                    auto spans = WolfRoadsMath::trimKerbOuterEdgeAgainstJunctions(
                        kLen,
                        { kS.mV[VX] + outerOff.mV[VX], kS.mV[VY] + outerOff.mV[VY] },
                        { kE.mV[VX] + outerOff.mV[VX], kE.mV[VY] + outerOff.mV[VY] },
                        { kS.mV[VX] + sideOff.mV[VX],  kS.mV[VY] + sideOff.mV[VY] },
                        { kE.mV[VX] + sideOff.mV[VX],  kE.mV[VY] + sideOff.mV[VY] },
                        swWidth,
                        plan.junctions,
                        true,
                        0.18f);
                    WolfRoadsMath::trimLineAgainstSegmentsCarriageway(
                        spans,
                        kLen,
                        { kS.mV[VX] + sideOff.mV[VX], kS.mV[VY] + sideOff.mV[VY] },
                        { kE.mV[VX] + sideOff.mV[VX], kE.mV[VY] + sideOff.mV[VY] },
                        midPt.mV[VZ],
                        swWidth * 0.5f,
                        plan.segments,
                        i,
                        params.widthM,
                        0.18f,
                        existingRoads);
                    for (const WolfRoadsMath::SubSpan& sp : spans)
                    {
                        const F32 tMid = (0.5f * (sp.startM + sp.endM)) / kLen;
                        PrimSpec sw;
                        sw.mShape = PrimSpec::SHAPE_BOX;
                        sw.mCentre = kS * (1.f - tMid) + kE * tMid + sideOff + upSlope * (0.18f - swThick * 0.5f);
                        sw.mScale = LLVector3(sp.endM - sp.startM, swWidth, swThick);
                        sw.mRot = boxRot;
                        sw.mMaterial = pal.mWallMaterial;
                        sw.mColor = isSpace ? SPACE_SIDEWALK : pal.mKerb;
                        sw.mShiny = isSpace ? pal.mDeckShiny : 0;
                        sw.mName = "Wolf Sidewalk Kerb";
                        specs.push_back(sw);
                    }
                }
            }

            // 4. Bridge parapets & supporting piers
            if (s.kind == WolfRoadsMath::SPAN_BRIDGE)
            {
                if (isSpace)
                {
                    if (s.needsPierEnd)
                    {
                        addSpaceSupport(specs, bPt, yawRot, params.widthM, s.pierBottomZ, s.floatingPod, SPACE_CYAN, pal.mPier);
                    }
                }
                else
                {
                    const F32 paraOffset = halfW + (params.sidewalks ? swWidth : (isFarm ? 0.14f : 0.20f));
                    const F32 paraH = isFarm ? 0.34f : 1.12f;
                    const F32 paraThick = isFarm ? 0.24f : 0.34f;
                    const LLVector3 pStart = segStart - u * 0.04f;
                    const LLVector3 pEnd   = segEnd   + u * 0.04f;
                    const F32 pLen = segLen + 0.08f;
                    for (F32 side : { -1.f, 1.f })
                    {
                        const LLVector3 sideOff = right * (side * paraOffset);
                        auto spans = params.sidewalks
                            ? WolfRoadsMath::trimKerbOuterEdgeAgainstJunctions(
                                pLen,
                                { pStart.mV[VX] + sideOff.mV[VX], pStart.mV[VY] + sideOff.mV[VY] },
                                { pEnd.mV[VX]   + sideOff.mV[VX], pEnd.mV[VY]   + sideOff.mV[VY] },
                                { pStart.mV[VX] + sideOff.mV[VX], pStart.mV[VY] + sideOff.mV[VY] },
                                { pEnd.mV[VX]   + sideOff.mV[VX], pEnd.mV[VY]   + sideOff.mV[VY] },
                                swWidth + 0.02f,
                                plan.junctions,
                                true,
                                0.22f)
                            : WolfRoadsMath::trimIntervalAgainstJunctions(
                                pLen,
                                { pStart.mV[VX] + sideOff.mV[VX], pStart.mV[VY] + sideOff.mV[VY] },
                                { pEnd.mV[VX]   + sideOff.mV[VX], pEnd.mV[VY]   + sideOff.mV[VY] },
                                plan.junctions,
                                0.14f,
                                0.25f,
                                paraThick * 0.5f);
                        WolfRoadsMath::trimLineAgainstSegmentsCarriageway(
                            spans,
                            pLen,
                            { pStart.mV[VX] + sideOff.mV[VX], pStart.mV[VY] + sideOff.mV[VY] },
                            { pEnd.mV[VX]   + sideOff.mV[VX], pEnd.mV[VY]   + sideOff.mV[VY] },
                            midPt.mV[VZ],
                            paraThick * 0.5f,
                            plan.segments,
                            i,
                            params.widthM,
                            0.25f,
                            existingRoads);
                        for (const WolfRoadsMath::SubSpan& sp : spans)
                        {
                            const F32 spLen = sp.endM - sp.startM;
                            const F32 tMid = (0.5f * (sp.startM + sp.endM)) / pLen;
                            PrimSpec wall;
                            wall.mShape = PrimSpec::SHAPE_BOX;
                            wall.mCentre = pStart * (1.f - tMid) + pEnd * tMid + sideOff + upSlope * (paraH * 0.5f - (isFarm ? 0.08f : 0.12f));
                            wall.mScale = LLVector3(spLen, paraThick, paraH);
                            wall.mRot = boxRot;
                            wall.mMaterial = isFarm ? LL_MCODE_WOOD : pal.mWallMaterial;
                            wall.mColor = pal.mBridgeWall;
                            if (isFarm)
                            {
                                wall.mTexture = texFarmWood();
                                wall.mRepeat = LLVector2(llmax(0.5f, spLen / 2.f), 1.f);
                            }
                            wall.mName = "Wolf Bridge Parapet";
                            specs.push_back(wall);
                        }
                    }

                    if (s.needsPierEnd && bPt.mV[VZ] > s.pierBottomZ + 1.0f)
                    {
                        const F32 pierTop = bPt.mV[VZ] - 0.22f;
                        const F32 pierH = llclamp(pierTop - s.pierBottomZ, 1.0f, 64.0f);
                        PrimSpec pier;
                        pier.mShape = PrimSpec::SHAPE_BOX;
                        pier.mCentre = LLVector3(bPt.mV[VX], bPt.mV[VY], pierTop - pierH * 0.5f);
                        pier.mScale = LLVector3(1.1f, llmax(1.8f, params.widthM * 0.65f), pierH);
                        pier.mRot = yawRot;
                        pier.mMaterial = pal.mWallMaterial;
                        pier.mColor = pal.mPier;
                        if (isFarm)
                        {
                            pier.mTexture = texFarmStone();
                            pier.mRepeat = LLVector2(1.f, llmax(1.f, pierH * 0.35f));
                        }
                        pier.mName = "Wolf Bridge Pier";
                        specs.push_back(pier);
                    }
                }
            }

            // 5. Mountain tunnel vaulted ceiling arch + junction-trimmed side lining + sealed masonry portals
            if (s.kind == WolfRoadsMath::SPAN_TUNNEL)
            {
                const F32 innerW = params.widthM + 1.2f;
                const F32 wallThick = 0.55f;
                const F32 outerW = innerW + wallThick * 2.f;
                const F32 wallH = 2.4f;
                const F32 archR = outerW * 0.5f;
                const F32 springZ = wallH - 0.15f;
                const F32 vaultTopH = springZ + archR;

                const LLVector3 wStart = segStart - u * 0.04f;
                const LLVector3 wEnd   = segEnd   + u * 0.04f;
                const F32 wLen = segLen + 0.08f;

                for (F32 side : { -1.f, 1.f })
                {
                    const LLVector3 sideOff = right * (side * (innerW * 0.5f + wallThick * 0.5f));
                    auto wallSpans = WolfRoadsMath::trimIntervalAgainstJunctions(
                        wLen,
                        { wStart.mV[VX] + sideOff.mV[VX], wStart.mV[VY] + sideOff.mV[VY] },
                        { wEnd.mV[VX]   + sideOff.mV[VX], wEnd.mV[VY]   + sideOff.mV[VY] },
                        plan.junctions,
                        0.18f,
                        0.30f,
                        wallThick * 0.5f);
                    WolfRoadsMath::trimLineAgainstSegmentsCarriageway(
                        wallSpans,
                        wLen,
                        { wStart.mV[VX] + sideOff.mV[VX], wStart.mV[VY] + sideOff.mV[VY] },
                        { wEnd.mV[VX]   + sideOff.mV[VX], wEnd.mV[VY]   + sideOff.mV[VY] },
                        midPt.mV[VZ],
                        wallThick * 0.5f,
                        plan.segments,
                        i,
                        params.widthM,
                        0.30f,
                        existingRoads);
                    for (const WolfRoadsMath::SubSpan& sp : wallSpans)
                    {
                        const F32 spLen = sp.endM - sp.startM;
                        const F32 tMid = (0.5f * (sp.startM + sp.endM)) / wLen;
                        PrimSpec lining;
                        lining.mShape = PrimSpec::SHAPE_BOX;
                        lining.mCentre = wStart * (1.f - tMid) + wEnd * tMid + sideOff + upSlope * (wallH * 0.5f - 0.15f);
                        lining.mScale = LLVector3(spLen, wallThick, wallH);
                        lining.mRot = boxRot;
                        lining.mMaterial = LL_MCODE_STONE;
                        lining.mColor = pal.mTunnelArch;
                        if (isFarm) lining.mTexture = texFarmStone();
                        lining.mName = "Wolf Tunnel Wall";
                        specs.push_back(lining);

                        // Frame interior underground junction openings with a portal jamb column
                        const F32 jambH = wallH + archR * 0.55f;
                        auto addJamb = [&](F32 sBoundary)
                        {
                            const F32 tB = sBoundary / wLen;
                            PrimSpec jamb;
                            jamb.mShape = PrimSpec::SHAPE_BOX;
                            jamb.mCentre = wStart * (1.f - tB) + wEnd * tB + sideOff + upSlope * (jambH * 0.5f - 0.25f);
                            jamb.mScale = LLVector3(0.65f, wallThick + 0.25f, jambH);
                            jamb.mRot = boxRot;
                            jamb.mMaterial = LL_MCODE_STONE;
                            jamb.mColor = pal.mTunnelPortal;
                            if (isFarm) jamb.mTexture = texFarmStone();
                            jamb.mName = "Wolf Tunnel Portal";
                            specs.push_back(jamb);
                        };
                        if (sp.startM > 0.10f) addJamb(sp.startM);
                        if (sp.endM < wLen - 0.10f) addJamb(sp.endM);

                        if (params.sidewalks || !isFarm)
                        {
                            const F32 tKerbInner = halfW - 0.03f;
                            const F32 tKerbOuter = innerW * 0.5f + 0.05f;
                            const F32 tKerbW = llmax(0.25f, tKerbOuter - tKerbInner);
                            const LLVector3 tKerbOff = right * (side * (tKerbInner + tKerbW * 0.5f));
                            PrimSpec tKerb;
                            tKerb.mShape = PrimSpec::SHAPE_BOX;
                            tKerb.mCentre = wStart * (1.f - tMid) + wEnd * tMid + tKerbOff + upSlope * (0.18f - swThick * 0.5f);
                            tKerb.mScale = LLVector3(spLen, tKerbW, swThick);
                            tKerb.mRot = boxRot;
                            tKerb.mMaterial = pal.mWallMaterial;
                            tKerb.mColor = isSpace ? SPACE_SIDEWALK : pal.mKerb;
                            tKerb.mShiny = isSpace ? pal.mDeckShiny : 0;
                            tKerb.mName = "Wolf Sidewalk Kerb";
                            specs.push_back(tKerb);
                        }
                    }
                }

                PrimSpec vault;
                vault.mShape = PrimSpec::SHAPE_ARCH;
                vault.mCentre = midPt + upSlope * springZ;
                vault.mScale = LLVector3(archR * 2.0f, outerW, segLen + 0.10f);
                vault.mRot = LLQuaternion(F_PI_BY_TWO - s.pitchRad, LLVector3::y_axis) * yawRot;
                vault.mHollow = llclamp(1.f - wallThick / archR, 0.72f, 0.90f);
                vault.mMaterial = LL_MCODE_STONE;
                vault.mColor = pal.mTunnelArch;
                if (isFarm) vault.mTexture = texFarmStone();
                vault.mName = "Wolf Tunnel Arch";
                specs.push_back(vault);

                // Full rectangular stone portal headwall + piers + diagonal spandrel haunches + portal threshold apron
                // + natural rocky boulder collar framing every tunnel entrance without intruding into the clear bore.
                const LLVector3 outHorizStart(-cosf(s.yawRad), -sinf(s.yawRad), 0.f);
                const LLVector3 outHorizEnd(cosf(s.yawRad), sinf(s.yawRad), 0.f);
                auto addPortal = [&](const LLVector3& anchor, const LLVector3& outHoriz, F32 outSignX, F32 portalExtM, const WolfRoadsMath::Segment* adjSeg)
                {
                    // 1. Threshold floor apron sealing under the extended portal cutout box across full outerW
                    {
                        LLVector3 apOut = outHoriz;
                        LLVector3 apUp = upSlope;
                        LLQuaternion apRot = boxRot;
                        F32 dropTop = 0.004f;
                        if (adjSeg)
                        {
                            const LLVector3 adjU(cosf(adjSeg->yawRad) * cosf(adjSeg->pitchRad),
                                                 sinf(adjSeg->yawRad) * cosf(adjSeg->pitchRad),
                                                 sinf(adjSeg->pitchRad));
                            const LLVector3 adjRight(sinf(adjSeg->yawRad), -cosf(adjSeg->yawRad), 0.f);
                            apOut = adjU * outSignX;
                            apUp = adjRight % adjU;
                            apRot = LLQuaternion(-adjSeg->pitchRad, LLVector3::y_axis) * LLQuaternion(adjSeg->yawRad, LLVector3::z_axis);
                            dropTop = 0.025f;
                        }
                        const F32 apronLen = llclamp(portalExtM + 0.45f, 1.80f, 8.60f);
                        PrimSpec apron;
                        apron.mShape = PrimSpec::SHAPE_BOX;
                        apron.mCentre = anchor + apOut * (0.5f * portalExtM - 0.12f) - apUp * (deckThick * 0.5f + dropTop);
                        apron.mScale = LLVector3(apronLen, outerW, deckThick);
                        apron.mRot = apRot;
                        apron.mMaterial = pal.mDeckMaterial;
                        apron.mColor = isFarm ? LLColor4(0.45f, 0.40f, 0.33f, 1.f) : pal.mDeck;
                        apron.mShiny = pal.mDeckShiny;
                        if (isFarm)
                        {
                            apron.mTexture = texFarmGravel();
                            apron.mRepeat = LLVector2(llmax(0.5f, apronLen / 2.2f), llmax(0.5f, outerW / 2.2f));
                        }
                        apron.mName = isSpace ? "Wolf Space Deck" : "Wolf Tunnel Roadbed";
                        specs.push_back(apron);
                    }

                    // 2. Masonry / metal portal headwall piers, diagonal spandrels & lintel
                    const F32 wingHalfOut = outerW * 0.5f + 1.25f;
                    const F32 spandrelTopZ = vaultTopH + 0.55f;
                    const F32 jambInnerEdge = innerW * 0.5f - 0.05f;
                    const F32 pierW = llmax(0.90f, wingHalfOut - jambInnerEdge);
                    const F32 pierCenterY = jambInnerEdge + pierW * 0.5f;
                    const F32 pierH = spandrelTopZ + 0.85f;

                    for (F32 side : { -1.f, 1.f })
                    {
                        PrimSpec col;
                        col.mShape = PrimSpec::SHAPE_BOX;
                        col.mCentre = anchor + right * (side * pierCenterY) + LLVector3(0.f, 0.f, -0.85f + pierH * 0.5f);
                        col.mScale = LLVector3(1.35f, pierW, pierH);
                        col.mRot = yawRot;
                        col.mMaterial = LL_MCODE_STONE;
                        col.mColor = pal.mTunnelPortal;
                        if (isFarm) col.mTexture = texFarmStone();
                        col.mName = "Wolf Tunnel Portal";
                        specs.push_back(col);

                        // 45 deg tangent spandrel haunch: inner face sits at radial distance R_tan >= archR - 0.12 m > innerR,
                        // completely outside the curved ceiling arch while sealing the rectangular cutout corner triangle.
                        const F32 rTan = archR - 0.12f;
                        const F32 haunchDepth = 2.15f;
                        const F32 haunchTangentialW = 3.20f;
                        const F32 radOff = rTan + haunchDepth * 0.5f;
                        const F32 diag = 0.70710678f * radOff;
                        PrimSpec spandrel;
                        spandrel.mShape = PrimSpec::SHAPE_BOX;
                        spandrel.mCentre = anchor + right * (side * diag) + LLVector3(0.f, 0.f, springZ + diag);
                        spandrel.mScale = LLVector3(1.30f, haunchTangentialW, haunchDepth);
                        spandrel.mRot = LLQuaternion(side * F_PI * 0.25f, LLVector3::x_axis) * yawRot;
                        spandrel.mMaterial = LL_MCODE_STONE;
                        spandrel.mColor = pal.mTunnelPortal;
                        if (isFarm) spandrel.mTexture = texFarmStone();
                        spandrel.mName = "Wolf Tunnel Portal";
                        specs.push_back(spandrel);
                    }

                    PrimSpec lintel;
                    lintel.mShape = PrimSpec::SHAPE_BOX;
                    lintel.mCentre = anchor + LLVector3(0.f, 0.f, vaultTopH + 0.15f);
                    lintel.mScale = LLVector3(1.40f, wingHalfOut * 2.0f, 1.35f);
                    lintel.mRot = yawRot;
                    lintel.mMaterial = LL_MCODE_STONE;
                    lintel.mColor = pal.mTunnelPortal;
                    if (isFarm) lintel.mTexture = texFarmStone();
                    lintel.mName = "Wolf Tunnel Portal";
                    specs.push_back(lintel);

                    // 3. Natural rock boulder collar flanking sides, shoulders & brow of the portal mouth
                    auto makeRockSpec = [&](const LLVector3& centre,
                                            const LLVector3& sc,
                                            const LLQuaternion& r,
                                            F32 shade,
                                            F32 taperX,
                                            F32 taperY)
                    {
                        PrimSpec rk;
                        rk.mShape = PrimSpec::SHAPE_BOX;
                        rk.mCentre = centre;
                        rk.mScale = sc;
                        rk.mRot = r;
                        rk.mRatioX = taperX;
                        rk.mRatioY = taperY;
                        rk.mMaterial = LL_MCODE_STONE;
                        rk.mTexture = texFarmStone();
                        rk.mColor = isSpace
                                        ? LLColor4(0.32f * shade, 0.34f * shade, 0.38f * shade, 1.f)
                                        : LLColor4(0.46f * shade, 0.41f * shade, 0.36f * shade, 1.f);
                        const F32 avgS = 0.5f * (sc.mV[VX] + sc.mV[VY]);
                        rk.mRepeat = LLVector2(llclamp(avgS * 0.42f, 0.8f, 2.5f), llclamp(sc.mV[VZ] * 0.42f, 0.8f, 2.5f));
                        rk.mName = "Wolf Tunnel Rock";
                        specs.push_back(rk);
                    };

                    auto rockHalfExtInFrame = [&](const LLQuaternion& rockRot, const LLVector3& sc,
                                                  F32& outHy, F32& outHz, const LLVector3& axisOut) -> F32
                    {
                        const LLVector3 ax = LLVector3::x_axis * rockRot;
                        const LLVector3 ay = LLVector3::y_axis * rockRot;
                        const LLVector3 az = LLVector3::z_axis * rockRot;
                        outHy = 0.5f * (fabsf(ax * right) * sc.mV[VX] + fabsf(ay * right) * sc.mV[VY] + fabsf(az * right) * sc.mV[VZ]);
                        outHz = 0.5f * (fabsf(ax.mV[VZ]) * sc.mV[VX] + fabsf(ay.mV[VZ]) * sc.mV[VY] + fabsf(az.mV[VZ]) * sc.mV[VZ]);
                        return 0.5f * (fabsf(ax * axisOut) * sc.mV[VX] + fabsf(ay * axisOut) * sc.mV[VY] + fabsf(az * axisOut) * sc.mV[VZ]);
                    };

                    const LLVector3 dirAlong = outHoriz * (-1.f);
                    for (F32 side : { -1.f, 1.f })
                    {
                        struct SideRockCfg { F32 sx, sy, sz, alongOut, extraY, zOff, roll, pitch, yaw, shade, tX, tY; };
                        const SideRockCfg sideCfgs[3] = {
                            { 2.65f, 2.30f, 2.75f,  0.18f, 0.25f, 0.30f,          side * 0.14f, -0.10f * outSignX, side * 0.22f, 0.94f, 0.62f, 0.66f },
                            { 2.40f, 2.55f, 2.95f, -0.35f, 0.42f, springZ + 0.55f, -side * 0.18f, 0.12f * outSignX, -side * 0.16f, 1.04f, 0.56f, 0.64f },
                            { 2.95f, 2.85f, 3.55f, -0.20f, 1.55f, springZ + 0.15f,  side * 0.22f, -0.08f * outSignX, side * 0.28f, 0.88f, 0.52f, 0.58f }
                        };
                        for (const SideRockCfg& c : sideCfgs)
                        {
                            const LLVector3 sc(c.sx, c.sy, c.sz);
                            const LLQuaternion r = LLQuaternion(c.yaw, LLVector3::z_axis)
                                                 * LLQuaternion(c.pitch, LLVector3::y_axis)
                                                 * LLQuaternion(c.roll, LLVector3::x_axis)
                                                 * yawRot;
                            F32 hy = 0.f, hz = 0.f;
                            rockHalfExtInFrame(r, sc, hy, hz, dirAlong);
                            const F32 yPos = innerW * 0.5f + 0.24f + hy + c.extraY;
                            const LLVector3 pos = anchor + outHoriz * c.alongOut + right * (side * yPos) + LLVector3(0.f, 0.f, c.zOff);
                            makeRockSpec(pos, sc, r, c.shade, c.tX, c.tY);
                        }

                        // 45-deg shoulder crag strictly outside radial archR + 0.16 m
                        const LLVector3 shScale(2.35f, 2.50f, 2.05f);
                        const LLQuaternion shRot = LLQuaternion(side * 0.12f, LLVector3::z_axis)
                                                 * LLQuaternion(0.10f * outSignX, LLVector3::y_axis)
                                                 * LLQuaternion(side * 0.72f, LLVector3::x_axis)
                                                 * yawRot;
                        const LLVector3 radDir = right * (side * 0.70710678f) + LLVector3(0.f, 0.f, 0.70710678f);
                        F32 hySh = 0.f, hzSh = 0.f;
                        const F32 hrSh = rockHalfExtInFrame(shRot, shScale, hySh, hzSh, radDir);
                        const F32 rCtr = archR + 0.18f + hrSh;
                        const LLVector3 shPos = anchor + outHoriz * (-0.30f) + LLVector3(0.f, 0.f, springZ) + radDir * rCtr;
                        makeRockSpec(shPos, shScale, shRot, 0.98f, 0.60f, 0.64f);
                    }

                    // 3 brow boulders crowning the top lintel without hanging inside the tunnel arch
                    struct BrowRockCfg { F32 sx, sy, sz, alongOut, yFrac, zGap, roll, pitch, yaw, shade, tX, tY; };
                    const BrowRockCfg browCfgs[3] = {
                        { 2.55f, 3.60f, 2.10f, -0.35f, -0.28f, 0.08f, -0.14f,  0.09f * outSignX,  0.18f, 0.92f, 0.58f, 0.64f },
                        { 2.85f, 4.10f, 2.35f, -0.18f,  0.00f, 0.16f,  0.06f, -0.10f * outSignX, -0.08f, 1.05f, 0.54f, 0.60f },
                        { 2.55f, 3.60f, 2.10f, -0.35f,  0.28f, 0.08f,  0.16f,  0.09f * outSignX, -0.19f, 0.90f, 0.58f, 0.64f }
                    };
                    for (const BrowRockCfg& b : browCfgs)
                    {
                        const LLVector3 sc(b.sx, b.sy, b.sz);
                        const LLQuaternion r = LLQuaternion(b.yaw, LLVector3::z_axis)
                                             * LLQuaternion(b.pitch, LLVector3::y_axis)
                                             * LLQuaternion(b.roll, LLVector3::x_axis)
                                             * yawRot;
                        F32 hy = 0.f, hz = 0.f;
                        rockHalfExtInFrame(r, sc, hy, hz, dirAlong);
                        const LLVector3 pos = anchor + outHoriz * b.alongOut + right * (b.yFrac * outerW) + LLVector3(0.f, 0.f, vaultTopH + b.zGap + hz);
                        makeRockSpec(pos, sc, r, b.shade, b.tX, b.tY);
                    }
                };
                if (s.tunnelStartPortal)
                {
                    const WolfRoadsMath::Segment* prevAdj = (i > 0 && plan.segments[i - 1].kind != WolfRoadsMath::SPAN_TUNNEL)
                                                                ? &plan.segments[i - 1]
                                                                : nullptr;
                    addPortal(aPt, outHorizStart, -1.f, s.portalExtStartM, prevAdj);
                }
                if (s.tunnelEndPortal)
                {
                    const WolfRoadsMath::Segment* nextAdj = (i + 1 < segN && plan.segments[i + 1].kind != WolfRoadsMath::SPAN_TUNNEL)
                                                                ? &plan.segments[i + 1]
                                                                : nullptr;
                    addPortal(bPt, outHorizEnd, 1.f, s.portalExtEndM, nextAdj);
                }

                if (s.needsLight)
                {
                    PrimSpec lamp;
                    lamp.mShape = PrimSpec::SHAPE_BOX;
                    lamp.mCentre = midPt + upSlope * (wallH + archR * 0.68f);
                    lamp.mScale = LLVector3(0.95f, 0.32f, 0.12f);
                    lamp.mRot = boxRot;
                    lamp.mMaterial = LL_MCODE_LIGHT;
                    lamp.mColor = isSpace ? SPACE_CYAN : LLColor4(1.0f, 0.92f, 0.76f, 1.f);
                    lamp.mFullbright = isSpace;
                    lamp.mGlow = 0.25f;
                    lamp.mLight = true;
                    lamp.mLightColor = isSpace ? SPACE_CYAN : LLColor4(1.0f, 0.88f, 0.68f, 1.f);
                    lamp.mLightRadius = 14.f;
                    lamp.mLightIntensity = 1.f;
                    lamp.mName = "Wolf Tunnel Light";
                    specs.push_back(lamp);
                }
            }
            else if (s.needsLight)
            {
                const F32 prefSide = (i % 2 == 0) ? 1.f : -1.f;
                const F32 postXOffset = isSpace ? spaceEdgeOffset : (params.widthM * 0.5f + (params.sidewalks ? 0.9f : 0.45f));
                LLVector3 baseA = midPt + right * (prefSide * postXOffset);
                LLVector3 baseB = midPt - right * (prefSide * postXOffset);
                const F32 poleClearW = params.widthM * 0.5f + 0.35f;
                const bool clearA = !WolfRoadsMath::isPointInJunctionCorridor({ baseA.mV[VX], baseA.mV[VY] }, plan.junctions, 1.4f)
                                 && !WolfRoadsMath::isPointInSegmentsCarriageway({ baseA.mV[VX], baseA.mV[VY] }, baseA.mV[VZ], poleClearW, plan.segments, existingRoads);
                const bool clearB = !WolfRoadsMath::isPointInJunctionCorridor({ baseB.mV[VX], baseB.mV[VY] }, plan.junctions, 1.4f)
                                 && !WolfRoadsMath::isPointInSegmentsCarriageway({ baseB.mV[VX], baseB.mV[VY] }, baseB.mV[VZ], poleClearW, plan.segments, existingRoads);
                if (clearA || clearB)
                {
                    const F32 sideSign = clearA ? prefSide : -prefSide;
                    const LLVector3 base = clearA ? baseA : baseB;
                    if (isSpace)
                    {
                        PrimSpec beacon;
                        beacon.mShape = PrimSpec::SHAPE_CYLINDER;
                        beacon.mCentre = base + upSlope * (spaceEdgeTopZ - 0.06f);
                        beacon.mScale = LLVector3(SPACE_EDGE_DIAM + 0.14f, SPACE_EDGE_DIAM + 0.14f, 0.52f);
                        beacon.mRot = rotFromZAndRight(u, right);
                        beacon.mMaterial = LL_MCODE_LIGHT;
                        beacon.mColor = LLColor4(0.38f, 0.96f, 1.00f, 1.f);
                        beacon.mFullbright = true;
                        beacon.mGlow = 0.42f;
                        beacon.mLight = true;
                        beacon.mLightColor = LLColor4(0.28f, 0.90f, 1.00f, 1.f);
                        beacon.mLightRadius = 16.f;
                        beacon.mLightIntensity = 1.f;
                        beacon.mName = "Wolf Space Beacon";
                        specs.push_back(beacon);
                    }
                    else
                    {
                        const F32 postH = isFarm ? 3.2f : 4.7f;

                        PrimSpec pole;
                        pole.mShape = PrimSpec::SHAPE_CYLINDER;
                        pole.mCentre = base + LLVector3(0.f, 0.f, postH * 0.5f);
                        pole.mScale = LLVector3(isFarm ? 0.16f : 0.18f, isFarm ? 0.16f : 0.18f, postH);
                        pole.mRot = yawRot;
                        pole.mMaterial = isFarm ? LL_MCODE_WOOD : LL_MCODE_METAL;
                        pole.mColor = isFarm ? LLColor4(0.34f, 0.24f, 0.15f, 1.f) : LLColor4(0.16f, 0.18f, 0.21f, 1.f);
                        pole.mShiny = isFarm ? 0 : 2;
                        pole.mName = "Wolf Streetlamp Pole";
                        specs.push_back(pole);

                        PrimSpec bulb;
                        bulb.mShape = PrimSpec::SHAPE_BOX;
                        bulb.mCentre = base - right * (sideSign * (isFarm ? 0.40f : 0.55f)) + LLVector3(0.f, 0.f, postH - 0.02f);
                        bulb.mScale = LLVector3(isFarm ? 0.36f : 0.45f, isFarm ? 0.52f : 0.75f, 0.22f);
                        bulb.mRot = yawRot;
                        bulb.mMaterial = LL_MCODE_LIGHT;
                        bulb.mColor = LLColor4(1.0f, 0.91f, 0.72f, 1.f);
                        bulb.mGlow = 0.35f;
                        bulb.mLight = true;
                        bulb.mLightRadius = isFarm ? 12.f : 15.f;
                        bulb.mLightIntensity = 1.f;
                        bulb.mName = "Wolf Streetlamp";
                        specs.push_back(bulb);
                    }
                }
            }
        }

        // 6. Connected curved corner sidewalks, coplanar deck flares, outer elbows & flush junction markings
        for (const WolfRoadsMath::Junction& j : plan.junctions)
        {
            const LLVector3 jPos(j.pos.x, j.pos.y, j.pos.z);
            LLVector2 jNewD(j.newDir.x, j.newDir.y);
            if (jNewD.magVec() < 1e-4f) jNewD.setVec(1.f, 0.f);
            else jNewD.normVec();
            LLVector2 jCrossD(j.crossDir.x, j.crossDir.y);
            if (jCrossD.magVec() < 1e-4f) jCrossD.setVec(0.f, 1.f);
            else jCrossD.normVec();

            const F32 yawNew = atan2f(jNewD.mV[VY], jNewD.mV[VX]);
            const LLQuaternion rotNew(yawNew, LLVector3::z_axis);
            const F32 sinAng = llmax(0.28f, fabsf(jNewD.mV[VX] * jCrossD.mV[VY] - jNewD.mV[VY] * jCrossD.mV[VX]));
            const F32 cosAng = sqrtf(llmax(0.f, 1.f - sinAng * sinAng));
            const LLVector3 newU(jNewD.mV[VX], jNewD.mV[VY], 0.f);

            const bool timberBridge = (j.hasBridge && isFarm);
            const U8 jDeckMat = timberBridge ? LL_MCODE_WOOD : pal.mDeckMaterial;
            const LLColor4 jDeckCol = timberBridge ? LLColor4(0.50f, 0.39f, 0.27f, 1.f) : pal.mDeck;
            const LLUUID jDeckTex = timberBridge ? texFarmWood() : (isFarm ? texFarmGravel() : imgWhite());
            const F32 jDeckDrop = (!timberBridge && isFarm) ? farmRutDrop : 0.f;

            const bool useCrossSlope = (!j.fromSelf && fabsf(j.crossSlope) > 0.005f);
            auto zAtCorner = [&](const WolfRoadsMath::Vec2& p) -> F32
            {
                if (!useCrossSlope) return j.pos.z;
                const F32 alongC = (p.x - j.pos.x) * jCrossD.mV[VX] + (p.y - j.pos.y) * jCrossD.mV[VY];
                return j.pos.z + alongC * j.crossSlope;
            };
            LLVector3 cornerUp = LLVector3::z_axis;
            if (useCrossSlope)
            {
                cornerUp.set(-j.crossSlope * jCrossD.mV[VX], -j.crossSlope * jCrossD.mV[VY], 1.f);
                cornerUp.normVec();
            }

            auto arms = WolfRoadsMath::collectJunctionArms(j);
            if (arms.size() >= 2)
            {
                std::sort(arms.begin(), arms.end(), [](const WolfRoadsMath::JunctionArm& a, const WolfRoadsMath::JunctionArm& b)
                {
                    return atan2f(a.dir.y, a.dir.x) < atan2f(b.dir.y, b.dir.x);
                });
                const WolfRoadsMath::Vec2 cOrig = WolfRoadsMath::computeCornerOrigin(j);
                const size_t nArms = arms.size();
                for (size_t k = 0; k < nArms; ++k)
                {
                    const WolfRoadsMath::JunctionArm& a1 = arms[k];
                    const WolfRoadsMath::JunctionArm& a2 = arms[(k + 1) % nArms];
                    F32 phi = atan2f(a2.dir.y, a2.dir.x) - atan2f(a1.dir.y, a1.dir.x);
                    if (phi <= 0.f) phi += F_TWO_PI;

                    if (phi >= 0.21f && phi <= F_PI - 0.21f)
                    {
                        const WolfRoadsMath::Vec2 r2(a2.dir.y, -a2.dir.x);
                        const F32 sinPhi = llmax(0.20f, sinf(phi));
                        const F32 sweep = F_PI - phi;
                        const F32 alphaStart = atan2f(-r2.y, -r2.x);
                        const LLQuaternion arcRot = useCrossSlope
                                                        ? makeTiltedDiscRot({ -r2.x, -r2.y }, cornerUp)
                                                        : LLQuaternion(alphaStart, LLVector3::z_axis);

                        if (params.sidewalks)
                        {
                            const F32 o1 = a1.halfW + swWidth - 0.05f;
                            const F32 o2 = a2.halfW + swWidth - 0.05f;
                            WolfRoadsMath::Vec2 cPt = cOrig + (a2.dir * o1 + a1.dir * o2) * (1.f / sinPhi);
                            cPt = WolfRoadsMath::nudgeCornerCenterOutOfCarriageways(
                                cPt, WolfRoadsMath::norm2D(a1.dir + a2.dir), j.pos.z, swWidth, params.widthM, plan.segments, existingRoads);
                            const F32 zC = zAtCorner(cPt);

                            const F32 maxRFill = 2.0f * llmin(a1.halfW, a2.halfW) + swWidth - 0.25f;
                            const F32 rFill = llmin(swWidth / llmax(0.20f, sinf(phi * 0.5f)) + 0.12f, llmax(swWidth + 0.15f, maxRFill));
                            PrimSpec flare;
                            flare.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            flare.mCentre = LLVector3(cPt.x, cPt.y, zC - 0.002f - jDeckDrop) - cornerUp * (deckThick * 0.5f);
                            flare.mScale = LLVector3(rFill * 2.f, rFill * 2.f, deckThick);
                            flare.mRot = arcRot;
                            flare.mBeginS = 0.f;
                            flare.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            flare.mMaterial = jDeckMat;
                            flare.mColor = jDeckCol;
                            flare.mTexture = jDeckTex;
                            if (isFarm) flare.mRepeat = LLVector2(llmax(1.f, rFill * 0.9f), llmax(1.f, rFill * 0.9f));
                            flare.mShiny = pal.mDeckShiny;
                            flare.mName = isSpace ? "Wolf Space Junction" : "Wolf Road Junction";
                            specs.push_back(flare);

                            PrimSpec cKerb;
                            cKerb.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            cKerb.mCentre = LLVector3(cPt.x, cPt.y, zC + 0.18f) - cornerUp * (swThick * 0.5f);
                            cKerb.mScale = LLVector3(swWidth * 2.f, swWidth * 2.f, swThick);
                            cKerb.mRot = arcRot;
                            cKerb.mBeginS = 0.f;
                            cKerb.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            cKerb.mMaterial = pal.mWallMaterial;
                            cKerb.mColor = isSpace ? SPACE_SIDEWALK : pal.mKerb;
                            cKerb.mShiny = isSpace ? pal.mDeckShiny : 0;
                            cKerb.mName = "Wolf Sidewalk Kerb";
                            specs.push_back(cKerb);

                            if (!isSpace && j.hasBridge)
                            {
                                const F32 po1 = a1.halfW + swWidth;
                                const F32 po2 = a2.halfW + swWidth;
                                const WolfRoadsMath::Vec2 pCorner = cOrig + (a2.dir * po1 + a1.dir * po2) * (1.f / sinPhi);
                                bool nearBridgeSeg = false;
                                const F32 bridgeCheckR = swWidth + 3.5f;
                                for (const WolfRoadsMath::Segment& bs : plan.segments)
                                {
                                    if (bs.kind != WolfRoadsMath::SPAN_BRIDGE) continue;
                                    float tTmp = 0.f;
                                    const WolfRoadsMath::Vec2 cp = WolfRoadsMath::closestPointSeg2D(
                                        pCorner, { bs.a.x, bs.a.y }, { bs.b.x, bs.b.y }, tTmp);
                                    if ((pCorner - cp).len() <= halfW + bridgeCheckR)
                                    {
                                        nearBridgeSeg = true;
                                        break;
                                    }
                                }
                                if (nearBridgeSeg)
                                {
                                    const F32 paraH = isFarm ? 0.34f : 1.12f;
                                    const F32 paraThick = isFarm ? 0.24f : 0.34f;
                                    PrimSpec pPost;
                                    pPost.mShape = PrimSpec::SHAPE_CYLINDER;
                                    pPost.mCentre = LLVector3(pCorner.x, pCorner.y, zAtCorner(pCorner) + paraH * 0.5f - (isFarm ? 0.08f : 0.12f));
                                    pPost.mScale = LLVector3(paraThick + 0.04f, paraThick + 0.04f, paraH);
                                    pPost.mMaterial = isFarm ? LL_MCODE_WOOD : pal.mWallMaterial;
                                    pPost.mColor = pal.mBridgeWall;
                                    if (isFarm) pPost.mTexture = texFarmWood();
                                    pPost.mName = "Wolf Bridge Parapet";
                                    specs.push_back(pPost);
                                }
                            }

                            if (isSpace)
                            {
                                addSpaceEdgeArcChords(specs,
                                                      LLVector3(cPt.x, cPt.y, zC + 0.18f),
                                                      cornerUp,
                                                      { -r2.x, -r2.y },
                                                      sweep,
                                                      swWidth - 0.02f,
                                                      SPACE_EDGE_DIAM,
                                                      SPACE_CYAN);
                            }
                        }
                        else
                        {
                            const F32 rSmall = isFarm ? 0.95f : 0.75f;
                            const F32 o1 = a1.halfW + rSmall + (isSpace ? 0.04f : 0.f);
                            const F32 o2 = a2.halfW + rSmall + (isSpace ? 0.04f : 0.f);
                            const WolfRoadsMath::Vec2 cPt = cOrig + (a2.dir * o1 + a1.dir * o2) * (1.f / sinPhi);
                            const F32 zC = zAtCorner(cPt);
                            const F32 maxRFill = 2.0f * llmin(a1.halfW, a2.halfW) - 0.20f;
                            const F32 rFill = llmin(rSmall / llmax(0.20f, sinf(phi * 0.5f)) + 0.10f, llmax(rSmall + 0.10f, maxRFill));
                            PrimSpec flare;
                            flare.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            flare.mCentre = LLVector3(cPt.x, cPt.y, zC - 0.002f - jDeckDrop) - cornerUp * (deckThick * 0.5f);
                            flare.mScale = LLVector3(rFill * 2.f, rFill * 2.f, deckThick);
                            flare.mRot = arcRot;
                            flare.mBeginS = 0.f;
                            flare.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            flare.mMaterial = jDeckMat;
                            flare.mColor = jDeckCol;
                            flare.mTexture = jDeckTex;
                            if (isFarm) flare.mRepeat = LLVector2(llmax(1.f, rFill * 0.9f), llmax(1.f, rFill * 0.9f));
                            flare.mShiny = pal.mDeckShiny;
                            flare.mName = isSpace ? "Wolf Space Junction" : "Wolf Road Junction";
                            specs.push_back(flare);

                            if (isSpace)
                            {
                                addSpaceEdgeArcChords(specs,
                                                      LLVector3(cPt.x, cPt.y, zC),
                                                      cornerUp,
                                                      { -r2.x, -r2.y },
                                                      sweep,
                                                      rSmall,
                                                      SPACE_EDGE_DIAM,
                                                      SPACE_CYAN);
                            }
                        }
                    }
                    else if (j.kind == WolfRoadsMath::JUNCTION_CORNER && phi >= F_PI + 0.13f && phi <= F_TWO_PI - 0.13f)
                    {
                        const F32 maxH = llmax(a1.halfW, a2.halfW);
                        const WolfRoadsMath::Vec2 l1(-a1.dir.y, a1.dir.x);
                        const LLQuaternion elbowRot = useCrossSlope
                                                          ? makeTiltedDiscRot(l1, cornerUp)
                                                          : LLQuaternion(atan2f(l1.y, l1.x), LLVector3::z_axis);
                        const F32 deckPadAng = 0.08f;
                        const WolfRoadsMath::Vec2 elbowDeckDir(l1.x * cosf(deckPadAng) + l1.y * sinf(deckPadAng),
                                                               -l1.x * sinf(deckPadAng) + l1.y * cosf(deckPadAng));
                        const LLQuaternion elbowDeckRot = useCrossSlope
                                                              ? makeTiltedDiscRot(elbowDeckDir, cornerUp)
                                                              : LLQuaternion(atan2f(l1.y, l1.x) - deckPadAng, LLVector3::z_axis);
                        const F32 sweep = phi - F_PI;
                        const F32 zOrig = zAtCorner(cOrig);

                        PrimSpec deckPie;
                        deckPie.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                        deckPie.mCentre = LLVector3(cOrig.x, cOrig.y, zOrig - 0.002f - jDeckDrop) - cornerUp * (deckThick * 0.5f);
                        deckPie.mScale = LLVector3(maxH * 2.f, maxH * 2.f, deckThick);
                        deckPie.mRot = elbowDeckRot;
                        deckPie.mBeginS = 0.f;
                        deckPie.mEndS = llclamp((sweep + 0.16f) / F_TWO_PI, 0.02f, 0.98f);
                        deckPie.mMaterial = jDeckMat;
                        deckPie.mColor = jDeckCol;
                        deckPie.mTexture = jDeckTex;
                        if (isFarm) deckPie.mRepeat = LLVector2(llmax(1.f, maxH * 0.9f), llmax(1.f, maxH * 0.9f));
                        deckPie.mShiny = pal.mDeckShiny;
                        deckPie.mName = isSpace ? "Wolf Space Junction" : "Wolf Road Junction";
                        specs.push_back(deckPie);

                        if (params.sidewalks)
                        {
                            const F32 rIn = llmax(0.1f, maxH - 0.05f);
                            const F32 rOut = rIn + swWidth;
                            PrimSpec swArc;
                            swArc.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            swArc.mCentre = LLVector3(cOrig.x, cOrig.y, zOrig + 0.18f) - cornerUp * (swThick * 0.5f);
                            swArc.mScale = LLVector3(rOut * 2.f, rOut * 2.f, swThick);
                            swArc.mRot = elbowRot;
                            swArc.mBeginS = 0.f;
                            swArc.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            swArc.mHollow = llclamp(rIn / rOut, 0.05f, 0.95f);
                            swArc.mMaterial = pal.mWallMaterial;
                            swArc.mColor = isSpace ? SPACE_SIDEWALK : pal.mKerb;
                            swArc.mShiny = isSpace ? pal.mDeckShiny : 0;
                            swArc.mName = "Wolf Sidewalk Kerb";
                            specs.push_back(swArc);
                        }
                        if (!isSpace && j.hasBridge)
                        {
                            const F32 paraH = isFarm ? 0.34f : 1.12f;
                            const F32 paraThick = isFarm ? 0.24f : 0.34f;
                            const F32 pOff = maxH + (params.sidewalks ? swWidth : (isFarm ? 0.14f : 0.20f));
                            const F32 rInP = llmax(0.1f, pOff - paraThick * 0.5f);
                            const F32 rOutP = rInP + paraThick;
                            PrimSpec pArc;
                            pArc.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            pArc.mCentre = LLVector3(cOrig.x, cOrig.y, zOrig + paraH * 0.5f - (isFarm ? 0.08f : 0.12f));
                            pArc.mScale = LLVector3(rOutP * 2.f, rOutP * 2.f, paraH);
                            pArc.mRot = elbowRot;
                            pArc.mBeginS = 0.f;
                            pArc.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            pArc.mHollow = llclamp(rInP / rOutP, 0.05f, 0.95f);
                            pArc.mMaterial = isFarm ? LL_MCODE_WOOD : pal.mWallMaterial;
                            pArc.mColor = pal.mBridgeWall;
                            if (isFarm) pArc.mTexture = texFarmWood();
                            pArc.mName = "Wolf Bridge Parapet";
                            specs.push_back(pArc);
                        }
                        if (isSpace)
                        {
                            addSpaceEdgeArcChords(specs,
                                                  LLVector3(cOrig.x, cOrig.y, zOrig + spaceEdgeTopZ),
                                                  cornerUp,
                                                  l1,
                                                  sweep,
                                                  maxH + (params.sidewalks ? (swWidth - 0.02f) : 0.04f),
                                                  SPACE_EDGE_DIAM,
                                                  SPACE_CYAN);
                        }
                    }
                }
            }

            if (j.kind == WolfRoadsMath::JUNCTION_CROSS)
            {
                if (params.style == WolfRoadsMath::STYLE_ASPHALT)
                {
                    const F32 barOff = (j.crossWidthM * 0.5f + (j.newWidthM * 0.44f) * cosAng + 0.45f) / sinAng;
                    for (F32 endSign : { -1.f, 1.f })
                    {
                        PrimSpec stopBar;
                        stopBar.mShape = PrimSpec::SHAPE_BOX;
                        stopBar.mCentre = jPos + newU * (endSign * barOff) + LLVector3(0.f, 0.f, 0.012f);
                        stopBar.mScale = LLVector3(0.28f, j.newWidthM * 0.88f, 0.024f);
                        stopBar.mRot = rotNew;
                        stopBar.mMaterial = LL_MCODE_STONE;
                        stopBar.mColor = LLColor4(0.95f, 0.95f, 0.95f, 1.f);
                        stopBar.mName = "Wolf Road Marking";
                        specs.push_back(stopBar);
                    }
                }
            }
            else if (j.kind == WolfRoadsMath::JUNCTION_TEE)
            {
                const LLVector3 edgePt(j.edgePos.x, j.edgePos.y, j.edgePos.z);
                LLVector3 intoRoad = jPos - edgePt;
                intoRoad.mV[VZ] = 0.f;
                const F32 intoLen = intoRoad.magVec();
                const LLVector3 intoDir = (intoLen > 0.05f && (intoRoad * newU) < 0.f) ? -newU : newU;

                if (params.style == WolfRoadsMath::STYLE_ASPHALT)
                {
                    const F32 barBack = (j.newWidthM * 0.44f) * (cosAng / sinAng) + 0.55f;
                    PrimSpec stopBar;
                    stopBar.mShape = PrimSpec::SHAPE_BOX;
                    stopBar.mCentre = edgePt - intoDir * barBack + LLVector3(0.f, 0.f, 0.012f);
                    stopBar.mScale = LLVector3(0.28f, j.newWidthM * 0.88f, 0.024f);
                    stopBar.mRot = rotNew;
                    stopBar.mMaterial = LL_MCODE_STONE;
                    stopBar.mColor = LLColor4(0.95f, 0.95f, 0.95f, 1.f);
                    stopBar.mName = "Wolf Road Marking";
                    specs.push_back(stopBar);
                }
            }
        }
        return specs;
    }

    inline std::vector<CutoutBoxSpec> collectTunnelCutouts(const WolfRoadsMath::Plan& plan, F32 widthM, F32 tunnelH)
    {
        std::vector<CutoutBoxSpec> boxes;
        const F32 innerW = widthM + 1.2f;
        const F32 wallThick = 0.55f;
        const F32 outerW = innerW + wallThick * 2.f;
        const F32 vaultTopH = (2.4f - 0.15f) + outerW * 0.5f;
        const F32 cutH = llmax(tunnelH, vaultTopH);
        // Box width strictly inside outer stone walls while enclosing innerW + bend chord deviation
        const F32 boxW = innerW + 0.44f;
        const size_t n = plan.segments.size();
        auto angDiff = [](F32 a, F32 b) -> F32
        {
            F32 d = a - b;
            while (d > F_PI) d -= F_TWO_PI;
            while (d < -F_PI) d += F_TWO_PI;
            return fabsf(d);
        };

        size_t i = 0;
        while (i < n)
        {
            if (plan.segments[i].kind != WolfRoadsMath::SPAN_TUNNEL) { ++i; continue; }
            size_t j = i;
            F32 minZ = llmin(plan.segments[i].a.z, plan.segments[i].b.z);
            F32 maxZ = llmax(plan.segments[i].a.z, plan.segments[i].b.z);
            const WolfRoadsMath::Vec3& startPt = plan.segments[i].a;

            while (j + 1 < n && plan.segments[j + 1].kind == WolfRoadsMath::SPAN_TUNNEL)
            {
                const WolfRoadsMath::Segment& nextSeg = plan.segments[j + 1];
                const F32 candMinZ = llmin(minZ, llmin(nextSeg.a.z, nextSeg.b.z));
                const F32 candMaxZ = llmax(maxZ, llmax(nextSeg.a.z, nextSeg.b.z));
                if ((candMaxZ + vaultTopH - 0.15f) - (candMinZ - 0.35f) > 24.0f) break;

                const F32 dx = nextSeg.b.x - startPt.x;
                const F32 dy = nextSeg.b.y - startPt.y;
                const F32 horizLen = hypotf(dx, dy);
                if (horizLen > 460.0f) break;

                const F32 chordYaw = atan2f(dy, dx);
                bool straight = true;
                for (size_t k = i; k <= j + 1; ++k)
                {
                    if (angDiff(plan.segments[k].yawRad, chordYaw) > 0.04f) { straight = false; break; }
                    if (k > i && horizLen > 1e-3f)
                    {
                        const F32 vx = plan.segments[k].a.x - startPt.x;
                        const F32 vy = plan.segments[k].a.y - startPt.y;
                        const F32 lat = fabsf(vx * dy - vy * dx) / horizLen;
                        if (lat > 0.14f) { straight = false; break; }
                    }
                }
                if (!straight) break;

                ++j;
                minZ = candMinZ;
                maxZ = candMaxZ;
            }

            const WolfRoadsMath::Segment& firstS = plan.segments[i];
            const WolfRoadsMath::Segment& lastS = plan.segments[j];
            const F32 dx = lastS.b.x - firstS.a.x;
            const F32 dy = lastS.b.y - firstS.a.y;
            const F32 horizLen = hypotf(dx, dy);
            const F32 zBot = minZ - 0.35f;
            const F32 zTop = maxZ + llmin(cutH, vaultTopH) - 0.15f;
            const F32 extStart = firstS.tunnelStartPortal
                                 ? llclamp(firstS.portalExtStartM, 1.60f, 8.50f)
                                 : (i > 0
                                    ? llclamp((boxW * 0.5f) * tanf(0.5f * llmin(1.2f, angDiff(firstS.yawRad, plan.segments[i - 1].yawRad))) + 0.18f, 0.22f, 1.80f)
                                    : llmin(0.25f, firstS.padStartM));
            const F32 extEnd   = lastS.tunnelEndPortal
                                 ? llclamp(lastS.portalExtEndM, 1.60f, 8.50f)
                                 : (j + 1 < n
                                    ? llclamp((boxW * 0.5f) * tanf(0.5f * llmin(1.2f, angDiff(lastS.yawRad, plan.segments[j + 1].yawRad))) + 0.18f, 0.22f, 1.80f)
                                    : llmin(0.25f, lastS.padEndM));
            const F32 ux = (horizLen > 1e-4f) ? (dx / horizLen) : cosf(firstS.yawRad);
            const F32 uy = (horizLen > 1e-4f) ? (dy / horizLen) : sinf(firstS.yawRad);
            const F32 shift = 0.5f * (extEnd - extStart);

            CutoutBoxSpec box;
            box.mCentre.set(0.5f * (firstS.a.x + lastS.b.x) + ux * shift,
                            0.5f * (firstS.a.y + lastS.b.y) + uy * shift,
                            0.5f * (zBot + zTop));
            box.mSize.set(llclamp(horizLen + extStart + extEnd, 0.6f, 510.0f),
                          llclamp(boxW, 0.6f, 510.0f),
                          llclamp(zTop - zBot, vaultTopH * 0.7f, 510.0f));
            box.mYawDeg = atan2f(uy, ux) * RAD_TO_DEG;
            boxes.push_back(box);
            i = j + 1;
        }
        return boxes;
    }
}

#endif // WOLF_ROADS_GEN_H
