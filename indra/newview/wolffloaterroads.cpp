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
#include "lldir.h"
#include "llenvironment.h"
#include "lleventcoro.h"
#include "llfloaterreg.h"
#include "llfloatertools.h"
#include "llfontgl.h"
#include "llframetimer.h"
#include "llgl.h"
#include "llinventorydefines.h"
#include "llinventorymodel.h"
#include "lllightconstants.h"
#include "llmaterialtable.h"
#include "llpanel.h"
#include "llparcel.h"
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
#include "llviewernetwork.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewerparcelmgr.h"
#include "llviewerregion.h"
#include "llviewerwindow.h"
#include "llvoavatarself.h"
#include "llvolume.h"
#include "llvolumemessage.h"
#include "llworld.h"
#include "material_codes.h"
#include "message.h"
#include "pipeline.h"
#include "rlvactions.h"
#include "wolfadaptivedrawdistance.h"
#include "wolfdigprogress.h"
#include "wolffarterrain.h"
#include "wolfgrid.h"
#include "wolfmiddaysky.h"
#include "wolfobjectprops.h"
#include "wolfroadsgen.h"
#include "wolfterraform.h"

namespace
{
    constexpr F32 REPLAN_S = 0.08f;
    constexpr F32 TOP_VIEW_M = 110.f;
    constexpr F32 TOP_VIEW_TILT = 0.02f;
    constexpr size_t MAX_LINK_BATCH = 32;

