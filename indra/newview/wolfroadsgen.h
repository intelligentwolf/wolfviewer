/**
 * @file wolfroadsgen.h
 * @brief WolfViewer: thin LGPL-2.1 adapter bridging road prim layout & tunnel cutouts to optional WolfCore.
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

#include <cstddef>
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
    inline const LLUUID& imgWhite()
    {
        static const LLUUID id("5748decc-f629-461c-9a36-a35a221fe21f");
        return id;
    }
    inline const LLUUID& texFarmGrass()
    {
        static const LLUUID id("abb783e6-3e93-26c0-248a-247666855da3");
        return id;
    }
    inline const LLUUID& texFarmGravel()
    {
        static const LLUUID id("00000000-0000-2222-3333-100000001014");
        return id;
    }
    inline const LLUUID& texFarmWood()
    {
        static const LLUUID id("00000000-0000-2222-3333-100000001043");
        return id;
    }
    inline const LLUUID& texFarmStone()
    {
        static const LLUUID id("00000000-0000-2222-3333-100000001028");
        return id;
    }

    inline const LLUUID& textureForSlot(int32_t slot)
    {
        switch (slot)
        {
        case 1: return texFarmGrass();
        case 2: return texFarmGravel();
        case 3: return texFarmWood();
        case 4: return texFarmStone();
        default: return imgWhite();
        }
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
        bool mNonColliding = false;
        std::string mName = "Wolf Road";
    };

    struct CutoutBoxSpec
    {
        LLVector3 mCentre;
        LLVector3 mSize;
        F32 mYawDeg = 0.f;
    };

    inline bool isDeckName(const std::string& name)
    {
        const auto* rd = WolfRoadsMath::api();
        return (rd && rd->is_deck_name) ? (rd->is_deck_name(name.c_str()) != 0u) : false;
    }

    inline bool isTrimmableRoadDetailName(const std::string& name)
    {
        const auto* rd = WolfRoadsMath::api();
        return (rd && rd->is_trimmable_detail_name) ? (rd->is_trimmable_detail_name(name.c_str()) != 0u) : false;
    }

    inline bool isNonCollidingRoadDetailName(const std::string& name)
    {
        const auto* rd = WolfRoadsMath::api();
        if (rd && rd->struct_size >= offsetof(WolfCoreRoadsApi, is_non_colliding_detail_name) + sizeof(rd->is_non_colliding_detail_name)
            && rd->is_non_colliding_detail_name)
        {
            return rd->is_non_colliding_detail_name(name.c_str()) != 0u;
        }
        return name == "Wolf Road Marking"
            || name == "Wolf Space Guide"
            || name == "Wolf Track Crown"
            || name == "Wolf Track Verge"
            || name == "Wolf Track Rut";
    }

    inline WolfCoreRoadPrim toCPrim(const PrimSpec& p)
    {
        WolfCoreRoadPrim cp{};
        cp.shape = static_cast<int32_t>(p.mShape);
        cp.cx = p.mCentre.mV[VX]; cp.cy = p.mCentre.mV[VY]; cp.cz = p.mCentre.mV[VZ];
        cp.sx = p.mScale.mV[VX];  cp.sy = p.mScale.mV[VY];  cp.sz = p.mScale.mV[VZ];
        cp.qx = p.mRot.mQ[VX]; cp.qy = p.mRot.mQ[VY]; cp.qz = p.mRot.mQ[VZ]; cp.qw = p.mRot.mQ[VW];
        cp.material = p.mMaterial;
        cp.shiny = p.mShiny;
        cp.fullbright = p.mFullbright ? 1u : 0u;
        cp.is_light = p.mLight ? 1u : 0u;
        cp.hollow = p.mHollow;
        cp.begin_s = p.mBeginS; cp.end_s = p.mEndS;
        cp.ratio_x = p.mRatioX; cp.ratio_y = p.mRatioY;
        cp.cr = p.mColor.mV[0]; cp.cg = p.mColor.mV[1]; cp.cb = p.mColor.mV[2]; cp.ca = p.mColor.mV[3];
        cp.glow = p.mGlow;
        cp.rep_x = p.mRepeat.mV[VX]; cp.rep_y = p.mRepeat.mV[VY];
        cp.lcr = p.mLightColor.mV[0]; cp.lcg = p.mLightColor.mV[1]; cp.lcb = p.mLightColor.mV[2]; cp.lca = p.mLightColor.mV[3];
        cp.light_radius = p.mLightRadius;
        cp.light_intensity = p.mLightIntensity;
        std::snprintf(cp.name, sizeof(cp.name), "%s", p.mName.c_str());
        return cp;
    }

    inline std::vector<PrimSpec> generatePrims(
        const WolfRoadsMath::Plan& plan,
        const WolfRoadsMath::Params& params,
        const std::vector<WolfRoadsMath::ExistingRoadSeg>& existingRoads = {})
    {
        std::vector<PrimSpec> out;
        const auto* rd = WolfRoadsMath::api();
        if (!rd || !rd->generate_prims || !plan.valid) return out;
        std::vector<WolfCoreRoadSample> csam(plan.samples.size());
        for (size_t i = 0; i < plan.samples.size(); ++i)
        {
            const auto& s = plan.samples[i];
            csam[i] = { s.pos.x, s.pos.y, s.pos.z, s.groundZ, s.waterZ, s.s, s.dir.x, s.dir.y, static_cast<int32_t>(s.kind), static_cast<uint8_t>(s.steep ? 1 : 0), {} };
        }
        std::vector<WolfCoreRoadSegment> cseg(plan.segments.size());
        for (size_t i = 0; i < plan.segments.size(); ++i) cseg[i] = WolfRoadsMath::toCSegment(plan.segments[i]);
        const auto cj = WolfRoadsMath::toCJunctions(plan.junctions);
        const auto cp = WolfRoadsMath::toCParams(params);
        const auto cex = WolfRoadsMath::toCExisting(existingRoads);
        auto sink = +[](const WolfCoreRoadPrim* prims, uint32_t count, void* user) {
            auto* vec = static_cast<std::vector<PrimSpec>*>(user);
            vec->resize(count);
            for (uint32_t i = 0; i < count; ++i)
            {
                const auto& c = prims[i];
                PrimSpec p;
                p.mShape = static_cast<PrimSpec::EShape>(c.shape);
                p.mCentre.set(c.cx, c.cy, c.cz);
                p.mScale.set(c.sx, c.sy, c.sz);
                p.mRot.set(c.qx, c.qy, c.qz, c.qw);
                p.mMaterial = c.material;
                p.mShiny = c.shiny;
                p.mFullbright = c.fullbright != 0u;
                p.mLight = c.is_light != 0u;
                p.mHollow = c.hollow;
                p.mBeginS = c.begin_s; p.mEndS = c.end_s;
                p.mRatioX = c.ratio_x; p.mRatioY = c.ratio_y;
                p.mColor.set(c.cr, c.cg, c.cb, c.ca);
                p.mTexture = textureForSlot(c.tex_slot);
                p.mGlow = c.glow;
                p.mRepeat.setVec(c.rep_x, c.rep_y);
                p.mLightColor.set(c.lcr, c.lcg, c.lcb, c.lca);
                p.mLightRadius = c.light_radius;
                p.mLightIntensity = c.light_intensity;
                p.mName = c.name;
                p.mNonColliding = isNonCollidingRoadDetailName(p.mName);
                (*vec)[i] = std::move(p);
            }
        };
        rd->generate_prims(
            csam.empty() ? nullptr : csam.data(), static_cast<uint32_t>(csam.size()),
            cseg.empty() ? nullptr : cseg.data(), static_cast<uint32_t>(cseg.size()),
            cj.empty() ? nullptr : cj.data(), static_cast<uint32_t>(cj.size()),
            &cp,
            cex.empty() ? nullptr : cex.data(), static_cast<uint32_t>(cex.size()),
            sink, &out);
        return out;
    }

    inline std::vector<CutoutBoxSpec> collectTunnelCutouts(const WolfRoadsMath::Plan& plan, float widthM, float tunnelHeightM)
    {
        std::vector<CutoutBoxSpec> out;
        const auto* rd = WolfRoadsMath::api();
        if (!rd || !rd->collect_tunnel_cutouts || plan.segments.empty()) return out;
        std::vector<WolfCoreRoadSegment> cseg(plan.segments.size());
        for (size_t i = 0; i < plan.segments.size(); ++i) cseg[i] = WolfRoadsMath::toCSegment(plan.segments[i]);
        auto sink = +[](const WolfCoreRoadCutout* boxes, uint32_t count, void* user) {
            auto* vec = static_cast<std::vector<CutoutBoxSpec>*>(user);
            vec->resize(count);
            for (uint32_t i = 0; i < count; ++i)
            {
                (*vec)[i].mCentre.set(boxes[i].cx, boxes[i].cy, boxes[i].cz);
                (*vec)[i].mSize.set(boxes[i].sx, boxes[i].sy, boxes[i].sz);
                (*vec)[i].mYawDeg = boxes[i].yaw_deg;
            }
        };
        rd->collect_tunnel_cutouts(cseg.data(), static_cast<uint32_t>(cseg.size()), widthM, tunnelHeightM, sink, &out);
        return out;
    }

    inline std::vector<CutoutBoxSpec> collectTunnelCutouts(const WolfRoadsMath::Plan& plan, const WolfRoadsMath::Params& params)
    {
        return collectTunnelCutouts(plan, params.widthM, params.tunnelHeightM);
    }

    inline std::vector<std::vector<PrimSpec>> partitionIntoLinkChunks(const std::vector<PrimSpec>& prims)
    {
        std::vector<std::vector<PrimSpec>> out;
        const auto* rd = WolfRoadsMath::api();
        if (!rd || !rd->partition_link_chunks || prims.empty()) return out;
        std::vector<WolfCoreRoadPrim> cp(prims.size());
        for (size_t i = 0; i < prims.size(); ++i) cp[i] = toCPrim(prims[i]);
        struct Ctx { const std::vector<PrimSpec>* src; std::vector<std::vector<PrimSpec>>* dst; } ctx { &prims, &out };
        auto sink = +[](const uint32_t* idxs, uint32_t count, void* user) {
            auto* c = static_cast<Ctx*>(user);
            std::vector<PrimSpec> chunk;
            chunk.reserve(count);
            for (uint32_t i = 0; i < count; ++i)
            {
                const uint32_t k = idxs[i];
                if (k < c->src->size()) chunk.push_back((*c->src)[k]);
            }
            if (!chunk.empty()) c->dst->push_back(std::move(chunk));
        };
        rd->partition_link_chunks(cp.data(), static_cast<uint32_t>(cp.size()), sink, &ctx);
        return out;
    }
}

#endif // WOLF_ROADS_GEN_H
