/**
 * @file wolffloaterroads.cpp
 * @brief WolfViewer: Build Roads, Bridges & Tunnels window + in-world spline builder.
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

#include "wolffloaterroads.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "fscommon.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llapp.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llcombobox.h"
#include "llcoros.h"
#include "lleventcoro.h"
#include "llfloaterreg.h"
#include "llfloatertools.h"
#include "llfontgl.h"
#include "llframetimer.h"
#include "llgl.h"
#include "llinventorydefines.h"
#include "llinventorymodel.h"
#include "lllightconstants.h"
#include "llpanel.h"
#include "llrender.h"
#include "llscrollcontainer.h"
#include "llselectmgr.h"
#include "llspinctrl.h"
#include "llsurface.h"
#include "llsurfacepatch.h"
#include "lltextbox.h"
#include "lltoolmgr.h"
#include "lluicolortable.h"
#include "lluictrlfactory.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewerregion.h"
#include "llviewerwindow.h"
#include "llvolume.h"
#include "llvolumemessage.h"
#include "llworld.h"
#include "material_codes.h"
#include "message.h"
#include "wolfdigprogress.h"
#include "wolfgrid.h"
#include "wolfobjectprops.h"
#include "wolfterraform.h"

namespace
{
    constexpr F32 REPLAN_S = 0.08f;
    constexpr F32 TOP_VIEW_M = 110.f;
    constexpr F32 TOP_VIEW_TILT = 0.02f;
    constexpr size_t MAX_LINK_BATCH = 32;

    // Verified OpenSim / Wolf Territories library textures in robust.fsassets
    const LLUUID TEX_FARM_GRASS ("abb783e6-3e93-26c0-248a-247666855da3"); // Terrain Grass
    const LLUUID TEX_FARM_GRAVEL("00000000-0000-2222-3333-100000001014"); // gravel
    const LLUUID TEX_FARM_WOOD  ("00000000-0000-2222-3333-100000001043"); // wood1
    const LLUUID TEX_FARM_STONE ("00000000-0000-2222-3333-100000001028"); // rockwallbig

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
        LLUUID mTexture = IMG_WHITE;
        U8 mShiny = 0;
        F32 mGlow = 0.f;
        LLVector2 mRepeat = LLVector2(1.f, 1.f);
        bool mLight = false;
        F32 mLightRadius = 12.f;
        F32 mLightIntensity = 1.f;
        std::string mName = "Wolf Road";
    };

    bool landAtRegion(LLViewerRegion* rgn, F32 rx, F32 ry, F32& groundZ, F32& waterZ)
    {
        if (!rgn) return false;
        const F32 w = rgn->getWidth();
        if (rx < 0.f || ry < 0.f || rx > w || ry > w) return false;
        const LLSurface& land = rgn->getLand();
        const S32 n = land.getPatchesPerEdge();
        const F32 mpg = land.getMetersPerGrid();
        const F32 patchM = mpg * (F32)land.getGridsPerPatchEdge();
        if (n <= 0 || patchM <= 0.f) return false;
        for (S32 dj = 0; dj < 2; ++dj)
        {
            for (S32 di = 0; di < 2; ++di)
            {
                const S32 i = llclamp((S32)floorf((rx + (F32)di * mpg) / patchM), 0, n - 1);
                const S32 j = llclamp((S32)floorf((ry + (F32)dj * mpg) / patchM), 0, n - 1);
                const LLSurfacePatch* patch = land.findPatch(i, j);
                if (!patch || !patch->getHasReceivedData()) return false;
            }
        }
        groundZ = land.resolveHeightRegion(rx, ry);
        waterZ = rgn->getWaterHeight();
        return std::isfinite(groundZ) && std::isfinite(waterZ);
    }

    LLViewerObject* liveObj(const LLUUID& id)
    {
        LLViewerObject* o = id.notNull() ? gObjectList.findObject(id) : nullptr;
        return (o && !o->isDead()) ? o : nullptr;
    }

    bool sameRegion(const LLUUID& regionId)
    {
        LLViewerRegion* rgn = gAgent.getRegion();
        return rgn && rgn->getRegionID() == regionId;
    }

    void sendPrimAdd(const PrimSpec& spec, LLViewerRegion* rgn)
    {
        LLVolumeParams vp;
        if (spec.mShape == PrimSpec::SHAPE_ARCH)
        {
            vp.setType(LL_PCODE_PROFILE_CIRCLE, LL_PCODE_PATH_LINE);
            vp.setBeginAndEndS(0.25f, 0.75f);
            vp.setBeginAndEndT(0.f, 1.f);
            vp.setHollow(llclamp(spec.mHollow, 0.f, 0.95f));
            vp.setRatio(1.f, 1.f);
        }
        else if (spec.mShape == PrimSpec::SHAPE_DISC_SECTOR)
        {
            vp.setType(LL_PCODE_PROFILE_CIRCLE, LL_PCODE_PATH_LINE);
            vp.setBeginAndEndS(llclamp(spec.mBeginS, 0.f, 0.98f), llclamp(spec.mEndS, 0.02f, 1.f));
            vp.setBeginAndEndT(0.f, 1.f);
            vp.setHollow(llclamp(spec.mHollow, 0.f, 0.95f));
            vp.setRatio(1.f, 1.f);
        }
        else if (spec.mShape == PrimSpec::SHAPE_CYLINDER)
        {
            vp.setType(LL_PCODE_PROFILE_CIRCLE, LL_PCODE_PATH_LINE);
            vp.setBeginAndEndS(0.f, 1.f);
            vp.setBeginAndEndT(0.f, 1.f);
            vp.setRatio(1.f, 1.f);
        }
        else
        {
            vp.setType(LL_PCODE_PROFILE_SQUARE, LL_PCODE_PATH_LINE);
            vp.setBeginAndEndS(0.f, 1.f);
            vp.setBeginAndEndT(0.f, 1.f);
            vp.setRatio(llclamp(spec.mRatioX, 0.05f, 2.f), llclamp(spec.mRatioY, 0.05f, 2.f));
        }
        vp.setShear(0.f, 0.f);

        const LLVector3 rayEnd = spec.mCentre - LLVector3(0.f, 0.f, 0.25f);
        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_ObjectAdd);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->addUUIDFast(_PREHASH_GroupID, FSCommon::getGroupForRezzing());
        msg->nextBlockFast(_PREHASH_ObjectData);
        msg->addU8Fast(_PREHASH_Material, spec.mMaterial);
        msg->addU32Fast(_PREHASH_AddFlags, (U32)0);
        LLVolumeMessage::packVolumeParams(&vp, msg);
        msg->addU8Fast(_PREHASH_PCode, LL_PCODE_VOLUME);
        msg->addVector3Fast(_PREHASH_Scale, spec.mScale);
        msg->addQuatFast(_PREHASH_Rotation, spec.mRot);
        msg->addVector3Fast(_PREHASH_RayStart, rayEnd);
        msg->addVector3Fast(_PREHASH_RayEnd, rayEnd);
        msg->addU8Fast(_PREHASH_BypassRaycast, (U8)1);
        msg->addU8Fast(_PREHASH_RayEndIsIntersection, (U8)1);
        msg->addU8Fast(_PREHASH_State, (U8)0);
        msg->addUUIDFast(_PREHASH_RayTargetID, LLUUID::null);
        msg->sendReliable(rgn->getHost());
    }

    void dressPrim(LLViewerObject* o, const PrimSpec& spec, const std::string& desc)
    {
        if (!o || o->isDead() || !o->getRegion()) return;
        LLViewerRegion* rgn = o->getRegion();

        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_ObjectName);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->nextBlockFast(_PREHASH_ObjectData);
        msg->addU32Fast(_PREHASH_LocalID, o->getLocalID());
        msg->addStringFast(_PREHASH_Name, spec.mName);
        msg->sendReliable(rgn->getHost());

        msg->newMessageFast(_PREHASH_ObjectDescription);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->nextBlockFast(_PREHASH_ObjectData);
        msg->addU32Fast(_PREHASH_LocalID, o->getLocalID());
        msg->addStringFast(_PREHASH_Description, desc);
        msg->sendReliable(rgn->getHost());

        const LLUUID& texId = spec.mTexture.notNull() ? spec.mTexture : IMG_WHITE;
        for (S32 te = 0, faces = o->getNumTEs(); te < faces; ++te)
        {
            o->setTETexture((U8)te, texId);
            o->setTEColor((U8)te, spec.mColor);
            o->setTEShiny((U8)te, spec.mShiny);
            o->setTEScale((U8)te, spec.mRepeat.mV[VX], spec.mRepeat.mV[VY]);
            if (spec.mGlow > 0.f) o->setTEGlow((U8)te, spec.mGlow);
        }
        o->sendTEUpdate();

        if (spec.mLight)
        {
            LLLightParams lp;
            lp.setSRGBColor(LLColor4(1.0f, 0.88f, 0.68f, spec.mLightIntensity));
            lp.setRadius(llclamp(spec.mLightRadius, 2.f, 20.f));
            lp.setFalloff(1.2f);
            lp.setCutoff(0.f);
            o->setParameterEntry(LLNetworkData::PARAMS_LIGHT, lp, true);
        }
        WolfObjectProps::instance().note(o->getID(), spec.mName, desc);
    }

    bool spawnWaveBatch(const std::vector<PrimSpec>& wave,
                        const LLUUID& regionId,
                        const std::string& desc,
                        std::vector<LLUUID>& outIds,
                        std::string& error)
    {
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn || rgn->getRegionID() != regionId)
        {
            error = "You left the region while building the road.";
            return false;
        }

        const size_t count = wave.size();
        if (count == 0) return true;
        std::vector<std::set<LLUUID>> before(count);
        for (size_t k = 0; k < count; ++k)
        {
            const LLVector3& c = wave[k].mCentre;
            for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
            {
                LLViewerObject* o = gObjectList.getObject(i);
                if (o && !o->isDead() && o->getRegion() == rgn && dist_vec(o->getPositionRegion(), c) < 1.f)
                {
                    before[k].insert(o->getID());
                }
            }
        }

        for (size_t k = 0; k < count; ++k)
        {
            sendPrimAdd(wave[k], rgn);
        }

        std::vector<LLUUID> found(count);
        std::set<LLUUID> claimed;
        size_t resolved = 0;

        for (S32 tick = 0; tick < 160 && resolved < count; ++tick)
        {
            llcoro::suspendUntilTimeout(0.08f);
            if (!sameRegion(regionId))
            {
                error = "You left the region while building the road.";
                return false;
            }
            LLViewerRegion* nowRgn = gAgent.getRegion();
            for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
            {
                LLViewerObject* o = gObjectList.getObject(i);
                if (!o || o->isDead() || !o->isRoot() || o->getRegion() != nowRgn) continue;
                if (o->getPCode() != LL_PCODE_VOLUME || !o->permYouOwner()) continue;
                if (claimed.count(o->getID())) continue;

                for (size_t k = 0; k < count; ++k)
                {
                    if (found[k].notNull() || before[k].count(o->getID())) continue;
                    if (dist_vec(o->getPositionRegion(), wave[k].mCentre) <= 0.35f)
                    {
                        found[k] = o->getID();
                        claimed.insert(o->getID());
                        dressPrim(o, wave[k], desc);
                        ++resolved;
                        break;
                    }
                }
            }
        }

        for (size_t k = 0; k < count; ++k)
        {
            if (found[k].notNull())
            {
                outIds.push_back(found[k]);
            }
        }

        if (resolved == 0)
        {
            error = "The region did not create the road parts. Check build permissions or parcel prim capacity.";
            return false;
        }
        return true;
    }

    template <typename ProgressFn>
    bool spawnAllGreedy(const std::vector<PrimSpec>& specs,
                        const LLUUID& regionId,
                        const std::string& desc,
                        std::vector<LLUUID>& outIds,
                        std::string& error,
                        ProgressFn&& onProgress)
    {
        constexpr size_t WAVE_MAX = 8;
        std::vector<bool> used(specs.size(), false);
        std::vector<PrimSpec> wave;
        wave.reserve(WAVE_MAX);
        size_t doneCount = 0;

        while (doneCount < specs.size())
        {
            if (!sameRegion(regionId))
            {
                error = "You left the region while placing road sections.";
                return false;
            }
            wave.clear();
            for (size_t k = 0; k < specs.size() && wave.size() < WAVE_MAX; ++k)
            {
                if (used[k]) continue;
                bool tooClose = false;
                for (const PrimSpec& w : wave)
                {
                    if (dist_vec(w.mCentre, specs[k].mCentre) < 0.80f)
                    {
                        tooClose = true;
                        break;
                    }
                }
                if (tooClose) continue;
                used[k] = true;
                wave.push_back(specs[k]);
                ++doneCount;
            }
            if (wave.empty())
            {
                for (size_t k = 0; k < specs.size(); ++k)
                {
                    if (!used[k])
                    {
                        used[k] = true;
                        wave.push_back(specs[k]);
                        ++doneCount;
                        break;
                    }
                }
            }
            onProgress(doneCount, specs.size());
            if (!spawnWaveBatch(wave, regionId, desc, outIds, error))
            {
                return false;
            }
        }
        return true;
    }

    void linkChunk(const std::vector<LLUUID>& prims, const LLUUID& regionId, std::vector<LLUUID>& outRoots)
    {
        if (prims.empty() || !sameRegion(regionId)) return;
        LLViewerObject* root = liveObj(prims[0]);
        if (!root || !root->getRegion()) return;
        outRoots.push_back(prims[0]);
        if (prims.size() == 1) return;

        for (size_t offset = 1; offset < prims.size(); offset += MAX_LINK_BATCH)
        {
            if (!sameRegion(regionId)) return;
            root = liveObj(prims[0]);
            if (!root || !root->getRegion()) return;

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_ObjectLink);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU32Fast(_PREHASH_ObjectLocalID, root->getLocalID());

            const size_t batchEnd = llmin(prims.size(), offset + MAX_LINK_BATCH);
            S32 packed = 0;
            for (size_t k = offset; k < batchEnd; ++k)
            {
                LLViewerObject* child = liveObj(prims[k]);
                if (!child) continue;
                msg->nextBlockFast(_PREHASH_ObjectData);
                msg->addU32Fast(_PREHASH_ObjectLocalID, child->getLocalID());
                ++packed;
            }
            if (packed > 0)
            {
                msg->sendReliable(root->getRegion()->getHost());
                // Wait briefly for children to reparent to root so any unlinked fallback is still tracked for Undo.
                for (S32 t = 0; t < 15; ++t)
                {
                    llcoro::suspendUntilTimeout(0.05f);
                    if (!sameRegion(regionId)) return;
                    bool allLinked = true;
                    for (size_t k = offset; k < batchEnd; ++k)
                    {
                        LLViewerObject* child = liveObj(prims[k]);
                        if (child && child->isRoot())
                        {
                            allLinked = false;
                            break;
                        }
                    }
                    if (allLinked) break;
                }
            }
        }

        // Safety net: record any prim still acting as its own root so Undo Last Road never leaves stragglers.
        for (size_t k = 1; k < prims.size(); ++k)
        {
            LLViewerObject* o = liveObj(prims[k]);
            if (o && o->isRoot())
            {
                outRoots.push_back(prims[k]);
            }
        }
    }

    void deRezObjects(const std::vector<LLUUID>& ids)
    {
        constexpr S32 MAX_OBJECTS_PER_PACKET = 254;
        const LLUUID trash = gInventory.findCategoryUUIDForType(LLFolderType::FT_TRASH);
        LLMessageSystem* msg = gMessageSystem;
        LLViewerRegion* openRgn = nullptr;
        S32 inPacket = 0;
        auto start = [&](LLViewerRegion* r)
        {
            msg->newMessageFast(_PREHASH_DeRezObject);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_AgentBlock);
            msg->addUUIDFast(_PREHASH_GroupID, gAgent.getGroupID());
            msg->addU8Fast(_PREHASH_Destination, (U8)DRD_TRASH);
            msg->addUUIDFast(_PREHASH_DestinationID, trash);
            LLUUID tid;
            tid.generate();
            msg->addUUIDFast(_PREHASH_TransactionID, tid);
            msg->addU8Fast(_PREHASH_PacketCount, (U8)1);
            msg->addU8Fast(_PREHASH_PacketNumber, (U8)1);
            openRgn = r;
            inPacket = 0;
        };

        for (const LLUUID& id : ids)
        {
            LLViewerObject* o = liveObj(id);
            if (!o || !o->getRegion()) continue;
            if (openRgn && (o->getRegion() != openRgn || msg->isSendFull(nullptr) || inPacket >= MAX_OBJECTS_PER_PACKET))
            {
                msg->sendReliable(openRgn->getHost());
                openRgn = nullptr;
            }
            if (!openRgn) start(o->getRegion());
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU32Fast(_PREHASH_ObjectLocalID, o->getLocalID());
            ++inPacket;
        }
        if (openRgn) msg->sendReliable(openRgn->getHost());
    }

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

    StylePalette paletteFor(WolfRoadsMath::EStyle style)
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

    bool isDeckName(const std::string& name)
    {
        return name == "Wolf Road Deck" || name == "Wolf Bridge Deck" || name == "Wolf Tunnel Roadbed";
    }

    bool isTrimmableRoadDetailName(const std::string& name)
    {
        return name == "Wolf Sidewalk Kerb" || name == "Wolf Bridge Parapet"
            || name == "Wolf Road Marking" || name == "Wolf Track Rut"
            || name == "Wolf Track Crown" || name == "Wolf Track Verge";
    }

    bool isCandidateRoadObject(LLViewerObject* o)
    {
        if (!o || o->isDead() || o->getPCode() != LL_PCODE_VOLUME) return false;
        const LLVector3 scale = o->getScale();
        const bool deckSized = (scale.mV[VX] >= 0.65f && scale.mV[VY] >= 2.0f && scale.mV[VZ] <= 1.2f);
        const bool detailSized = (scale.mV[VX] >= 0.12f && scale.mV[VY] <= 1.8f && scale.mV[VZ] <= 1.8f);
        return deckSized || detailSized;
    }

    size_t requestCandidateRoadProps(LLViewerRegion* rgn, size_t* outPendingCount = nullptr)
    {
        size_t known = 0;
        size_t pending = 0;
        if (!rgn)
        {
            if (outPendingCount) *outPendingCount = 0;
            return 0;
        }
        WolfObjectProps& propsMgr = WolfObjectProps::instance();
        for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
        {
            LLViewerObject* o = gObjectList.getObject(i);
            if (!o || o->getRegion() != rgn || !isCandidateRoadObject(o)) continue;
            propsMgr.want(o, false);
            if (propsMgr.get(o->getID())) ++known;
            else ++pending;
        }
        if (outPendingCount) *outPendingCount = pending;
        return known;
    }

    void awaitNearbyRoadProps(const LLUUID& regionId,
                              const std::vector<WolfRoadsMath::Vec2>& routePts,
                              F32 marginM = 36.f)
    {
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn || rgn->getRegionID() != regionId || routePts.empty()) return;

        F32 minX = routePts[0].x, maxX = routePts[0].x;
        F32 minY = routePts[0].y, maxY = routePts[0].y;
        for (const WolfRoadsMath::Vec2& p : routePts)
        {
            minX = llmin(minX, p.x); maxX = llmax(maxX, p.x);
            minY = llmin(minY, p.y); maxY = llmax(maxY, p.y);
        }
        minX -= marginM; maxX += marginM;
        minY -= marginM; maxY += marginM;

        WolfObjectProps& propsMgr = WolfObjectProps::instance();
        for (S32 tick = 0; tick < 32; ++tick)
        {
            rgn = gAgent.getRegion();
            if (!rgn || rgn->getRegionID() != regionId) return;
            size_t pending = 0;
            for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
            {
                LLViewerObject* o = gObjectList.getObject(i);
                if (!o || o->getRegion() != rgn || !isCandidateRoadObject(o)) continue;
                const LLVector3 p = o->getPositionRegion();
                if (p.mV[VX] < minX || p.mV[VX] > maxX || p.mV[VY] < minY || p.mV[VY] > maxY) continue;
                propsMgr.want(o, false);
                if (!propsMgr.get(o->getID())) ++pending;
            }
            if (pending == 0) break;
            llcoro::suspendUntilTimeout(0.10f);
        }
    }

    void delinkSinglePrim(LLViewerObject* o)
    {
        if (!o || o->isDead() || o->isRoot() || !o->getRegion()) return;
        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_ObjectDelink);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->nextBlockFast(_PREHASH_ObjectData);
        msg->addU32Fast(_PREHASH_ObjectLocalID, o->getLocalID());
        msg->sendReliable(o->getRegion()->getHost());
    }

    std::vector<WolfRoadsMath::ExistingRoadSeg> scanExistingRoads(LLViewerRegion* rgn)
    {
        std::vector<WolfRoadsMath::ExistingRoadSeg> out;
        if (!rgn) return out;
        WolfObjectProps& propsMgr = WolfObjectProps::instance();
        for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
        {
            LLViewerObject* o = gObjectList.getObject(i);
            if (!o || o->getRegion() != rgn || !isCandidateRoadObject(o)) continue;

            propsMgr.want(o, false);
            const WolfObjectProps::Props* props = propsMgr.get(o->getID());
            if (!props || !isDeckName(props->mName)) continue;

            const LLVector3 scale = o->getScale();
            if (scale.mV[VX] < 0.65f || scale.mV[VY] < 2.0f) continue;

            const LLQuaternion rot = o->getRotationRegion();
            const LLVector3 axisX = LLVector3::x_axis * rot;
            const LLVector3 upSlope = LLVector3::z_axis * rot;
            const LLVector3 topMid = o->getPositionRegion() + upSlope * (scale.mV[VZ] * 0.5f);
            const LLVector3 a = topMid - axisX * (scale.mV[VX] * 0.5f);
            const LLVector3 b = topMid + axisX * (scale.mV[VX] * 0.5f);

            WolfRoadsMath::ExistingRoadSeg seg;
            seg.a = { a.mV[VX], a.mV[VY], a.mV[VZ] };
            seg.b = { b.mV[VX], b.mV[VY], b.mV[VZ] };
            seg.widthM = llclamp(scale.mV[VY], 2.0f, 24.f);
            seg.kind = (props->mName == "Wolf Bridge Deck")   ? WolfRoadsMath::SPAN_BRIDGE
                     : (props->mName == "Wolf Tunnel Roadbed") ? WolfRoadsMath::SPAN_TUNNEL
                                                               : WolfRoadsMath::SPAN_GROUND;
            out.push_back(seg);
        }
        return out;
    }

    // Remove or trim existing owned road kerbs/parapets/markings/ruts at new junctions,
    // and flatten sloped existing ground road decks across external 4-way crossroads.
    void prepareExistingRoadJunctions(LLHandle<LLFloater> floaterHandle,
                                      const WolfRoadsMath::Plan& plan,
                                      const WolfRoadsMath::Params& params,
                                      const std::vector<WolfRoadsMath::ExistingRoadSeg>& existingRoads,
                                      const LLUUID& regionId,
                                      const std::string& desc)
    {
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn || rgn->getRegionID() != regionId || plan.junctions.empty()) return;

        std::vector<WolfRoadsMath::Junction> extJunctions;
        for (const WolfRoadsMath::Junction& j : plan.junctions)
        {
            if (!j.fromSelf) extJunctions.push_back(j);
        }
        if (extJunctions.empty()) return;

        WolfObjectProps& propsMgr = WolfObjectProps::instance();

        struct CrossLevelZone
        {
            WolfRoadsMath::Junction mJunction;
            F32 mPlatHalfM = 4.f;
            F32 mRadiusM = 16.f;
        };
        std::vector<CrossLevelZone> candidateZones;
        std::vector<CrossLevelZone> levelZones;

        for (const WolfRoadsMath::Junction& j : extJunctions)
        {
            if (j.kind != WolfRoadsMath::JUNCTION_CROSS) continue;
            const F32 sinAng = llmax(0.28f, fabsf(j.newDir.x * j.crossDir.y - j.newDir.y * j.crossDir.x));
            const F32 cosAng = sqrtf(llmax(0.f, 1.f - sinAng * sinAng));
            const F32 platHalf = (j.newWidthM * 0.5f + j.crossWidthM * 0.5f * cosAng + 1.20f) / sinAng + 0.8f;
            candidateZones.push_back({ j, platHalf, platHalf + 12.0f });
        }

        // First check whether any existing owned "Wolf Road Deck" inside a crossroad plateau deviates from j.pos.z
        if (!candidateZones.empty())
        {
            std::vector<bool> zoneNeedsLevel(candidateZones.size(), false);
            for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
            {
                LLViewerObject* o = gObjectList.getObject(i);
                if (!o || o->isDead() || o->getRegion() != rgn || o->getPCode() != LL_PCODE_VOLUME) continue;
                if (!o->permYouOwner()) continue;
                const WolfObjectProps::Props* props = propsMgr.get(o->getID());
                if (!props || props->mName != "Wolf Road Deck") continue;

                const LLVector3 centre = o->getPositionRegion();
                const LLQuaternion rot = o->getRotationRegion();
                const LLVector3 scale = o->getScale();
                const LLVector3 axisX = LLVector3::x_axis * rot;
                const LLVector3 upSlope = LLVector3::z_axis * rot;
                const LLVector3 topA = centre - axisX * (scale.mV[VX] * 0.5f) + upSlope * (scale.mV[VZ] * 0.5f);
                const LLVector3 topB = centre + axisX * (scale.mV[VX] * 0.5f) + upSlope * (scale.mV[VZ] * 0.5f);
                const WolfRoadsMath::Vec2 aDir = WolfRoadsMath::norm2D({ axisX.mV[VX], axisX.mV[VY] });

                for (size_t zIdx = 0; zIdx < candidateZones.size(); ++zIdx)
                {
                    if (zoneNeedsLevel[zIdx]) continue;
                    const CrossLevelZone& cz = candidateZones[zIdx];
                    const WolfRoadsMath::Vec2 cDir = WolfRoadsMath::norm2D(cz.mJunction.crossDir);
                    if (fabsf(WolfRoadsMath::cross2(aDir, cDir)) > 0.25f) continue;
                    const WolfRoadsMath::Vec2 cPerp(cDir.y, -cDir.x);
                    const F32 dPerp = fabsf(WolfRoadsMath::dot2({ centre.mV[VX] - cz.mJunction.pos.x, centre.mV[VY] - cz.mJunction.pos.y }, cPerp));
                    if (dPerp > 1.5f) continue;

                    const F32 sA = WolfRoadsMath::dot2({ topA.mV[VX] - cz.mJunction.pos.x, topA.mV[VY] - cz.mJunction.pos.y }, cDir);
                    const F32 sB = WolfRoadsMath::dot2({ topB.mV[VX] - cz.mJunction.pos.x, topB.mV[VY] - cz.mJunction.pos.y }, cDir);
                    if (llmax(sA, sB) < -cz.mPlatHalfM || llmin(sA, sB) > cz.mPlatHalfM) continue;

                    if (fabsf(topA.mV[VZ] - cz.mJunction.pos.z) > 0.035f || fabsf(topB.mV[VZ] - cz.mJunction.pos.z) > 0.035f)
                    {
                        zoneNeedsLevel[zIdx] = true;
                    }
                }
            }
            for (size_t zIdx = 0; zIdx < candidateZones.size(); ++zIdx)
            {
                if (zoneNeedsLevel[zIdx])
                {
                    levelZones.push_back(candidateZones[zIdx]);
                }
            }
        }

        struct CutTarget
        {
            LLUUID mId;
            bool mWasLinkedChild = false;
            bool mWasMultiRoot = false;
            std::vector<PrimSpec> mReplacements;
        };
        std::vector<CutTarget> toRemove;
        std::set<LLUUID> toRemoveIds;

        auto matchingLevelZone = [&](const LLVector3& centre, const LLVector3& axisX, F32 lenX, const LLVector3& kA, const LLVector3& kB) -> const CrossLevelZone*
        {
            if (levelZones.empty()) return nullptr;
            const WolfRoadsMath::Vec2 aDir = WolfRoadsMath::norm2D({ axisX.mV[VX], axisX.mV[VY] });
            for (const CrossLevelZone& cz : levelZones)
            {
                if (fabsf(centre.mV[VZ] - cz.mJunction.pos.z) > 3.2f) continue;
                const WolfRoadsMath::Vec2 cDir = WolfRoadsMath::norm2D(cz.mJunction.crossDir);
                if (fabsf(WolfRoadsMath::cross2(aDir, cDir)) > 0.25f) continue;
                const WolfRoadsMath::Vec2 cPerp(cDir.y, -cDir.x);
                const F32 dPerp = fabsf(WolfRoadsMath::dot2({ centre.mV[VX] - cz.mJunction.pos.x, centre.mV[VY] - cz.mJunction.pos.y }, cPerp));
                if (dPerp > cz.mJunction.crossWidthM * 0.5f + 2.0f) continue;

                const F32 sA = WolfRoadsMath::dot2({ kA.mV[VX] - cz.mJunction.pos.x, kA.mV[VY] - cz.mJunction.pos.y }, cDir);
                const F32 sB = WolfRoadsMath::dot2({ kB.mV[VX] - cz.mJunction.pos.x, kB.mV[VY] - cz.mJunction.pos.y }, cDir);
                const F32 sMin = llmin(sA, sB);
                const F32 sMax = llmax(sA, sB);
                if (sMax < -cz.mRadiusM || sMin > cz.mRadiusM) continue;
                (void)lenX;
                return &cz;
            }
            return nullptr;
        };

        auto evalLeveledPoint = [](const CrossLevelZone* cz, F32 x, F32 y, F32 origZ) -> F32
        {
            if (!cz) return origZ;
            const WolfRoadsMath::Vec2 cDir = WolfRoadsMath::norm2D(cz->mJunction.crossDir);
            const F32 d = fabsf(WolfRoadsMath::dot2({ x - cz->mJunction.pos.x, y - cz->mJunction.pos.y }, cDir));
            if (d <= cz->mPlatHalfM) return cz->mJunction.pos.z;
            if (d >= cz->mRadiusM) return origZ;
            const F32 t = 1.f - WolfRoadsMath::clampf((d - cz->mPlatHalfM) / llmax(0.1f, cz->mRadiusM - cz->mPlatHalfM), 0.f, 1.f);
            const F32 w = t * t * (3.f - 2.f * t);
            return origZ + (cz->mJunction.pos.z - origZ) * w;
        };

        for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
        {
            LLViewerObject* o = gObjectList.getObject(i);
            if (!o || o->isDead() || o->getRegion() != rgn || o->getPCode() != LL_PCODE_VOLUME) continue;
            if (!o->permYouOwner()) continue;
            const WolfObjectProps::Props* props = propsMgr.get(o->getID());
            if (!props) continue;

            const bool isDeck = (props->mName == "Wolf Road Deck");
            const bool isJunctionPiece = (props->mName == "Wolf Road Junction" || props->mName == "Wolf Track Junction");
            const bool isStreetlamp = (props->mName == "Wolf Streetlamp Pole" || props->mName == "Wolf Streetlamp");
            const bool isCircleVol = (o->getVolume()
                                      && (o->getVolume()->getParams().getProfileParams().getCurveType() & LL_PCODE_PROFILE_MASK) == LL_PCODE_PROFILE_CIRCLE);
            const bool isDetail = isTrimmableRoadDetailName(props->mName);
            if (!isDeck && !isDetail && !isJunctionPiece && !isStreetlamp) continue;

            const LLVector3 centre = o->getPositionRegion();
            if (isStreetlamp)
            {
                const WolfRoadsMath::Vec2 c2(centre.mV[VX], centre.mV[VY]);
                if (WolfRoadsMath::isPointInJunctionCorridor(c2, extJunctions, 1.4f)
                    || WolfRoadsMath::isPointInSegmentsCarriageway(c2, centre.mV[VZ], params.widthM * 0.5f + 0.35f, plan.segments))
                {
                    CutTarget ct;
                    ct.mId = o->getID();
                    ct.mWasLinkedChild = !o->isRoot();
                    ct.mWasMultiRoot = (o->isRoot() && o->numChildren() > 0);
                    toRemoveIds.insert(ct.mId);
                    toRemove.push_back(std::move(ct));
                }
                continue;
            }
            const LLQuaternion rot = o->getRotationRegion();
            const LLVector3 scale = o->getScale();
            const U8 mat = o->getMaterial();
            const LLTextureEntry* te0 = o->getTE(0);
            const LLColor4 col = te0 ? te0->getColor() : LLColor4(0.66f, 0.67f, 0.69f, 1.f);
            const LLUUID tex = (te0 && te0->getID().notNull()) ? te0->getID() : IMG_WHITE;
            const LLVector2 repUv = te0 ? LLVector2(te0->getScaleS(), te0->getScaleT()) : LLVector2(1.f, 1.f);
            const F32 ratioX = o->getVolume() ? o->getVolume()->getParams().getRatioX() : 1.f;
            const F32 ratioY = o->getVolume() ? o->getVolume()->getParams().getRatioY() : 1.f;
            const U8 shiny = te0 ? te0->getShiny() : 0;

            auto findSectorLevelZone = [&](F32 origTopZ) -> const CrossLevelZone*
            {
                for (const CrossLevelZone& cz : levelZones)
                {
                    if (fabsf(centre.mV[VZ] - cz.mJunction.pos.z) >= 3.0f) continue;
                    if (hypotf(centre.mV[VX] - cz.mJunction.pos.x, centre.mV[VY] - cz.mJunction.pos.y) > cz.mRadiusM) continue;
                    const F32 leveledTopZ = evalLeveledPoint(&cz, centre.mV[VX], centre.mV[VY], origTopZ);
                    if (fabsf(origTopZ - leveledTopZ) > 0.035f) return &cz;
                }
                return nullptr;
            };

            // Preserve curve bend deck discs (only adjust Z if a cross-slope leveling zone shifts them)
            if (isJunctionPiece)
            {
                const F32 origTopZ = centre.mV[VZ] + scale.mV[VZ] * 0.5f;
                const CrossLevelZone* sectorCz = findSectorLevelZone(origTopZ);
                if (!sectorCz) continue;
                const F32 leveledTopZ = evalLeveledPoint(sectorCz, centre.mV[VX], centre.mV[VY], origTopZ);
                CutTarget ct;
                ct.mId = o->getID();
                ct.mWasLinkedChild = !o->isRoot();
                ct.mWasMultiRoot = (o->isRoot() && o->numChildren() > 0);
                PrimSpec rep;
                rep.mShape = isCircleVol ? PrimSpec::SHAPE_DISC_SECTOR : PrimSpec::SHAPE_BOX;
                rep.mCentre = LLVector3(centre.mV[VX], centre.mV[VY], leveledTopZ - scale.mV[VZ] * 0.5f);
                rep.mScale = scale;
                rep.mRot = rot;
                if (isCircleVol)
                {
                    const LLVolumeParams& vp = o->getVolume()->getParams();
                    rep.mBeginS = vp.getBeginS();
                    rep.mEndS = vp.getEndS();
                    rep.mHollow = vp.getHollow();
                }
                rep.mMaterial = mat;
                rep.mColor = col;
                rep.mTexture = tex;
                rep.mRepeat = repUv;
                rep.mRatioX = ratioX;
                rep.mRatioY = ratioY;
                rep.mShiny = shiny;
                rep.mName = props->mName;
                ct.mReplacements.push_back(rep);
                toRemoveIds.insert(ct.mId);
                toRemove.push_back(std::move(ct));
                continue;
            }

            // Angularly trim existing curved DISC_SECTOR kerbs around new junction openings while keeping unaffected bend arcs
            if (isCircleVol && props->mName == "Wolf Sidewalk Kerb")
            {
                std::vector<WolfRoadsMath::Junction> nearJunctions;
                for (const WolfRoadsMath::Junction& j : extJunctions)
                {
                    if (fabsf(centre.mV[VZ] - j.pos.z) <= 2.6f)
                        nearJunctions.push_back(j);
                }
                if (nearJunctions.empty()) continue;

                const LLVolumeParams& vp = o->getVolume()->getParams();
                const F32 bS = vp.getBeginS();
                const F32 eS = vp.getEndS();
                const F32 hol = vp.getHollow();
                const F32 rOut = scale.mV[VX] * 0.5f;
                const F32 rIn = hol * rOut;
                const LLVector3 axX = LLVector3::x_axis * rot;
                const LLVector3 axY = LLVector3::y_axis * rot;
                const auto arcSpans = WolfRoadsMath::trimCurvedKerbSectorAgainstJunctions(
                    bS, eS, rIn, rOut,
                    { centre.mV[VX], centre.mV[VY] },
                    { axX.mV[VX], axX.mV[VY] },
                    { axY.mV[VX], axY.mV[VY] },
                    nearJunctions,
                    params.sidewalks);

                const bool unchanged = (arcSpans.size() == 1
                                        && fabsf(arcSpans[0].startM - bS) < 0.005f
                                        && fabsf(arcSpans[0].endM - eS) < 0.005f);
                if (unchanged) continue;

                CutTarget ct;
                ct.mId = o->getID();
                ct.mWasLinkedChild = !o->isRoot();
                ct.mWasMultiRoot = (o->isRoot() && o->numChildren() > 0);
                const F32 origTopZ = centre.mV[VZ] + scale.mV[VZ] * 0.5f;
                const CrossLevelZone* sectorCz = findSectorLevelZone(origTopZ);
                LLVector3 adjCentre = centre;
                if (sectorCz)
                {
                    adjCentre.mV[VZ] = evalLeveledPoint(sectorCz, centre.mV[VX], centre.mV[VY], origTopZ) - scale.mV[VZ] * 0.5f;
                }
                for (const WolfRoadsMath::SubSpan& sp : arcSpans)
                {
                    PrimSpec rep;
                    rep.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                    rep.mCentre = adjCentre;
                    rep.mScale = scale;
                    rep.mRot = rot;
                    rep.mBeginS = sp.startM;
                    rep.mEndS = sp.endM;
                    rep.mHollow = hol;
                    rep.mMaterial = mat;
                    rep.mColor = col;
                    rep.mTexture = tex;
                    rep.mRepeat = repUv;
                    rep.mShiny = shiny;
                    rep.mName = props->mName;
                    ct.mReplacements.push_back(rep);
                }
                toRemoveIds.insert(ct.mId);
                toRemove.push_back(std::move(ct));
                continue;
            }
            if (scale.mV[VX] < (isDeck ? 0.65f : 0.12f)) continue;

            const LLVector3 axisX = LLVector3::x_axis * rot;
            const LLVector3 upSlope = LLVector3::z_axis * rot;
            const LLVector3 kA = centre - axisX * (scale.mV[VX] * 0.5f);
            const LLVector3 kB = centre + axisX * (scale.mV[VX] * 0.5f);
            const CrossLevelZone* levelCz = matchingLevelZone(centre, axisX, scale.mV[VX], kA, kB);

            if (isDeck)
            {
                if (!levelCz) continue;
                const LLVector3 topA = kA + upSlope * (scale.mV[VZ] * 0.5f);
                const LLVector3 topB = kB + upSlope * (scale.mV[VZ] * 0.5f);
                const S32 divs = llmax(1, (S32)ceilf(scale.mV[VX] / 2.5f));
                CutTarget ct;
                ct.mId = o->getID();
                ct.mWasLinkedChild = !o->isRoot();
                ct.mWasMultiRoot = (o->isRoot() && o->numChildren() > 0);
                for (S32 d = 0; d < divs; ++d)
                {
                    const F32 u0 = (F32)d / (F32)divs;
                    const F32 u1 = (F32)(d + 1) / (F32)divs;
                    LLVector3 pA = topA * (1.f - u0) + topB * u0;
                    LLVector3 pB = topA * (1.f - u1) + topB * u1;
                    pA.mV[VZ] = evalLeveledPoint(levelCz, pA.mV[VX], pA.mV[VY], pA.mV[VZ]);
                    pB.mV[VZ] = evalLeveledPoint(levelCz, pB.mV[VX], pB.mV[VY], pB.mV[VZ]);
                    const LLVector3 dv = pB - pA;
                    const F32 horiz = llmax(0.05f, hypotf(dv.mV[VX], dv.mV[VY]));
                    const F32 len = dv.magVec();
                    const F32 yaw = atan2f(dv.mV[VY], dv.mV[VX]);
                    const F32 pitch = atan2f(dv.mV[VZ], horiz);
                    const LLQuaternion newRot = LLQuaternion(-pitch, LLVector3::y_axis) * LLQuaternion(yaw, LLVector3::z_axis);
                    const LLVector3 newUp = LLVector3::z_axis * newRot;

                    PrimSpec rep;
                    rep.mShape = PrimSpec::SHAPE_BOX;
                    rep.mCentre = (pA + pB) * 0.5f - newUp * (scale.mV[VZ] * 0.5f);
                    rep.mScale = LLVector3(len + 0.04f, scale.mV[VY], scale.mV[VZ]);
                    rep.mRot = newRot;
                    rep.mMaterial = mat;
                    rep.mColor = col;
                    rep.mTexture = tex;
                    rep.mRepeat = repUv;
                    rep.mRatioX = ratioX;
                    rep.mRatioY = ratioY;
                    rep.mShiny = shiny;
                    rep.mName = props->mName;
                    ct.mReplacements.push_back(rep);
                }
                toRemoveIds.insert(ct.mId);
                toRemove.push_back(std::move(ct));
                continue;
            }

            // Trimmable road details (kerbs, bridge parapets, markings, farm track ruts)
            std::vector<WolfRoadsMath::Junction> nearJunctions;
            for (const WolfRoadsMath::Junction& j : extJunctions)
            {
                if (fabsf(centre.mV[VZ] - j.pos.z) > 2.6f) continue;
                nearJunctions.push_back(j);
            }
            if (nearJunctions.empty() && !levelCz) continue;

            const F32 clearanceM = (props->mName == "Wolf Road Marking" || props->mName == "Wolf Track Rut"
                                    || props->mName == "Wolf Track Crown" || props->mName == "Wolf Track Verge") ? 0.08f : 0.14f;
            std::vector<WolfRoadsMath::SubSpan> spans;
            if (props->mName == "Wolf Sidewalk Kerb")
            {
                // Determine outward lateral direction of this sidewalk away from its host road centerline
                const LLVector3 axisY = LLVector3::y_axis * rot;
                WolfRoadsMath::Vec2 outN = WolfRoadsMath::norm2D({ axisY.mV[VX], axisY.mV[VY] });
                const WolfRoadsMath::Vec2 cXY(centre.mV[VX], centre.mV[VY]);
                const WolfRoadsMath::Vec2 aDir2 = WolfRoadsMath::norm2D({ axisX.mV[VX], axisX.mV[VY] });
                F32 bestRoadD = 1e9f;
                for (const WolfRoadsMath::ExistingRoadSeg& er : existingRoads)
                {
                    const WolfRoadsMath::Vec2 ea(er.a.x, er.a.y), eb(er.b.x, er.b.y);
                    const WolfRoadsMath::Vec2 ed = WolfRoadsMath::norm2D(eb - ea);
                    if (fabsf(WolfRoadsMath::cross2(aDir2, ed)) > 0.25f) continue;
                    float tRoad = 0.f;
                    const WolfRoadsMath::Vec2 cp = WolfRoadsMath::closestPointSeg2D(cXY, ea, eb, tRoad);
                    const F32 d = (cXY - cp).len();
                    if (d < bestRoadD)
                    {
                        bestRoadD = d;
                        const WolfRoadsMath::Vec2 away = cXY - cp;
                        if (WolfRoadsMath::dot2(away, outN) < 0.f) outN = outN * -1.f;
                    }
                }
                const WolfRoadsMath::Vec2 outShift = outN * (scale.mV[VY] * 0.5f);
                spans = WolfRoadsMath::trimKerbOuterEdgeAgainstJunctions(
                    scale.mV[VX],
                    { kA.mV[VX] + outShift.x, kA.mV[VY] + outShift.y },
                    { kB.mV[VX] + outShift.x, kB.mV[VY] + outShift.y },
                    { kA.mV[VX], kA.mV[VY] },
                    { kB.mV[VX], kB.mV[VY] },
                    scale.mV[VY],
                    nearJunctions,
                    params.sidewalks,
                    0.18f);
            }
            else
            {
                spans = WolfRoadsMath::trimIntervalAgainstJunctions(
                    scale.mV[VX],
                    { kA.mV[VX], kA.mV[VY] },
                    { kB.mV[VX], kB.mV[VY] },
                    nearJunctions,
                    clearanceM,
                    0.25f,
                    scale.mV[VY] * 0.5f);
            }

            const bool trimmed = !(spans.size() == 1 && fabsf((spans[0].endM - spans[0].startM) - scale.mV[VX]) < 0.06f);
            if (!trimmed && !levelCz) continue;

            CutTarget ct;
            ct.mId = o->getID();
            ct.mWasLinkedChild = !o->isRoot();
            ct.mWasMultiRoot = (o->isRoot() && o->numChildren() > 0);

            // Preserve top surface offset above deck (0.18 m for kerb, ~0.006 m for rut, ~0.024 m for stripe)
            const F32 halfZ = scale.mV[VZ] * 0.5f;
            F32 topRelDeck = 0.18f;
            if (levelCz)
            {
                if (props->mName == "Wolf Sidewalk Kerb") topRelDeck = 0.18f;
                else if (props->mName == "Wolf Track Crown") topRelDeck = 0.036f;
                else if (props->mName == "Wolf Track Verge") topRelDeck = 0.028f;
                else if (props->mName == "Wolf Track Rut") topRelDeck = 0.006f;
                else if (props->mName == "Wolf Road Marking") topRelDeck = 0.024f;
                else topRelDeck = 0.f;
            }

            for (const WolfRoadsMath::SubSpan& sp : spans)
            {
                const F32 spLen = sp.endM - sp.startM;
                const S32 divs = levelCz ? llmax(1, (S32)ceilf(spLen / 2.5f)) : 1;
                for (S32 d = 0; d < divs; ++d)
                {
                    const F32 s0 = sp.startM + spLen * ((F32)d / (F32)divs);
                    const F32 s1 = sp.startM + spLen * ((F32)(d + 1) / (F32)divs);
                    const LLVector3 pA = kA + axisX * s0;
                    const LLVector3 pB = kA + axisX * s1;

                    PrimSpec rep;
                    rep.mShape = PrimSpec::SHAPE_BOX;
                    rep.mMaterial = mat;
                    rep.mColor = col;
                    rep.mTexture = tex;
                    rep.mRepeat = repUv;
                    rep.mRatioX = ratioX;
                    rep.mRatioY = ratioY;
                    rep.mShiny = shiny;
                    rep.mName = props->mName;

                    if (levelCz)
                    {
                        const LLVector3 topA = pA + upSlope * halfZ;
                        const LLVector3 topB = pB + upSlope * halfZ;
                        const F32 origDeckZA = topA.mV[VZ] - topRelDeck;
                        const F32 origDeckZB = topB.mV[VZ] - topRelDeck;
                        const F32 newTopZA = evalLeveledPoint(levelCz, pA.mV[VX], pA.mV[VY], origDeckZA) + topRelDeck;
                        const F32 newTopZB = evalLeveledPoint(levelCz, pB.mV[VX], pB.mV[VY], origDeckZB) + topRelDeck;
                        const LLVector3 qA(pA.mV[VX], pA.mV[VY], newTopZA);
                        const LLVector3 qB(pB.mV[VX], pB.mV[VY], newTopZB);
                        const LLVector3 dv = qB - qA;
                        const F32 horiz = llmax(0.05f, hypotf(dv.mV[VX], dv.mV[VY]));
                        const F32 yaw = atan2f(dv.mV[VY], dv.mV[VX]);
                        const F32 pitch = atan2f(dv.mV[VZ], horiz);
                        const LLQuaternion newRot = LLQuaternion(-pitch, LLVector3::y_axis) * LLQuaternion(yaw, LLVector3::z_axis);
                        const LLVector3 newUp = LLVector3::z_axis * newRot;
                        rep.mCentre = (qA + qB) * 0.5f - newUp * halfZ;
                        rep.mScale = LLVector3(dv.magVec(), scale.mV[VY], scale.mV[VZ]);
                        rep.mRot = newRot;
                    }
                    else
                    {
                        const F32 midDist = 0.5f * (s0 + s1);
                        rep.mCentre = kA + axisX * midDist;
                        rep.mScale = LLVector3(s1 - s0, scale.mV[VY], scale.mV[VZ]);
                        rep.mRot = rot;
                    }
                    ct.mReplacements.push_back(std::move(rep));
                }
            }
            toRemoveIds.insert(ct.mId);
            toRemove.push_back(std::move(ct));
        }

        if (toRemove.empty()) return;

        // Collect surviving siblings of any multi-prim linkset root we need to break & delete
        struct BrokenRootSiblings
        {
            LLUUID mOldRootId;
            std::vector<LLUUID> mSiblingIds;
        };
        std::vector<BrokenRootSiblings> brokenRoots;
        std::vector<LLViewerObject*> delinkQueue;

        for (const CutTarget& ct : toRemove)
        {
            LLViewerObject* obj = liveObj(ct.mId);
            if (!obj) continue;
            if (ct.mWasMultiRoot && obj->isRoot() && obj->numChildren() > 0)
            {
                BrokenRootSiblings br;
                br.mOldRootId = ct.mId;
                for (LLViewerObject* child : obj->getChildren())
                {
                    if (!child || child->isDead()) continue;
                    delinkQueue.push_back(child);
                    if (!toRemoveIds.count(child->getID()))
                    {
                        br.mSiblingIds.push_back(child->getID());
                    }
                }
                if (!br.mSiblingIds.empty())
                {
                    brokenRoots.push_back(std::move(br));
                }
            }
            else if (ct.mWasLinkedChild && !obj->isRoot())
            {
                delinkQueue.push_back(obj);
            }
        }

        if (!delinkQueue.empty())
        {
            for (LLViewerObject* obj : delinkQueue)
            {
                delinkSinglePrim(obj);
            }
            for (S32 tick = 0; tick < 20; ++tick)
            {
                llcoro::suspendUntilTimeout(0.06f);
                if (!sameRegion(regionId)) return;
                bool allReady = true;
                for (const CutTarget& ct : toRemove)
                {
                    LLViewerObject* obj = liveObj(ct.mId);
                    if (obj && (!obj->isRoot() || obj->numChildren() > 0))
                    {
                        allReady = false;
                        break;
                    }
                }
                if (allReady) break;
            }
        }

        std::vector<LLUUID> safeDelete;
        std::vector<PrimSpec> existingReps;
        for (CutTarget& ct : toRemove)
        {
            LLViewerObject* obj = liveObj(ct.mId);
            if (obj && obj->isRoot() && obj->numChildren() == 0)
            {
                safeDelete.push_back(ct.mId);
                existingReps.insert(existingReps.end(),
                                    std::make_move_iterator(ct.mReplacements.begin()),
                                    std::make_move_iterator(ct.mReplacements.end()));
            }
        }

        if (!safeDelete.empty())
        {
            deRezObjects(safeDelete);
            llcoro::suspendUntilTimeout(0.15f);
        }

        // Re-link any surviving sibling prims from broken roots and keep Undo history valid
        for (const BrokenRootSiblings& br : brokenRoots)
        {
            if (!sameRegion(regionId)) return;
            std::vector<LLUUID> alive;
            alive.reserve(br.mSiblingIds.size());
            for (const LLUUID& id : br.mSiblingIds)
            {
                if (LLViewerObject* o = liveObj(id))
                {
                    if (o->isRoot()) alive.push_back(id);
                }
            }
            if (alive.empty()) continue;

            for (size_t i = 1; i < alive.size(); ++i)
            {
                const WolfObjectProps::Props* p = propsMgr.get(alive[i]);
                if (p && isDeckName(p->mName))
                {
                    std::swap(alive[0], alive[i]);
                    break;
                }
            }
            std::vector<LLUUID> newRoots;
            const WolfObjectProps::Props* rootP = propsMgr.get(alive[0]);
            if (rootP && isDeckName(rootP->mName) && alive.size() >= 2)
            {
                linkChunk(alive, regionId, newRoots);
            }
            else
            {
                newRoots = alive;
            }
            if (WolfFloaterRoads* f = dynamic_cast<WolfFloaterRoads*>(floaterHandle.get()))
            {
                f->replaceHistoryRoot(br.mOldRootId, newRoots);
            }
        }

        // Spawn existing road replacement prims separately from the new road's Undo record
        if (!existingReps.empty())
        {
            std::vector<LLUUID> created;
            created.reserve(existingReps.size());
            std::string dummyErr;
            spawnAllGreedy(existingReps, regionId, desc, created, dummyErr, [](size_t, size_t) {});

            if (created.size() >= 2 && sameRegion(regionId))
            {
                std::vector<LLUUID> chunk;
                LLVector3 cMin, cMax;
                auto flushExisting = [&]()
                {
                    if (chunk.size() < 2) { chunk.clear(); return; }
                    size_t deckIdx = chunk.size();
                    for (size_t i = 0; i < chunk.size(); ++i)
                    {
                        const WolfObjectProps::Props* p = propsMgr.get(chunk[i]);
                        if (p && isDeckName(p->mName)) { deckIdx = i; break; }
                    }
                    if (deckIdx < chunk.size())
                    {
                        if (deckIdx > 0) std::swap(chunk[0], chunk[deckIdx]);
                        std::vector<LLUUID> dummyRoots;
                        linkChunk(chunk, regionId, dummyRoots);
                    }
                    chunk.clear();
                };
                for (const LLUUID& id : created)
                {
                    LLViewerObject* o = liveObj(id);
                    if (!o) continue;
                    const LLVector3 pt = o->getPositionRegion();
                    if (chunk.empty())
                    {
                        cMin = cMax = pt;
                        chunk.push_back(id);
                        continue;
                    }
                    LLVector3 nMin(llmin(cMin.mV[VX], pt.mV[VX]), llmin(cMin.mV[VY], pt.mV[VY]), llmin(cMin.mV[VZ], pt.mV[VZ]));
                    LLVector3 nMax(llmax(cMax.mV[VX], pt.mV[VX]), llmax(cMax.mV[VY], pt.mV[VY]), llmax(cMax.mV[VZ], pt.mV[VZ]));
                    if (chunk.size() >= 64 || (nMax - nMin).magVec() > 40.f)
                    {
                        flushExisting();
                        cMin = cMax = pt;
                    }
                    else
                    {
                        cMin = nMin;
                        cMax = nMax;
                    }
                    chunk.push_back(id);
                }
                flushExisting();
            }
        }
    }

    LLQuaternion makeTiltedDiscRot(const WolfRoadsMath::Vec2& startDirXY, const LLVector3& upUnit)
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

    std::vector<PrimSpec> generatePrims(const WolfRoadsMath::Plan& plan,
                                        const WolfRoadsMath::Params& params,
                                        const std::vector<WolfRoadsMath::ExistingRoadSeg>& existingRoads = {})
    {
        std::vector<PrimSpec> specs;
        const StylePalette pal = paletteFor(params.style);
        const bool isFarm = (params.style == WolfRoadsMath::STYLE_FARM_TRACK);
        const F32 deckThick = isFarm ? 0.22f : 0.36f;
        const F32 farmRutDrop = isFarm ? 0.036f : 0.f;
        const F32 halfW = params.widthM * 0.5f;
        const F32 swWidth = 1.15f;
        const F32 swThick = 0.54f;
        const F32 swOffset = halfW + swWidth * 0.5f - 0.05f;
        const F32 swOuterOffset = halfW + swWidth - 0.05f;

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

        // Precompute inner-side bend trims & curved bend joints between adjacent segments
        const size_t segN = plan.segments.size();
        std::vector<F32> innerLeftTrimStart(segN, 0.f), innerRightTrimStart(segN, 0.f);
        std::vector<F32> innerLeftTrimEnd(segN, 0.f), innerRightTrimEnd(segN, 0.f);

        for (size_t i = 1; i < segN; ++i)
        {
            const WolfRoadsMath::Segment& s0 = plan.segments[i - 1];
            const WolfRoadsMath::Segment& s1 = plan.segments[i];
            if (s0.kind == WolfRoadsMath::SPAN_TUNNEL || s1.kind == WolfRoadsMath::SPAN_TUNNEL) continue;
            const F32 dYaw = wrapAng(s1.yawRad - s0.yawRad);
            const F32 theta = fabsf(dYaw);
            if (theta < 0.13f || theta > F_PI - 0.20f) continue;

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

            // Outer bend deck pie (coplanar bridge across wedge gap with 0.08 rad angular tuck)
            constexpr F32 DECK_PAD_ANG = 0.08f;
            const F32 csPad = cosf(DECK_PAD_ANG), snPad = sinf(DECK_PAD_ANG);
            const WolfRoadsMath::Vec2 deckStartDir(outStartDir.x * csPad + outStartDir.y * snPad,
                                                   -outStartDir.x * snPad + outStartDir.y * csPad);
            const bool farmBridge = (isFarm && s0.kind == WolfRoadsMath::SPAN_BRIDGE);
            const bool farmGround = (isFarm && s0.kind == WolfRoadsMath::SPAN_GROUND);
            PrimSpec deckPie;
            deckPie.mShape = PrimSpec::SHAPE_DISC_SECTOR;
            deckPie.mCentre = vPt - upAvg * ((farmGround ? farmRutDrop : 0.f) + deckThick * 0.5f + 0.001f);
            deckPie.mScale = LLVector3(halfW * 2.f, halfW * 2.f, deckThick);
            deckPie.mRot = makeTiltedDiscRot(deckStartDir, upAvg);
            deckPie.mBeginS = 0.f;
            deckPie.mEndS = llclamp((theta + 2.f * DECK_PAD_ANG) / F_TWO_PI, 0.02f, 0.98f);
            deckPie.mMaterial = farmBridge ? LL_MCODE_WOOD : pal.mDeckMaterial;
            deckPie.mColor = farmBridge ? LLColor4(0.50f, 0.39f, 0.27f, 1.f) : pal.mDeck;
            deckPie.mTexture = farmBridge ? TEX_FARM_WOOD : (isFarm ? TEX_FARM_GRAVEL : IMG_WHITE);
            if (isFarm) deckPie.mRepeat = LLVector2(llmax(1.f, halfW * 0.9f), llmax(1.f, halfW * 0.9f));
            deckPie.mShiny = pal.mDeckShiny;
            deckPie.mName = "Wolf Road Junction";
            specs.push_back(deckPie);

            if (farmGround)
            {
                // Outer curved grassy verge along the bend perimeter (trimmed against junctions)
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
                    vArc.mTexture = TEX_FARM_GRASS;
                    vArc.mColor = LLColor4(0.58f, 0.63f, 0.43f, 1.f);
                    vArc.mRepeat = LLVector2(llmax(1.f, rOut), llmax(0.5f, farmDims.vergeW));
                    vArc.mName = "Wolf Track Verge";
                    specs.push_back(vArc);
                }
                // Gentle bends preserve the central grass crown; sharp corners naturally scrub it to gravel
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
                    cArc.mTexture = TEX_FARM_GRASS;
                    cArc.mColor = LLColor4(0.64f, 0.70f, 0.48f, 1.f);
                    cArc.mRepeat = LLVector2(1.f, 1.f);
                    cArc.mName = "Wolf Track Crown";
                    specs.push_back(cArc);
                }
            }

            if (params.sidewalks)
            {
                // Outer curved sidewalk arc (trimmed cleanly around any nearby junction openings, preserving far side)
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
                    swArc.mColor = pal.mKerb;
                    swArc.mName = "Wolf Sidewalk Kerb";
                    specs.push_back(swArc);
                }

                // Inner bend trim distance along straight kerbs + inner corner sidewalk pie (outside junction corners)
                const F32 dTrim = swOuterOffset * tanf(theta * 0.5f);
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
                    innerPie.mColor = pal.mKerb;
                    innerPie.mName = "Wolf Sidewalk Kerb";
                    specs.push_back(innerPie);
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
            const LLVector3 upSlope = right % u; // unit normal tilted with road pitch

            // 1. Carriageway slab (for Farm Track ground spans, top sits 3.6 cm below crown so twin wheel ruts are physically depressed)
            {
                const bool farmGround = (isFarm && s.kind == WolfRoadsMath::SPAN_GROUND);
                const bool farmBridge = (isFarm && s.kind == WolfRoadsMath::SPAN_BRIDGE);
                PrimSpec deck;
                deck.mShape = PrimSpec::SHAPE_BOX;
                deck.mCentre = midPt - upSlope * ((farmGround ? farmRutDrop : 0.f) + deckThick * 0.5f);
                deck.mScale = LLVector3(segLen, params.widthM, deckThick);
                deck.mRot = boxRot;
                deck.mMaterial = pal.mDeckMaterial;
                deck.mColor = pal.mDeck;
                deck.mShiny = pal.mDeckShiny;
                if (isFarm)
                {
                    if (farmBridge)
                    {
                        deck.mMaterial = LL_MCODE_WOOD;
                        deck.mTexture = TEX_FARM_WOOD;
                        deck.mColor = LLColor4(0.50f, 0.39f, 0.27f, 1.f);
                        deck.mRepeat = LLVector2(llmax(0.5f, segLen / 2.0f), llmax(0.5f, params.widthM / 1.5f));
                    }
                    else
                    {
                        deck.mTexture = TEX_FARM_GRAVEL;
                        deck.mColor = (s.kind == WolfRoadsMath::SPAN_TUNNEL)
                                          ? LLColor4(0.45f, 0.40f, 0.33f, 1.f)
                                          : pal.mDeck;
                        deck.mRepeat = LLVector2(llmax(0.5f, segLen / 2.2f), llmax(0.5f, params.widthM / 2.2f));
                    }
                }
                deck.mName = (s.kind == WolfRoadsMath::SPAN_BRIDGE) ? "Wolf Bridge Deck"
                           : (s.kind == WolfRoadsMath::SPAN_TUNNEL) ? "Wolf Tunnel Roadbed"
                                                                    : "Wolf Road Deck";
                specs.push_back(deck);
            }

            // 2. Uniform-pitch dashed center line on asphalt roads & bridges (skipped cleanly across junctions)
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

            // 2b. Authentic Farm Track cross-section: raised cambered central grass crown + outer grassy verges flanking depressed gravel wheel ruts
            if (isFarm && s.kind == WolfRoadsMath::SPAN_GROUND)
            {
                const LLVector3 rStart = segStart - u * 0.02f;
                const LLVector3 rEnd   = segEnd   + u * 0.02f;
                const F32 rLen = segLen + 0.04f;

                // Central grass/weed ridge down the middle between tyre tracks (trimmed at junction turning throats)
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
                        crown.mTexture = TEX_FARM_GRASS;
                        crown.mColor = LLColor4(0.64f, 0.70f, 0.48f, 1.f);
                        crown.mRepeat = LLVector2(llmax(0.5f, spanLen / 2.4f), 0.6f);
                        crown.mName = "Wolf Track Crown";
                        specs.push_back(crown);
                    }
                }

                // Twin cambered grassy outer verges framing the depressed wheel ruts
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
                            verge.mTexture = TEX_FARM_GRASS;
                            verge.mColor = LLColor4(0.58f, 0.63f, 0.43f, 1.f);
                            verge.mRepeat = LLVector2(llmax(0.5f, spanLen / 2.4f), 0.5f);
                            verge.mName = "Wolf Track Verge";
                            specs.push_back(verge);
                        }
                    }
                }
            }

            // 3. Sidewalks / raised kerbs (outer-edge trimmed to junction corner kerbs + bend trims + carriageway guard)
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
                        sw.mColor = pal.mKerb;
                        sw.mName = "Wolf Sidewalk Kerb";
                        specs.push_back(sw);
                    }
                }
            }

            // 4. Bridge parapets & supporting piers (trimmed cleanly around bridge junctions & carriageways)
            if (s.kind == WolfRoadsMath::SPAN_BRIDGE)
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
                    auto spans = WolfRoadsMath::trimIntervalAgainstJunctions(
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
                            wall.mTexture = TEX_FARM_WOOD;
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
                        pier.mTexture = TEX_FARM_STONE;
                        pier.mRepeat = LLVector2(1.f, llmax(1.f, pierH * 0.35f));
                    }
                    pier.mName = "Wolf Bridge Pier";
                    specs.push_back(pier);
                }
            }

            // 5. Mountain tunnel vaulted ceiling arch + side lining + portals
            if (s.kind == WolfRoadsMath::SPAN_TUNNEL)
            {
                const F32 innerW = params.widthM + 1.2f;
                const F32 wallThick = 0.55f;
                const F32 outerW = innerW + wallThick * 2.f;
                const F32 wallH = 2.4f;
                const F32 archR = outerW * 0.5f;
                const F32 springZ = wallH - 0.15f;

                for (F32 side : { -1.f, 1.f })
                {
                    PrimSpec lining;
                    lining.mShape = PrimSpec::SHAPE_BOX;
                    lining.mCentre = midPt + right * (side * (innerW * 0.5f + wallThick * 0.5f)) + upSlope * (wallH * 0.5f - 0.15f);
                    lining.mScale = LLVector3(segLen + 0.08f, wallThick, wallH);
                    lining.mRot = boxRot;
                    lining.mMaterial = LL_MCODE_STONE;
                    lining.mColor = pal.mTunnelArch;
                    if (isFarm) lining.mTexture = TEX_FARM_STONE;
                    lining.mName = "Wolf Tunnel Wall";
                    specs.push_back(lining);
                }

                PrimSpec vault;
                vault.mShape = PrimSpec::SHAPE_ARCH;
                vault.mCentre = midPt + upSlope * springZ;
                vault.mScale = LLVector3(archR * 2.0f, outerW, segLen + 0.10f);
                vault.mRot = LLQuaternion(F_PI_BY_TWO - s.pitchRad, LLVector3::y_axis) * yawRot;
                vault.mHollow = llclamp(1.f - wallThick / archR, 0.72f, 0.90f);
                vault.mMaterial = LL_MCODE_STONE;
                vault.mColor = pal.mTunnelArch;
                if (isFarm) vault.mTexture = TEX_FARM_STONE;
                vault.mName = "Wolf Tunnel Arch";
                specs.push_back(vault);

                auto addPortal = [&](const LLVector3& anchor)
                {
                    const F32 pH = wallH + archR * 0.75f;
                    for (F32 side : { -1.f, 1.f })
                    {
                        PrimSpec col;
                        col.mShape = PrimSpec::SHAPE_BOX;
                        col.mCentre = anchor + right * (side * (outerW * 0.5f + 0.35f)) + LLVector3(0.f, 0.f, pH * 0.5f - 0.4f);
                        col.mScale = LLVector3(1.1f, 0.9f, pH + 0.4f);
                        col.mRot = yawRot;
                        col.mMaterial = LL_MCODE_STONE;
                        col.mColor = pal.mTunnelPortal;
                        if (isFarm) col.mTexture = TEX_FARM_STONE;
                        col.mName = "Wolf Tunnel Portal";
                        specs.push_back(col);
                    }
                    PrimSpec lintel;
                    lintel.mShape = PrimSpec::SHAPE_BOX;
                    lintel.mCentre = anchor + LLVector3(0.f, 0.f, pH + 0.15f);
                    lintel.mScale = LLVector3(1.25f, outerW + 1.8f, 1.15f);
                    lintel.mRot = yawRot;
                    lintel.mMaterial = LL_MCODE_STONE;
                    lintel.mColor = pal.mTunnelPortal;
                    if (isFarm) lintel.mTexture = TEX_FARM_STONE;
                    lintel.mName = "Wolf Tunnel Portal";
                    specs.push_back(lintel);
                };
                if (s.tunnelStartPortal) addPortal(aPt);
                if (s.tunnelEndPortal) addPortal(bPt);

                if (s.needsLight)
                {
                    PrimSpec lamp;
                    lamp.mShape = PrimSpec::SHAPE_BOX;
                    lamp.mCentre = midPt + upSlope * (wallH + archR * 0.68f);
                    lamp.mScale = LLVector3(0.95f, 0.32f, 0.12f);
                    lamp.mRot = boxRot;
                    lamp.mMaterial = LL_MCODE_LIGHT;
                    lamp.mColor = LLColor4(1.0f, 0.92f, 0.76f, 1.f);
                    lamp.mGlow = 0.25f;
                    lamp.mLight = true;
                    lamp.mLightRadius = 14.f;
                    lamp.mLightIntensity = 1.f;
                    lamp.mName = "Wolf Tunnel Light";
                    specs.push_back(lamp);
                }
            }
            else if (s.needsLight)
            {
                // Roadside streetlight post + lantern bulb (pick a side clear of any junction)
                const F32 prefSide = (i % 2 == 0) ? 1.f : -1.f;
                const F32 postXOffset = params.widthM * 0.5f + (params.sidewalks ? 0.9f : 0.45f);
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
                    const bool isFarm = (params.style == WolfRoadsMath::STYLE_FARM_TRACK);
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
            const LLUUID jDeckTex = timberBridge ? TEX_FARM_WOOD : (isFarm ? TEX_FARM_GRAVEL : IMG_WHITE);
            const F32 jDeckDrop = (!timberBridge && isFarm) ? farmRutDrop : 0.f;

            // Emit rounded corner kerbs & coplanar deck flares for every adjacent arm pair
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
                        const LLQuaternion arcRot(alphaStart, LLVector3::z_axis);

                        if (params.sidewalks)
                        {
                            const F32 o1 = a1.halfW + swWidth - 0.05f;
                            const F32 o2 = a2.halfW + swWidth - 0.05f;
                            WolfRoadsMath::Vec2 cPt = cOrig + (a2.dir * o1 + a1.dir * o2) * (1.f / sinPhi);
                            cPt = WolfRoadsMath::nudgeCornerCenterOutOfCarriageways(
                                cPt, WolfRoadsMath::norm2D(a1.dir + a2.dir), j.pos.z, swWidth, params.widthM, plan.segments, existingRoads);

                            const F32 maxRFill = 2.0f * llmin(a1.halfW, a2.halfW) + swWidth - 0.25f;
                            const F32 rFill = llmin(swWidth / llmax(0.20f, sinf(phi * 0.5f)) + 0.12f, llmax(swWidth + 0.15f, maxRFill));
                            PrimSpec flare;
                            flare.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            flare.mCentre = LLVector3(cPt.x, cPt.y, j.pos.z - 0.002f - jDeckDrop - deckThick * 0.5f);
                            flare.mScale = LLVector3(rFill * 2.f, rFill * 2.f, deckThick);
                            flare.mRot = arcRot;
                            flare.mBeginS = 0.f;
                            flare.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            flare.mMaterial = jDeckMat;
                            flare.mColor = jDeckCol;
                            flare.mTexture = jDeckTex;
                            if (isFarm) flare.mRepeat = LLVector2(llmax(1.f, rFill * 0.9f), llmax(1.f, rFill * 0.9f));
                            flare.mShiny = pal.mDeckShiny;
                            flare.mName = "Wolf Road Junction";
                            specs.push_back(flare);

                            PrimSpec cKerb;
                            cKerb.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            cKerb.mCentre = LLVector3(cPt.x, cPt.y, j.pos.z + 0.18f - swThick * 0.5f);
                            cKerb.mScale = LLVector3(swWidth * 2.f, swWidth * 2.f, swThick);
                            cKerb.mRot = arcRot;
                            cKerb.mBeginS = 0.f;
                            cKerb.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            cKerb.mMaterial = pal.mWallMaterial;
                            cKerb.mColor = pal.mKerb;
                            cKerb.mName = "Wolf Sidewalk Kerb";
                            specs.push_back(cKerb);
                        }
                        else
                        {
                            const F32 rSmall = isFarm ? 0.95f : 0.75f;
                            const F32 o1 = a1.halfW + rSmall;
                            const F32 o2 = a2.halfW + rSmall;
                            const WolfRoadsMath::Vec2 cPt = cOrig + (a2.dir * o1 + a1.dir * o2) * (1.f / sinPhi);
                            const F32 maxRFill = 2.0f * llmin(a1.halfW, a2.halfW) - 0.20f;
                            const F32 rFill = llmin(rSmall / llmax(0.20f, sinf(phi * 0.5f)) + 0.10f, llmax(rSmall + 0.10f, maxRFill));
                            PrimSpec flare;
                            flare.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            flare.mCentre = LLVector3(cPt.x, cPt.y, j.pos.z - 0.002f - jDeckDrop - deckThick * 0.5f);
                            flare.mScale = LLVector3(rFill * 2.f, rFill * 2.f, deckThick);
                            flare.mRot = arcRot;
                            flare.mBeginS = 0.f;
                            flare.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            flare.mMaterial = jDeckMat;
                            flare.mColor = jDeckCol;
                            flare.mTexture = jDeckTex;
                            if (isFarm) flare.mRepeat = LLVector2(llmax(1.f, rFill * 0.9f), llmax(1.f, rFill * 0.9f));
                            flare.mShiny = pal.mDeckShiny;
                            flare.mName = "Wolf Road Junction";
                            specs.push_back(flare);
                        }
                    }
                    else if (j.kind == WolfRoadsMath::JUNCTION_CORNER && phi >= F_PI + 0.13f && phi <= F_TWO_PI - 0.13f)
                    {
                        // Reflex outer elbow of a 2-arm corner or closed loop: bridge outer wedge + outer curved kerb
                        const F32 maxH = llmax(a1.halfW, a2.halfW);
                        const WolfRoadsMath::Vec2 l1(-a1.dir.y, a1.dir.x);
                        const LLQuaternion elbowRot(atan2f(l1.y, l1.x), LLVector3::z_axis);
                        const LLQuaternion elbowDeckRot(atan2f(l1.y, l1.x) - 0.08f, LLVector3::z_axis);
                        const F32 sweep = phi - F_PI;

                        PrimSpec deckPie;
                        deckPie.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                        deckPie.mCentre = LLVector3(cOrig.x, cOrig.y, j.pos.z - 0.002f - jDeckDrop - deckThick * 0.5f);
                        deckPie.mScale = LLVector3(maxH * 2.f, maxH * 2.f, deckThick);
                        deckPie.mRot = elbowDeckRot;
                        deckPie.mBeginS = 0.f;
                        deckPie.mEndS = llclamp((sweep + 0.16f) / F_TWO_PI, 0.02f, 0.98f);
                        deckPie.mMaterial = jDeckMat;
                        deckPie.mColor = jDeckCol;
                        deckPie.mTexture = jDeckTex;
                        if (isFarm) deckPie.mRepeat = LLVector2(llmax(1.f, maxH * 0.9f), llmax(1.f, maxH * 0.9f));
                        deckPie.mShiny = pal.mDeckShiny;
                        deckPie.mName = "Wolf Road Junction";
                        specs.push_back(deckPie);

                        if (params.sidewalks)
                        {
                            const F32 rIn = llmax(0.1f, maxH - 0.05f);
                            const F32 rOut = rIn + swWidth;
                            PrimSpec swArc;
                            swArc.mShape = PrimSpec::SHAPE_DISC_SECTOR;
                            swArc.mCentre = LLVector3(cOrig.x, cOrig.y, j.pos.z + 0.18f - swThick * 0.5f);
                            swArc.mScale = LLVector3(rOut * 2.f, rOut * 2.f, swThick);
                            swArc.mRot = elbowRot;
                            swArc.mBeginS = 0.f;
                            swArc.mEndS = llclamp(sweep / F_TWO_PI, 0.02f, 0.98f);
                            swArc.mHollow = llclamp(rIn / rOut, 0.05f, 0.95f);
                            swArc.mMaterial = pal.mWallMaterial;
                            swArc.mColor = pal.mKerb;
                            swArc.mName = "Wolf Sidewalk Kerb";
                            specs.push_back(swArc);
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

    struct CutoutBoxSpec
    {
        LLVector3 mCentre;
        LLVector3 mSize;
        F32 mYawDeg = 0.f;
    };

    std::vector<CutoutBoxSpec> collectTunnelCutouts(const WolfRoadsMath::Plan& plan, F32 widthM, F32 tunnelH)
    {
        std::vector<CutoutBoxSpec> boxes;
        const F32 boxW = widthM + 2.2f;
        for (size_t i = 0; i < plan.segments.size(); ++i)
        {
            const WolfRoadsMath::Segment& s = plan.segments[i];
            if (s.kind != WolfRoadsMath::SPAN_TUNNEL) continue;
            const F32 dz = fabsf(s.b.z - s.a.z);
            const LLVector3 a(s.a.x, s.a.y, s.a.z);
            const LLVector3 b(s.b.x, s.b.y, s.b.z);
            CutoutBoxSpec box;
            box.mCentre = (a + b) * 0.5f + LLVector3(0.f, 0.f, tunnelH * 0.5f - 0.15f);
            box.mSize = LLVector3(s.lengthM + s.padStartM + s.padEndM + 0.8f, boxW, tunnelH + dz + 0.8f);
            box.mYawDeg = s.yawRad * RAD_TO_DEG;
            boxes.push_back(box);
        }
        return boxes;
    }

    std::vector<std::vector<LLVector2>> collectGroundRuns(const WolfRoadsMath::Plan& plan, bool includeTunnelsForOpenCut)
    {
        std::vector<std::vector<LLVector2>> runs;
        std::vector<LLVector2> cur;
        auto pushPt = [&](F32 x, F32 y)
        {
            if (cur.empty() || dist_vec(cur.back(), LLVector2(x, y)) > 0.35f)
            {
                cur.emplace_back(x, y);
            }
        };
        for (const WolfRoadsMath::Segment& s : plan.segments)
        {
            const bool want = (s.kind == WolfRoadsMath::SPAN_GROUND) || (includeTunnelsForOpenCut && s.kind == WolfRoadsMath::SPAN_TUNNEL);
            if (want)
            {
                pushPt(s.a.x, s.a.y);
                pushPt(s.b.x, s.b.y);
            }
            else if (cur.size() >= 2)
            {
                runs.push_back(std::move(cur));
                cur.clear();
            }
            else
            {
                cur.clear();
            }
        }
        if (cur.size() >= 2) runs.push_back(std::move(cur));
        return runs;
    }
}

WolfFloaterRoads::WolfFloaterRoads(const LLSD& key)
    : LLFloater(key)
{
}

WolfFloaterRoads::~WolfFloaterRoads()
{
    if (WolfToolTunnel::instanceExists() && WolfToolTunnel::getInstance()->hostIs(this))
    {
        WolfToolTunnel::getInstance()->detach();
    }
    if (mSeeThroughActive)
    {
        if (!LLFloaterReg::instanceVisible("wolf_tunnels"))
        {
            WolfTunnels::setSeeThrough(0.f);
        }
        mSeeThroughActive = false;
    }
    if (LLEditMenuHandler::gEditMenuHandler == this)
    {
        LLEditMenuHandler::gEditMenuHandler = nullptr;
    }
}

bool WolfFloaterRoads::postBuild()
{
    mScroll         = getChild<LLScrollContainer>("roads_scroll");
    mContent        = getChild<LLPanel>("roads_content");
    mHeaderH        = getRect().getHeight() - mScroll->getRect().getHeight();
    mContentW       = mContent->getRect().getWidth();
    mContentH       = mContent->getRect().getHeight();

    mHint           = getChild<LLTextBox>("roads_hint");
    mAskText        = getChild<LLTextBox>("roads_ask_text");
    mSummary        = getChild<LLTextBox>("roads_summary");
    mStatus         = getChild<LLTextBox>("roads_status");
    mUndoPtBtn      = getChild<LLButton>("roads_undo_pt");
    mClearBtn       = getChild<LLButton>("roads_clear");
    mTopViewBtn     = getChild<LLButton>("roads_top_view");
    mAskYesBtn      = getChild<LLButton>("roads_ask_yes");
    mAskNoBtn       = getChild<LLButton>("roads_ask_no");
    mUndoBuildBtn   = getChild<LLButton>("roads_undo_build");
    mBuildBtn       = getChild<LLButton>("roads_build");
    mModeCombo      = getChild<LLComboBox>("roads_mode");
    mStyleCombo     = getChild<LLComboBox>("roads_style");
    mWidthSpin      = getChild<LLSpinCtrl>("roads_width");
    mMaxGradeSpin   = getChild<LLSpinCtrl>("roads_max_grade");
    mSidewalksCheck = getChild<LLCheckBoxCtrl>("roads_sidewalks");
    mLightsCheck    = getChild<LLCheckBoxCtrl>("roads_lights");
    mTerraformCheck = getChild<LLCheckBoxCtrl>("roads_terraform");

    mUndoPtBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onUndoPoint(); });
    mClearBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onStartOver(); });
    mTopViewBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { lookDown(); });
    mAskYesBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onConfirmYes(); });
    mAskNoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onConfirmNo(); });
    mUndoBuildBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onUndoLastRoad(); });
    mBuildBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onBuild(); });

    for (LLUICtrl* c : std::initializer_list<LLUICtrl*>{
            mModeCombo, mStyleCombo, mWidthSpin, mMaxGradeSpin, mSidewalksCheck, mLightsCheck, mTerraformCheck })
    {
        c->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSettingChanged(); });
    }

    LLRect area = mSummary->getRect();
    area.unionWith(mStatus->getRect());
    mProgress = WolfDigProgress::add(mContent, area);

    relayout();
    updateControls();
    return true;
}

void WolfFloaterRoads::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    if (!WolfGrid::isOnWolfTerritories())
    {
        setStatus("Road building tools are available on Wolf Territories regions only.", true);
        mPenWanted = false;
        updateControls();
        return;
    }

    LLEditMenuHandler::gEditMenuHandler = this;
    mPenWanted = true;
    mStartPending = true;

    for (const char* other : { "wolf_tunnels", "wolf_terraform", "wolf_track" })
    {
        if (LLFloaterReg::instanceVisible(other))
        {
            LLFloaterReg::hideInstance(other);
        }
    }

    LLViewerRegion* rgn = gAgent.getRegion();
    const LLUUID nowId = rgn ? rgn->getRegionID() : LLUUID::null;
    if (mRegionId != nowId)
    {
        mClicks.clear();
        mPlan = WolfRoadsMath::Plan();
        mRegionId = nowId;
    }
    scanExistingRoads(rgn);
    mPlanDirty = true;
    keepPen();
    updateControls();
}

void WolfFloaterRoads::onClose(bool app_quitting)
{
    mPenWanted = false;
    mStartPending = false;
    if (!app_quitting)
    {
        giveCameraBack();
    }
    if (WolfToolTunnel::instanceExists() && WolfToolTunnel::getInstance()->hostIs(this))
    {
        WolfToolTunnel::getInstance()->detach();
    }
    if (mSeeThroughActive)
    {
        if (!LLFloaterReg::instanceVisible("wolf_tunnels"))
        {
            WolfTunnels::setSeeThrough(0.f);
        }
        mSeeThroughActive = false;
    }
    if (LLEditMenuHandler::gEditMenuHandler == this)
    {
        LLEditMenuHandler::gEditMenuHandler = nullptr;
    }
    LLFloater::onClose(app_quitting);
}

void WolfFloaterRoads::onFocusReceived()
{
    LLEditMenuHandler::gEditMenuHandler = this;
    keepPen();
    LLFloater::onFocusReceived();
}

void WolfFloaterRoads::draw()
{
    relayout();
    if (mStartPending)
    {
        mStartPending = false;
        if (LLFloaterReg::instanceVisible("build"))
        {
            LLFloaterReg::hideInstance("build");
        }
        if (mClicks.empty())
        {
            lookDown();
        }
    }

    LLViewerRegion* rgn = gAgent.getRegion();
    const LLUUID nowId = rgn ? rgn->getRegionID() : LLUUID::null;
    if (nowId != mRegionId)
    {
        mClicks.clear();
        mPlan = WolfRoadsMath::Plan();
        mRegionId = nowId;
        mPlanDirty = true;
        updateSeeThrough();
        updateControls();
    }

    const F64 nowSec = LLFrameTimer::getTotalSeconds();
    if (rgn && (nowSec - mNextPropsPollAt) >= 1.5)
    {
        mNextPropsPollAt = nowSec;
        size_t pending = 0;
        const size_t known = requestCandidateRoadProps(rgn, &pending);
        if (known != mLastKnownRoadProps)
        {
            mLastKnownRoadProps = known;
            if (mClicks.size() >= 2) mPlanDirty = true;
        }
    }

    if (mPlanDirty && (nowSec - mPlanAt) >= REPLAN_S)
    {
        replan();
    }

    keepPen();
    LLFloater::draw();
}

WolfRoadsMath::Params WolfFloaterRoads::readParams() const
{
    WolfRoadsMath::Params p;
    p.mode            = static_cast<WolfRoadsMath::EMode>(llclamp(mModeCombo->getValue().asInteger(), 0, 3));
    p.style           = static_cast<WolfRoadsMath::EStyle>(llclamp(mStyleCombo->getValue().asInteger(), 0, 4));
    p.widthM          = llclamp(mWidthSpin->getValueF32(), 3.f, 16.f);
    p.maxGrade        = llclamp(mMaxGradeSpin->getValueF32() * 0.01f, 0.06f, 0.30f);
    p.sidewalks       = mSidewalksCheck->get();
    p.streetLights    = mLightsCheck->get();
    p.terraformGround = mTerraformCheck->get();
    if (LLViewerRegion* rgn = gAgent.getRegion())
    {
        p.regionSizeM = rgn->getWidth();
    }
    return p;
}

void WolfFloaterRoads::replan()
{
    mPlanDirty = false;
    mPlanAt = LLFrameTimer::getTotalSeconds();
    LLViewerRegion* rgn = gAgent.getRegion();
    const WolfRoadsMath::Params p = readParams();
    if (!rgn || mClicks.size() < 2)
    {
        mPlan = WolfRoadsMath::Plan();
        updateSeeThrough();
        updateControls();
        return;
    }

    std::vector<WolfRoadsMath::Vec2> wps;
    wps.reserve(mClicks.size());
    for (const LLVector2& c : mClicks)
    {
        wps.emplace_back(c.mV[0], c.mV[1]);
    }
    const auto existingRoads = scanExistingRoads(rgn);
    mPlan = WolfRoadsMath::buildPlan(wps, p, [rgn](float x, float y, float& gz, float& wz)
    {
        return landAtRegion(rgn, x, y, gz, wz);
    }, existingRoads);
    updateSeeThrough();
    updateControls();
}

void WolfFloaterRoads::updateSeeThrough()
{
    const bool want = getVisible() && !isMinimized() && mPlan.valid && mPlan.tunnelSpanCount > 0;
    if (want == mSeeThroughActive) return;
    if (want)
    {
        WolfTunnels::setSeeThrough(0.45f);
        mSeeThroughActive = true;
    }
    else
    {
        if (!LLFloaterReg::instanceVisible("wolf_tunnels"))
        {
            WolfTunnels::setSeeThrough(0.f);
        }
        mSeeThroughActive = false;
    }
}

void WolfFloaterRoads::relayout()
{
    if (!mScroll || !mContent) return;
    const bool inArea = gFloaterView && getParent() == gFloaterView;
    const S32 areaH = inArea ? gFloaterView->getSnapRect().getHeight() : S32_MAX;
    if (areaH == mAreaH) return;
    mAreaH = areaH;

    const S32 full = mContentH + mHeaderH;
    const S32 want = llmax(llmin(full, areaH), mHeaderH + 140);
    static LLUICachedControl<S32> scrollbarSize("UIScrollbarSize", 0);
    const S32 width = mContentW + (want < full ? (S32)scrollbarSize : 0);

    LLRect r = getRect();
    if (r.getHeight() != want || r.getWidth() != width)
    {
        r.mBottom = r.mTop - want;
        r.mRight = r.mLeft + width;
        setShape(r);
    }
    mScroll->reshape(mScroll->getRect().getWidth(), mScroll->getRect().getHeight());
}

void WolfFloaterRoads::updateControls()
{
    const bool wolf = WolfGrid::isOnWolfTerritories();
    const bool busy = mBuilding || mUndoing;

    mUndoPtBtn->setEnabled(wolf && !busy && !mClicks.empty());
    mClearBtn->setEnabled(wolf && !busy && !mClicks.empty());
    mTopViewBtn->setEnabled(wolf && !busy);
    mBuildBtn->setEnabled(wolf && !busy && mPlan.valid);
    mUndoBuildBtn->setEnabled(wolf && !busy && !mHistory.empty());

    for (LLUICtrl* c : std::initializer_list<LLUICtrl*>{
            mModeCombo, mStyleCombo, mWidthSpin, mMaxGradeSpin, mSidewalksCheck, mLightsCheck, mTerraformCheck })
    {
        c->setEnabled(wolf && !busy);
    }

    if (mClicks.empty())
    {
        mHint->setText(std::string("1. Click points on the ground to lay out your road across hills, rivers, or valleys."));
        mSummary->setColor(LLUIColorTable::instance().getColor("LabelTextColor"));
        mSummary->setText(std::string("No waypoints placed yet."));
        return;
    }
    if (mClicks.size() == 1)
    {
        mHint->setText(std::string("Click the next waypoint along your route (drag markers to fine-tune, Ctrl+click to insert or delete)."));
        mSummary->setColor(LLUIColorTable::instance().getColor("LabelTextColor"));
        mSummary->setText(std::string("1 waypoint placed — click at least one more point."));
        return;
    }

    mHint->setText(std::string("2. Keep clicking bends, drag markers to adjust, or click Build Road when the preview looks right."));
    if (!mPlan.valid)
    {
        mSummary->setColor(LLUIColorTable::instance().getColor("AlertCautionTextColor"));
        mSummary->setText(mPlan.error.empty() ? std::string("Cannot plan this route.") : mPlan.error);
        return;
    }

    std::string line = llformat("Total %.0f m — Ground %.0f m", mPlan.totalLengthM, mPlan.groundLengthM);
    if (mPlan.bridgeSpanCount > 0)
    {
        line += llformat(", %d Bridge%s (%.0f m)", mPlan.bridgeSpanCount, mPlan.bridgeSpanCount > 1 ? "s" : "", mPlan.bridgeLengthM);
    }
    if (mPlan.tunnelSpanCount > 0)
    {
        const bool hasCutoutCap = gAgent.getRegion() && !gAgent.getRegionCapability("WolfTunnels").empty();
        line += llformat(", %d Tunnel%s (%.0f m%s)",
                         mPlan.tunnelSpanCount,
                         mPlan.tunnelSpanCount > 1 ? "s" : "",
                         mPlan.tunnelLengthM,
                         hasCutoutCap ? "" : ", open-gorge vault");
    }
    if (mPlan.teeJunctionCount > 0)
    {
        line += llformat(", %d T-Junction%s", mPlan.teeJunctionCount, mPlan.teeJunctionCount > 1 ? "s" : "");
    }
    if (mPlan.crossJunctionCount > 0)
    {
        line += llformat(", %d Crossroad%s", mPlan.crossJunctionCount, mPlan.crossJunctionCount > 1 ? "s" : "");
    }
    line += llformat("\nSteepest grade %.0f%% • ~%d parts", mPlan.maxObservedGrade * 100.f, mPlan.estimatedPrims);
    if (mPlan.steepCount > 0)
    {
        line += llformat(" • Caution: %d steep stretch%s (shown in red)", mPlan.steepCount, mPlan.steepCount > 1 ? "es" : "");
        mSummary->setColor(LLUIColorTable::instance().getColor("AlertCautionTextColor"));
    }
    else
    {
        mSummary->setColor(LLUIColorTable::instance().getColor("LabelTextColor"));
    }
    mSummary->setText(line);
}

bool WolfFloaterRoads::penAllowed() const
{
    return mPenWanted && !mBuilding && !mUndoing && getVisible() && !isMinimized() && WolfGrid::isOnWolfTerritories();
}

void WolfFloaterRoads::keepPen()
{
    if (!penAllowed())
    {
        if (WolfToolTunnel::instanceExists() && WolfToolTunnel::getInstance()->hostIs(this) && WolfToolTunnel::getInstance()->current())
        {
            WolfToolTunnel::getInstance()->cancel();
        }
        return;
    }
    WolfToolTunnel* tool = WolfToolTunnel::getInstance();
    if (!tool->hostIs(this) || !tool->current())
    {
        tool->begin(getHandle(), WolfToolTunnel::PEN_ROUTE);
    }
}

void WolfFloaterRoads::lookDown()
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || LLApp::isExiting()) return;
    if (!mCamSaved)
    {
        mCamSaved = true;
        mCamWasOnAvatar = gAgentCamera.getFocusOnAvatar();
        mCamPos = gAgentCamera.getCameraPositionGlobal();
        mCamFocus = gAgentCamera.getFocusTargetGlobal();
    }
    LLVector2 c;
    if (!mClicks.empty())
    {
        for (const LLVector2& p : mClicks) c += p;
        c *= (1.f / (F32)mClicks.size());
    }
    else
    {
        const LLVector3 me = rgn->getPosRegionFromAgent(gAgent.getPositionAgent());
        c.set(me.mV[VX], me.mV[VY]);
    }
    const F32 g = rgn->getLand().resolveHeightRegion(c.mV[0], c.mV[1]);
    const F32 h = TOP_VIEW_M;
    const LLVector3d focus = rgn->getPosGlobalFromRegion(LLVector3(c.mV[0], c.mV[1], g));
    const LLVector3d cam = focus + LLVector3d(0.0, -(F64)(h * TOP_VIEW_TILT), (F64)h);
    gAgentCamera.setFocusOnAvatar(false, false);
    gAgentCamera.setCameraPosAndFocusGlobal(cam, focus, LLUUID::null);
    mCamFocusSet = focus;
}

void WolfFloaterRoads::giveCameraBack()
{
    if (!mCamSaved) return;
    mCamSaved = false;
    const bool stillOurs = !gAgentCamera.getFocusOnAvatar()
                           && (gAgentCamera.getFocusTargetGlobal() - mCamFocusSet).magVecSquared() < 0.01;
    if (!stillOurs) return;
    if (mCamWasOnAvatar) gAgentCamera.setFocusOnAvatar(true, true, false);
    else gAgentCamera.setCameraPosAndFocusGlobal(mCamPos, mCamFocus, LLUUID::null);
}

void WolfFloaterRoads::clickAt(F32 x, F32 y)
{
    if (mBuilding || mUndoing) return;
    clearQuestion();
    LLViewerRegion* rgn = gAgent.getRegion();
    const F32 w = rgn ? rgn->getWidth() : 256.f;
    const LLVector2 pt(llclamp(x, 1.f, w - 1.f), llclamp(y, 1.f, w - 1.f));
    if (!mClicks.empty() && dist_vec(mClicks.back(), pt) < 0.6f)
    {
        setStatus("Click slightly farther along for the next waypoint.", false);
        return;
    }
    mClicks.push_back(pt);
    mPlanDirty = true;
    setStatus(std::string(), false);
    updateControls();
}

void WolfFloaterRoads::moveClick(S32 k, F32 x, F32 y, bool done)
{
    if (mBuilding || mUndoing || k < 0 || (size_t)k >= mClicks.size()) return;
    LLViewerRegion* rgn = gAgent.getRegion();
    const F32 w = rgn ? rgn->getWidth() : 256.f;
    mClicks[(size_t)k].set(llclamp(x, 1.f, w - 1.f), llclamp(y, 1.f, w - 1.f));
    mPlanDirty = true;
    if (done) replan();
}

void WolfFloaterRoads::undoPoint()
{
    onUndoPoint();
}

void WolfFloaterRoads::removeClick(S32 k)
{
    if (mBuilding || mUndoing || k < 0 || (size_t)k >= mClicks.size()) return;
    mClicks.erase(mClicks.begin() + k);
    mPlanDirty = true;
    updateControls();
}

void WolfFloaterRoads::insertClickNear(F32 x, F32 y)
{
    if (mBuilding || mUndoing || mClicks.size() < 2) return;
    const LLVector2 p(x, y);
    size_t bestIdx = 1;
    F32 bestD = 1e30f;
    for (size_t i = 0; i + 1 < mClicks.size(); ++i)
    {
        const LLVector2 ab = mClicks[i + 1] - mClicks[i];
        const F32 l2 = ab.lengthSquared();
        const F32 u = l2 > 1e-6f ? llclamp(((p.mV[0] - mClicks[i].mV[0]) * ab.mV[0] + (p.mV[1] - mClicks[i].mV[1]) * ab.mV[1]) / l2, 0.f, 1.f) : 0.f;
        const F32 d = dist_vec(p, mClicks[i] + ab * u);
        if (d < bestD)
        {
            bestD = d;
            bestIdx = i + 1;
        }
    }
    if (bestD <= 14.f)
    {
        mClicks.insert(mClicks.begin() + (ptrdiff_t)bestIdx, p);
        mPlanDirty = true;
        replan();
    }
}

void WolfFloaterRoads::setStatus(const std::string& text, bool error)
{
    mStatus->setColor(LLUIColorTable::instance().getColor(error ? "AlertCautionTextColor" : "LabelTextColor"));
    mStatus->setText(text);
}

void WolfFloaterRoads::penStopped()
{
    updateControls();
}

F32 WolfFloaterRoads::planeHeight() const
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return 22.f;
    if (!mClicks.empty())
    {
        return rgn->getLand().resolveHeightRegion(mClicks.back().mV[0], mClicks.back().mV[1]);
    }
    return rgn->getPosRegionFromAgent(gAgent.getPositionAgent()).mV[VZ];
}

bool WolfFloaterRoads::routeEditing() const
{
    return getVisible() && !isMinimized() && WolfGrid::isOnWolfTerritories();
}

std::string WolfFloaterRoads::noGroundText(bool underground) const
{
    return underground ? "Click the grid to place a road waypoint." : "Click on the terrain inside your region.";
}

std::string WolfFloaterRoads::escapeText() const
{
    return "Released waypoint drag.";
}

F32 WolfFloaterRoads::cursorRadius() const
{
    return llmax(1.5f, readParams().widthM * 0.5f);
}

std::string WolfFloaterRoads::markerLabel(size_t k) const
{
    if (k == 0) return "Start";
    if (mClicks.size() >= 2 && k + 1 == mClicks.size()) return "End";
    return llformat("%d", (S32)k + 1);
}

std::string WolfFloaterRoads::routeHint() const
{
    if (mClicks.empty()) return "Click anywhere on the land to start the road (Ctrl+click a segment to insert a bend).";
    if (mClicks.size() == 1) return "Click where the road goes next.";
    return "Click to extend road • Drag a marker to adjust • Ctrl+click to remove or insert.";
}

void WolfFloaterRoads::renderRouteExtras(LLViewerRegion* rgn)
{
    if (!rgn || !mPlan.valid || mPlan.segments.empty()) return;
    const F32 halfW = readParams().widthM * 0.5f;
    auto A = [rgn](const LLVector3& p) { return rgn->getPosAgentFromRegion(p); };

    LLGLEnable blend(GL_BLEND);
    gGL.setSceneBlendType(LLRender::BT_ALPHA);
    LLGLDisable cull(GL_CULL_FACE);

    // Translucent ribbon deck fill
    gGL.begin(LLRender::TRIANGLES);
    for (const WolfRoadsMath::Segment& s : mPlan.segments)
    {
        if (s.steep)                   gGL.color4f(0.95f, 0.22f, 0.18f, 0.48f);
        else if (s.kind == WolfRoadsMath::SPAN_BRIDGE) gGL.color4f(0.95f, 0.68f, 0.20f, 0.45f);
        else if (s.kind == WolfRoadsMath::SPAN_TUNNEL) gGL.color4f(0.32f, 0.80f, 0.96f, 0.45f);
        else                           gGL.color4f(0.38f, 0.90f, 0.50f, 0.36f);

        const LLVector3 right(sinf(s.yawRad), -cosf(s.yawRad), 0.f);
        const LLVector3 lift(0.f, 0.f, 0.14f);
        const LLVector3 a0 = A(LLVector3(s.a.x, s.a.y, s.a.z) - right * halfW + lift);
        const LLVector3 a1 = A(LLVector3(s.a.x, s.a.y, s.a.z) + right * halfW + lift);
        const LLVector3 b0 = A(LLVector3(s.b.x, s.b.y, s.b.z) - right * halfW + lift);
        const LLVector3 b1 = A(LLVector3(s.b.x, s.b.y, s.b.z) + right * halfW + lift);
        gGL.vertex3fv(a0.mV); gGL.vertex3fv(a1.mV); gGL.vertex3fv(b1.mV);
        gGL.vertex3fv(a0.mV); gGL.vertex3fv(b1.mV); gGL.vertex3fv(b0.mV);
    }
    gGL.end();

    // Crisp shoulder rails, bridge piers, and tunnel arch hoops
    gGL.setLineWidth(2.5f);
    gGL.begin(LLRender::LINES);
    for (const WolfRoadsMath::Segment& s : mPlan.segments)
    {
        if (s.steep)                   gGL.color4f(1.0f, 0.28f, 0.22f, 0.95f);
        else if (s.kind == WolfRoadsMath::SPAN_BRIDGE) gGL.color4f(1.0f, 0.78f, 0.26f, 0.95f);
        else if (s.kind == WolfRoadsMath::SPAN_TUNNEL) gGL.color4f(0.45f, 0.90f, 1.0f, 0.95f);
        else                           gGL.color4f(0.65f, 1.0f, 0.72f, 0.88f);

        const LLVector3 right(sinf(s.yawRad), -cosf(s.yawRad), 0.f);
        const LLVector3 lift(0.f, 0.f, 0.18f);
        const LLVector3 aL = A(LLVector3(s.a.x, s.a.y, s.a.z) - right * halfW + lift);
        const LLVector3 aR = A(LLVector3(s.a.x, s.a.y, s.a.z) + right * halfW + lift);
        const LLVector3 bL = A(LLVector3(s.b.x, s.b.y, s.b.z) - right * halfW + lift);
        const LLVector3 bR = A(LLVector3(s.b.x, s.b.y, s.b.z) + right * halfW + lift);
        gGL.vertex3fv(aL.mV); gGL.vertex3fv(bL.mV);
        gGL.vertex3fv(aR.mV); gGL.vertex3fv(bR.mV);

        if (s.kind == WolfRoadsMath::SPAN_BRIDGE && s.needsPierEnd)
        {
            gGL.color4f(0.95f, 0.72f, 0.24f, 0.9f);
            const LLVector3 pTop = A(LLVector3(s.b.x, s.b.y, s.b.z));
            const LLVector3 pBot = A(LLVector3(s.b.x, s.b.y, s.pierBottomZ));
            gGL.vertex3fv(pTop.mV); gGL.vertex3fv(pBot.mV);
        }

        if (s.kind == WolfRoadsMath::SPAN_TUNNEL)
        {
            gGL.color4f(0.45f, 0.92f, 1.0f, 0.9f);
            const LLVector3 topA = A(LLVector3(s.a.x, s.a.y, s.a.z + 4.0f));
            const LLVector3 topB = A(LLVector3(s.b.x, s.b.y, s.b.z + 4.0f));
            gGL.vertex3fv(aL.mV); gGL.vertex3fv(topA.mV);
            gGL.vertex3fv(aR.mV); gGL.vertex3fv(topA.mV);
            gGL.vertex3fv(topA.mV); gGL.vertex3fv(topB.mV);
        }
    }

    // Junction snap & crossroad rings
    for (const WolfRoadsMath::Junction& j : mPlan.junctions)
    {
        const bool isCross = (j.kind == WolfRoadsMath::JUNCTION_CROSS);
        gGL.color4f(isCross ? 1.0f : 0.35f, isCross ? 0.88f : 0.95f, isCross ? 0.25f : 1.0f, 0.98f);
        const LLVector3 ctr(j.edgePos.x, j.edgePos.y, j.edgePos.z + 0.26f);
        const F32 r = llmax(j.newWidthM, j.crossWidthM) * 0.52f;
        const LLVector3 dN(j.newDir.x * r, j.newDir.y * r, 0.f);
        const LLVector3 dC(j.crossDir.x * r, j.crossDir.y * r, 0.f);
        const LLVector3 p0 = A(ctr + dN), p1 = A(ctr + dC), p2 = A(ctr - dN), p3 = A(ctr - dC);
        gGL.vertex3fv(p0.mV); gGL.vertex3fv(p1.mV);
        gGL.vertex3fv(p1.mV); gGL.vertex3fv(p2.mV);
        gGL.vertex3fv(p2.mV); gGL.vertex3fv(p3.mV);
        gGL.vertex3fv(p3.mV); gGL.vertex3fv(p0.mV);
    }
    gGL.end();
    gGL.setLineWidth(1.f);
}

void WolfFloaterRoads::drawRouteExtras(LLViewerRegion* rgn)
{
    if (!rgn || !mPlan.valid || mPlan.segments.empty()) return;
    LLViewerCamera* cam = LLViewerCamera::getInstance();
    const LLFontGL* font = LLFontGL::getFontSansSerifSmall();
    for (const WolfRoadsMath::Segment& s : mPlan.segments)
    {
        if (!s.steep && !s.tunnelStartPortal && !(s.kind == WolfRoadsMath::SPAN_BRIDGE && s.needsPierEnd)) continue;
        LLCoordGL sp;
        const LLVector3 mid(0.5f * (s.a.x + s.b.x), 0.5f * (s.a.y + s.b.y), 0.5f * (s.a.z + s.b.z) + 1.2f);
        if (!cam->projectPosAgentToScreen(rgn->getPosAgentFromRegion(mid), sp, false)) continue;
        std::string tag;
        LLColor4 col(1.f, 1.f, 1.f, 0.95f);
        if (s.steep)
        {
            tag = llformat("Steep %.0f%%", s.grade * 100.f);
            col = LLColor4(1.0f, 0.42f, 0.36f, 1.f);
        }
        else if (s.tunnelStartPortal)
        {
            tag = "Tunnel Portal";
            col = LLColor4(0.55f, 0.92f, 1.0f, 1.f);
        }
        else
        {
            tag = "Bridge Pier";
            col = LLColor4(1.0f, 0.82f, 0.36f, 1.f);
        }
        font->renderUTF8(tag, 0, (F32)sp.mX, (F32)sp.mY, col, LLFontGL::HCENTER, LLFontGL::BOTTOM, LLFontGL::BOLD, LLFontGL::DROP_SHADOW);
    }
    for (const WolfRoadsMath::Junction& j : mPlan.junctions)
    {
        LLCoordGL sp;
        const LLVector3 pt(j.edgePos.x, j.edgePos.y, j.edgePos.z + 1.6f);
        if (!cam->projectPosAgentToScreen(rgn->getPosAgentFromRegion(pt), sp, false)) continue;
        const bool isCross = (j.kind == WolfRoadsMath::JUNCTION_CROSS);
        const std::string tag = isCross ? "4-Way Crossroad" : "T-Junction";
        const LLColor4 col = isCross ? LLColor4(1.0f, 0.90f, 0.32f, 1.f) : LLColor4(0.45f, 0.96f, 1.0f, 1.f);
        font->renderUTF8(tag, 0, (F32)sp.mX, (F32)sp.mY, col, LLFontGL::HCENTER, LLFontGL::BOTTOM, LLFontGL::BOLD, LLFontGL::DROP_SHADOW);
    }
}

void WolfFloaterRoads::undo()
{
    onUndoPoint();
}

bool WolfFloaterRoads::canUndo() const
{
    return !mBuilding && !mUndoing && !mClicks.empty();
}

void WolfFloaterRoads::askQuestion(const std::string& prompt)
{
    mConfirmClear = true;
    mAskText->setText(prompt);
    mAskText->setVisible(true);
    mAskYesBtn->setVisible(true);
    mAskNoBtn->setVisible(true);
}

void WolfFloaterRoads::clearQuestion()
{
    mConfirmClear = false;
    mAskText->setVisible(false);
    mAskYesBtn->setVisible(false);
    mAskNoBtn->setVisible(false);
}

void WolfFloaterRoads::onUndoPoint()
{
    if (mBuilding || mUndoing || mClicks.empty()) return;
    clearQuestion();
    mClicks.pop_back();
    mPlanDirty = true;
    replan();
}

void WolfFloaterRoads::onStartOver()
{
    if (mBuilding || mUndoing || mClicks.empty()) return;
    if (mClicks.size() <= 1)
    {
        mClicks.clear();
        mPlanDirty = true;
        replan();
        return;
    }
    askQuestion(llformat("Clear all %d waypoints?", (S32)mClicks.size()));
}

void WolfFloaterRoads::onConfirmYes()
{
    const bool doClear = mConfirmClear;
    clearQuestion();
    if (doClear && !mBuilding && !mUndoing)
    {
        mClicks.clear();
        mPlanDirty = true;
        replan();
        setStatus("Waypoints cleared — click on the ground to start a new road.", false);
    }
}

void WolfFloaterRoads::onConfirmNo()
{
    clearQuestion();
}

void WolfFloaterRoads::onSettingChanged()
{
    const S32 newStyle = llclamp(mStyleCombo->getValue().asInteger(), 0, 4);
    if (newStyle == (S32)WolfRoadsMath::STYLE_FARM_TRACK && mLastStyle != newStyle)
    {
        mSidewalksCheck->set(false);
        mLightsCheck->set(false);
        if (fabsf(mWidthSpin->getValueF32() - 6.5f) < 0.15f)
        {
            mWidthSpin->set(3.5f);
        }
    }
    else if (mLastStyle == (S32)WolfRoadsMath::STYLE_FARM_TRACK && newStyle != mLastStyle)
    {
        if (mWidthSpin->getValueF32() <= 3.8f)
        {
            mWidthSpin->set(6.5f);
        }
        if ((newStyle == (S32)WolfRoadsMath::STYLE_ASPHALT || newStyle == (S32)WolfRoadsMath::STYLE_COBBLE)
            && !mSidewalksCheck->get() && !mLightsCheck->get())
        {
            mSidewalksCheck->set(true);
            mLightsCheck->set(true);
        }
    }
    mLastStyle = newStyle;
    mPlanDirty = true;
    replan();
}

void WolfFloaterRoads::replaceHistoryRoot(const LLUUID& oldRoot, const std::vector<LLUUID>& newRoots)
{
    for (BuiltRoadRecord& rec : mHistory)
    {
        for (size_t i = 0; i < rec.mRootIds.size(); ++i)
        {
            if (rec.mRootIds[i] == oldRoot)
            {
                rec.mRootIds.erase(rec.mRootIds.begin() + (ptrdiff_t)i);
                rec.mRootIds.insert(rec.mRootIds.begin() + (ptrdiff_t)i, newRoots.begin(), newRoots.end());
                return;
            }
        }
    }
}

void WolfFloaterRoads::onBuild()
{
    if (mBuilding || mUndoing) return;
    clearQuestion();
    replan();
    if (!mPlan.valid)
    {
        updateControls();
        return;
    }
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || !WolfGrid::isOnWolfTerritories())
    {
        setStatus("Stand inside a Wolf Territories region to build a road.", true);
        return;
    }

    mBuilding = true;
    mPenWanted = false;
    keepPen();
    updateControls();
    mProgress->showWork("Preparing road plan...", 0.05f);

    const WolfRoadsMath::Params params = readParams();
    LLHandle<LLFloater> handle = getHandle();
    const LLUUID regionId = rgn->getRegionID();
    std::vector<LLVector2> wps = mClicks;
    WolfRoadsMath::Plan plan = mPlan;

    LLCoros::instance().launch("WolfBuildRoad", [handle, regionId, wps, params, plan]() mutable
    {
        buildCoro(handle, regionId, std::move(wps), params, std::move(plan));
    });
}

void WolfFloaterRoads::onUndoLastRoad()
{
    if (mBuilding || mUndoing || mHistory.empty()) return;
    clearQuestion();
    BuiltRoadRecord rec = std::move(mHistory.back());
    mHistory.pop_back();
    mUndoing = true;
    updateControls();
    mProgress->showWork("Removing last built road...", 0.1f);

    LLHandle<LLFloater> handle = getHandle();
    LLCoros::instance().launch("WolfUndoRoad", [handle, rec]() mutable
    {
        undoCoro(handle, std::move(rec));
    });
}

// static
void WolfFloaterRoads::buildCoro(LLHandle<LLFloater> handle,
                                 LLUUID regionId,
                                 std::vector<LLVector2> waypoints,
                                 WolfRoadsMath::Params params,
                                 WolfRoadsMath::Plan plan)
{
    auto showWork = [handle](const std::string& line, F32 frac)
    {
        if (WolfFloaterRoads* f = dynamic_cast<WolfFloaterRoads*>(handle.get()))
        {
            if (f->mProgress) f->mProgress->showWork(line, frac);
        }
    };
    auto finishOk = [handle](BuiltRoadRecord&& rec, const std::string& msg)
    {
        if (WolfFloaterRoads* f = dynamic_cast<WolfFloaterRoads*>(handle.get()))
        {
            f->mBuilding = false;
            f->mClicks.clear();
            f->mPlan = WolfRoadsMath::Plan();
            f->mHistory.push_back(std::move(rec));
            f->mPenWanted = true;
            f->updateSeeThrough();
            if (f->mProgress) f->mProgress->showDone(msg);
            f->setStatus(msg, false);
            f->updateControls();
        }
    };
    auto finishFail = [handle](const std::string& msg)
    {
        if (WolfFloaterRoads* f = dynamic_cast<WolfFloaterRoads*>(handle.get()))
        {
            f->mBuilding = false;
            f->mPenWanted = true;
            if (f->mProgress) f->mProgress->showFailed(msg);
            f->setStatus(msg, true);
            f->updateControls();
        }
    };

    BuiltRoadRecord rec;
    rec.mRegionId = regionId;
    rec.mLabel = llformat("Road %.0f m", plan.totalLengthM);

    // Ensure names/properties for nearby existing road/kerb prims have arrived before planning or cutting
    std::vector<WolfRoadsMath::ExistingRoadSeg> existingRoadsSnapshot;
    {
        std::vector<WolfRoadsMath::Vec2> wps;
        wps.reserve(waypoints.size());
        for (const LLVector2& wp : waypoints) wps.emplace_back(wp.mV[0], wp.mV[1]);
        awaitNearbyRoadProps(regionId, wps, 36.f);
        if (!sameRegion(regionId))
        {
            finishFail("You left the region before building started.");
            return;
        }
        LLViewerRegion* rgnNow = gAgent.getRegion();
        existingRoadsSnapshot = scanExistingRoads(rgnNow);
        WolfRoadsMath::Plan freshPlan = WolfRoadsMath::buildPlan(wps, params, [rgnNow](float x, float y, float& gz, float& wz)
        {
            return landAtRegion(rgnNow, x, y, gz, wz);
        }, existingRoadsSnapshot);
        if (freshPlan.valid)
        {
            plan = std::move(freshPlan);
            rec.mLabel = llformat("Road %.0f m", plan.totalLengthM);
        }
    }

    const bool hasTunnelCap = gAgent.getRegion() && !gAgent.getRegionCapability("WolfTunnels").empty();
    const bool hasTunnelSegments = (plan.tunnelSpanCount > 0);
    const bool needOpenGorgeCut = hasTunnelSegments && !hasTunnelCap;

    // 1. Optional terrain grading (and open-gorge fallback for simulators without WolfTunnels cutout capability)
    if (params.terraformGround || needOpenGorgeCut)
    {
        const auto runs = collectGroundRuns(plan, needOpenGorgeCut);
        if (!runs.empty())
        {
            for (size_t r = 0; r < runs.size(); ++r)
            {
                if (!sameRegion(regionId))
                {
                    finishFail("You left the region while grading the roadbed.");
                    return;
                }
                while (WolfTerraform::Jobs::instance().busy())
                {
                    llcoro::suspendUntilTimeout(0.12f);
                }

                const bool isFarm = (params.style == WolfRoadsMath::STYLE_FARM_TRACK);
                WolfTerraform::Params tp;
                tp.roadWidth    = params.widthM + (params.sidewalks ? 2.6f : (isFarm ? 0.3f : 0.6f));
                tp.roadShoulder = isFarm ? 2.2f : 3.2f;
                tp.roadMaxGrade = params.maxGrade;
                tp.roadFollow   = !needOpenGorgeCut;
                tp.roadSmooth   = true;

                WolfTerraform::Plan tplan = WolfTerraform::makePlan(WolfTerraform::TOOL_ROAD, runs[r], tp);
                if (!tplan.mError.empty() || tplan.mRuns.empty()) continue;

                showWork(llformat("Step 1 of 3: grading roadbed (%d of %d)...", (S32)r + 1, (S32)runs.size()),
                         0.08f + 0.14f * (F32)r / (F32)llmax((size_t)1, runs.size()));
                std::string why;
                if (!WolfTerraform::Jobs::instance().apply(tplan, why))
                {
                    finishFail("Terrain grading stopped: " + why);
                    return;
                }
                while (WolfTerraform::Jobs::instance().busy())
                {
                    llcoro::suspendUntilTimeout(0.15f);
                }
                if (WolfTerraform::Jobs::instance().lastOk())
                {
                    ++rec.mTerraformSteps;
                }
            }
        }

        // Level terrain slightly below flattened ground junctions so terrain humps never poke through crossroads
        if (params.terraformGround && !plan.junctions.empty())
        {
            for (const WolfRoadsMath::Junction& j : plan.junctions)
            {
                if (j.hasBridge) continue;
                if (!sameRegion(regionId))
                {
                    finishFail("You left the region while levelling a crossroad.");
                    return;
                }
                LLViewerRegion* rgnNow = gAgent.getRegion();
                const F32 rPad = llclamp(j.plateauHalfM + 1.5f, 4.0f, 24.0f);
                bool needPad = false;
                if (rgnNow)
                {
                    const S32 x0 = llmax(0, (S32)floorf(j.pos.x - rPad));
                    const S32 x1 = llmin((S32)rgnNow->getWidth() - 1, (S32)ceilf(j.pos.x + rPad));
                    const S32 y0 = llmax(0, (S32)floorf(j.pos.y - rPad));
                    const S32 y1 = llmin((S32)rgnNow->getWidth() - 1, (S32)ceilf(j.pos.y + rPad));
                    for (S32 y = y0; y <= y1 && !needPad; ++y)
                    {
                        for (S32 x = x0; x <= x1; ++x)
                        {
                            const F32 dx = (F32)x - j.pos.x;
                            const F32 dy = (F32)y - j.pos.y;
                            if (dx * dx + dy * dy > rPad * rPad) continue;
                            F32 gz = 0.f, wz = 0.f;
                            if (landAtRegion(rgnNow, (F32)x, (F32)y, gz, wz) && gz > j.pos.z - 0.05f)
                            {
                                needPad = true;
                                break;
                            }
                        }
                    }
                }
                if (!needPad) continue;

                while (WolfTerraform::Jobs::instance().busy())
                {
                    llcoro::suspendUntilTimeout(0.12f);
                }
                WolfTerraform::Params tpLvl;
                tpLvl.levelHeight = j.pos.z - 0.09f;
                tpLvl.levelEdge = 4.0f;
                tpLvl.round = true;
                tpLvl.roundSoft = 0.0f;

                std::vector<LLVector2> boxPts = {
                    LLVector2(j.pos.x - rPad, j.pos.y - rPad),
                    LLVector2(j.pos.x + rPad, j.pos.y + rPad)
                };
                WolfTerraform::Plan lvlPlan = WolfTerraform::makePlan(WolfTerraform::TOOL_LEVEL, boxPts, tpLvl);
                if (!lvlPlan.mError.empty() || lvlPlan.mRuns.empty()) continue;

                showWork("Flattening ground under crossroad...", 0.24f);
                std::string why;
                if (WolfTerraform::Jobs::instance().apply(lvlPlan, why))
                {
                    while (WolfTerraform::Jobs::instance().busy())
                    {
                        llcoro::suspendUntilTimeout(0.15f);
                    }
                    if (WolfTerraform::Jobs::instance().lastOk())
                    {
                        ++rec.mTerraformSteps;
                    }
                }
            }
        }
    }

    // Re-verify ground clearance on shared vertices outside junctions without introducing segment steps
    if (LLViewerRegion* rgnNow = gAgent.getRegion(); rgnNow && !plan.segments.empty())
    {
        const size_t segCount = plan.segments.size();
        for (size_t v = 0; v <= segCount; ++v)
        {
            const bool hasPrev = (v > 0 && plan.segments[v - 1].kind == WolfRoadsMath::SPAN_GROUND);
            const bool hasNext = (v < segCount && plan.segments[v].kind == WolfRoadsMath::SPAN_GROUND);
            if (!hasPrev && !hasNext) continue;

            const WolfRoadsMath::Vec3& pt = hasNext ? plan.segments[v].a : plan.segments[v - 1].b;
            if (WolfRoadsMath::isPointInJunctionCorridor({ pt.x, pt.y }, plan.junctions, 2.0f)) continue;

            F32 gz = pt.z - 0.08f, wz = 20.f;
            if (!landAtRegion(rgnNow, pt.x, pt.y, gz, wz)) continue;
            const F32 clampedZ = llmax(pt.z, gz + (params.style == WolfRoadsMath::STYLE_FARM_TRACK ? 0.036f : 0.05f));
            if (hasPrev) plan.segments[v - 1].b.z = clampedZ;
            if (hasNext) plan.segments[v].a.z = clampedZ;
        }
        for (WolfRoadsMath::Segment& s : plan.segments)
        {
            if (s.kind != WolfRoadsMath::SPAN_GROUND) continue;
            const WolfRoadsMath::Vec2 dv{ s.b.x - s.a.x, s.b.y - s.a.y };
            const float horiz = llmax(0.05f, dv.len());
            const float dz = s.b.z - s.a.z;
            s.lengthM = std::sqrt(horiz * horiz + dz * dz);
            s.pitchRad = std::atan2(dz, horiz);
        }
    }

    // 2. Mountain tunnel cutout volumes through WolfTunnels capability (when supported)
    if (hasTunnelSegments && hasTunnelCap)
    {
        const auto boxes = collectTunnelCutouts(plan, params.widthM, params.tunnelHeightM);
        std::set<S32> knownIds;
        for (const WolfTunnels::Box& b : WolfTunnels::boxes()) knownIds.insert(b.mId);

        for (size_t k = 0; k < boxes.size(); ++k)
        {
            if (!sameRegion(regionId))
            {
                finishFail("You left the region while opening tunnels.");
                return;
            }
            showWork(llformat("Step 2 of 3: opening tunnel (%d of %d)...", (S32)k + 1, (S32)boxes.size()),
                     0.26f + 0.18f * (F32)k / (F32)llmax((size_t)1, boxes.size()));

            LLSD tunnel;
            tunnel["c"] = LLSD::emptyArray();
            tunnel["c"].append(boxes[k].mCentre.mV[VX]);
            tunnel["c"].append(boxes[k].mCentre.mV[VY]);
            tunnel["c"].append(boxes[k].mCentre.mV[VZ]);
            tunnel["s"] = LLSD::emptyArray();
            tunnel["s"].append(boxes[k].mSize.mV[VX]);
            tunnel["s"].append(boxes[k].mSize.mV[VY]);
            tunnel["s"].append(boxes[k].mSize.mV[VZ]);
            tunnel["yaw"] = boxes[k].mYawDeg;

            LLSD answer;
            std::string err;
            if (!WolfTunnels::capChange(LLSD().with("op", "add").with("tunnel", tunnel), answer, err))
            {
                for (S32 id : rec.mTunnelBoxIds)
                {
                    LLSD a2;
                    std::string e2;
                    WolfTunnels::capChange(LLSD().with("op", "remove").with("id", id), a2, e2);
                }
                finishFail("Tunnel cutout failed: " + err);
                return;
            }

            S32 newId = -1;
            for (const LLSD& b : llsd::inArray(answer["tunnels"]))
            {
                const S32 id = b["id"].asInteger();
                if (!knownIds.count(id))
                {
                    newId = llmax(newId, id);
                    knownIds.insert(id);
                }
            }
            if (newId >= 0) rec.mTunnelBoxIds.push_back(newId);
        }
    }

    const std::string desc = llformat("wolf_road:%.0fm", plan.totalLengthM);

    // 3. Open existing Wolf Road sidewalks/parapets/markings/ruts & level existing sloped decks at new junctions, then generate prims
    if (!plan.junctions.empty())
    {
        showWork("Preparing existing road junctions cleanly...", 0.43f);
        prepareExistingRoadJunctions(handle, plan, params, existingRoadsSnapshot, regionId, desc);
        if (!sameRegion(regionId))
        {
            finishFail("You left the region while preparing road junctions.");
            return;
        }
    }
    std::vector<PrimSpec> specs = generatePrims(plan, params, existingRoadsSnapshot);
    std::vector<LLUUID> allCreated;
    allCreated.reserve(specs.size());

    {
        std::string err;
        const bool ok = spawnAllGreedy(specs, regionId, desc, allCreated, err,
                                       [&showWork](size_t done, size_t total)
                                       {
                                           showWork(llformat("Step 3 of 3: laying road, bridges & tunnels (%d of %d parts)...",
                                                             (S32)done, (S32)total),
                                                    0.45f + 0.45f * (F32)done / (F32)llmax((size_t)1, total));
                                       });
        if (!ok)
        {
            if (!allCreated.empty()) deRezObjects(allCreated);
            for (S32 id : rec.mTunnelBoxIds)
            {
                LLSD a2;
                std::string e2;
                WolfTunnels::capChange(LLSD().with("op", "remove").with("id", id), a2, e2);
            }
            finishFail(err);
            return;
        }
    }

    showWork("Linking road segments cleanly...", 0.94f);
    // Group prims into spatial linksets <= 64 prims and <= 40 m span, preferring a deck prim as chunk root
    // so kerbs remain child prims that future road junctions can cleanly trim.
    std::vector<LLUUID> chunk;
    LLVector3 chunkMin, chunkMax;
    auto flushChunk = [&]()
    {
        if (!chunk.empty())
        {
            size_t deckIdx = chunk.size();
            for (size_t i = 0; i < chunk.size(); ++i)
            {
                const WolfObjectProps::Props* props = WolfObjectProps::instance().get(chunk[i]);
                if (props && isDeckName(props->mName))
                {
                    deckIdx = i;
                    break;
                }
            }
            if (deckIdx < chunk.size())
            {
                if (deckIdx > 0) std::swap(chunk[0], chunk[deckIdx]);
                linkChunk(chunk, regionId, rec.mRootIds);
            }
            else
            {
                // Never make a kerb/parapet/detail prim into a multi-prim linkset root
                for (const LLUUID& id : chunk) rec.mRootIds.push_back(id);
            }
            chunk.clear();
        }
    };
    for (const LLUUID& id : allCreated)
    {
        LLViewerObject* o = liveObj(id);
        if (!o) continue;
        const LLVector3 p = o->getPositionRegion();
        if (chunk.empty())
        {
            chunkMin = chunkMax = p;
            chunk.push_back(id);
            continue;
        }
        LLVector3 nextMin(llmin(chunkMin.mV[VX], p.mV[VX]), llmin(chunkMin.mV[VY], p.mV[VY]), llmin(chunkMin.mV[VZ], p.mV[VZ]));
        LLVector3 nextMax(llmax(chunkMax.mV[VX], p.mV[VX]), llmax(chunkMax.mV[VY], p.mV[VY]), llmax(chunkMax.mV[VZ], p.mV[VZ]));
        if (chunk.size() >= 64 || (nextMax - nextMin).magVec() > 40.f)
        {
            flushChunk();
            chunkMin = chunkMax = p;
        }
        else
        {
            chunkMin = nextMin;
            chunkMax = nextMax;
        }
        chunk.push_back(id);
    }
    flushChunk();

    std::string summary = llformat("Built %.0f m road (%d parts", plan.totalLengthM, (S32)allCreated.size());
    if (plan.bridgeSpanCount > 0) summary += llformat(", %d bridge%s", plan.bridgeSpanCount, plan.bridgeSpanCount > 1 ? "s" : "");
    if (plan.tunnelSpanCount > 0) summary += llformat(", %d tunnel%s", plan.tunnelSpanCount, plan.tunnelSpanCount > 1 ? "s" : "");
    if (plan.teeJunctionCount > 0) summary += llformat(", %d T-junction%s", plan.teeJunctionCount, plan.teeJunctionCount > 1 ? "s" : "");
    if (plan.crossJunctionCount > 0) summary += llformat(", %d crossroad%s", plan.crossJunctionCount, plan.crossJunctionCount > 1 ? "s" : "");
    summary += ").";
    finishOk(std::move(rec), summary);
}

// static
void WolfFloaterRoads::undoCoro(LLHandle<LLFloater> handle, BuiltRoadRecord rec)
{
    auto showWork = [handle](const std::string& line, F32 frac)
    {
        if (WolfFloaterRoads* f = dynamic_cast<WolfFloaterRoads*>(handle.get()))
        {
            if (f->mProgress) f->mProgress->showWork(line, frac);
        }
    };
    auto finish = [handle](const std::string& msg, bool err)
    {
        if (WolfFloaterRoads* f = dynamic_cast<WolfFloaterRoads*>(handle.get()))
        {
            f->mUndoing = false;
            if (f->mProgress)
            {
                if (err) f->mProgress->showFailed(msg);
                else     f->mProgress->showDone(msg);
            }
            f->setStatus(msg, err);
            f->updateControls();
        }
    };

    if (!sameRegion(rec.mRegionId))
    {
        finish("Return to the region where the road was built to undo it.", true);
        return;
    }

    if (!rec.mRootIds.empty())
    {
        showWork("Moving road, bridge & tunnel parts to Trash...", 0.25f);
        deRezObjects(rec.mRootIds);
        llcoro::suspendUntilTimeout(0.35f);
    }

    if (!rec.mTunnelBoxIds.empty())
    {
        showWork("Closing tunnel cutouts...", 0.55f);
        for (S32 id : rec.mTunnelBoxIds)
        {
            LLSD ans;
            std::string err;
            WolfTunnels::capChange(LLSD().with("op", "remove").with("id", id), ans, err);
        }
    }

    for (S32 s = 0; s < rec.mTerraformSteps; ++s)
    {
        showWork(llformat("Restoring terrain (%d of %d)...", s + 1, rec.mTerraformSteps),
                 0.70f + 0.25f * (F32)(s + 1) / (F32)llmax(1, rec.mTerraformSteps));
        while (WolfTerraform::Jobs::instance().busy())
        {
            llcoro::suspendUntilTimeout(0.12f);
        }
        std::string why;
        if (WolfTerraform::Jobs::instance().undo(rec.mRegionId, why))
        {
            while (WolfTerraform::Jobs::instance().busy())
            {
                llcoro::suspendUntilTimeout(0.12f);
            }
        }
    }

    finish("Last built road removed and moved to Trash.", false);
}
