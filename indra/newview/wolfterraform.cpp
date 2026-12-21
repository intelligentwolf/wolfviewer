/**
 * @file wolfterraform.cpp
 * @brief WolfViewer: the Terraform tools' plans, history and jobs.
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

// [WOLF TERRAFORM 2026-10-23] See wolfterraform.h.

#include "llviewerprecompiledheaders.h"

#include "wolfterraform.h"

#include <cmath>

#include "llagent.h"
#include "llcoros.h"
#include "lleventcoro.h"   // [SKY LAND TOOLS 2026-11-10] llcoro::suspendUntilTimeout (a busy region's retry_after)
#include "llparcel.h"
#include "llsurface.h"
#include "llsurfacepatch.h"
#include "lltoolbrush.h"
#include "llviewerparceloverlay.h"
#include "llviewerregion.h"
#include "wolfcave.h"
#include "wolffloatertunnels.h"
#include "wolfgrid.h"
#include "wolfterrainwriter.h"
#include "wolfterrainlevels.h"   // [SKY LAND TOOLS 2026-11-10]
#include "vk/wolfcoreloader.h"

#include <cstddef>

using namespace WolfTerraformMath;

namespace WolfTerraform
{
    bool isBoxTool(ETool t) { return t == TOOL_LEVEL || t == TOOL_TERRACE || t == TOOL_SMOOTH || t == TOOL_BEACH; }
    bool isRouteTool(ETool t) { return t == TOOL_ROAD || t == TOOL_RIVER; }
    std::vector<F32> smoothRouteWaypoints(const std::vector<F32>& xy, bool smooth)
    {
        if (!smooth || xy.size() < 6) return xy;
        if (const WolfCoreApi* wc = WolfCoreLoader::api())
        {
            if (wc->struct_size >= offsetof(WolfCoreApi, eval_catmull_rom_2d) + sizeof(wc->eval_catmull_rom_2d) &&
                wc->eval_catmull_rom_2d)
            {
                const uint32_t in_pairs = static_cast<uint32_t>(xy.size() / 2u);
                const uint32_t out_pairs = wc->eval_catmull_rom_2d(xy.data(), in_pairs, nullptr, 0u);
                if (out_pairs >= 2u)
                {
                    std::vector<F32> out(static_cast<size_t>(out_pairs) * 2u, 0.f);
                    wc->eval_catmull_rom_2d(xy.data(), in_pairs, out.data(), out_pairs);
                    return out;
                }
            }
        }
        return xy;
    }
    S32 minClicks(ETool) { return 2; }
    S32 maxClicks(ETool t) { return (isRouteTool(t) || t == TOOL_RAMP) ? 0 : 2; }

    bool knownHeight(LLViewerRegion* rgn, S32 x, S32 y, F32& z)
    {
        if (!rgn) return false;
        const LLSurface& land = rgn->getLand();
        const S32 w = (S32)rgn->getWidth(), gpp = land.getGridsPerPatchEdge(), ppe = land.getPatchesPerEdge();
        // one sample a metre (the region's cell x, y is the surface's grid point x, y): checked by makePlan as well
        if (land.getMetersPerGrid() != 1.f || gpp <= 0 || ppe <= 0 || x < 0 || y < 0 || x >= w || y >= w) return false;
        // Source: llsurface.cpp:659-673 getZ - the patch that owns the point; a patch made but never sent its heights reads 0
        // (llsurfacepatch.h:182 mHasReceivedData "has the patch EVER received height data?").
        const LLSurfacePatch* patch = land.findPatch(llmin(x / gpp, ppe - 1), llmin(y / gpp, ppe - 1));
        if (!patch || !patch->getHasReceivedData()) return false;
        z = land.getZ(x, y);
        return true;
    }

    // [SKY LAND TOOLS 2026-11-10] wolfterraform.h
    bool knownHeightOn(LLViewerRegion* rgn, S32 level_id, S32 x, S32 y, F32& z)
    {
        if (!level_id) return knownHeight(rgn, x, y, z);
        const WolfTerrainLevels* sky = rgn ? rgn->getWolfSkyLevels() : nullptr;
        const WolfTerrainLevels::Level* level = sky ? sky->findLevel(level_id) : nullptr;
        return level && sky->sample(*level, x, y, z);
    }

    F32 drawHeight(LLViewerRegion* rgn, S32 level_id, F32 x, F32 y)
    {
        if (!rgn) return 0.f;
        const WolfTerrainLevels* sky = level_id ? rgn->getWolfSkyLevels() : nullptr;
        const WolfTerrainLevels::Level* level = sky ? sky->findLevel(level_id) : nullptr;
        if (!level) return rgn->getLand().resolveHeightRegion(x, y);
        F32 z;
        return sky->surface(*level, x, y, z) ? z : level->mBase;
    }

    std::string timeText(size_t floods)
    {
        const F32 per = WolfTerrainWriter::measuredSecsPerFlood();
        if (per <= 0.f) return "the time shows once this viewer has measured its first job";
        const S32 secs = (S32)std::ceil((F32)floods * per + WolfTerrainWriter::READBACK_SECS);
        if (secs < 60) return llformat("about %d s", secs);
        return llformat("about %d min %d s", secs / 60, secs % 60);
    }

    namespace
    {
        /** The ground at the cell nearest a click (a click on the region's far edge rounds onto its last cell). */
        F32 groundAt(const Grid& g, const LLVector2& p)
        {
            if (!g.w || !g.h) return WolfTerraformMath::nan();
            return g.at(llclamp((S32)ll_round(p.mV[0]), g.x0, g.x0 + g.w - 1), llclamp((S32)ll_round(p.mV[1]), g.y0, g.y0 + g.h - 1));
        }
        std::string pct(F32 grade) { return llformat("%d%%", (S32)ll_round(grade * 100.f)); }
        /** The area in the history's words: "12 x 8 m" (Square, as before), "a 12 m circle" or "a 12 x 8 m oval" (Round). */
        std::string areaWords(const Box& b, bool round)
        {
            const S32 w = b.x1 - b.x0 + 1, h = b.y1 - b.y0 + 1;
            if (!round) return llformat("%d x %d m", w, h);
            return w == h ? llformat("a %d m circle", w) : llformat("a %d x %d m oval", w, h);
        }

        /** Populate `ground` across `area`+`margin` on `rgn` (or `sky_level`), validating grid bounds & known heights. */
        bool prepareAreaGround(LLViewerRegion* rgn,
                               const Box& area,
                               S32 margin,
                               const WolfTerrainLevels* sky,
                               const WolfTerrainLevels::Level* sky_level,
                               Plan& plan,
                               Grid& ground,
                               Grid& level_has)
        {
            const S32 W = plan.mRegionW;
            const Box clip{ llmax(0, area.x0), llmax(0, area.y0), llmin(W - 1, area.x1), llmin(W - 1, area.y1) };
            if (clip.x1 < clip.x0 || clip.y1 < clip.y0) { plan.mError = "That is outside this region."; return false; }
            const S32 side_w = clip.x1 - clip.x0 + 1, side_h = clip.y1 - clip.y0 + 1;
            if (side_w > MAX_SIDE_M || side_h > MAX_SIDE_M)
            {
                plan.mError = llformat("That covers %d x %d m; one job shapes at most %d m a side. Make it smaller, or do it in parts.",
                                       side_w, side_h, MAX_SIDE_M);
                return false;
            }
            ground = areaGrid(clip, margin, W);
            S32 unknown = 0;
            level_has = sky_level ? Grid(ground.x0, ground.y0, ground.w, ground.h) : Grid();
            for (S32 y = ground.y0; y < ground.y0 + ground.h; ++y)
                for (S32 x = ground.x0; x < ground.x0 + ground.w; ++x)
                {
                    F32 z;
                    if (sky_level)
                    {
                        if (sky->sample(*sky_level, x, y, z)) { ground.ref(x, y) = z; level_has.ref(x, y) = 1.f; }
                        else ground.ref(x, y) = sky_level->mBase;
                    }
                    else if (knownHeight(rgn, x, y, z)) ground.ref(x, y) = z;
                    else if (x >= clip.x0 && x <= clip.x1 && y >= clip.y0 && y <= clip.y1) ++unknown;
                }
            if (unknown > 0)
            {
                plan.mError = llformat("%d m² of that ground has not reached this viewer yet, so its heights could not be kept for Undo. "
                                       "Go nearer to it, wait a moment, then try again.", unknown);
                return false;
            }
            return true;
        }

        /** Clamp `plan.mTarget` against region bounds, record `mBefore`/`mNotYours`, and build flood runs. */
        void finalizeTargetPlan(LLViewerRegion* rgn,
                                const Grid& ground,
                                const WolfTerrainLevels* sky,
                                const WolfTerrainLevels::Level* sky_level,
                                const Grid& level_has,
                                Plan& plan)
        {
            Grid& t = plan.mTarget;
            plan.mBefore = Grid(t.x0, t.y0, t.w, t.h);
            LLViewerParcelOverlay* overlay = rgn->getParcelOverlay();
            const bool manager = rgn->canManageEstate();
            const F32 lo = sky_level ? sky_level->mBase : MIN_TERRAIN_M, hi = sky_level ? sky->maxHeight() : MAX_TERRAIN_M;
            for (S32 y = t.y0; y < t.y0 + t.h; ++y)
                for (S32 x = t.x0; x < t.x0 + t.w; ++x)
                {
                    F32& v = t.ref(x, y);
                    if (!has(v)) continue;
                    if (sky_level && !has(level_has.at(x, y))) { v = nan(); continue; }
                    v = llclamp(v, lo, hi);
                    const F32 g = ground.at(x, y);
                    plan.mBefore.ref(x, y) = g;
                    const F32 d = v - g;
                    if (fabsf(d) <= WRITE_SKIP_M) continue;
                    ++plan.mCells;
                    plan.mMaxCut = llmax(plan.mMaxCut, -d);
                    plan.mMaxFill = llmax(plan.mMaxFill, d);
                    if (!manager && (!overlay || overlay->ownership(LLVector3((F32)x + 0.5f, (F32)y + 0.5f, 0.f)) != PARCEL_SELF)) ++plan.mNotYours;
                }
            plan.mRuns = planRuns(t, plan.mBefore, WRITE_BAND_M, WRITE_SKIP_M);
            if (plan.mRuns.empty())
            {
                plan.mError = sky_level ? "Nothing to change: the sky land there is already like that (or there is no sky land there)."
                                        : "Nothing to change: the ground there is already like that.";
                return;
            }
            if (sky_level)
            {
                plan.mLabel += " on " + sky_level->mName;
                return;
            }
            if ((S32)plan.mRuns.size() > MAX_FLOODS)
            {
                plan.mError = llformat("That needs %d floods (the ground is set a strip at a time); one job sends at most %d. "
                                       "Make the area smaller or do it in parts.", (S32)plan.mRuns.size(), MAX_FLOODS);
                return;
            }
            const size_t undo_floods = planRuns(plan.mBefore, t, WRITE_BAND_M, WRITE_SKIP_M).size();
            if ((S32)undo_floods > MAX_FLOODS)
            {
                plan.mError = llformat("That could not be undone in one job (Undo would need %d floods, the most is %d). Make the area smaller "
                                       "or do it in parts.", (S32)undo_floods, MAX_FLOODS);
                plan.mRuns.clear();
            }
        }
    }

    Plan makePlan(ETool tool, const std::vector<LLVector2>& clicks, const Params& p)
    {
        Plan plan;
        plan.mTool = tool;
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn) { plan.mError = "You are not in a region yet."; return plan; }
        plan.mRegion = rgn->getRegionID();
        const S32 W = (S32)rgn->getWidth();
        plan.mRegionW = W;
        if (rgn->getLand().getMetersPerGrid() != 1.f)
        {
            plan.mError = "This region's ground is not one height a metre, so the Terraform tools cannot shape it.";
            return plan;
        }
        // The viewer's own estate rule for the land tools (lltoolbrush.cpp:684-689 canTerraformRegion: estate managers, or a region
        // without Block Terraform).
        if (!LLToolBrushLand::getInstance()->canTerraformRegion(rgn))
        {
            plan.mError = "This region does not allow terraforming (Block Terraform is on): only its estate owner and managers can change the ground.";
            return plan;
        }
        // [SKY LAND TOOLS 2026-11-10] a sky level: the region's own list (wolfterrainlevels.h), and the tools that have a meaning there.
        // A level has no water (README.md 3.3 item 10: "A level has no water, and region water stays at the ground's water height").
        plan.mLevel = p.skyLevel;
        const WolfTerrainLevels* sky = p.skyLevel ? rgn->getWolfSkyLevels() : nullptr;
        const WolfTerrainLevels::Level* sky_level = sky ? sky->findLevel(p.skyLevel) : nullptr;
        if (p.skyLevel && !sky_level)
        {
            plan.mError = "That sky level is not in this region any more. Choose Ground or another level.";
            return plan;
        }
        if (sky_level && tool == TOOL_BEACH)
        {
            plan.mError = "Beach shapes the shore at the water's edge, and sky land has no water. Choose Ground to make a beach.";
            return plan;
        }
        if (sky_level && tool == TOOL_RIVER && p.riverToSea)
        {
            plan.mError = "Sky land has no sea to run into: untick Run into the sea, or choose Ground.";
            return plan;
        }
        if ((S32)clicks.size() < minClicks(tool)) return plan;   // not drawn yet: the window says what to click
        if (!WolfCoreLoader::terraformApi())
        {
            plan.mError = "Smart Terraforming requires the WolfCore runtime library (libwolfcore).";
            return plan;
        }

        // the area the tool writes, and the ground it needs round it
        Box area{ 0, 0, -1, -1 };
        S32 margin = 1;   // the ground a cell past the area (sample() between cells)
        const F32 water = rgn->getWaterHeight();
        RouteLine line(std::vector<F32>{});
        if (isRouteTool(tool) || tool == TOOL_RAMP)
        {
            std::vector<F32> xy;
            for (const LLVector2& c : clicks) { xy.push_back(c.mV[0]); xy.push_back(c.mV[1]); }
            const bool smooth_curve = (tool == TOOL_RAMP && p.rampSmooth) || (tool == TOOL_ROAD && p.roadSmooth);
            line = RouteLine(smoothRouteWaypoints(xy, smooth_curve));
            if (!line.usable()) { plan.mError = "The points are all on one spot - click further along."; return plan; }
            const F32 reach = tool == TOOL_RAMP ? p.rampWidth * 0.5f + p.rampShoulder
                            : tool == TOOL_ROAD ? p.roadWidth * 0.5f + p.roadShoulder
                                                : p.riverWidth * 0.5f + p.riverBanks;
            area = line.bounds(reach);
        }
        else
        {
            const Box b = boxOf(clicks[0].mV[0], clicks[0].mV[1], clicks[1].mV[0], clicks[1].mV[1]);
            const F32 edge = tool == TOOL_LEVEL ? p.levelEdge : tool == TOOL_TERRACE ? p.terraceEdge : 0.f;
            const S32 grow = (S32)std::ceil(llmax(0.f, edge));
            area = Box{ b.x0 - grow, b.y0 - grow, b.x1 + grow, b.y1 + grow };
            if (tool == TOOL_SMOOTH) margin = llclamp(p.smoothRadius, 1, SMOOTH_RADIUS_MAX) + 1;
        }
        Grid ground, level_has;
        if (!prepareAreaGround(rgn, area, margin, sky, sky_level, plan, ground, level_has))
        {
            return plan;
        }

        switch (tool)
        {
        case TOOL_LEVEL:
        {
            const Box b = boxOf(clicks[0].mV[0], clicks[0].mV[1], clicks[1].mV[0], clicks[1].mV[1]);
            const F32 h = has(p.levelHeight) ? p.levelHeight : groundAt(ground, clicks[0]);
            plan.mTarget = level(ground, b, h, llmax(0.f, p.levelEdge), W, p.round, p.roundSoft);
            plan.mLabel = llformat("Level %s to %.2f m", areaWords(b, p.round).c_str(), h);
            break;
        }
        case TOOL_RAMP:
        {
            const F32 len = line.len;
            if (len < 1.f) { plan.mError = "The ramp is shorter than 1 m - click the far end further away."; return plan; }
            const F32 za = has(p.rampHeightA) ? p.rampHeightA : groundAt(ground, clicks.front());
            const F32 zb = p.rampUseAngle
                ? za + len * std::tan(llclamp(p.rampAngleDeg, -75.f, 75.f) * DEG_TO_RAD)
                : (has(p.rampHeightB) ? p.rampHeightB : groundAt(ground, clicks.back()));
            const F32 g = fabsf(zb - za) / len;
            const F32 deg = slopeDegrees(g);
            if (clicks.size() == 2 && !p.rampSmooth)
            {
                RampShape r;
                r.ax = clicks[0].mV[0]; r.ay = clicks[0].mV[1]; r.az = za;
                r.bx = clicks[1].mV[0]; r.by = clicks[1].mV[1]; r.bz = zb;
                r.width = llmax(1.f, p.rampWidth);
                r.shoulder = llmax(0.f, p.rampShoulder);
                plan.mTarget = ramp(ground, r, W);
            }
            else
            {
                plan.mTarget = rampRoute(ground, line, za, zb, llmax(1.f, p.rampWidth), llmax(0.f, p.rampShoulder), W);
            }
            plan.mLabel = llformat("Ramp %.0f m (%.1f deg / %s)", len, deg, pct(g).c_str());
            // Source: wolffloatertunnels.h WolfTunnels::WALK_GRADE_WARN (DESIGN.md 3.2 #2 "warns over the walk grade")
            if (g > WolfTunnels::WALK_GRADE_WARN)
                plan.mNotes.push_back(llformat("It rises %.1f deg (%s) - steeper than %s, the Tunnel tool's walking limit: people may slide on it.",
                                               deg, pct(g).c_str(), pct(WolfTunnels::WALK_GRADE_WARN).c_str()));
            break;
        }
        case TOOL_TERRACE:
        {
            const Box b = boxOf(clicks[0].mV[0], clicks[0].mV[1], clicks[1].mV[0], clicks[1].mV[1]);
            const F32 step = llmax(0.25f, p.terraceStep);
            plan.mTarget = terrace(ground, b, step, llclamp(p.terraceSharpness, 0.f, 1.f), llmax(0.f, p.terraceEdge), W, p.round, p.roundSoft);
            plan.mLabel = llformat("Terraces %.1f m apart, %s", step, areaWords(b, p.round).c_str());
            break;
        }
        case TOOL_SMOOTH:
        {
            const Box b = boxOf(clicks[0].mV[0], clicks[0].mV[1], clicks[1].mV[0], clicks[1].mV[1]);
            plan.mTarget = smooth(ground, b, llclamp(p.smoothRadius, 1, SMOOTH_RADIUS_MAX), llclamp(p.smoothStrength, 0.f, 1.f), W, p.round,
                                  p.roundSoft);
            plan.mLabel = llformat("Smooth %s", areaWords(b, p.round).c_str());
            break;
        }
        case TOOL_ROAD:
        {
            Profile gp;
            if (!groundProfile(ground, line, gp)) { plan.mError = "Part of the route's ground has not reached this viewer yet - go nearer, then try again."; return plan; }
            const F32 max_grade = llmax(0.01f, p.roadMaxGrade);
            const Profile prof = roadProfile(gp, llmax(1.f, p.roadWidth), p.roadFollow, max_grade);
            plan.mTarget = road(ground, line, prof, llmax(1.f, p.roadWidth), llmax(0.f, p.roadShoulder), W);
            plan.mLabel = llformat("Road %.0f m", line.len);
            const F32 g = steepest(prof);
            if (!p.roadFollow && g > max_grade + 1e-4f)
                plan.mNotes.push_back(llformat("The even grade is %s - steeper than your most (%s). Choose Follow the ground, or move an end.",
                                               pct(g).c_str(), pct(max_grade).c_str()));
            else if (g > WolfTunnels::WALK_GRADE_WARN)
                plan.mNotes.push_back(llformat("Its steepest part rises %s - steeper than %s, the Tunnel tool's walking limit.",
                                               pct(g).c_str(), pct(WolfTunnels::WALK_GRADE_WARN).c_str()));
            break;
        }
        case TOOL_RIVER:
        {
            Profile gp;
            if (!groundProfile(ground, line, gp)) { plan.mError = "Part of the route's ground has not reached this viewer yet - go nearer, then try again."; return plan; }
            const F32 depth = llmax(0.25f, p.riverDepth);
            const Profile bed = riverBed(gp, llmax(1.f, p.riverWidth), depth, p.riverToSea ? water - depth : nan());
            plan.mTarget = river(ground, line, bed, llmax(1.f, p.riverWidth), depth, llmax(0.f, p.riverBanks), W);
            plan.mLabel = llformat("River %.0f m", line.len);
            if (!p.riverToSea && bed.z.back() > water)
                plan.mNotes.push_back(llformat("Its bed ends at %.1f m, above the water (%.1f m): tick Run into the sea to carry it down to the water.",
                                               bed.z.back(), water));
            break;
        }
        case TOOL_BEACH:
        {
            const Box b = boxOf(clicks[0].mV[0], clicks[0].mV[1], clicks[1].mV[0], clicks[1].mV[1]);
            plan.mTarget = beach(ground, b, water, llmax(0.01f, p.beachSlope), llmax(0.f, p.beachAbove), llmax(0.f, p.beachBelow),
                                 llmax(0.f, p.beachEdge), W, p.round, p.roundSoft);
            if (plan.mTarget.defined() == 0)
            {
                plan.mError = p.round ? llformat("There is no shore in that circle: the water here is at %.1f m. Draw it across the water's edge.", water)
                                      : llformat("There is no shore in that box: the water here is at %.1f m. Draw the box across the water's edge.", water);
                return plan;
            }
            plan.mLabel = llformat("Beach %s", areaWords(b, p.round).c_str());
            break;
        }
        default:
            plan.mError = "Pick a tool.";
            return plan;
        }

        finalizeTargetPlan(rgn, ground, sky, sky_level, level_has, plan);
        return plan;
    }

    Plan makeRoadDeckPlan(const std::vector<LLVector3>& deckPoints,
                          F32 roadWidth,
                          F32 roadShoulder,
                          const std::vector<DeckCeilingSeg>& ceilingSegs,
                          bool cutOnly,
                          const std::vector<PortalGuard>& portalGuards)
    {
        Plan plan;
        plan.mTool = TOOL_ROAD;
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn) { plan.mError = "You are not in a region yet."; return plan; }
        plan.mRegion = rgn->getRegionID();
        const S32 W = (S32)rgn->getWidth();
        plan.mRegionW = W;
        if (rgn->getLand().getMetersPerGrid() != 1.f)
        {
            plan.mError = "This region's ground is not one height a metre, so the Terraform tools cannot shape it.";
            return plan;
        }
        if (!LLToolBrushLand::getInstance()->canTerraformRegion(rgn))
        {
            plan.mError = "This region does not allow terraforming (Block Terraform is on): only its estate owner and managers can change the ground.";
            return plan;
        }
        if (deckPoints.size() < 2) return plan;

        // Filter duplicate XY points consistently with RouteLine so vertex Zs align 1:1 with cumulative arc length
        std::vector<F32> xy;
        std::vector<F32> keptZ;
        xy.reserve(deckPoints.size() * 2);
        keptZ.reserve(deckPoints.size());
        for (const LLVector3& pt : deckPoints)
        {
            if (!xy.empty())
            {
                const F32 dx = pt.mV[0] - xy[xy.size() - 2];
                const F32 dy = pt.mV[1] - xy[xy.size() - 1];
                if (dx * dx + dy * dy < 1e-6f) continue;
            }
            xy.push_back(pt.mV[0]);
            xy.push_back(pt.mV[1]);
            keptZ.push_back(pt.mV[2]);
        }
        RouteLine line(xy);
        if (!line.usable() || keptZ.size() != line.cum.size())
        {
            plan.mError = "The points are all on one spot - click further along.";
            return plan;
        }

        const F32 width = llmax(1.f, roadWidth);
        const F32 shoulder = llmax(0.f, roadShoulder);
        const Box area = line.bounds(width * 0.5f + shoulder);
        Grid ground, level_has;
        if (!prepareAreaGround(rgn, area, 1, nullptr, nullptr, plan, ground, level_has))
        {
            return plan;
        }

        const int n = llmax(1, (int)std::ceil(line.len));
        Profile prof;
        prof.len = line.len;
        prof.z.resize((size_t)n + 1, keptZ[0]);
        size_t seg = 1;
        for (int i = 0; i <= n; ++i)
        {
            const F32 s = line.len * (F32)i / (F32)n;
            while (seg + 1 < line.cum.size() && line.cum[seg] < s) ++seg;
            const F32 span = line.cum[seg] - line.cum[seg - 1];
            const F32 u = (span > 1e-5f) ? llclamp((s - line.cum[seg - 1]) / span, 0.f, 1.f) : 0.f;
            prof.z[(size_t)i] = keptZ[seg - 1] + (keptZ[seg] - keptZ[seg - 1]) * u;
        }

        plan.mTarget = road(ground, line, prof, width, shoulder, W);
        if (plan.mTarget.w > 0 && plan.mTarget.h > 0)
        {
            const F32 featherW = 2.5f;
            for (S32 y = plan.mTarget.y0; y < plan.mTarget.y0 + plan.mTarget.h; ++y)
            {
                for (S32 x = plan.mTarget.x0; x < plan.mTarget.x0 + plan.mTarget.w; ++x)
                {
                    const F32 g0 = ground.at(x, y);
                    if (!has(g0)) continue;

                    bool skipCeilingForTunnel = false;
                    if (!portalGuards.empty())
                    {
                        const F32 tCur = plan.mTarget.at(x, y);
                        for (const PortalGuard& pg : portalGuards)
                        {
                            const F32 dx = (F32)x - pg.px;
                            const F32 dy = (F32)y - pg.py;
                            const F32 alongIn = dx * pg.ux + dy * pg.uy;
                            const F32 lat = fabsf(-dx * pg.uy + dy * pg.ux);
                            if (alongIn > 0.45f && alongIn < shoulder + width + 4.0f && lat <= pg.halfSpan + shoulder)
                            {
                                if (alongIn >= 0.75f) skipCeilingForTunnel = true;
                                if (has(tCur))
                                {
                                    if (alongIn >= 1.45f)
                                    {
                                        plan.mTarget.ref(x, y) = nan();
                                    }
                                    else
                                    {
                                        const F32 blend = WolfTerraformMath::fall((alongIn - 0.45f) / 1.0f);
                                        plan.mTarget.ref(x, y) = g0 + (tCur - g0) * blend;
                                    }
                                }
                            }
                        }
                    }

                    if (!skipCeilingForTunnel && !ceilingSegs.empty())
                    {
                        const F32 tCur = plan.mTarget.at(x, y);
                        F32 zVal = has(tCur) ? tCur : g0;
                        const F32 zOrig = zVal;
                        bool clamped = false;

                        for (const DeckCeilingSeg& seg : ceilingSegs)
                        {
                            const F32 dx = seg.bx - seg.ax;
                            const F32 dy = seg.by - seg.ay;
                            const F32 l2 = dx * dx + dy * dy;
                            if (l2 < 1e-6f) continue;
                            const F32 reach = seg.halfWidth + featherW;
                            if (x < std::min(seg.ax, seg.bx) - reach || x > std::max(seg.ax, seg.bx) + reach ||
                                y < std::min(seg.ay, seg.by) - reach || y > std::max(seg.ay, seg.by) + reach)
                            {
                                continue;
                            }
                            const F32 t = llclamp(((F32)x - seg.ax) * dx + ((F32)y - seg.ay) * dy, 0.f, l2) / l2;
                            const F32 px = seg.ax + t * dx;
                            const F32 py = seg.ay + t * dy;
                            const F32 gz = seg.az + t * (seg.bz - seg.az);
                            if (gz - g0 > 3.5f && gz - zOrig > 3.5f) continue;
                            const F32 d = hypotf((F32)x - px, (F32)y - py);
                            if (d <= seg.halfWidth)
                            {
                                if (zVal > gz)
                                {
                                    zVal = gz;
                                    clamped = true;
                                }
                            }
                            else if (d < seg.halfWidth + featherW && zVal > gz)
                            {
                                const F32 u = (d - seg.halfWidth) / featherW;
                                const F32 w = u * u * (3.f - 2.f * u);
                                const F32 maxZ = gz + (zVal - gz) * w;
                                if (zVal > maxZ)
                                {
                                    zVal = maxZ;
                                    clamped = true;
                                }
                            }
                        }

                        if (clamped)
                        {
                            plan.mTarget.ref(x, y) = zVal;
                        }
                    }

                    if (cutOnly)
                    {
                        const F32 tNow = plan.mTarget.at(x, y);
                        if (has(tNow) && tNow >= g0 - WRITE_SKIP_M)
                        {
                            plan.mTarget.ref(x, y) = nan();
                        }
                    }
                }
            }
        }
        plan.mLabel = llformat("Road %.0f m", line.len);
        finalizeTargetPlan(rgn, ground, nullptr, nullptr, level_has, plan);
        return plan;
    }

    // ---- the jobs and the history --------------------------------------------------------------------------------------------

    const std::vector<Step>& Jobs::steps(const LLUUID& region) const
    {
        static const std::vector<Step> none;
        auto it = mHistory.find(region);
        return it == mHistory.end() ? none : it->second.mSteps;
    }

    size_t Jobs::done(const LLUUID& region) const
    {
        auto it = mHistory.find(region);
        return it == mHistory.end() ? 0 : it->second.mDone;
    }

    namespace
    {
        /** The floods writing `target` back would take from the ground as this viewer has it now (what Undo / Redo plan). */
        size_t floodsFromNow(const Grid& target)
        {
            LLViewerRegion* rgn = gAgent.getRegion();
            Grid now(target.x0, target.y0, target.w, target.h);
            for (S32 y = target.y0; y < target.y0 + target.h; ++y)
                for (S32 x = target.x0; x < target.x0 + target.w; ++x)
                {
                    F32 z;
                    if (has(target.at(x, y)) && knownHeight(rgn, x, y, z)) now.ref(x, y) = z;
                }
            return planRuns(target, now, WRITE_BAND_M, WRITE_SKIP_M).size();
        }
    }

    size_t Jobs::undoFloods(const LLUUID& region) const
    {
        auto it = mHistory.find(region);
        if (it == mHistory.end() || it->second.mDone == 0) return 0;
        if (it->second.mSteps[it->second.mDone - 1].mLevel) return 0;   // [SKY LAND TOOLS 2026-11-10/] heights, no floods
        return floodsFromNow(it->second.mSteps[it->second.mDone - 1].mBefore);
    }

    size_t Jobs::redoFloods(const LLUUID& region) const
    {
        auto it = mHistory.find(region);
        if (it == mHistory.end() || it->second.mDone >= it->second.mSteps.size()) return 0;
        if (it->second.mSteps[it->second.mDone].mLevel) return 0;   // [SKY LAND TOOLS 2026-11-10/] heights, no floods
        return floodsFromNow(it->second.mSteps[it->second.mDone].mAfter);
    }

    std::string Jobs::startBlocker(const LLUUID& region) const
    {
        if (mBusy) return "A Terraform job is still running - wait for it to finish (or press Stop), then try again.";
        // both write the ground with the same floods; two writers at once would drop each other's (TerrainModule.cs:1792, :1946)
        if (WolfCaves::instance().busy() || WolfTerrainWriter::busy())
            return "The Cave Builder is changing the ground right now - wait for it to finish, then try again.";
        // [WOLF GRID GATE] anything that SENDS to the region uses the Confirmed gate (wolfgrid.h isOnWolfTerritoriesConfirmed)
        if (!WolfGrid::isOnWolfTerritoriesConfirmed()) return "Terraform works on Wolf Territories regions only.";
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn || rgn->getRegionID() != region) return "You are on another region now - these steps belong to the region they were made on.";
        return std::string();
    }

    void Jobs::start(const std::string& line)
    {
        mBusy = true;
        mCancel = false;
        mStatus = line;
        mProgress = 0.f;
    }

    void Jobs::finish(bool ok, const std::string& text)
    {
        mBusy = false;
        mCancel = false;
        mLastOk = ok;
        mLastText = text;
        mStatus = text;
        mProgress = ok ? 1.f : -1.f;
        ++mSerial;
        if (!ok) LL_WARNS("WolfTerraform") << text << LL_ENDL;
    }

    // Paul's no-eternal-logs rule (DESIGN.md 3.4 "Undo": capped, gone on restart): at most MAX_STEPS a region, MAX_HISTORY_BYTES
    // in all, the oldest step going first.
    void Jobs::trim(U64 keep_seq)
    {
        for (auto& kv : mHistory)
        {
            History& h = kv.second;
            while (h.mSteps.size() > MAX_STEPS && h.mSteps.front().mSeq != keep_seq)
            {
                h.mSteps.erase(h.mSteps.begin());
                if (h.mDone > 0) --h.mDone;
            }
        }
        for (;;)
        {
            size_t total = 0;
            History* oldest = nullptr;
            U64 oldest_seq = 0;
            for (auto& kv : mHistory)
                for (const Step& s : kv.second.mSteps)
                {
                    total += s.bytes();
                    if (!oldest || s.mSeq < oldest_seq) { oldest = &kv.second; oldest_seq = s.mSeq; }
                }
            // the step a job is about always stays
            if (total <= MAX_HISTORY_BYTES || !oldest || oldest_seq == keep_seq) break;
            oldest->mSteps.erase(oldest->mSteps.begin());
            if (oldest->mDone > 0) --oldest->mDone;
        }
    }

    Step* Jobs::findStep(const LLUUID& region, U64 seq)
    {
        auto it = mHistory.find(region);
        if (it == mHistory.end()) return nullptr;
        for (Step& s : it->second.mSteps) if (s.mSeq == seq) return &s;
        return nullptr;
    }

    bool Jobs::apply(const Plan& plan, std::string& why_not)
    {
        why_not = startBlocker(plan.mRegion);
        if (why_not.empty() && !plan.ok()) why_not = plan.mError.empty() ? std::string("Draw it on the ground first.") : plan.mError;
        if (!why_not.empty()) return false;
        // The step is kept BEFORE anything is written, so a job stopped part way can still be undone.
        History& h = mHistory[plan.mRegion];
        h.mSteps.resize(h.mDone);   // a new step drops what could have been redone
        Step st;
        st.mLabel = plan.mLabel;
        st.mLevel = plan.mLevel;   // [SKY LAND TOOLS 2026-11-10/]
        st.mSeq = mNextSeq++;
        // every cell it may write (a run can cover a cell that already stood near its target and move it by up to WRITE_SKIP_M +
        // WRITE_BAND_M / 2); Undo's own plan then leaves out the cells that are still within WRITE_SKIP_M of these
        st.mBefore = plan.mBefore;
        h.mSteps.push_back(st);
        h.mDone = h.mSteps.size();
        ++mHistoryVersion;
        trim(st.mSeq);
        static const char* VERB[TOOL_COUNT] = { "Levelling the ground", "Grading the ramp", "Cutting the terraces", "Smoothing the ground",
                                                "Laying the road", "Carving the river bed", "Shaping the shore" };
        const std::string verb = VERB[plan.mTool];
        start(verb + "...");
        const U64 seq = st.mSeq;
        LLCoros::instance().launch("WolfTerraform apply", [this, plan, verb, seq]()
        {
            if (plan.mLevel) levelCoro(KIND_APPLY, plan.mRegion, plan, verb, seq);   // [SKY LAND TOOLS 2026-11-10/]
            else runCoro(KIND_APPLY, plan.mRegion, plan, verb, seq);
        });
        return true;
    }

    namespace
    {
        /** The heights now of `cells`' cells (those with a value), from this viewer's ground; false when one is not known.
         *  [SKY LAND TOOLS 2026-11-10] On a sky level (level != 0) the level's heights; a cell where it has no ground now (removed
         *  since) is simply left out. */
        bool heightsNow(LLViewerRegion* rgn, S32 level, const Grid& cells, Grid& out)
        {
            out = Grid(cells.x0, cells.y0, cells.w, cells.h);
            for (S32 y = cells.y0; y < cells.y0 + cells.h; ++y)
                for (S32 x = cells.x0; x < cells.x0 + cells.w; ++x)
                {
                    if (!has(cells.at(x, y))) continue;
                    F32 z;
                    if (!knownHeightOn(rgn, level, x, y, z))
                    {
                        if (level) continue;
                        return false;
                    }
                    out.ref(x, y) = z;
                }
            return true;
        }
    }

    bool Jobs::undo(const LLUUID& region, std::string& why_not)
    {
        why_not = startBlocker(region);
        auto it = mHistory.find(region);
        if (why_not.empty() && (it == mHistory.end() || it->second.mDone == 0)) why_not = "There is nothing to undo here.";
        if (!why_not.empty()) return false;
        Step& st = it->second.mSteps[it->second.mDone - 1];
        if (!st.mLevel && (S32)floodsFromNow(st.mBefore) > MAX_FLOODS)
        {
            why_not = llformat("Undo of \"%s\" would need more than %d floods now, the most one job sends: the ground there has changed too much since.",
                               st.mLabel.c_str(), MAX_FLOODS);
            return false;
        }
        // Redo will put back what the step made: the ground as it is now, read before Undo writes over it
        Grid now;
        if (!heightsNow(gAgent.getRegion(), st.mLevel, st.mBefore, now))
        {
            why_not = "Part of that ground has not reached this viewer - go nearer to it, then press Undo again.";
            return false;
        }
        // a retry of a stopped Undo keeps the after heights read the first time (the ground now is half put back)
        if (!st.mUndoPartial) st.mAfter = now;
        Plan plan;
        plan.mRegion = region;
        plan.mLevel = st.mLevel;   // [SKY LAND TOOLS 2026-11-10/]
        plan.mTarget = st.mBefore;
        plan.mBefore = now;
        plan.mLabel = st.mLabel;
        const U64 seq = st.mSeq;
        trim(seq);   // (st may have moved: only the copies above are used from here)
        start("Undoing \"" + plan.mLabel + "\": putting the ground back...");
        const std::string verb = "Undoing \"" + plan.mLabel + "\": putting the ground back";
        LLCoros::instance().launch("WolfTerraform undo", [this, region, plan, verb, seq]()
        {
            if (plan.mLevel) levelCoro(KIND_UNDO, region, plan, verb, seq);   // [SKY LAND TOOLS 2026-11-10/]
            else runCoro(KIND_UNDO, region, plan, verb, seq);
        });
        return true;
    }

    bool Jobs::redo(const LLUUID& region, std::string& why_not)
    {
        why_not = startBlocker(region);
        auto it = mHistory.find(region);
        if (why_not.empty() && (it == mHistory.end() || it->second.mDone >= it->second.mSteps.size())) why_not = "There is nothing to redo here.";
        if (!why_not.empty()) return false;
        Step& st = it->second.mSteps[it->second.mDone];
        if (st.mAfter.cells() == 0) { why_not = "That step cannot be redone (its heights were not kept)."; return false; }
        if (!st.mLevel && (S32)floodsFromNow(st.mAfter) > MAX_FLOODS)
        {
            why_not = llformat("Redo of \"%s\" would need more than %d floods now, the most one job sends.", st.mLabel.c_str(), MAX_FLOODS);
            return false;
        }
        Grid now;
        if (!heightsNow(gAgent.getRegion(), st.mLevel, st.mAfter, now))
        {
            why_not = "Part of that ground has not reached this viewer - go nearer to it, then press Redo again.";
            return false;
        }
        // Undo after this Redo puts back the ground as it is now; a retry of a stopped Redo keeps the first reading
        if (!st.mRedoPartial) st.mBefore = now;
        Plan plan;
        plan.mRegion = region;
        plan.mLevel = st.mLevel;   // [SKY LAND TOOLS 2026-11-10/]
        plan.mTarget = st.mAfter;
        plan.mBefore = now;
        plan.mLabel = st.mLabel;
        const U64 seq = st.mSeq;
        trim(seq);
        start("Redoing \"" + plan.mLabel + "\"...");
        const std::string verb = "Redoing \"" + plan.mLabel + "\"";
        LLCoros::instance().launch("WolfTerraform redo", [this, region, plan, verb, seq]()
        {
            if (plan.mLevel) levelCoro(KIND_REDO, region, plan, verb, seq);   // [SKY LAND TOOLS 2026-11-10/]
            else runCoro(KIND_REDO, region, plan, verb, seq);
        });
        return true;
    }

    void Jobs::runCoro(EKind kind, LLUUID region, Plan plan, std::string verb, U64 seq)
    {
        const Grid& target = plan.mTarget;
        std::vector<Point> pts;
        for (S32 y = target.y0; y < target.y0 + target.h; ++y)
            for (S32 x = target.x0; x < target.x0 + target.w; ++x)
                if (has(target.at(x, y))) pts.push_back(Point{ x, y, target.at(x, y) });
        bool first = true;
        S32 pass = 0;   // which pass (counted by the planner, so an empty first pass still counts)
        auto here = [region]() -> LLViewerRegion*
        {
            LLViewerRegion* rgn = gAgent.getRegion();
            return rgn && rgn->getRegionID() == region && WolfGrid::isOnWolfTerritoriesConfirmed() ? rgn : nullptr;
        };
        WolfTerrainWriter::Hooks hooks;
        hooks.cancelled = [this]() { return mCancel; };
        hooks.sendRegion = here;
        hooks.readRegion = here;
        hooks.label = plan.mLabel;   // [WOLF TERRAFORM 2026-10-23 Phase 3/] the region's undo history names the step
        hooks.sent = [this, &pass, verb](S32 n, S32 total)
        {
            // [WOLF TERRAFORM 2026-10-23 Phase 3] the region's WolfTerraform cap: no floods, no planner passes - one request per
            // 256 m block (wolfterraincap.h)
            if (pass == 0)
            {
                mProgress = (F32)n / (F32)llmax(1, total);
                mStatus = llformat("%s: the region has set %d of %d block%s", verb.c_str(), n, total, total == 1 ? "" : "s");
                return;
            }
            mProgress = (pass == 1 ? 0.f : 0.9f) + (pass == 1 ? 0.9f : 0.1f) * (F32)n / (F32)llmax(1, total);
            if (n == total) mStatus = verb + ": checking the ground took it...";
            else if (pass == 1) mStatus = llformat("%s: %d of %d floods", verb.c_str(), n, total);
            else mStatus = llformat("%s: going over %d place%s again (%d of %d)", verb.c_str(), total, total == 1 ? "" : "s", n, total);
        };
        const Grid before = plan.mBefore;
        const WolfTerrainWriter::Result res = WolfTerrainWriter::write(pts, [&first, &pass, &before, &target](const std::vector<Point>& list)
        {
            ++pass;
            Grid g(target.x0, target.y0, target.w, target.h);
            for (const Point& p : list) g.ref(p.x, p.y) = p.z;
            // the first pass leaves out what already stands right; the second pass sends every point that did not take
            std::vector<Run> runs = planRuns(g, first ? before : Grid(), WRITE_BAND_M, WRITE_SKIP_M);
            first = false;
            return runs;
        }, hooks);

        auto markStopped = [this, region, seq]()
        {
            if (Step* s = findStep(region, seq)) s->mStopped = true;
            ++mHistoryVersion;
        };
        // an Undo / Redo that did not finish: pressing it again goes on from its first readings
        auto markPartial = [this, kind, region, seq](bool partial)
        {
            if (Step* s = findStep(region, seq)) (kind == KIND_UNDO ? s->mUndoPartial : s->mRedoPartial) = partial;
            ++mHistoryVersion;
        };
        const std::string label = "\"" + plan.mLabel + "\"";
        if (res.stoppedFirst)
        {
            const bool asked = mCancel;
            const std::string why = asked ? "Stopped as you asked" : "Stopped: you left the region (or it stopped answering)";
            if (kind == KIND_APPLY)
            {
                markStopped();
                finish(false, why + " part way through " + label + ". Undo puts back what it changed.");
            }
            else if (kind == KIND_UNDO) { markPartial(true); finish(false, why + " part way through undoing " + label + ". Press Undo again to finish putting it back."); }
            else { markPartial(true); finish(false, why + " part way through redoing " + label + ". Press Redo again to finish it."); }
            return;
        }
        // Stop pressed during the second pass (going over the places that did not take): that is a stop, not a refusal
        if (mCancel && !res.left.empty())
        {
            if (kind == KIND_APPLY)
            {
                markStopped();
                finish(false, "Stopped as you asked while going over the places that did not take in " + label + ". Undo puts back what it changed.");
            }
            else
            {
                markPartial(true);
                finish(false, std::string("Stopped as you asked part way through ") + (kind == KIND_UNDO ? "undoing " : "redoing ") + label
                              + (kind == KIND_UNDO ? ". Press Undo again to finish putting it back." : ". Press Redo again to finish it."));
            }
            return;
        }
        // the history moves on once the job went through (a stopped Undo / Redo can simply be pressed again)
        auto it = mHistory.find(region);
        if (it != mHistory.end())
        {
            if (kind == KIND_UNDO && it->second.mDone > 0) --it->second.mDone;
            if (kind == KIND_REDO && it->second.mDone < it->second.mSteps.size()) ++it->second.mDone;
        }
        if (kind != KIND_APPLY) markPartial(false);
        if (!res.left.empty() && !here())
        {
            // the read-back could not be made (the writer then counts every point as not taken): say that, not "refused"
            finish(false, "All of " + label + " was sent, but you left the region before the ground could be checked. Come back and look: "
                          "Undo still puts back what it changed.");
            if (kind == KIND_APPLY) markStopped();
            return;
        }
        if (!res.left.empty() && res.viaCap && !res.reason.empty())
        {
            // [WOLF TERRAFORM 2026-10-23 Phase 3] through the WolfTerraform cap the region says exactly what it did not set and why
            // (the parcels and their owners, or the estate's limits): its words, as they are
            const std::string what = kind == KIND_APPLY ? label + " is done" : kind == KIND_UNDO ? "Undo of " + label + " is done" : "Redo of " + label + " is done";
            finish(false, llformat("%s, but %d m² did not change. The region says: %s", what.c_str(), (S32)res.left.size(), res.reason.c_str()));
            if (kind == KIND_APPLY) markStopped();
            return;
        }
        if (!res.left.empty())
        {
            // [2026-10-23 Paul's Terrace] Every cell that still looks off is said, never dropped - and its cause only when that
            // cause was possible: the land's rights (PermissionsModule.cs:2028-2067: never for an estate owner / manager or
            // on the agent's own parcel), the estate's raise / lower limits (TerrainModule.cs:1421-1489, read from the region:
            // never when they span the whole range), else the region skipped the flood while busy, or this viewer's rounded
            // view (LayerData, wolflayerdata.h) cannot confirm it. Never blame rights when the agent holds the region.
            S32 rights = 0, limits = 0, none = 0;
            for (U8 w : res.why)
            {
                if (w & WolfTerrainWriter::MAY_RIGHTS) ++rights;
                if (w & WolfTerrainWriter::MAY_LIMITS) ++limits;
                if (!w) ++none;
            }
            const Point& ex = res.left.front();
            LLViewerRegion* rgn = here();
            F32 got = 0.f;
            const bool known = rgn && knownHeight(rgn, ex.x, ex.y, got);
            const std::string what = kind == KIND_APPLY ? label + " is done" : kind == KIND_UNDO ? "Undo of " + label + " is done" : "Redo of " + label + " is done";
            std::string text = llformat("%s, but %d m² still look%s off (for example at %d, %d: wanted %.2f m, this viewer sees %s m). ",
                                        what.c_str(), (S32)res.left.size(), res.left.size() == 1 ? "s" : "", ex.x, ex.y, ex.z,
                                        known ? llformat("%.2f", got).c_str() : "?");
            if (rights > 0)
                text += llformat("%d m² of it is on land this viewer does not know to be yours: its owner decides whether you may change "
                                 "the ground there (About Land > Options > Edit Terrain). ", rights);
            if (limits > 0)
            {
                if (res.limitsKnown)
                    text += llformat("The estate only allows raising the ground %.1f m above and lowering it %.1f m below its baked shape "
                                     "(World > Region/Estate > Terrain), which may have held %d m² of it. ", res.raiseLimit, -res.lowerLimit, limits);
                else
                    text += llformat("The estate's terrain raise / lower limits may have held %d m² of it (this viewer could not read them). ", limits);
            }
            if (none > 0)
                text += llformat("%d m² could not have been refused here: the region may have skipped a flood while it was busy, or this "
                                 "viewer's view of the ground is too rounded to confirm it (terrain arrives compressed). Look at it in the world: "
                                 "Undo still puts back all of it. ", none);
            if (rights == 0 && limits == 0)
            {
                // nothing the user's rights or the estate held: a note, not a failure
                finish(true, text);
                return;
            }
            finish(false, text);
            if (kind == KIND_APPLY) markStopped();
            return;
        }
        if (kind == KIND_APPLY) finish(true, "Done: " + plan.mLabel + ".");
        else if (kind == KIND_UNDO) finish(true, "Undone: " + plan.mLabel + ".");
        else finish(true, "Redone: " + plan.mLabel + ".");
    }
    // [SKY LAND TOOLS 2026-11-10] wolfterraform.h. A job on a sky level: the region takes the target heights themselves through the
    // WolfSkyLevels cap's "apply" (WolfTerrainLevels::applyBody, as the Sky Land window and the land brush send), at most 256 m a
    // side a request (TerrainModule.WolfTerraform.cs:47 WolfMaxApplySide), NaN where a cell is left alone. The region checks every
    // cell (CanTerraformLand, WolfSkyLevelsModule.Edit.cs MayTerraform) and says what it would not change and why. The ground is
    // never sent anything. A busy answer (30 changes a minute, WolfTerrainRate) waits retry_after and tries that block again.
    void Jobs::levelCoro(EKind kind, LLUUID region, Plan plan, std::string verb, U64 seq)
    {
        constexpr S32 BLOCK = 256;
        constexpr S32 BUSY_TRIES = 6;
        const Grid& t = plan.mTarget;
        auto here = [region]() -> LLViewerRegion*
        {
            LLViewerRegion* rgn = gAgent.getRegion();
            return rgn && rgn->getRegionID() == region && WolfGrid::isOnWolfTerritoriesConfirmed() ? rgn : nullptr;
        };
        auto markStopped = [this, region, seq]()
        {
            if (Step* s = findStep(region, seq)) s->mStopped = true;
            ++mHistoryVersion;
        };
        auto markPartial = [this, kind, region, seq](bool partial)
        {
            if (Step* s = findStep(region, seq)) (kind == KIND_UNDO ? s->mUndoPartial : s->mRedoPartial) = partial;
            ++mHistoryVersion;
        };
        const std::string label = "\"" + plan.mLabel + "\"";
        // the blocks with something to set
        std::vector<std::pair<S32, S32>> blocks;
        for (S32 by = t.y0; by < t.y0 + t.h; by += BLOCK)
            for (S32 bx = t.x0; bx < t.x0 + t.w; bx += BLOCK)
            {
                bool any = false;
                for (S32 y = by; y < llmin(by + BLOCK, t.y0 + t.h) && !any; ++y)
                    for (S32 x = bx; x < llmin(bx + BLOCK, t.x0 + t.w) && !any; ++x)
                        any = has(t.at(x, y));
                if (any) blocks.emplace_back(bx, by);
            }
        S32 changed = 0, refused = 0, no_room = 0, sent = 0;
        std::string reason;
        // [review 2 2026-11-11] the region this job is for, by handle, for the Sky Land window's Undo rule (wolfterrainlevels.h)
        LLViewerRegion* job_rgn = here();
        const U64 job_handle = job_rgn ? job_rgn->getHandle() : 0;
        auto stopped = [&](const std::string& why)
        {
            if (kind == KIND_APPLY)
            {
                markStopped();
                finish(false, why + " part way through " + label + ". Undo puts back what it changed.");
            }
            else if (kind == KIND_UNDO) { markPartial(true); finish(false, why + " part way through undoing " + label + ". Press Undo again to finish putting it back."); }
            else { markPartial(true); finish(false, why + " part way through redoing " + label + ". Press Redo again to finish it."); }
        };
        for (const auto& b : blocks)
        {
            if (mCancel) { stopped("Stopped as you asked"); return; }
            const S32 x0 = b.first, y0 = b.second;
            const S32 w = llmin(BLOCK, t.x0 + t.w - x0), h = llmin(BLOCK, t.y0 + t.h - y0);
            std::vector<F32> heights((size_t)w * (size_t)h, nan());
            for (S32 y = 0; y < h; ++y)
                for (S32 x = 0; x < w; ++x)
                    heights[(size_t)y * (size_t)w + (size_t)x] = t.at(x0 + x, y0 + y);
            const LLSD body = WolfTerrainLevels::applyBody(plan.mLevel, x0, y0, w, h, heights, plan.mLabel);
            LLSD answer;
            for (S32 tries = 0; ; ++tries)
            {
                LLViewerRegion* rgn = here();   // looked up again after every wait: the region may be gone
                if (!rgn) { stopped("Stopped: you left the region (or it stopped answering)"); return; }
                answer = WolfTerrainLevels::postAndWait(rgn, body);
                if (answer["success"].asBoolean() || !answer["busy"].asBoolean() || tries + 1 >= BUSY_TRIES) break;
                mStatus = verb + ": the region asks to wait a moment...";
                llcoro::suspendUntilTimeout((F32)llmax(1, answer["retry_after"].asInteger()));
                if (mCancel) { stopped("Stopped as you asked"); return; }
            }
            if (!answer["success"].asBoolean())
            {
                if (sent == 0 && kind == KIND_APPLY)
                {
                    // nothing was changed: the step goes again (there is nothing to undo)
                    auto it = mHistory.find(region);
                    if (it != mHistory.end() && it->second.mDone > 0 && it->second.mSteps[it->second.mDone - 1].mSeq == seq)
                    {
                        it->second.mSteps.pop_back();
                        it->second.mDone = it->second.mSteps.size();
                        ++mHistoryVersion;
                    }
                    finish(false, label + " was not done. The region says: " + answer["message"].asString());
                    return;
                }
                stopped("Stopped: the region says \"" + answer["message"].asString() + "\"");
                return;
            }
            ++sent;
            changed += answer["changed"].asInteger();
            if (answer["changed"].asInteger() > 0)
            {
                // [W104 FEATFIX review 2026-11-11] the region remembers this as this login's last sky change (wolfterrainlevels.h)
                WolfTerrainLevels::noteChange(job_handle, WolfTerrainLevels::EDITOR_TERRAFORM);
            }
            refused += answer["refused"].asInteger();
            no_room += answer["no_room"].asInteger();
            if ((answer["refused"].asInteger() > 0 || answer["no_room"].asInteger() > 0) && reason.empty()) reason = answer["message"].asString();
            mProgress = (F32)sent / (F32)llmax((size_t)1, blocks.size());
            mStatus = llformat("%s: the region has set %d of %d block%s", verb.c_str(), sent, (S32)blocks.size(), blocks.size() == 1 ? "" : "s");
        }
        // [W104 FEATFIX 2026-11-11 B6] an Undo / Redo the region refused everywhere changed nothing: the history stays where it was
        // (the step can still be undone / redone, and is said not done) rather than move on as if it had gone through
        if (kind != KIND_APPLY && changed == 0 && (refused > 0 || no_room > 0))
        {
            const std::string verb_done = kind == KIND_UNDO ? "Undo of " : "Redo of ";
            finish(false, verb_done + label + " was not done: nothing could be changed. The region says: " + reason);
            return;
        }
        // the history moves on once the job went through
        auto it = mHistory.find(region);
        if (it != mHistory.end())
        {
            if (kind == KIND_UNDO && it->second.mDone > 0) --it->second.mDone;
            if (kind == KIND_REDO && it->second.mDone < it->second.mSteps.size()) ++it->second.mDone;
        }
        if (kind != KIND_APPLY) markPartial(false);
        const std::string what = kind == KIND_APPLY ? label + " is done" : kind == KIND_UNDO ? "Undo of " + label + " is done" : "Redo of " + label + " is done";
        if ((refused > 0 || no_room > 0) && changed == 0 && kind == KIND_APPLY)
        {
            // nothing at all went through (in-world test 11-10: every cell on land Shadow may not terraform): there is nothing to
            // undo, so the step goes, and the words say it was not done (not "done, but")
            auto h = mHistory.find(region);
            if (h != mHistory.end() && h->second.mDone > 0 && h->second.mSteps[h->second.mDone - 1].mSeq == seq)
            {
                h->second.mSteps.erase(h->second.mSteps.begin() + (std::ptrdiff_t)(h->second.mDone - 1));
                --h->second.mDone;
                ++mHistoryVersion;
            }
            finish(false, label + " was not done. The region says: " + reason);
            return;
        }
        if (refused > 0 || no_room > 0)
        {
            // Apply's Words(): the parcels and their owners it would not change. [W104 FEATFIX 2026-11-11 B6] the step counts as
            // done for what changed, and the words say how much did and did not
            finish(false, llformat("%s for %d m², but %d m² did not change. The region says: %s", what.c_str(), changed,
                                   refused + no_room, reason.c_str()));
            if (kind == KIND_APPLY) markStopped();
            return;
        }
        if (kind == KIND_APPLY) finish(true, llformat("Done: %s (%d m² of sky land changed).", plan.mLabel.c_str(), changed));
        else if (kind == KIND_UNDO) finish(true, "Undone: " + plan.mLabel + ".");
        else finish(true, "Redone: " + plan.mLabel + ".");
    }
}
