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

    struct PrimSpec
    {
        enum EShape { SHAPE_BOX = 0, SHAPE_ARCH = 1, SHAPE_CYLINDER = 2 };
        EShape mShape = SHAPE_BOX;
        LLVector3 mCentre;
        LLVector3 mScale;
        LLQuaternion mRot;
        U8 mMaterial = LL_MCODE_STONE;
        F32 mHollow = 0.f;
        LLColor4 mColor = LLColor4::white;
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
            vp.setRatio(1.f, 1.f);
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

        for (S32 te = 0, faces = o->getNumTEs(); te < faces; ++te)
        {
            o->setTETexture((U8)te, IMG_WHITE);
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

    bool spawnWave(const std::vector<PrimSpec>& specs,
                   size_t beginIdx,
                   size_t endIdx,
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

        const size_t count = endIdx - beginIdx;
        std::vector<std::set<LLUUID>> before(count);
        for (size_t k = 0; k < count; ++k)
        {
            const LLVector3& c = specs[beginIdx + k].mCentre;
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
            sendPrimAdd(specs[beginIdx + k], rgn);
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
                    if (dist_vec(o->getPositionRegion(), specs[beginIdx + k].mCentre) <= 0.35f)
                    {
                        found[k] = o->getID();
                        claimed.insert(o->getID());
                        dressPrim(o, specs[beginIdx + k], desc);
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

    bool isKerbOrParapetName(const std::string& name)
    {
        return name == "Wolf Sidewalk Kerb" || name == "Wolf Bridge Parapet";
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
            if (!o || o->isDead() || o->getRegion() != rgn || o->getPCode() != LL_PCODE_VOLUME) continue;
            const LLVector3 scale = o->getScale();
            const bool deckSized = (scale.mV[VX] >= 0.8f && scale.mV[VY] >= 2.0f && scale.mV[VZ] <= 1.2f);
            const bool kerbSized = (scale.mV[VX] >= 0.6f && scale.mV[VY] <= 1.6f && scale.mV[VZ] <= 1.8f);
            if (!deckSized && !kerbSized) continue;

            propsMgr.want(o, false);
            const WolfObjectProps::Props* props = propsMgr.get(o->getID());
            if (!props || !isDeckName(props->mName)) continue;

            const LLQuaternion rot = o->getRotationRegion();
            const LLVector3 axisX = LLVector3::x_axis * rot;
            const LLVector3 upSlope = LLVector3::z_axis * rot;
            const LLVector3 topMid = o->getPositionRegion() + upSlope * (scale.mV[VZ] * 0.5f);
            const LLVector3 a = topMid - axisX * (scale.mV[VX] * 0.5f);
            const LLVector3 b = topMid + axisX * (scale.mV[VX] * 0.5f);

            WolfRoadsMath::ExistingRoadSeg seg;
            seg.a = { a.mV[VX], a.mV[VY], a.mV[VZ] };
            seg.b = { b.mV[VX], b.mV[VY], b.mV[VZ] };
            seg.widthM = llclamp(scale.mV[VY], 2.5f, 24.f);
            seg.kind = (props->mName == "Wolf Bridge Deck")   ? WolfRoadsMath::SPAN_BRIDGE
                     : (props->mName == "Wolf Tunnel Roadbed") ? WolfRoadsMath::SPAN_TUNNEL
                                                               : WolfRoadsMath::SPAN_GROUND;
            out.push_back(seg);
        }
        return out;
    }

    void openExistingRoadKerbs(const WolfRoadsMath::Plan& plan,
                               const LLUUID& regionId,
                               std::vector<PrimSpec>& outReplacements)
    {
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn || rgn->getRegionID() != regionId || plan.junctions.empty()) return;

        std::vector<WolfRoadsMath::Junction> extJunctions;
        for (const WolfRoadsMath::Junction& j : plan.junctions)
        {
            if (!j.fromSelf) extJunctions.push_back(j);
        }
        if (extJunctions.empty()) return;

        struct CutTarget
        {
            LLUUID mId;
            bool mWasLinkedChild = false;
        };
        std::vector<CutTarget> toRemove;
        std::vector<PrimSpec> replacements;
        WolfObjectProps& propsMgr = WolfObjectProps::instance();

        for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
        {
            LLViewerObject* o = gObjectList.getObject(i);
            if (!o || o->isDead() || o->getRegion() != rgn || o->getPCode() != LL_PCODE_VOLUME) continue;
            if (!o->permYouOwner()) continue;
            const WolfObjectProps::Props* props = propsMgr.get(o->getID());
            if (!props || !isKerbOrParapetName(props->mName)) continue;

            // Safety: never delete a multi-prim linkset root
            if (o->isRoot() && o->numChildren() > 0) continue;

            const LLVector3 centre = o->getPositionRegion();
            const LLQuaternion rot = o->getRotationRegion();
            const LLVector3 scale = o->getScale();
            if (scale.mV[VX] < 0.65f) continue;

            const LLVector3 axisX = LLVector3::x_axis * rot;
            const LLVector3 kA = centre - axisX * (scale.mV[VX] * 0.5f);
            const LLVector3 kB = centre + axisX * (scale.mV[VX] * 0.5f);

            std::vector<WolfRoadsMath::Junction> cutters;
            for (const WolfRoadsMath::Junction& j : extJunctions)
            {
                if (fabsf(centre.mV[VZ] - j.pos.z) > 2.2f) continue;
                if (j.kind == WolfRoadsMath::JUNCTION_TEE)
                {
                    const F32 sideDot = (centre.mV[VX] - j.pos.x) * (j.edgePos.x - j.pos.x)
                                      + (centre.mV[VY] - j.pos.y) * (j.edgePos.y - j.pos.y);
                    if (sideDot <= 0.f) continue; // Keep far-side sidewalk intact at T-junctions
                }
                WolfRoadsMath::Junction cutJ = j;
                cutJ.crossDir = j.newDir;
                cutJ.crossWidthM = j.newWidthM;
                cutJ.newDir = j.crossDir;
                cutJ.newWidthM = j.crossWidthM;
                if (j.kind == WolfRoadsMath::JUNCTION_TEE) cutJ.pos = j.edgePos;
                cutters.push_back(cutJ);
            }
            if (cutters.empty()) continue;

            const auto spans = WolfRoadsMath::trimIntervalAgainstJunctions(
                scale.mV[VX],
                { kA.mV[VX], kA.mV[VY] },
                { kB.mV[VX], kB.mV[VY] },
                cutters,
                0.70f,
                0.60f);

            if (spans.size() == 1 && fabsf((spans[0].endM - spans[0].startM) - scale.mV[VX]) < 0.08f)
            {
                continue;
            }

            toRemove.push_back({ o->getID(), !o->isRoot() });
            const U8 mat = o->getMaterial();
            const LLColor4 col = o->getTE(0) ? o->getTE(0)->getColor() : LLColor4(0.66f, 0.67f, 0.69f, 1.f);
            for (const WolfRoadsMath::SubSpan& sp : spans)
            {
                const F32 midDist = 0.5f * (sp.startM + sp.endM);
                PrimSpec rep;
                rep.mShape = PrimSpec::SHAPE_BOX;
                rep.mCentre = kA + axisX * midDist;
                rep.mScale = LLVector3(sp.endM - sp.startM, scale.mV[VY], scale.mV[VZ]);
                rep.mRot = rot;
                rep.mMaterial = mat;
                rep.mColor = col;
                rep.mName = props->mName;
                replacements.push_back(rep);
            }
        }

        if (toRemove.empty()) return;

        bool anyLinked = false;
        for (const CutTarget& ct : toRemove)
        {
            if (ct.mWasLinkedChild)
            {
                delinkSinglePrim(liveObj(ct.mId));
                anyLinked = true;
            }
        }
        if (anyLinked)
        {
            for (S32 tick = 0; tick < 16; ++tick)
            {
                llcoro::suspendUntilTimeout(0.06f);
                if (!sameRegion(regionId)) return;
                bool allUnlinked = true;
                for (const CutTarget& ct : toRemove)
                {
                    LLViewerObject* obj = liveObj(ct.mId);
                    if (obj && !obj->isRoot()) { allUnlinked = false; break; }
                }
                if (allUnlinked) break;
            }
        }

        std::vector<LLUUID> safeDelete;
        for (const CutTarget& ct : toRemove)
        {
            LLViewerObject* obj = liveObj(ct.mId);
            if (obj && obj->isRoot() && obj->numChildren() == 0)
            {
                safeDelete.push_back(ct.mId);
            }
        }
        if (!safeDelete.empty())
        {
            deRezObjects(safeDelete);
            outReplacements.insert(outReplacements.end(), replacements.begin(), replacements.end());
        }
    }

    std::vector<PrimSpec> generatePrims(const WolfRoadsMath::Plan& plan, const WolfRoadsMath::Params& params)
    {
        std::vector<PrimSpec> specs;
        const StylePalette pal = paletteFor(params.style);
        const F32 deckThick = 0.36f;

        for (size_t i = 0; i < plan.segments.size(); ++i)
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

            // 1. Carriageway slab (top face sits cleanly at midPt.z)
            {
                PrimSpec deck;
                deck.mShape = PrimSpec::SHAPE_BOX;
                deck.mCentre = midPt - upSlope * (deckThick * 0.5f);
                deck.mScale = LLVector3(segLen, params.widthM, deckThick);
                deck.mRot = boxRot;
                deck.mMaterial = pal.mDeckMaterial;
                deck.mColor = pal.mDeck;
                deck.mShiny = pal.mDeckShiny;
                deck.mName = (s.kind == WolfRoadsMath::SPAN_BRIDGE) ? "Wolf Bridge Deck"
                           : (s.kind == WolfRoadsMath::SPAN_TUNNEL) ? "Wolf Tunnel Roadbed"
                                                                    : "Wolf Road Deck";
                specs.push_back(deck);
            }

            // 2. Dashed center line on asphalt roads & bridges (skipped across junctions)
            if (params.style == WolfRoadsMath::STYLE_ASPHALT && (i % 2 == 0))
            {
                const auto stripeSpans = WolfRoadsMath::trimIntervalAgainstJunctions(
                    segLen,
                    { segStart.mV[VX], segStart.mV[VY] },
                    { segEnd.mV[VX], segEnd.mV[VY] },
                    plan.junctions,
                    1.35f,
                    0.75f);
                if (!stripeSpans.empty())
                {
                    PrimSpec stripe;
                    stripe.mShape = PrimSpec::SHAPE_BOX;
                    stripe.mCentre = midPt + upSlope * 0.012f;
                    stripe.mScale = LLVector3(llmin(segLen * 0.55f, 2.8f), 0.14f, 0.024f);
                    stripe.mRot = boxRot;
                    stripe.mMaterial = LL_MCODE_STONE;
                    stripe.mColor = LLColor4(0.92f, 0.86f, 0.45f, 1.f);
                    stripe.mName = "Wolf Road Marking";
                    specs.push_back(stripe);
                }
            }

            // 3. Sidewalks / raised kerbs (not inside tunnel arch, trimmed cleanly around junctions)
            if (params.sidewalks && s.kind != WolfRoadsMath::SPAN_TUNNEL)
            {
                const F32 swWidth = 1.15f;
                const F32 swThick = 0.54f;
                const F32 offset = params.widthM * 0.5f + swWidth * 0.5f - 0.05f;
                const LLVector3 kerbStart = segStart - u * 0.03f;
                const LLVector3 kerbEnd   = segEnd   + u * 0.03f;
                const F32 kerbLen = segLen + 0.06f;
                for (F32 side : { -1.f, 1.f })
                {
                    const LLVector3 sideOff = right * (side * offset);
                    const auto spans = WolfRoadsMath::trimIntervalAgainstJunctions(
                        kerbLen,
                        { kerbStart.mV[VX] + sideOff.mV[VX], kerbStart.mV[VY] + sideOff.mV[VY] },
                        { kerbEnd.mV[VX]   + sideOff.mV[VX], kerbEnd.mV[VY]   + sideOff.mV[VY] },
                        plan.junctions,
                        0.72f,
                        0.50f);
                    for (const WolfRoadsMath::SubSpan& sp : spans)
                    {
                        const F32 tMid = (0.5f * (sp.startM + sp.endM)) / kerbLen;
                        PrimSpec sw;
                        sw.mShape = PrimSpec::SHAPE_BOX;
                        sw.mCentre = kerbStart * (1.f - tMid) + kerbEnd * tMid + sideOff + upSlope * (0.18f - swThick * 0.5f);
                        sw.mScale = LLVector3(sp.endM - sp.startM, swWidth, swThick);
                        sw.mRot = boxRot;
                        sw.mMaterial = pal.mWallMaterial;
                        sw.mColor = pal.mKerb;
                        sw.mName = "Wolf Sidewalk Kerb";
                        specs.push_back(sw);
                    }
                }
            }

            // 4. Bridge parapets & supporting piers (parapets trimmed cleanly around bridge junctions)
            if (s.kind == WolfRoadsMath::SPAN_BRIDGE)
            {
                const F32 paraOffset = params.widthM * 0.5f + (params.sidewalks ? 1.15f : 0.20f);
                const F32 paraH = 1.12f;
                const LLVector3 pStart = segStart - u * 0.04f;
                const LLVector3 pEnd   = segEnd   + u * 0.04f;
                const F32 pLen = segLen + 0.08f;
                for (F32 side : { -1.f, 1.f })
                {
                    const LLVector3 sideOff = right * (side * paraOffset);
                    const auto spans = WolfRoadsMath::trimIntervalAgainstJunctions(
                        pLen,
                        { pStart.mV[VX] + sideOff.mV[VX], pStart.mV[VY] + sideOff.mV[VY] },
                        { pEnd.mV[VX]   + sideOff.mV[VX], pEnd.mV[VY]   + sideOff.mV[VY] },
                        plan.junctions,
                        0.72f,
                        0.55f);
                    for (const WolfRoadsMath::SubSpan& sp : spans)
                    {
                        const F32 tMid = (0.5f * (sp.startM + sp.endM)) / pLen;
                        PrimSpec wall;
                        wall.mShape = PrimSpec::SHAPE_BOX;
                        wall.mCentre = pStart * (1.f - tMid) + pEnd * tMid + sideOff + upSlope * (paraH * 0.5f - 0.12f);
                        wall.mScale = LLVector3(sp.endM - sp.startM, 0.34f, paraH);
                        wall.mRot = boxRot;
                        wall.mMaterial = pal.mWallMaterial;
                        wall.mColor = pal.mBridgeWall;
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
                // Roadside streetlight post + lantern bulb
                const F32 sideSign = (i % 2 == 0) ? 1.f : -1.f;
                const F32 postXOffset = params.widthM * 0.5f + (params.sidewalks ? 0.9f : 0.45f);
                const LLVector3 base = midPt + right * (sideSign * postXOffset);
                PrimSpec pole;
                pole.mShape = PrimSpec::SHAPE_CYLINDER;
                pole.mCentre = base + LLVector3(0.f, 0.f, 2.35f);
                pole.mScale = LLVector3(0.18f, 0.18f, 4.7f);
                pole.mRot = yawRot;
                pole.mMaterial = LL_MCODE_METAL;
                pole.mColor = LLColor4(0.16f, 0.18f, 0.21f, 1.f);
                pole.mShiny = 2;
                pole.mName = "Wolf Streetlamp Pole";
                specs.push_back(pole);

                PrimSpec bulb;
                bulb.mShape = PrimSpec::SHAPE_BOX;
                bulb.mCentre = base - right * (sideSign * 0.55f) + LLVector3(0.f, 0.f, 4.68f);
                bulb.mScale = LLVector3(0.45f, 0.75f, 0.22f);
                bulb.mRot = yawRot;
                bulb.mMaterial = LL_MCODE_LIGHT;
                bulb.mColor = LLColor4(1.0f, 0.91f, 0.72f, 1.f);
                bulb.mGlow = 0.35f;
                bulb.mLight = true;
                bulb.mLightRadius = 15.f;
                bulb.mLightIntensity = 1.f;
                bulb.mName = "Wolf Streetlamp";
                specs.push_back(bulb);
            }
        }

        // 6. T-junction aprons, 4-way crossroad pads, Give-Way/Stop bars & corner kerb fillets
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
            const F32 yawCross = atan2f(jCrossD.mV[VY], jCrossD.mV[VX]);
            const LLQuaternion rotNew(yawNew, LLVector3::z_axis);
            const LLQuaternion rotCross(yawCross, LLVector3::z_axis);
            const F32 sinAng = llmax(0.32f, fabsf(jNewD.mV[VX] * jCrossD.mV[VY] - jNewD.mV[VY] * jCrossD.mV[VX]));
            const LLVector3 newU(jNewD.mV[VX], jNewD.mV[VY], 0.f);
            const LLVector3 crossU(jCrossD.mV[VX], jCrossD.mV[VY], 0.f);
            const LLVector3 newRight(jNewD.mV[VY], -jNewD.mV[VX], 0.f);

            if (j.kind == WolfRoadsMath::JUNCTION_CROSS)
            {
                PrimSpec padA;
                padA.mShape = PrimSpec::SHAPE_BOX;
                padA.mCentre = jPos + LLVector3(0.f, 0.f, 0.008f - deckThick * 0.5f);
                padA.mScale = LLVector3((j.crossWidthM + 1.2f) / sinAng, j.newWidthM, deckThick);
                padA.mRot = rotNew;
                padA.mMaterial = pal.mDeckMaterial;
                padA.mColor = pal.mDeck;
                padA.mShiny = pal.mDeckShiny;
                padA.mName = "Wolf Road Junction";
                specs.push_back(padA);

                PrimSpec padB;
                padB.mShape = PrimSpec::SHAPE_BOX;
                padB.mCentre = jPos + LLVector3(0.f, 0.f, 0.005f - deckThick * 0.5f);
                padB.mScale = LLVector3((j.newWidthM + 1.2f) / sinAng, j.crossWidthM, deckThick);
                padB.mRot = rotCross;
                padB.mMaterial = pal.mDeckMaterial;
                padB.mColor = pal.mDeck;
                padB.mShiny = pal.mDeckShiny;
                padB.mName = "Wolf Road Junction";
                specs.push_back(padB);

                const F32 barOff = (j.crossWidthM * 0.5f) / sinAng + 0.55f;
                if (params.style == WolfRoadsMath::STYLE_ASPHALT)
                {
                    for (F32 endSign : { -1.f, 1.f })
                    {
                        PrimSpec stopBar;
                        stopBar.mShape = PrimSpec::SHAPE_BOX;
                        stopBar.mCentre = jPos + newU * (endSign * barOff) + LLVector3(0.f, 0.f, 0.014f);
                        stopBar.mScale = LLVector3(0.28f, j.newWidthM * 0.88f, 0.024f);
                        stopBar.mRot = rotNew;
                        stopBar.mMaterial = LL_MCODE_STONE;
                        stopBar.mColor = LLColor4(0.95f, 0.95f, 0.95f, 1.f);
                        stopBar.mName = "Wolf Road Marking";
                        specs.push_back(stopBar);
                    }
                }

                if (params.sidewalks)
                {
                    const F32 cOffNew = (j.crossWidthM * 0.5f + 0.65f) / sinAng;
                    const F32 cOffRight = j.newWidthM * 0.5f + 0.55f;
                    const LLQuaternion diagA(0.5f * (yawNew + yawCross), LLVector3::z_axis);
                    const LLQuaternion diagB(0.5f * (yawNew + yawCross) + F_PI_BY_TWO, LLVector3::z_axis);
                    for (F32 sA : { -1.f, 1.f })
                    {
                        for (F32 sR : { -1.f, 1.f })
                        {
                            PrimSpec fillet;
                            fillet.mShape = PrimSpec::SHAPE_BOX;
                            fillet.mCentre = jPos + newU * (sA * cOffNew) + newRight * (sR * cOffRight) + LLVector3(0.f, 0.f, 0.18f - 0.27f);
                            fillet.mScale = LLVector3(1.15f, 0.85f, 0.54f);
                            fillet.mRot = ((sA * sR) > 0.f) ? diagA : diagB;
                            fillet.mMaterial = pal.mWallMaterial;
                            fillet.mColor = pal.mKerb;
                            fillet.mName = "Wolf Sidewalk Kerb";
                            specs.push_back(fillet);
                        }
                    }
                }
            }
            else if (j.kind == WolfRoadsMath::JUNCTION_TEE)
            {
                const LLVector3 edgePt(j.edgePos.x, j.edgePos.y, j.edgePos.z);
                LLVector3 intoRoad = jPos - edgePt;
                intoRoad.mV[VZ] = 0.f;
                const F32 intoLen = intoRoad.magVec();
                // Align intoDir along newU pointing from edgePt toward existing centerline jPos
                const LLVector3 intoDir = (intoLen > 0.05f && (intoRoad * newU) < 0.f) ? -newU : newU;

                PrimSpec apron;
                apron.mShape = PrimSpec::SHAPE_BOX;
                if (intoLen > 0.15f)
                {
                    const F32 apronLen = (j.crossWidthM * 0.5f) / sinAng + 0.45f;
                    apron.mCentre = edgePt + intoDir * (apronLen * 0.5f - 0.30f) + LLVector3(0.f, 0.f, 0.008f - deckThick * 0.5f);
                    apron.mScale = LLVector3(apronLen, j.newWidthM, deckThick);
                }
                else
                {
                    apron.mCentre = jPos + LLVector3(0.f, 0.f, 0.008f - deckThick * 0.5f);
                    apron.mScale = LLVector3(1.4f, j.newWidthM, deckThick);
                }
                apron.mRot = rotNew;
                apron.mMaterial = pal.mDeckMaterial;
                apron.mColor = pal.mDeck;
                apron.mShiny = pal.mDeckShiny;
                apron.mName = "Wolf Road Junction";
                specs.push_back(apron);

                if (params.style == WolfRoadsMath::STYLE_ASPHALT)
                {
                    PrimSpec stopBar;
                    stopBar.mShape = PrimSpec::SHAPE_BOX;
                    stopBar.mCentre = edgePt - intoDir * 0.55f + LLVector3(0.f, 0.f, 0.014f);
                    stopBar.mScale = LLVector3(0.28f, j.newWidthM * 0.88f, 0.024f);
                    stopBar.mRot = rotNew;
                    stopBar.mMaterial = LL_MCODE_STONE;
                    stopBar.mColor = LLColor4(0.95f, 0.95f, 0.95f, 1.f);
                    stopBar.mName = "Wolf Road Marking";
                    specs.push_back(stopBar);
                }

                if (params.sidewalks && intoLen > 0.15f)
                {
                    const F32 cOffRight = j.newWidthM * 0.5f + 0.55f;
                    const LLQuaternion diagA(0.5f * (yawNew + yawCross), LLVector3::z_axis);
                    const LLQuaternion diagB(0.5f * (yawNew + yawCross) + F_PI_BY_TWO, LLVector3::z_axis);
                    const F32 fSign = ((intoDir * newU) >= 0.f) ? 1.f : -1.f;
                    for (F32 sR : { -1.f, 1.f })
                    {
                        PrimSpec fillet;
                        fillet.mShape = PrimSpec::SHAPE_BOX;
                        fillet.mCentre = edgePt - intoDir * 0.40f + newRight * (sR * cOffRight) + LLVector3(0.f, 0.f, 0.18f - 0.27f);
                        fillet.mScale = LLVector3(1.15f, 0.85f, 0.54f);
                        fillet.mRot = ((fSign * sR) > 0.f) ? diagA : diagB;
                        fillet.mMaterial = pal.mWallMaterial;
                        fillet.mColor = pal.mKerb;
                        fillet.mName = "Wolf Sidewalk Kerb";
                        specs.push_back(fillet);
                    }
                }
            }
            (void)crossU;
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

    if (mPlanDirty && (LLFrameTimer::getTotalSeconds() - mPlanAt) >= REPLAN_S)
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
    p.style           = static_cast<WolfRoadsMath::EStyle>(llclamp(mStyleCombo->getValue().asInteger(), 0, 3));
    p.widthM          = llclamp(mWidthSpin->getValueF32(), 4.f, 16.f);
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
    mPlanDirty = true;
    replan();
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

                WolfTerraform::Params tp;
                tp.roadWidth    = params.widthM + (params.sidewalks ? 2.6f : 0.6f);
                tp.roadShoulder = 3.2f;
                tp.roadMaxGrade = params.maxGrade;
                tp.roadFollow   = !needOpenGorgeCut;
                tp.roadSmooth   = true;

                WolfTerraform::Plan tplan = WolfTerraform::makePlan(WolfTerraform::TOOL_ROAD, runs[r], tp);
                if (!tplan.mError.empty() || tplan.mRuns.empty()) continue;

                showWork(llformat("Step 1 of 3: grading roadbed (%d of %d)...", (S32)r + 1, (S32)runs.size()),
                         0.08f + 0.16f * (F32)r / (F32)llmax((size_t)1, runs.size()));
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

    // 3. Open existing Wolf Road sidewalks/parapets at new junctions & generate prims
    std::vector<PrimSpec> specs = generatePrims(plan, params);
    if (!plan.junctions.empty())
    {
        showWork("Opening kerbs cleanly at road junctions...", 0.43f);
        openExistingRoadKerbs(plan, regionId, specs);
        if (!sameRegion(regionId))
        {
            finishFail("You left the region while preparing road junctions.");
            return;
        }
    }
    const std::string desc = llformat("wolf_road:%.0fm", plan.totalLengthM);
    std::vector<LLUUID> allCreated;
    allCreated.reserve(specs.size());

    constexpr size_t WAVE_MAX = 8;
    size_t idx = 0;
    while (idx < specs.size())
    {
        if (!sameRegion(regionId))
        {
            finishFail("You left the region while placing road sections.");
            return;
        }
        size_t endIdx = idx + 1;
        while (endIdx < specs.size() && (endIdx - idx) < WAVE_MAX)
        {
            bool tooClose = false;
            for (size_t prev = idx; prev < endIdx; ++prev)
            {
                if (dist_vec(specs[prev].mCentre, specs[endIdx].mCentre) < 0.75f)
                {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose) break;
            ++endIdx;
        }

        showWork(llformat("Step 3 of 3: laying road, bridges & tunnels (%d of %d parts)...",
                          (S32)endIdx, (S32)specs.size()),
                 0.45f + 0.45f * (F32)endIdx / (F32)llmax((size_t)1, specs.size()));

        std::string err;
        if (!spawnWave(specs, idx, endIdx, regionId, desc, allCreated, err))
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
        idx = endIdx;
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
            for (size_t i = 1; i < chunk.size(); ++i)
            {
                const WolfObjectProps::Props* props = WolfObjectProps::instance().get(chunk[i]);
                if (props && isDeckName(props->mName))
                {
                    std::swap(chunk[0], chunk[i]);
                    break;
                }
            }
            linkChunk(chunk, regionId, rec.mRootIds);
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