    using WolfRoadsGen::PrimSpec;
    using WolfRoadsGen::CutoutBoxSpec;
    using WolfRoadsGen::isDeckName;
    using WolfRoadsGen::isTrimmableRoadDetailName;
    using WolfRoadsGen::isNonCollidingRoadDetailName;
    using WolfRoadsGen::partitionIntoLinkChunks;
    using WolfRoadsGen::generatePrims;
    using WolfRoadsGen::collectTunnelCutouts;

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
        bool allPatchesReady = true;
        for (S32 dj = 0; dj < 2 && allPatchesReady; ++dj)
        {
            for (S32 di = 0; di < 2; ++di)
            {
                const S32 i = llclamp((S32)floorf((rx + (F32)di * mpg) / patchM), 0, n - 1);
                const S32 j = llclamp((S32)floorf((ry + (F32)dj * mpg) / patchM), 0, n - 1);
                const LLSurfacePatch* patch = land.findPatch(i, j);
                if (!patch || !patch->getHasReceivedData())
                {
                    allPatchesReady = false;
                    break;
                }
            }
        }
        waterZ = rgn->getWaterHeight();
        if (allPatchesReady)
        {
            groundZ = land.resolveHeightRegion(rx, ry);
            return std::isfinite(groundZ) && std::isfinite(waterZ);
        }
        const LLVector3d origin = rgn->getOriginGlobal();
        F32 farZ = 0.f;
        if (WolfFarTerrain::instanceExists()
            && WolfFarTerrain::instance().sampleHeightGlobal(origin.mdV[VX] + (F64)rx, origin.mdV[VY] + (F64)ry, farZ))
        {
            groundZ = farZ;
            return std::isfinite(groundZ) && std::isfinite(waterZ);
        }
        return false;
    }

    bool pickRoadGround(LLViewerRegion* rgn, S32 x, S32 y, LLVector3& out)
    {
        if (!rgn) return false;
        const F32 w = rgn->getWidth();
        LLVector3d g;
        if (gViewerWindow->mousePointOnLandGlobal(x, y, &g, true))
        {
            const LLVector3 p = rgn->getPosRegionFromGlobal(g);
            if (std::isfinite(p.mV[VX]) && std::isfinite(p.mV[VY]) && std::isfinite(p.mV[VZ])
                && p.mV[VX] >= 0.f && p.mV[VY] >= 0.f && p.mV[VX] < w && p.mV[VY] < w)
            {
                const LLSurface& land = rgn->getLand();
                const S32 n = land.getPatchesPerEdge();
                const F32 mpg = land.getMetersPerGrid();
                const F32 patchM = mpg * (F32)land.getGridsPerPatchEdge();
                if (n > 0 && patchM > 0.f)
                {
                    const S32 pi = llclamp((S32)floorf(p.mV[VX] / patchM), 0, n - 1);
                    const S32 pj = llclamp((S32)floorf(p.mV[VY] / patchM), 0, n - 1);
                    const LLSurfacePatch* patch = land.findPatch(pi, pj);
                    if (patch && patch->getHasReceivedData())
                    {
                        out = p;
                        return true;
                    }
                }
            }
        }

        const LLVector3 dir = gViewerWindow->mouseDirectionGlobal(x, y);
        const LLVector3d dirD(dir);
        const LLVector3d camPos = gAgentCamera.getCameraPositionGlobal();
        const F32 maxDist = llmax(WolfAdaptiveDrawDistance::userDrawDistance(), w * 1.6f);
        constexpr F32 COARSE_STEP = 2.0f;
        constexpr F32 FINE_STEP = 0.2f;

        bool hit = false;
        F32 hitDist = 0.f;
        F32 hitGz = 0.f;
        LLVector3 hitPos;
        for (F32 d = 1.0f; d < maxDist; d += COARSE_STEP)
        {
            const LLVector3 p = rgn->getPosRegionFromGlobal(camPos + dirD * (F64)d);
            if (p.mV[VX] < 0.f || p.mV[VY] < 0.f || p.mV[VX] >= w || p.mV[VY] >= w) continue;
            F32 gz = 0.f, wz = 0.f;
            if (landAtRegion(rgn, p.mV[VX], p.mV[VY], gz, wz) && p.mV[VZ] < gz)
            {
                hit = true;
                hitDist = d;
                hitGz = gz;
                hitPos = p;
                break;
            }
        }
        if (!hit) return false;

        const F32 refineStart = llmax(1.0f, hitDist - COARSE_STEP);
        const F32 refineEnd = hitDist + COARSE_STEP;
        for (F32 d = refineStart; d <= refineEnd; d += FINE_STEP)
        {
            const LLVector3 p = rgn->getPosRegionFromGlobal(camPos + dirD * (F64)d);
            if (p.mV[VX] < 0.f || p.mV[VY] < 0.f || p.mV[VX] >= w || p.mV[VY] >= w) continue;
            F32 gz = 0.f, wz = 0.f;
            if (landAtRegion(rgn, p.mV[VX], p.mV[VY], gz, wz) && p.mV[VZ] < gz)
            {
                hitPos = p;
                hitGz = gz;
                break;
            }
        }
        out.set(hitPos.mV[VX], hitPos.mV[VY], hitGz);
        return true;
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
            vp.setHollow(llclamp(spec.mHollow, 0.f, 0.95f));
            vp.setRatio(llclamp(spec.mRatioX, 0.05f, 2.f), llclamp(spec.mRatioY, 0.05f, 2.f));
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
            o->setTEFullbright((U8)te, spec.mFullbright ? 1 : 0);
            o->setTEScale((U8)te, spec.mRepeat.mV[VX], spec.mRepeat.mV[VY]);
            if (spec.mGlow > 0.f) o->setTEGlow((U8)te, spec.mGlow);
        }
        o->sendTEUpdate();

        if (spec.mLight)
        {
            LLLightParams lp;
            lp.setSRGBColor(LLColor4(spec.mLightColor.mV[VRED],
                                     spec.mLightColor.mV[VGREEN],
                                     spec.mLightColor.mV[VBLUE],
                                     spec.mLightIntensity));
            lp.setRadius(llclamp(spec.mLightRadius, 2.f, 20.f));
            lp.setFalloff(1.2f);
            lp.setCutoff(0.f);
            o->setParameterEntry(LLNetworkData::PARAMS_LIGHT, lp, true);
        }
        WolfObjectProps::instance().note(o->getID(), spec.mName, desc);
    }

    void applyNonCollidingPrimPhysics(LLViewerObject* o, U8 materialCode)
    {
        if (!o || o->isDead() || !o->getRegion() || o->getLocalID() == 0) return;
        LLViewerRegion* rgn = o->getRegion();
        LLMessageSystem* msg = gMessageSystem;

        if (!o->isRoot())
        {
            F32 density = o->getPhysicsDensity();
            F32 friction = o->getPhysicsFriction();
            F32 restitution = o->getPhysicsRestitution();
            F32 gravity = o->getPhysicsGravity();
            if (density < 1.f)
            {
                density = DEFAULT_OBJECT_DENSITY;
                friction = LLMaterialTable::basic.getFriction(materialCode);
                restitution = LLMaterialTable::basic.getRestitution(materialCode);
                gravity = 1.0f;
            }
            o->setPhysicsShapeType(LLViewerObject::PHYSICS_SHAPE_NONE);
            o->setPhysicsDensity(density);
            o->setPhysicsFriction(friction);
            o->setPhysicsRestitution(restitution);
            o->setPhysicsGravity(gravity);

            msg->newMessageFast(_PREHASH_ObjectFlagUpdate);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->addU32Fast(_PREHASH_ObjectLocalID, o->getLocalID());
            msg->addBOOLFast(_PREHASH_UsePhysics, FALSE);
            msg->addBOOL("IsTemporary", FALSE);
            msg->addBOOL("IsPhantom", FALSE);
            msg->addBOOL("CastsShadows", FALSE);
            msg->nextBlock("ExtraPhysics");
            msg->addU8("PhysicsShapeType", (U8)LLViewerObject::PHYSICS_SHAPE_NONE);
            msg->addF32("Density", density);
            msg->addF32("Friction", friction);
            msg->addF32("Restitution", restitution);
            msg->addF32("GravityMultiplier", gravity);
            msg->sendReliable(rgn->getHost());
        }
        else if (o->numChildren() == 0)
        {
            o->setFlagsWithoutUpdate(FLAGS_PHANTOM, true);

            msg->newMessageFast(_PREHASH_ObjectFlagUpdate);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->addU32Fast(_PREHASH_ObjectLocalID, o->getLocalID());
            msg->addBOOLFast(_PREHASH_UsePhysics, FALSE);
            msg->addBOOL("IsTemporary", FALSE);
            msg->addBOOL("IsPhantom", TRUE);
            msg->addBOOL("CastsShadows", FALSE);
            msg->sendReliable(rgn->getHost());
        }
    }

    bool spawnWaveBatch(const std::vector<PrimSpec>& wave,
                        const std::vector<size_t>& waveOrigIndices,
                        const LLUUID& regionId,
                        const std::string& desc,
                        std::vector<std::pair<LLUUID, U32>>& outSlots,
                        std::vector<LLUUID>& outAllIds,
                        std::vector<U32>& outAllLocalIds,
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
        std::vector<U32> foundLocal(count, 0);
        std::set<LLUUID> claimed;
        size_t resolved = 0;

        for (S32 tick = 0; tick < 200 && resolved < count; ++tick)
        {
            if (tick >= 160 && resolved == 0) break;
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
                        foundLocal[k] = o->getLocalID();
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
                const size_t origIdx = waveOrigIndices[k];
                if (origIdx < outSlots.size())
                {
                    outSlots[origIdx] = { found[k], foundLocal[k] };
                }
                outAllIds.push_back(found[k]);
                outAllLocalIds.push_back(foundLocal[k]);
            }
        }

        if (resolved == 0)
        {
            LLViewerParcelMgr& pm = LLViewerParcelMgr::instance();
            const LLParcel* parcel = pm.getAgentParcel();
            LLViewerRegion* here = gAgent.getRegion();
            if (parcel && here && pm.inAgentParcel(here->getPosGlobalFromRegion(wave[0].mCentre))
                && parcel->getSimWideMaxPrimCapacity() > 0
                && parcel->getSimWidePrimCount() + (S32)count > parcel->getSimWideMaxPrimCapacity())
            {
                error = llformat("The parcel is full (%d of %d prims used). Remove some objects and try again.",
                                 parcel->getSimWidePrimCount(), parcel->getSimWideMaxPrimCapacity());
            }
            else
            {
                error = "The region did not create the road parts. Check build permissions or parcel prim capacity.";
            }
            return false;
        }
        return true;
    }

    template <typename ProgressFn>
    bool spawnAllGreedy(const std::vector<PrimSpec>& specs,
                        const LLUUID& regionId,
                        const std::string& desc,
                        std::vector<std::pair<LLUUID, U32>>& outSlots,
                        std::vector<LLUUID>& outAllIds,
                        std::vector<U32>& outAllLocalIds,
                        std::string& error,
                        ProgressFn&& onProgress)
    {
        constexpr size_t WAVE_MAX = 8;
        outSlots.assign(specs.size(), { LLUUID::null, 0 });
        std::vector<bool> used(specs.size(), false);
        std::vector<PrimSpec> wave;
        std::vector<size_t> waveIndices;
        wave.reserve(WAVE_MAX);
        waveIndices.reserve(WAVE_MAX);
        size_t doneCount = 0;

        while (doneCount < specs.size())
        {
            if (!sameRegion(regionId))
            {
                error = "You left the region while placing road sections.";
                return false;
            }
            wave.clear();
            waveIndices.clear();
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
                waveIndices.push_back(k);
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
                        waveIndices.push_back(k);
                        ++doneCount;
                        break;
                    }
                }
            }
            onProgress(doneCount, specs.size());
            if (!spawnWaveBatch(wave, waveIndices, regionId, desc, outSlots, outAllIds, outAllLocalIds, error))
            {
                return false;
            }
        }
        return true;
    }

    void sendMoveGroupPosition(LLViewerRegion* rgn, U32 rootLocalId, const LLVector3& targetPos)
    {
        if (!rgn || rootLocalId == 0) return;
        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_MultipleObjectUpdate);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->nextBlockFast(_PREHASH_ObjectData);
        msg->addU32Fast(_PREHASH_ObjectLocalID, rootLocalId);
        msg->addU8Fast(_PREHASH_Type, UPD_POSITION | UPD_LINKED_SETS);
        U8 data[12];
        htolememcpy(data, targetPos.mV, MVT_LLVector3, 12);
        msg->addBinaryDataFast(_PREHASH_Data, data, 12);
        msg->sendReliable(rgn->getHost());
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
                for (S32 t = 0; t < 25; ++t)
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

    template <typename ProgressFn>
    bool spawnAndLinkChunks(const std::vector<PrimSpec>& specs,
                            const LLUUID& regionId,
                            const std::string& desc,
                            std::vector<LLUUID>& outAllCreated,
                            std::vector<U32>& outAllCreatedLocalIds,
                            std::vector<LLUUID>& outRootIds,
                            std::vector<U32>& outRootLocalIds,
                            std::string& error,
                            ProgressFn&& onProgress)
    {
        if (specs.empty()) return true;
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn || rgn->getRegionID() != regionId)
        {
            error = "You left the region while building the road.";
            return false;
        }

        const F32 savedDrawDist = gAgentCamera.mDrawDistance;
        const F32 safeDirectRadius = llclamp(savedDrawDist * 0.65f, 24.f, 320.f);
        struct DrawDistGuard
        {
            F32 mOrig;
            bool mChanged = false;
            explicit DrawDistGuard(F32 orig) : mOrig(orig) {}
            ~DrawDistGuard()
            {
                if (mChanged) gAgentCamera.mDrawDistance = mOrig;
            }
        } drawGuard(savedDrawDist);

        const auto chunks = partitionIntoLinkChunks(specs);
        const LLVector3 avatarPos = rgn->getPosRegionFromAgent(gAgent.getPositionAgent());
        bool anyDistant = false;
        for (const PrimSpec& s : specs)
        {
            if (dist_vec(s.mCentre, avatarPos) > safeDirectRadius)
            {
                anyDistant = true;
                break;
            }
        }
        if (anyDistant && gAgentCamera.mDrawDistance < 512.f)
        {
            gAgentCamera.mDrawDistance = 512.f;
            drawGuard.mChanged = true;
        }

        const F32 regionW = rgn->getWidth();
        size_t completedPrims = 0;

        for (const std::vector<PrimSpec>& chunk : chunks)
        {
            if (!sameRegion(regionId))
            {
                error = "You left the region while placing road sections.";
                return false;
            }
            rgn = gAgent.getRegion();
            const LLVector3 nowAvatarPos = rgn->getPosRegionFromAgent(gAgent.getPositionAgent());
            bool needStage = false;
            for (const PrimSpec& s : chunk)
            {
                if (dist_vec(s.mCentre, nowAvatarPos) > safeDirectRadius)
                {
                    needStage = true;
                    break;
                }
            }

            std::vector<PrimSpec> stagedChunk;
            const std::vector<PrimSpec>* spawnSpecs = &chunk;
            if (needStage)
            {
                F32 gz = nowAvatarPos.mV[VZ], wz = 10.f;
                landAtRegion(rgn, nowAvatarPos.mV[VX], nowAvatarPos.mV[VY], gz, wz);
                F32 minOffZ = 0.f, maxOffZ = 0.f;
                for (const PrimSpec& s : chunk)
                {
                    const F32 dz = s.mCentre.mV[VZ] - chunk[0].mCentre.mV[VZ];
                    minOffZ = llmin(minOffZ, dz);
                    maxOffZ = llmax(maxOffZ, dz);
                }
                const F32 wantStageZ = llmax(nowAvatarPos.mV[VZ] + 18.f, llmax(gz, wz) + 20.f) - minOffZ;
                const F32 lowStageZ = llmax(22.f, llmax(gz, wz) + 4.f - minOffZ);
                const F32 highStageZ = llmax(lowStageZ, 4040.f - maxOffZ);
                const F32 stageZ = llclamp(wantStageZ, lowStageZ, highStageZ);
                const LLVector3 stageOrigin(
                    llclamp(nowAvatarPos.mV[VX], 42.f, llmax(42.f, regionW - 42.f)),
                    llclamp(nowAvatarPos.mV[VY], 42.f, llmax(42.f, regionW - 42.f)),
                    stageZ);
                const LLVector3 delta = chunk[0].mCentre - stageOrigin;
                stagedChunk = chunk;
                for (PrimSpec& s : stagedChunk)
                {
                    s.mCentre -= delta;
                    s.mCentre.mV[VX] = llclamp(s.mCentre.mV[VX], 0.5f, regionW - 0.5f);
                    s.mCentre.mV[VY] = llclamp(s.mCentre.mV[VY], 0.5f, regionW - 0.5f);
                    s.mCentre.mV[VZ] = llclamp(s.mCentre.mV[VZ], 1.f, 4050.f);
                }
                spawnSpecs = &stagedChunk;
            }

            std::vector<std::pair<LLUUID, U32>> slots;
            if (!spawnAllGreedy(*spawnSpecs, regionId, desc, slots, outAllCreated, outAllCreatedLocalIds, error,
                                [&](size_t chunkDone, size_t /*chunkTotal*/)
                                {
                                    onProgress(completedPrims + chunkDone, specs.size());
                                }))
            {
                return false;
            }
            completedPrims += chunk.size();

            if (!sameRegion(regionId))
            {
                error = "You left the region while linking road sections.";
                return false;
            }
            rgn = gAgent.getRegion();

            std::vector<LLUUID> liveIds;
            std::vector<size_t> liveSrcIndices;
            liveIds.reserve(slots.size());
            liveSrcIndices.reserve(slots.size());
            for (size_t i = 0; i < slots.size(); ++i)
            {
                if (slots[i].first.notNull() && liveObj(slots[i].first))
                {
                    liveIds.push_back(slots[i].first);
                    liveSrcIndices.push_back(i);
                }
            }
            if (liveIds.empty()) continue;

            for (size_t i = 0; i < liveIds.size(); ++i)
            {
                if (isDeckName(chunk[liveSrcIndices[i]].mName))
                {
                    if (i > 0)
                    {
                        std::swap(liveIds[0], liveIds[i]);
                        std::swap(liveSrcIndices[0], liveSrcIndices[i]);
                    }
                    break;
                }
            }

            std::vector<LLUUID> chunkRoots;
            if (liveIds.size() >= 2 && isDeckName(chunk[liveSrcIndices[0]].mName))
            {
                linkChunk(liveIds, regionId, chunkRoots);
            }
            else
            {
                chunkRoots = liveIds;
            }

            for (size_t i = 0; i < liveIds.size(); ++i)
            {
                const PrimSpec& srcSpec = chunk[liveSrcIndices[i]];
                if (srcSpec.mNonColliding || isNonCollidingRoadDetailName(srcSpec.mName))
                {
                    applyNonCollidingPrimPhysics(liveObj(liveIds[i]), srcSpec.mMaterial);
                }
            }

            for (const LLUUID& rootId : chunkRoots)
            {
                U32 rootLocal = 0;
                size_t srcIdx = 0;
                for (size_t i = 0; i < slots.size(); ++i)
                {
                    if (slots[i].first == rootId)
                    {
                        rootLocal = slots[i].second;
                        srcIdx = i;
                        break;
                    }
                }
                if (LLViewerObject* rootObj = liveObj(rootId))
                {
                    rootLocal = rootObj->getLocalID();
                }
                if (needStage && rootLocal != 0 && rgn)
                {
                    sendMoveGroupPosition(rgn, rootLocal, chunk[srcIdx].mCentre);
                }
                outRootIds.push_back(rootId);
                if (rootLocal != 0)
                {
                    outRootLocalIds.push_back(rootLocal);
                }
            }
            if (needStage)
            {
                llcoro::suspendUntilTimeout(0.05f);
            }
        }
        return true;
    }

    void deRezObjects(const std::vector<LLUUID>& ids,
                      const std::vector<U32>& fallbackLocalIds = {},
                      LLViewerRegion* fallbackRgn = nullptr)
    {
        constexpr S32 MAX_OBJECTS_PER_PACKET = 254;
        std::vector<std::pair<LLViewerRegion*, U32>> targets;
        targets.reserve(ids.size() + fallbackLocalIds.size());
        std::set<U32> seenLocalIds;

        for (const LLUUID& id : ids)
        {
            LLViewerObject* o = liveObj(id);
            if (!o || !o->getRegion()) continue;
            const U32 lid = o->getLocalID();
            if (lid == 0 || !seenLocalIds.insert(lid).second) continue;
            targets.emplace_back(o->getRegion(), lid);
        }
        if (fallbackRgn)
        {
            for (U32 lid : fallbackLocalIds)
            {
                if (lid == 0 || !seenLocalIds.insert(lid).second) continue;
                targets.emplace_back(fallbackRgn, lid);
            }
        }
        if (targets.empty()) return;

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

        for (const auto& [rgn, lid] : targets)
        {
            if (openRgn && (rgn != openRgn || msg->isSendFull(nullptr) || inPacket >= MAX_OBJECTS_PER_PACKET))
            {
                msg->sendReliable(openRgn->getHost());
                openRgn = nullptr;
            }
            if (!openRgn) start(rgn);
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU32Fast(_PREHASH_ObjectLocalID, lid);
            ++inPacket;
        }
        if (openRgn) msg->sendReliable(openRgn->getHost());
    }

    bool isCandidateRoadObject(LLViewerObject* o)
    {
        if (!o || o->isDead() || o->getPCode() != LL_PCODE_VOLUME) return false;
        const LLVector3 scale = o->getScale();
        const bool deckSized = (scale.mV[VX] >= 0.65f && scale.mV[VY] >= 2.0f && scale.mV[VZ] <= 1.2f);
        const bool detailSized = (scale.mV[VX] >= 0.12f && scale.mV[VY] <= 1.8f && scale.mV[VZ] <= 2.6f);
        const bool cylDetailSized = (scale.mV[VX] <= 1.8f && scale.mV[VY] <= 1.8f && scale.mV[VZ] >= 0.12f);
        return deckSized || detailSized || cylDetailSized;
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
            if (props->mName == "Wolf Space Deck")
            {
                F32 gz = topMid.mV[VZ] - 1.f, wz = 20.f;
                const bool haveLand = landAtRegion(rgn, topMid.mV[VX], topMid.mV[VY], gz, wz);
                seg.kind = (haveLand && topMid.mV[VZ] < gz + 0.45f) ? WolfRoadsMath::SPAN_GROUND : WolfRoadsMath::SPAN_BRIDGE;
            }
            else
            {
                seg.kind = (props->mName == "Wolf Bridge Deck")   ? WolfRoadsMath::SPAN_BRIDGE
                         : (props->mName == "Wolf Tunnel Roadbed") ? WolfRoadsMath::SPAN_TUNNEL
                                                                   : WolfRoadsMath::SPAN_GROUND;
            }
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
            if (j.kind == WolfRoadsMath::JUNCTION_NONE) continue;
            const F32 platHalf = llmax(4.0f, j.plateauHalfM);
            candidateZones.push_back({ j, platHalf, platHalf + 12.0f });
        }

        // First check whether any existing owned road/bridge deck inside a junction plateau deviates from j.pos.z
        if (!candidateZones.empty())
        {
            std::vector<bool> zoneNeedsLevel(candidateZones.size(), false);
            for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
            {
                LLViewerObject* o = gObjectList.getObject(i);
                if (!o || o->isDead() || o->getRegion() != rgn || o->getPCode() != LL_PCODE_VOLUME) continue;
                if (!o->permYouOwner()) continue;
                const WolfObjectProps::Props* props = propsMgr.get(o->getID());
                if (!props || (props->mName != "Wolf Road Deck" && props->mName != "Wolf Bridge Deck")) continue;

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

            const bool isDeck = (props->mName == "Wolf Road Deck"
                                 || props->mName == "Wolf Bridge Deck"
                                 || props->mName == "Wolf Space Deck");
            const bool isJunctionPiece = (props->mName == "Wolf Road Junction"
                                          || props->mName == "Wolf Track Junction"
                                          || props->mName == "Wolf Space Junction");
            const bool isStreetlamp = (props->mName == "Wolf Streetlamp Pole"
                                       || props->mName == "Wolf Streetlamp"
                                       || props->mName == "Wolf Space Beacon");
            const bool isCircleVol = (o->getVolume()
                                      && (o->getVolume()->getParams().getProfileParams().getCurveType() & LL_PCODE_PROFILE_MASK) == LL_PCODE_PROFILE_CIRCLE);
            const bool isDetail = isTrimmableRoadDetailName(props->mName);
            const bool isHorizCylDetail = (props->mName == "Wolf Space Edge" && isCircleVol);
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
            const bool fullbright = te0 && (te0->getFullbright() != 0);
            const F32 glow = te0 ? te0->getGlow() : 0.f;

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
                rep.mFullbright = fullbright;
                rep.mGlow = glow;
                rep.mName = props->mName;
                ct.mReplacements.push_back(rep);
                toRemoveIds.insert(ct.mId);
                toRemove.push_back(std::move(ct));
                continue;
            }

            // Angularly trim existing curved DISC_SECTOR kerbs/parapets around new junction openings while keeping unaffected bend arcs
            if (isCircleVol && (props->mName == "Wolf Sidewalk Kerb" || props->mName == "Wolf Bridge Parapet"))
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
            const F32 segSpanM = isHorizCylDetail ? scale.mV[VZ] : scale.mV[VX];
            const F32 segWidthM = isHorizCylDetail ? scale.mV[VX] : scale.mV[VY];
            if (segSpanM < (isDeck ? 0.65f : 0.12f)) continue;

            const LLVector3 axisX = (isHorizCylDetail ? LLVector3::z_axis : LLVector3::x_axis) * rot;
            const LLVector3 upSlope = (isHorizCylDetail ? LLVector3::x_axis : LLVector3::z_axis) * rot;
            const LLVector3 kA = centre - axisX * (segSpanM * 0.5f);
            const LLVector3 kB = centre + axisX * (segSpanM * 0.5f);
            const CrossLevelZone* levelCz = matchingLevelZone(centre, axisX, segSpanM, kA, kB);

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
            if (props->mName == "Wolf Sidewalk Kerb" || (props->mName == "Wolf Bridge Parapet" && params.sidewalks))
            {
                // Determine outward lateral direction of this sidewalk/parapet away from its host road centerline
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
                const bool isPara = (props->mName == "Wolf Bridge Parapet");
                const WolfRoadsMath::Vec2 outShift = isPara ? WolfRoadsMath::Vec2(0.f, 0.f) : (outN * (scale.mV[VY] * 0.5f));
                const F32 trimSw = isPara ? 1.17f : scale.mV[VY];
                spans = WolfRoadsMath::trimKerbOuterEdgeAgainstJunctions(
                    scale.mV[VX],
                    { kA.mV[VX] + outShift.x, kA.mV[VY] + outShift.y },
                    { kB.mV[VX] + outShift.x, kB.mV[VY] + outShift.y },
                    { kA.mV[VX], kA.mV[VY] },
                    { kB.mV[VX], kB.mV[VY] },
                    trimSw,
                    nearJunctions,
                    params.sidewalks,
                    isPara ? 0.22f : 0.18f);
            }
            else
            {
                spans = WolfRoadsMath::trimIntervalAgainstJunctions(
                    segSpanM,
                    { kA.mV[VX], kA.mV[VY] },
                    { kB.mV[VX], kB.mV[VY] },
                    nearJunctions,
                    clearanceM,
                    isHorizCylDetail ? 0.22f : 0.25f,
                    segWidthM * 0.5f);
            }

            const bool trimmed = !(spans.size() == 1 && fabsf((spans[0].endM - spans[0].startM) - segSpanM) < 0.06f);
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
                else if (props->mName == "Wolf Bridge Parapet") topRelDeck = scale.mV[VZ] - ((params.style == WolfRoadsMath::STYLE_FARM_TRACK) ? 0.08f : 0.12f);
                else if (props->mName == "Wolf Track Crown") topRelDeck = 0.036f;
                else if (props->mName == "Wolf Track Verge") topRelDeck = 0.028f;
                else if (props->mName == "Wolf Track Rut") topRelDeck = 0.006f;
                else if (props->mName == "Wolf Road Marking" || props->mName == "Wolf Space Guide") topRelDeck = 0.024f;
                else topRelDeck = 0.f;
            }

            for (const WolfRoadsMath::SubSpan& sp : spans)
            {
                const F32 spLen = sp.endM - sp.startM;
                const S32 divs = (levelCz && !isHorizCylDetail) ? llmax(1, (S32)ceilf(spLen / 2.5f)) : 1;
                for (S32 d = 0; d < divs; ++d)
                {
                    const F32 s0 = sp.startM + spLen * ((F32)d / (F32)divs);
                    const F32 s1 = sp.startM + spLen * ((F32)(d + 1) / (F32)divs);
                    const LLVector3 pA = kA + axisX * s0;
                    const LLVector3 pB = kA + axisX * s1;

                    PrimSpec rep;
                    rep.mShape = isHorizCylDetail ? PrimSpec::SHAPE_CYLINDER : PrimSpec::SHAPE_BOX;
                    rep.mMaterial = mat;
                    rep.mColor = col;
                    rep.mTexture = tex;
                    rep.mRepeat = repUv;
                    rep.mRatioX = ratioX;
                    rep.mRatioY = ratioY;
                    rep.mShiny = shiny;
                    rep.mFullbright = fullbright;
                    rep.mGlow = glow;
                    rep.mName = props->mName;
                    rep.mNonColliding = isNonCollidingRoadDetailName(rep.mName);

                    if (levelCz && !isHorizCylDetail)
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
                        rep.mScale = isHorizCylDetail
                                         ? LLVector3(scale.mV[VX], scale.mV[VY], s1 - s0)
                                         : LLVector3(s1 - s0, scale.mV[VY], scale.mV[VZ]);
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
            for (const LLUUID& id : alive)
            {
                const WolfObjectProps::Props* sibProps = propsMgr.get(id);
                if (sibProps && isNonCollidingRoadDetailName(sibProps->mName))
                {
                    if (LLViewerObject* sibObj = liveObj(id))
                    {
                        applyNonCollidingPrimPhysics(sibObj, sibObj->getMaterial());
                    }
                }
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
            std::vector<U32> createdLids;
            std::vector<LLUUID> dummyRoots;
            std::vector<U32> dummyRootLids;
            created.reserve(existingReps.size());
            createdLids.reserve(existingReps.size());
            std::string dummyErr;
            if (!spawnAndLinkChunks(existingReps, regionId, desc, created, createdLids, dummyRoots, dummyRootLids, dummyErr, [](size_t, size_t) {})
                && !created.empty())
            {
                deRezObjects(created, createdLids, gAgent.getRegion());
            }
        }
    }

    bool tunnelCapChangeRetry(const LLSD& body, LLSD& answer, std::string& err)
    {
        for (S32 attempt = 0;; ++attempt)
        {
            if (WolfTunnels::capChange(body, answer, err)) return true;
            if (attempt >= 3 || err.find("one change at a time") == std::string::npos) return false;
            llcoro::suspendUntilTimeout(0.5f);
        }
    }

    bool isWolfRoadPartName(const std::string& name)
    {
        return name.rfind("Wolf Road", 0) == 0 || name.rfind("Wolf Bridge", 0) == 0
            || name.rfind("Wolf Space", 0) == 0 || name.rfind("Wolf Tunnel", 0) == 0
            || name.rfind("Wolf Sidewalk", 0) == 0 || name.rfind("Wolf Track", 0) == 0
            || name.rfind("Wolf Streetlamp", 0) == 0;
    }

    S32 countLoadedObstacles(LLViewerRegion* rgn, const WolfRoadsMath::Plan& plan, F32 widthM)
    {
        if (!rgn || !plan.valid || plan.segments.empty()) return 0;
        const F32 halfRoadW = widthM * 0.5f;
        const WolfObjectProps& propsMgr = WolfObjectProps::instance();
        S32 hits = 0;

        for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
        {
            LLViewerObject* o = gObjectList.getObject(i);
            if (!o || o->isDead() || o->getRegion() != rgn || o->getPCode() != LL_PCODE_VOLUME) continue;
            if (o->flagPhantom() || o->isAvatar() || o->isAttachment()) continue;

            const LLVector3 sc = o->getScale();
            if (sc.mV[VX] < 2.2f && sc.mV[VY] < 2.2f && sc.mV[VZ] < 2.2f) continue;

            if (const WolfObjectProps::Props* props = propsMgr.get(o->getID()))
            {
                if (isWolfRoadPartName(props->mName)) continue;
            }

            const LLVector3 c = o->getPositionRegion();
            const LLQuaternion rot = o->getRotationRegion();
            const LLQuaternion invRot = ~rot;
            const LLVector3 ax = LLVector3::x_axis * rot;
            const LLVector3 ay = LLVector3::y_axis * rot;
            const LLVector3 az = LLVector3::z_axis * rot;
            const F32 halfExtZ = 0.5f * (fabsf(ax.mV[VZ]) * sc.mV[VX]
                                         + fabsf(ay.mV[VZ]) * sc.mV[VY]
                                         + fabsf(az.mV[VZ]) * sc.mV[VZ]);
            const F32 objMinZ = c.mV[VZ] - halfExtZ;
            const F32 objMaxZ = c.mV[VZ] + halfExtZ;
            const F32 rObjXY = 0.5f * hypotf(sc.mV[VX], sc.mV[VY]);
            const F32 broadR = rObjXY + halfRoadW;

            bool blocked = false;
            for (const WolfRoadsMath::Segment& s : plan.segments)
            {
                if (s.kind == WolfRoadsMath::SPAN_TUNNEL) continue;
                const F32 segMinZ = llmin(s.a.z, s.b.z) - 0.3f;
                const F32 segMaxZ = llmax(s.a.z, s.b.z) + 3.5f;
                if (objMaxZ < segMinZ || objMinZ > segMaxZ) continue;

                const WolfRoadsMath::Vec2 ab(s.b.x - s.a.x, s.b.y - s.a.y);
                const F32 len2 = ab.lenSq();
                const F32 t = len2 > 1e-4f
                    ? WolfRoadsMath::clampf(((c.mV[VX] - s.a.x) * ab.x + (c.mV[VY] - s.a.y) * ab.y) / len2, 0.f, 1.f)
                    : 0.f;
                const F32 cx = s.a.x + t * ab.x;
                const F32 cy = s.a.y + t * ab.y;
                const F32 dx = c.mV[VX] - cx;
                const F32 dy = c.mV[VY] - cy;
                if (dx * dx + dy * dy > broadR * broadR) continue;

                const F32 cz = s.a.z + t * (s.b.z - s.a.z) + 1.2f;
                const LLVector3 loc = (LLVector3(cx, cy, cz) - c) * invRot;
                if (fabsf(loc.mV[VX]) <= sc.mV[VX] * 0.5f + halfRoadW
                    && fabsf(loc.mV[VY]) <= sc.mV[VY] * 0.5f + halfRoadW
                    && fabsf(loc.mV[VZ]) <= sc.mV[VZ] * 0.5f + 2.0f)
                {
                    blocked = true;
                    break;
                }
            }
            if (blocked) ++hits;
        }
        return hits;
    }

    std::vector<std::vector<LLVector3>> chunkRoutePoints(const std::function<void(const std::function<void(const WolfRoadsMath::Vec3&, F32)>&, const std::function<void()>&)>& emit)
    {
        std::vector<std::vector<LLVector3>> runs;
        std::vector<LLVector3> cur;
        F32 minX = 0.f, maxX = 0.f, minY = 0.f, maxY = 0.f;
        F32 runLen = 0.f;
        auto flush = [&]()
        {
            if (cur.size() >= 2) runs.push_back(std::move(cur));
            cur.clear();
            runLen = 0.f;
        };
        auto pushPt = [&](const WolfRoadsMath::Vec3& p, F32 offZ)
        {
            const LLVector3 targetPt(p.x, p.y, p.z + offZ);
            if (cur.empty())
            {
                minX = maxX = p.x;
                minY = maxY = p.y;
                cur.push_back(targetPt);
                return;
            }
            const F32 stepD = hypotf(p.x - cur.back().mV[VX], p.y - cur.back().mV[VY]);
            if (stepD <= 0.35f) return;

            const F32 nextMinX = llmin(minX, p.x), nextMaxX = llmax(maxX, p.x);
            const F32 nextMinY = llmin(minY, p.y), nextMaxY = llmax(maxY, p.y);
            if ((runLen + stepD > 260.f || (nextMaxX - nextMinX) > 280.f || (nextMaxY - nextMinY) > 280.f)
                && cur.size() >= 2)
            {
                const size_t keep = llmin(cur.size(), (size_t)8);
                std::vector<LLVector3> tail(cur.end() - keep, cur.end());
                flush();
                cur = std::move(tail);
                minX = maxX = cur[0].mV[VX];
                minY = maxY = cur[0].mV[VY];
                runLen = 0.f;
                for (size_t k = 1; k < cur.size(); ++k)
                {
                    minX = llmin(minX, cur[k].mV[VX]); maxX = llmax(maxX, cur[k].mV[VX]);
                    minY = llmin(minY, cur[k].mV[VY]); maxY = llmax(maxY, cur[k].mV[VY]);
                    runLen += hypotf(cur[k].mV[VX] - cur[k - 1].mV[VX], cur[k].mV[VY] - cur[k - 1].mV[VY]);
                }
            }
            minX = llmin(minX, p.x); maxX = llmax(maxX, p.x);
            minY = llmin(minY, p.y); maxY = llmax(maxY, p.y);
            runLen += stepD;
            cur.push_back(targetPt);
        };
        emit(pushPt, flush);
        flush();
        return runs;
    }

    std::vector<std::vector<LLVector3>> collectDeckRuns(const WolfRoadsMath::Plan& plan,
                                                      const WolfRoadsMath::Params& params,
                                                      bool includeTunnelsForOpenCut)
    {
        const F32 deckOffZ = (params.style == WolfRoadsMath::STYLE_FARM_TRACK) ? -0.12f : -0.18f;
        auto wantKind = [&](WolfRoadsMath::ESpanKind k) -> bool
        {
            return (k == WolfRoadsMath::SPAN_GROUND) || (includeTunnelsForOpenCut && k == WolfRoadsMath::SPAN_TUNNEL);
        };
        return chunkRoutePoints([&](const auto& pushPt, const auto& flush)
        {
            const size_t segN = plan.segments.size();
            for (size_t i = 0; i < segN; ++i)
            {
                const WolfRoadsMath::Segment& s = plan.segments[i];
                if (wantKind(s.kind))
                {
                    // Include up to 6 m under an adjacent shallow bridge abutment so descending bridge decks never intersect shore terrain
                    if (i > 0 && plan.segments[i - 1].kind == WolfRoadsMath::SPAN_BRIDGE)
                    {
                        const WolfRoadsMath::Segment& prev = plan.segments[i - 1];
                        const F32 frac = llmin(0.8f, 6.0f / llmax(0.5f, prev.lengthM));
                        const WolfRoadsMath::Vec3 abut = prev.b + (prev.a - prev.b) * frac;
                        pushPt(abut, deckOffZ);
                    }
                    pushPt(s.a, deckOffZ);
                    pushPt(s.b, deckOffZ);
                    if (i + 1 < segN && plan.segments[i + 1].kind == WolfRoadsMath::SPAN_BRIDGE)
                    {
                        const WolfRoadsMath::Segment& next = plan.segments[i + 1];
                        const F32 frac = llmin(0.8f, 6.0f / llmax(0.5f, next.lengthM));
                        const WolfRoadsMath::Vec3 abut = next.a + (next.b - next.a) * frac;
                        pushPt(abut, deckOffZ);
                    }
                }
                else
                {
                    flush();
                }
            }
        });
    }

    std::vector<std::vector<LLVector3>> collectCliffCutRuns(const WolfRoadsMath::Plan& plan,
                                                          const WolfRoadsMath::Params& params)
    {
        const F32 deckOffZ = (params.style == WolfRoadsMath::STYLE_FARM_TRACK) ? -0.12f : -0.18f;
        return chunkRoutePoints([&](const auto& pushPt, const auto& flush)
        {
            const size_t segN = plan.segments.size();
            for (size_t i = 0; i < segN; ++i)
            {
                const WolfRoadsMath::Segment& s = plan.segments[i];
                if (s.kind == WolfRoadsMath::SPAN_BRIDGE && s.needsCliffCut)
                {
                    WolfRoadsMath::Vec3 ptA = s.a;
                    WolfRoadsMath::Vec3 ptB = s.b;
                    const WolfRoadsMath::Vec3 d = (s.b - s.a) * (1.f / llmax(0.1f, s.lengthM));
                    if (i > 0 && plan.segments[i - 1].kind == WolfRoadsMath::SPAN_TUNNEL && s.lengthM > 1.2f)
                    {
                        ptA = s.a + d * 0.40f;
                    }
                    if (i + 1 < segN && plan.segments[i + 1].kind == WolfRoadsMath::SPAN_TUNNEL && s.lengthM > 1.2f)
                    {
                        ptB = s.b - d * 0.40f;
                    }
                    pushPt(ptA, deckOffZ);
                    pushPt(ptB, deckOffZ);
                }
                else
                {
                    flush();
                }
            }
        });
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
    mAirZSpin       = getChild<LLSpinCtrl>("roads_air_z");
    mUseMyHeightBtn = getChild<LLButton>("roads_use_my_height");
    mUseGroundBtn   = getChild<LLButton>("roads_use_ground");
    mSidewalksCheck = getChild<LLCheckBoxCtrl>("roads_sidewalks");
    mLightsCheck    = getChild<LLCheckBoxCtrl>("roads_lights");
    mTerraformCheck = getChild<LLCheckBoxCtrl>("roads_terraform");
    mMiddayCheck    = getChild<LLCheckBoxCtrl>("roads_midday");

    mUndoPtBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onUndoPoint(); });
    mClearBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onStartOver(); });
    mTopViewBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { lookDown(); });
    mUseMyHeightBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onUseMyHeight(); });
    mUseGroundBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onUseGround(); });
    mAskYesBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onConfirmYes(); });
    mAskNoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onConfirmNo(); });
    mUndoBuildBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onUndoLastRoad(); });
    mBuildBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onBuild(); });
    mMiddayCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onToggleMidday(); });

    for (LLUICtrl* c : std::initializer_list<LLUICtrl*>{
            mModeCombo, mStyleCombo, mWidthSpin, mMaxGradeSpin, mAirZSpin, mSidewalksCheck, mLightsCheck, mTerraformCheck })
    {
        c->setCommitCallback([this](LLUICtrl* ctrl, const LLSD&)
        {
            if (ctrl == mAirZSpin) mAirZAutoSet = false;
            onSettingChanged();
        });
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

    for (const char* other : { "build", "wolf_tunnels", "wolf_terraform", "wolf_track" })
    {
        if (LLFloaterReg::instanceVisible(other))
        {
            LLFloaterReg::hideInstance(other);
        }
    }

    if (!mMiddayCheck || mMiddayCheck->getValue().asBoolean())
    {
        applyMiddayMode();
    }

    LLViewerRegion* rgn = gAgent.getRegion();
    const LLUUID nowId = rgn ? rgn->getRegionID() : LLUUID::null;
    if (mRegionId != nowId)
    {
        mClicks.clear();
        mPlan = WolfRoadsMath::Plan();
        mObstacleCount = 0;
        mRegionId = nowId;
    }
    scanExistingRoads(rgn);
    mPlanDirty = true;
    keepPen();
    updateControls();
    if (WolfFarTerrain::instanceExists())
    {
        WolfFarTerrain::instance().idle();
    }
}

void WolfFloaterRoads::onClose(bool app_quitting)
{
    mPenWanted = false;
    mStartPending = false;
    if (!app_quitting)
    {
        giveCameraBack();
        restoreMiddayMode();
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

    if (mMiddayApplied && (!mMiddayCheck || mMiddayCheck->getValue().asBoolean()) && WolfGrid::isOnWolfTerritories())
    {
        LLEnvironment& env = LLEnvironment::instance();
        if (!env.getEnvironmentFixedSky(LLEnvironment::ENV_LOCAL) && !env.getEnvironmentDay(LLEnvironment::ENV_LOCAL))
        {
            applyMiddayMode();
        }
    }

    LLViewerRegion* rgn = gAgent.getRegion();
    const LLUUID nowId = rgn ? rgn->getRegionID() : LLUUID::null;
    if (nowId != mRegionId)
    {
        mClicks.clear();
        mPlan = WolfRoadsMath::Plan();
        mObstacleCount = 0;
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

F32 WolfFloaterRoads::currentAirAltitudeM() const
{
    return mAirZSpin ? llclamp(mAirZSpin->getValueF32(), 0.f, 4000.f) : 0.f;
}

bool WolfFloaterRoads::airModeActive() const
{
    return currentAirAltitudeM() > 0.05f;
}

void WolfFloaterRoads::applyMiddayMode()
{
    if (!WolfGrid::isOnWolfTerritories() || !RlvActions::canChangeEnvironment())
    {
        return;
    }

    LLEnvironment& env = LLEnvironment::instance();
    if (mMiddayApplied)
    {
        if (env.getEnvironmentFixedSky(LLEnvironment::ENV_LOCAL) || env.getEnvironmentDay(LLEnvironment::ENV_LOCAL))
        {
            return;
        }
    }
    else
    {
        mHadLocalEnv = env.hasEnvironment(LLEnvironment::ENV_LOCAL);
        mSavedSkyFixed = false;
        mSavedDay.reset();
        mSavedSky.reset();
        mSavedWater.reset();
        mAppliedMiddaySky.reset();
        if (mHadLocalEnv)
        {
            mSavedDay = env.getEnvironmentDay(LLEnvironment::ENV_LOCAL);
            mSavedDayLength = env.getEnvironmentDayLength(LLEnvironment::ENV_LOCAL);
            mSavedDayOffset = env.getEnvironmentDayOffset(LLEnvironment::ENV_LOCAL);
            mSavedSky = env.getEnvironmentFixedSky(LLEnvironment::ENV_LOCAL);
            mSavedWater = env.getEnvironmentFixedWater(LLEnvironment::ENV_LOCAL);
            mSavedSkyFixed = (env.getEnvironmentAnimateFlags(LLEnvironment::ENV_LOCAL) & LLEnvironment::DayInstance::NO_ANIMATE_SKY) != 0;
            if (!mSavedDay && !mSavedSky && !mSavedWater)
            {
                mHadLocalEnv = false;
            }
        }
    }

    LLSettingsSky::ptr_t sky;
#ifdef OPENSIM
    if (LLGridManager::getInstance()->isInOpenSim() && !env.isExtendedEnvironmentEnabled())
    {
        LLSD messages;
        sky = LLEnvironment::createSkyFromLegacyPreset(
            gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "windlight", "skies", "Midday.xml"), messages);
        if (!sky)
        {
            LL_WARNS("WolfRoads") << "Legacy windlight conversion failed for Midday, existing env unchanged." << LL_ENDL;
            return;
        }
    }
    else
#endif
    {
        sky = WolfMiddaySky::apply();
    }

    if (sky)
    {
        constexpr F32 CLEAR_BUILDER_DISTANCE_MULT = 0.8f; // EEP clear-air ~52 km range (llsettingssky.cpp:1230)
        if (sky->getDistanceMultiplier() > CLEAR_BUILDER_DISTANCE_MULT)
        {
            sky->setDistanceMultiplier(CLEAR_BUILDER_DISTANCE_MULT);
            sky->update();
        }
        env.setEnvironment(LLEnvironment::ENV_LOCAL, sky);
    }

    env.setSelectedEnvironment(LLEnvironment::ENV_LOCAL, LLEnvironment::TRANSITION_FAST);
    env.updateEnvironment(LLEnvironment::TRANSITION_FAST, true);
    mAppliedMiddaySky = sky;
    mMiddayApplied = true;
}

void WolfFloaterRoads::restoreMiddayMode()
{
    if (!mMiddayApplied)
    {
        return;
    }
    mMiddayApplied = false;

    LLEnvironment& env = LLEnvironment::instance();
    LLSettingsSky::ptr_t now = env.getEnvironmentFixedSky(LLEnvironment::ENV_LOCAL);
    const bool still_ours = !now
        || now == mAppliedMiddaySky
        || now == mSavedSky
        || WolfMiddaySky::isMidday(now);

    if (still_ours && RlvActions::canChangeEnvironment())
    {
        if (!mHadLocalEnv)
        {
            gPipeline.mReflectionMapManager.reset();
            env.clearEnvironment(LLEnvironment::ENV_LOCAL);
            env.setSelectedEnvironment(LLEnvironment::ENV_LOCAL, LLEnvironment::TRANSITION_INSTANT);
        }
        else if (mSavedDay && !mSavedSkyFixed)
        {
            env.setEnvironment(LLEnvironment::ENV_LOCAL, mSavedDay, mSavedDayLength, mSavedDayOffset);
            env.setSelectedEnvironment(LLEnvironment::ENV_LOCAL);
            env.updateEnvironment(LLEnvironment::TRANSITION_FAST, true);
        }
        else
        {
            env.setEnvironment(LLEnvironment::ENV_LOCAL, mSavedSky, mSavedWater);
            env.setSelectedEnvironment(LLEnvironment::ENV_LOCAL);
            env.updateEnvironment(LLEnvironment::TRANSITION_FAST, true);
        }
    }

    mHadLocalEnv = false;
    mSavedSkyFixed = false;
    mSavedDay.reset();
    mSavedSky.reset();
    mSavedWater.reset();
    mAppliedMiddaySky.reset();
}

void WolfFloaterRoads::onToggleMidday()
{
    if (!mMiddayCheck || mMiddayCheck->getValue().asBoolean())
    {
        applyMiddayMode();
    }
    else
    {
        restoreMiddayMode();
    }
}

F32 WolfFloaterRoads::avatarFootRegionZ() const
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return 22.f;
    const LLVector3 me = rgn->getPosRegionFromAgent(gAgent.getPositionAgent());
    const F32 footOff = isAgentAvatarValid() ? gAgentAvatarp->getPelvisToFoot() : 0.85f;
    const F32 rawZ = llclamp(me.mV[VZ] - footOff, 0.5f, 4000.f);
    return roundf(rawZ * 2.f) * 0.5f;
}

WolfRoadsMath::Params WolfFloaterRoads::readParams() const
{
    WolfRoadsMath::Params p;
    p.mode            = static_cast<WolfRoadsMath::EMode>(llclamp(mModeCombo->getValue().asInteger(), 0, 3));
    p.style           = static_cast<WolfRoadsMath::EStyle>(llclamp(mStyleCombo->getValue().asInteger(), 0, 5));
    p.widthM          = llclamp(mWidthSpin->getValueF32(), 3.f, 16.f);
    p.maxGrade        = llclamp(mMaxGradeSpin->getValueF32() * 0.01f, 0.06f, 0.30f);
    p.airAltitudeM    = currentAirAltitudeM();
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
        mObstacleCount = 0;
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
    mObstacleCount = mPlan.valid ? countLoadedObstacles(rgn, mPlan, p.widthM) : 0;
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
    mUseMyHeightBtn->setEnabled(wolf && !busy);
    mUseGroundBtn->setEnabled(wolf && !busy && currentAirAltitudeM() > 0.05f);

    for (LLUICtrl* c : std::initializer_list<LLUICtrl*>{
            mModeCombo, mStyleCombo, mWidthSpin, mMaxGradeSpin, mAirZSpin, mSidewalksCheck, mLightsCheck, mTerraformCheck })
    {
        c->setEnabled(wolf && !busy);
    }
    if (mMiddayCheck)
    {
        mMiddayCheck->setEnabled(wolf);
    }

    if (mClicks.empty())
    {
        mHint->setText(airModeActive()
                           ? llformat("1. Click on the ground where the road starts — it will ramp smoothly up to %.1f m.", currentAirAltitudeM())
                           : std::string("1. Click points on the ground to lay out your road across hills, rivers, or valleys."));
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
    if (mPlan.steepCount > 0 || mObstacleCount > 0)
    {
        if (mPlan.steepCount > 0)
        {
            line += llformat(" • Caution: %d steep stretch%s (shown in red)", mPlan.steepCount, mPlan.steepCount > 1 ? "es" : "");
        }
        if (mObstacleCount > 0)
        {
            line += llformat(" • Caution: crosses %d loaded object/building%s", mObstacleCount, mObstacleCount > 1 ? "s" : "");
        }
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
    F32 g = 20.f, wz = 20.f;
    if (!landAtRegion(rgn, c.mV[0], c.mV[1], g, wz))
    {
        g = rgn->getLand().resolveHeightRegion(c.mV[0], c.mV[1]);
    }
    const F32 focusZ = airModeActive() ? llmax(g, currentAirAltitudeM()) : g;
    const F32 h = TOP_VIEW_M;
    const LLVector3d focus = rgn->getPosGlobalFromRegion(LLVector3(c.mV[0], c.mV[1], focusZ));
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

bool WolfFloaterRoads::customSurface() const
{
    return true;
}

bool WolfFloaterRoads::pickSurface(S32 x, S32 y, LLVector3& out) const
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return false;
    const F32 w = rgn->getWidth();

    // Ground roads and the starting point of elevated roads always pick terrain (with far-terrain fallback).
    if (!airModeActive() || mClicks.empty())
    {
        return pickRoadGround(rgn, x, y, out);
    }

    const F32 zPlane = currentAirAltitudeM();
    const LLVector3 camPos = rgn->getPosRegionFromAgent(LLViewerCamera::getInstance()->getOrigin());
    if (std::isfinite(camPos.mV[VZ]) && camPos.mV[VZ] >= zPlane + 3.0f)
    {
        LLVector3d spot;
        if (gViewerWindow->mousePointOnPlaneGlobal(spot, x, y, rgn->getPosGlobalFromRegion(LLVector3(0.f, 0.f, zPlane)), LLVector3::z_axis))
        {
            const LLVector3 p = rgn->getPosRegionFromGlobal(spot);
            const F32 maxHorizDist = llmax(450.f, (camPos.mV[VZ] - zPlane) * 6.0f);
            if (std::isfinite(p.mV[VX]) && std::isfinite(p.mV[VY]) && std::isfinite(p.mV[VZ])
                && p.mV[VX] >= 0.f && p.mV[VY] >= 0.f && p.mV[VX] < w && p.mV[VY] < w
                && hypotf(p.mV[VX] - camPos.mV[VX], p.mV[VY] - camPos.mV[VY]) <= maxHorizDist)
            {
                out.set(p.mV[VX], p.mV[VY], zPlane);
                return true;
            }
        }
    }
    return pickRoadGround(rgn, x, y, out);
}

bool WolfFloaterRoads::surfaceZ(F32 x, F32 y, F32& z) const
{
    if (!mClicks.empty() && mPlan.valid && !mPlan.samples.empty())
    {
        F32 bestD2 = 24.f * 24.f;
        F32 bestZ = 0.f;
        bool matched = false;
        for (const WolfRoadsMath::Sample& sp : mPlan.samples)
        {
            const F32 dx = sp.pos.x - x;
            const F32 dy = sp.pos.y - y;
            const F32 d2 = dx * dx + dy * dy;
            if (d2 <= bestD2)
            {
                bestD2 = d2;
                bestZ = sp.pos.z;
                matched = true;
            }
        }
        if (matched)
        {
            z = bestZ;
            return true;
        }
    }
    if (!airModeActive())
    {
        F32 gz = 0.f, wz = 0.f;
        if (LLViewerRegion* rgn = gAgent.getRegion(); rgn && landAtRegion(rgn, x, y, gz, wz))
        {
            z = gz;
            return true;
        }
        return false;
    }
    if (LLViewerRegion* rgn = gAgent.getRegion(); rgn && !mClicks.empty() && hypotf(x - mClicks[0].mV[0], y - mClicks[0].mV[1]) <= 1.5f)
    {
        F32 gz = 20.f, wz = 10.f;
        if (landAtRegion(rgn, x, y, gz, wz))
        {
            z = (gz < wz + 0.25f) ? (wz + 3.5f) : (gz + 0.08f);
            return true;
        }
    }
    z = currentAirAltitudeM();
    return true;
}

F32 WolfFloaterRoads::planeHeight() const
{
    if (airModeActive() && !mClicks.empty()) return currentAirAltitudeM();
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return 22.f;
    if (!mClicks.empty())
    {
        F32 gz = 0.f, wz = 0.f;
        if (landAtRegion(rgn, mClicks.back().mV[0], mClicks.back().mV[1], gz, wz)) return gz;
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
    if (customSurface() && !mClicks.empty()) return llformat("Click inside your region to extend the road (altitude %.1f m).", currentAirAltitudeM());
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
    if (mClicks.empty())
    {
        return customSurface()
                   ? llformat("Click on the ground to start your Space Road (ramps smoothly up to %.1f m).", currentAirAltitudeM())
                   : std::string("Click anywhere on the land to start the road (Ctrl+click a segment to insert a bend).");
    }
    if (mClicks.size() == 1) return "Click where the road goes next.";
    return "Click to extend road • Drag a marker to adjust • Ctrl+click to remove or insert.";
}

void WolfFloaterRoads::renderRouteExtras(LLViewerRegion* rgn)
{
    if (!rgn || !mPlan.valid || mPlan.segments.empty()) return;
    const WolfRoadsMath::Params params = readParams();
    const bool isSpace = (params.style == WolfRoadsMath::STYLE_SPACE_ROAD);
    const F32 halfW = params.widthM * 0.5f;
    auto A = [rgn](const LLVector3& p) { return rgn->getPosAgentFromRegion(p); };

    LLGLEnable blend(GL_BLEND);
    gGL.setSceneBlendType(LLRender::BT_ALPHA);
    LLGLDisable cull(GL_CULL_FACE);

    // Translucent ribbon deck fill
    gGL.begin(LLRender::TRIANGLES);
    for (const WolfRoadsMath::Segment& s : mPlan.segments)
    {
        if (s.steep)                   gGL.color4f(0.95f, 0.22f, 0.18f, 0.48f);
        else if (isSpace)              gGL.color4f(0.14f, 0.22f, 0.36f, 0.50f);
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

    // Crisp shoulder rails, bridge piers / space supports, and tunnel arch hoops
    gGL.setLineWidth(isSpace ? 3.5f : 2.5f);
    gGL.begin(LLRender::LINES);
    for (const WolfRoadsMath::Segment& s : mPlan.segments)
    {
        if (s.steep)                   gGL.color4f(1.0f, 0.28f, 0.22f, 0.95f);
        else if (isSpace)              gGL.color4f(0.20f, 0.94f, 1.00f, 0.98f);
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

        if (isSpace)
        {
            gGL.color4f(0.14f, 0.78f, 1.0f, 0.72f);
            const LLVector3 aM = A(LLVector3(s.a.x, s.a.y, s.a.z) + lift);
            const LLVector3 bM = A(LLVector3(s.b.x, s.b.y, s.b.z) + lift);
            gGL.vertex3fv(aM.mV); gGL.vertex3fv(bM.mV);
        }

        if (s.kind == WolfRoadsMath::SPAN_BRIDGE && s.needsPierEnd)
        {
            if (isSpace && s.floatingPod)
            {
                gGL.color4f(0.22f, 0.95f, 1.0f, 0.95f);
                const F32 wingOff = llmax(1.1f, halfW * 0.70f);
                for (F32 side : { -1.f, 1.f })
                {
                    const LLVector3 topP(s.b.x + right.mV[VX] * (side * wingOff),
                                         s.b.y + right.mV[VY] * (side * wingOff),
                                         s.b.z - 0.3f);
                    const LLVector3 botP(topP.mV[VX], topP.mV[VY], s.b.z - 2.1f);
                    gGL.vertex3fv(A(topP).mV);
                    gGL.vertex3fv(A(botP).mV);
                    for (S32 k = 0; k < 8; ++k)
                    {
                        const F32 ang0 = (F32)k * F_TWO_PI / 8.f;
                        const F32 ang1 = (F32)(k + 1) * F_TWO_PI / 8.f;
                        const LLVector3 r0(cosf(ang0) * 0.7f, sinf(ang0) * 0.7f, 0.f);
                        const LLVector3 r1(cosf(ang1) * 0.7f, sinf(ang1) * 0.7f, 0.f);
                        gGL.vertex3fv(A(botP + r0).mV);
                        gGL.vertex3fv(A(botP + r1).mV);
                    }
                }
            }
            else if (isSpace)
            {
                gGL.color4f(0.22f, 0.95f, 1.0f, 0.92f);
                const F32 topOff = llmax(0.95f, halfW * 0.72f);
                const F32 botOff = llmax(0.35f, halfW * 0.28f);
                for (F32 side : { -1.f, 1.f })
                {
                    const LLVector3 topP(s.b.x + right.mV[VX] * (side * topOff), s.b.y + right.mV[VY] * (side * topOff), s.b.z - 0.3f);
                    const LLVector3 botP(s.b.x + right.mV[VX] * (side * botOff), s.b.y + right.mV[VY] * (side * botOff), s.pierBottomZ);
                    gGL.vertex3fv(A(topP).mV); gGL.vertex3fv(A(botP).mV);
                }
            }
            else
            {
                gGL.color4f(0.95f, 0.72f, 0.24f, 0.9f);
                const LLVector3 pTop = A(LLVector3(s.b.x, s.b.y, s.b.z));
                const LLVector3 pBot = A(LLVector3(s.b.x, s.b.y, s.pierBottomZ));
                gGL.vertex3fv(pTop.mV); gGL.vertex3fv(pBot.mV);
            }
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

    // Subtle vertical drop guides from elevated waypoints to terrain so sky-to-ground alignment is clear
    if (airModeActive() && mClicks.size() >= 2)
    {
        gGL.color4f(0.25f, 0.92f, 1.0f, 0.45f);
        for (size_t k = 1; k < mClicks.size(); ++k)
        {
            F32 airZ = 0.f;
            if (!surfaceZ(mClicks[k].mV[0], mClicks[k].mV[1], airZ)) continue;
            F32 groundZ = 0.f, waterZ = 0.f;
            if (!landAtRegion(rgn, mClicks[k].mV[0], mClicks[k].mV[1], groundZ, waterZ))
            {
                groundZ = rgn->getLand().resolveHeightRegion(mClicks[k].mV[0], mClicks[k].mV[1]);
            }
            const F32 clearM = airZ - groundZ;
            if (clearM < 0.5f || clearM > 160.f) continue;
            const LLVector3 topA = A(LLVector3(mClicks[k].mV[0], mClicks[k].mV[1], airZ));
            const LLVector3 botA = A(LLVector3(mClicks[k].mV[0], mClicks[k].mV[1], groundZ + 0.08f));
            gGL.vertex3fv(topA.mV); gGL.vertex3fv(botA.mV);
            gGL.vertex3fv((botA + LLVector3(-0.8f, 0.f, 0.f)).mV); gGL.vertex3fv((botA + LLVector3(0.8f, 0.f, 0.f)).mV);
            gGL.vertex3fv((botA + LLVector3(0.f, -0.8f, 0.f)).mV); gGL.vertex3fv((botA + LLVector3(0.f, 0.8f, 0.f)).mV);
        }
    }
    gGL.end();
    gGL.setLineWidth(1.f);
}

void WolfFloaterRoads::drawRouteExtras(LLViewerRegion* rgn)
{
    if (!rgn || !mPlan.valid || mPlan.segments.empty()) return;
    const bool isSpace = (readParams().style == WolfRoadsMath::STYLE_SPACE_ROAD);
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
        else if (isSpace)
        {
            tag = s.floatingPod ? "Space Thruster" : "Space Pylon";
            col = LLColor4(0.32f, 0.95f, 1.0f, 1.f);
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
    const S32 newStyle = llclamp(mStyleCombo->getValue().asInteger(), 0, 5);
    if (newStyle == (S32)WolfRoadsMath::STYLE_FARM_TRACK && mLastStyle != newStyle)
    {
        mSidewalksCheck->set(false);
        mLightsCheck->set(false);
        if (fabsf(mWidthSpin->getValueF32() - 6.5f) < 0.15f)
        {
            mWidthSpin->set(3.5f);
        }
    }
    else if (newStyle == (S32)WolfRoadsMath::STYLE_SPACE_ROAD && mLastStyle != newStyle)
    {
        mLightsCheck->set(true);
        if (mWidthSpin->getValueF32() <= 3.8f)
        {
            mWidthSpin->set(6.5f);
        }
        if (currentAirAltitudeM() <= 0.05f)
        {
            LLViewerRegion* rgn = gAgent.getRegion();
            const F32 footZ = avatarFootRegionZ();
            F32 surfZ = 20.f;
            if (rgn)
            {
                const LLVector3 me = rgn->getPosRegionFromAgent(gAgent.getPositionAgent());
                F32 gz = 20.f, wz = 20.f;
                if (landAtRegion(rgn, me.mV[VX], me.mV[VY], gz, wz))
                {
                    surfZ = llmax(gz, wz);
                }
            }
            const F32 defAirZ = (footZ > surfZ + 2.5f) ? footZ : roundf((surfZ + 12.0f) * 2.f) * 0.5f;
            if (mAirZSpin)
            {
                mAirZSpin->setValue(llclamp(defAirZ, 0.5f, 4000.f));
                mAirZAutoSet = true;
            }
        }
        if (mCamSaved && !gAgentCamera.getFocusOnAvatar()
            && (gAgentCamera.getFocusTargetGlobal() - mCamFocusSet).magVecSquared() < 0.01)
        {
            lookDown();
        }
    }
    else if (mLastStyle == (S32)WolfRoadsMath::STYLE_SPACE_ROAD && newStyle != mLastStyle && mAirZAutoSet)
    {
        if (mAirZSpin) mAirZSpin->setValue(0.f);
        mAirZAutoSet = false;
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

void WolfFloaterRoads::onUseMyHeight()
{
    if (mBuilding || mUndoing || !mAirZSpin) return;
    const F32 footZ = avatarFootRegionZ();
    mAirZSpin->setValue(footZ);
    mAirZAutoSet = false;
    mPlanDirty = true;
    replan();
    if (mCamSaved && !gAgentCamera.getFocusOnAvatar()
        && (gAgentCamera.getFocusTargetGlobal() - mCamFocusSet).magVecSquared() < 0.01)
    {
        lookDown();
    }
    setStatus(llformat("Deck altitude set to %.1f m (your height).", footZ), false);
}

void WolfFloaterRoads::onUseGround()
{
    if (mBuilding || mUndoing || !mAirZSpin) return;
    mAirZSpin->setValue(0.f);
    mAirZAutoSet = false;
    mPlanDirty = true;
    replan();
    if (mCamSaved && !gAgentCamera.getFocusOnAvatar()
        && (gAgentCamera.getFocusTargetGlobal() - mCamFocusSet).magVecSquared() < 0.01)
    {
        lookDown();
    }
    setStatus("Deck altitude reset to terrain height.", false);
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
                for (const LLUUID& nid : newRoots)
                {
                    if (LLViewerObject* o = liveObj(nid))
                    {
                        if (o->getLocalID() != 0) rec.mRootLocalIds.push_back(o->getLocalID());
                    }
                }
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
    bool anyTerraformBlocked = false;
    const bool isFarm = (params.style == WolfRoadsMath::STYLE_FARM_TRACK);
    const F32 deckOffZ = isFarm ? -0.12f : -0.18f;
    if (params.terraformGround || needOpenGorgeCut)
    {
        const auto runs = collectDeckRuns(plan, params, needOpenGorgeCut);
        const auto cliffRuns = (params.terraformGround && !needOpenGorgeCut)
                                   ? collectCliffCutRuns(plan, params)
                                   : std::vector<std::vector<LLVector3>>{};
        if (!runs.empty() || !cliffRuns.empty())
        {
            const F32 roadFlatW = params.widthM + (params.sidewalks ? 3.6f : (isFarm ? 1.2f : 1.6f));
            const F32 roadShoulder = isFarm ? 3.2f : llclamp(roadFlatW * 0.75f, 4.5f, 9.0f);
            std::vector<WolfTerraform::DeckCeilingSeg> ceilingSegs;
            std::vector<WolfTerraform::PortalGuard> portalGuards;
            ceilingSegs.reserve(plan.segments.size() + plan.junctions.size());
            for (const WolfRoadsMath::Segment& s : plan.segments)
            {
                if (s.kind == WolfRoadsMath::SPAN_TUNNEL && !needOpenGorgeCut)
                {
                    if (s.tunnelStartPortal)
                    {
                        portalGuards.push_back({ s.a.x, s.a.y, cosf(s.yawRad), sinf(s.yawRad), params.widthM * 0.5f + 2.5f });
                    }
                    if (s.tunnelEndPortal)
                    {
                        portalGuards.push_back({ s.b.x, s.b.y, -cosf(s.yawRad), -sinf(s.yawRad), params.widthM * 0.5f + 2.5f });
                    }
                    continue;
                }
                ceilingSegs.push_back({ s.a.x, s.a.y, s.a.z + deckOffZ, s.b.x, s.b.y, s.b.z + deckOffZ, roadFlatW * 0.5f });
            }
            for (const WolfRoadsMath::Junction& j : plan.junctions)
            {
                ceilingSegs.push_back({ j.pos.x - j.crossDir.x * 2.f, j.pos.y - j.crossDir.y * 2.f, j.pos.z + deckOffZ,
                                        j.pos.x + j.crossDir.x * 2.f, j.pos.y + j.crossDir.y * 2.f, j.pos.z + deckOffZ,
                                        j.plateauHalfM });
            }

            const size_t totalSteps = runs.size() + cliffRuns.size();
            size_t stepIdx = 0;
            auto applyTerraformRunList = [&](const std::vector<std::vector<LLVector3>>& runList, bool cutOnly, const char* label) -> bool
            {
                for (size_t r = 0; r < runList.size(); ++r)
                {
                    ++stepIdx;
                    if (!sameRegion(regionId))
                    {
                        finishFail("You left the region while grading the roadbed.");
                        return false;
                    }
                    while (WolfTerraform::Jobs::instance().busy())
                    {
                        llcoro::suspendUntilTimeout(0.12f);
                    }

                    WolfTerraform::Plan tplan = WolfTerraform::makeRoadDeckPlan(
                        runList[r], roadFlatW, roadShoulder, ceilingSegs, cutOnly, portalGuards);
                    if (!tplan.mError.empty() || tplan.mRuns.empty()) continue;

                    showWork(llformat("Step 1 of 3: %s (%d of %d)...", label, (S32)stepIdx, (S32)totalSteps),
                             0.08f + 0.14f * (F32)(stepIdx - 1) / (F32)llmax((size_t)1, totalSteps));
                    std::string why;
                    if (!WolfTerraform::Jobs::instance().apply(tplan, why))
                    {
                        finishFail("Terrain grading stopped: " + why);
                        return false;
                    }
                    while (WolfTerraform::Jobs::instance().busy())
                    {
                        llcoro::suspendUntilTimeout(0.15f);
                    }
                    if (WolfTerraform::Jobs::instance().lastOk())
                    {
                        ++rec.mTerraformSteps;
                    }
                    else
                    {
                        anyTerraformBlocked = true;
                    }
                }
                return true;
            };

            if (!applyTerraformRunList(runs, false, "grading roadbed")) return;
            if (!applyTerraformRunList(cliffRuns, true, "clearing cliff edges")) return;
        }

        // Level terrain slightly below flattened ground junctions so terrain humps never poke through crossroads
        if (params.terraformGround
            && !(params.style == WolfRoadsMath::STYLE_SPACE_ROAD && params.airAltitudeM > 0.05f)
            && !plan.junctions.empty())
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
                tpLvl.levelHeight = j.pos.z + deckOffZ;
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
                    else
                    {
                        anyTerraformBlocked = true;
                    }
                }
            }
        }
    }

    // Only if terraform could not grade terrain (e.g. non-terraform mode or parcel restrictions) left ground
    // above any SPAN_GROUND vertex, lift smoothly with grade limiting so zero sharp /\ humps appear.
    if ((!params.terraformGround || anyTerraformBlocked) && gAgent.getRegion() && !plan.segments.empty())
    {
        LLViewerRegion* rgnNow = gAgent.getRegion();
        const size_t segCount = plan.segments.size();
        const size_t vertCount = segCount + 1;
        std::vector<F32> vZ(vertCount, 0.f);
        std::vector<bool> pinnedV(vertCount, false);
        bool anyRaised = false;

        for (size_t v = 0; v < vertCount; ++v)
        {
            const WolfRoadsMath::Vec3& pt = (v < segCount) ? plan.segments[v].a : plan.segments[v - 1].b;
            vZ[v] = pt.z;
            const bool touchesNonGround = (v > 0 && plan.segments[v - 1].kind != WolfRoadsMath::SPAN_GROUND)
                                       || (v < segCount && plan.segments[v].kind != WolfRoadsMath::SPAN_GROUND);
            if (touchesNonGround)
            {
                pinnedV[v] = true;
                continue;
            }
            if (WolfRoadsMath::isPointInJunctionCorridor({ pt.x, pt.y }, plan.junctions, 2.0f)) continue;
            F32 gz = pt.z - 0.08f, wz = 20.f;
            if (landAtRegion(rgnNow, pt.x, pt.y, gz, wz))
            {
                const F32 minClear = gz + (params.style == WolfRoadsMath::STYLE_FARM_TRACK ? 0.036f : 0.05f);
                if (minClear > vZ[v] + 0.02f)
                {
                    vZ[v] = minClear;
                    anyRaised = true;
                }
            }
        }
        if (anyRaised)
        {
            const F32 maxG = llmax(0.04f, params.maxGrade);
            for (int pass = 0; pass < 4; ++pass)
            {
                for (size_t v = 1; v < vertCount; ++v)
                {
                    if (pinnedV[v]) continue;
                    const F32 ds = llmax(0.1f, plan.segments[v - 1].lengthM);
                    vZ[v] = llmax(vZ[v], vZ[v - 1] - ds * maxG);
                }
                for (size_t v = vertCount - 1; v-- > 0;)
                {
                    if (pinnedV[v]) continue;
                    const F32 ds = llmax(0.1f, plan.segments[v].lengthM);
                    vZ[v] = llmax(vZ[v], vZ[v + 1] - ds * maxG);
                }
            }
            for (size_t i = 0; i < segCount; ++i)
            {
                WolfRoadsMath::Segment& s = plan.segments[i];
                s.a.z = vZ[i];
                s.b.z = vZ[i + 1];
                if (s.kind != WolfRoadsMath::SPAN_GROUND) continue;
                const WolfRoadsMath::Vec2 dv{ s.b.x - s.a.x, s.b.y - s.a.y };
                const float horiz = llmax(0.05f, dv.len());
                const float dz = s.b.z - s.a.z;
                s.lengthM = std::sqrt(horiz * horiz + dz * dz);
                s.pitchRad = std::atan2(dz, horiz);
                s.grade = std::fabs(dz) / horiz;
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
            if (!tunnelCapChangeRetry(LLSD().with("op", "add").with("tunnel", tunnel), answer, err))
            {
                for (S32 id : rec.mTunnelBoxIds)
                {
                    LLSD a2;
                    std::string e2;
                    tunnelCapChangeRetry(LLSD().with("op", "remove").with("id", id), a2, e2);
                    llcoro::suspendUntilTimeout(0.15f);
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
            if (k + 1 < boxes.size())
            {
                llcoro::suspendUntilTimeout(0.15f);
            }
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
    std::vector<U32> allCreatedLocalIds;
    allCreated.reserve(specs.size());
    allCreatedLocalIds.reserve(specs.size());

    {
        std::string err;
        const bool ok = spawnAndLinkChunks(
            specs, regionId, desc, allCreated, allCreatedLocalIds, rec.mRootIds, rec.mRootLocalIds, err,
            [&showWork](size_t done, size_t total)
            {
                showWork(llformat("Step 3 of 3: laying road, bridges & tunnels (%d of %d parts)...",
                                  (S32)done, (S32)total),
                         0.45f + 0.49f * (F32)done / (F32)llmax((size_t)1, total));
            });
        if (!ok)
        {
            if (!allCreated.empty() || !allCreatedLocalIds.empty())
            {
                deRezObjects(allCreated, allCreatedLocalIds, gAgent.getRegion());
            }
            for (S32 id : rec.mTunnelBoxIds)
            {
                LLSD a2;
                std::string e2;
                tunnelCapChangeRetry(LLSD().with("op", "remove").with("id", id), a2, e2);
                llcoro::suspendUntilTimeout(0.15f);
            }
            finishFail(err);
            return;
        }
    }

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

    if (!rec.mRootIds.empty() || !rec.mRootLocalIds.empty())
    {
        showWork("Moving road, bridge & tunnel parts to Trash...", 0.25f);
        deRezObjects(rec.mRootIds, rec.mRootLocalIds, gAgent.getRegion());
        llcoro::suspendUntilTimeout(0.35f);
    }

    if (!rec.mTunnelBoxIds.empty())
    {
        showWork("Closing tunnel cutouts...", 0.55f);
        for (size_t k = 0; k < rec.mTunnelBoxIds.size(); ++k)
        {
            LLSD ans;
            std::string err;
            tunnelCapChangeRetry(LLSD().with("op", "remove").with("id", rec.mTunnelBoxIds[k]), ans, err);
            if (k + 1 < rec.mTunnelBoxIds.size())
            {
                llcoro::suspendUntilTimeout(0.15f);
            }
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
