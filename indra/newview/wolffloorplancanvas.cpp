/**
 * @file wolffloorplancanvas.cpp
 * @brief WolfViewer: Room-Block Drag-and-Drop 2D + Live 3D House Studio (Studio v2).
 *        100% Native Vulkan-safe: exclusively LLRender::TRIANGLES and LLFontGL via gUIProgram.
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

#include "wolffloorplancanvas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

#include <boost/json.hpp>

#include "llfocusmgr.h"
#include "llfontgl.h"
#include "lllocalcliprect.h"
#include "llrender.h"
#include "llsdjson.h"
#include "lluictrlfactory.h"

namespace
{
    constexpr S32 MAX_FLOORS = 10;
    constexpr F32 MAX_COORD_M = 30.0f;
    constexpr F32 MAX_TOTAL_HEIGHT_M = 54.0f;
    constexpr F32 MIN_ROOM_M = 1.5f;
    constexpr F32 SNAP_MAGNET_M = 0.35f;
    constexpr size_t UNDO_LIMIT = 50;
    constexpr S32 TOOLBOX_W = 204;
    constexpr S32 HEADER_H = 28;
    constexpr S32 CARD_H = 40;
    constexpr S32 CARD_GAP = 4;

    static LLDefaultChildRegistry::Register<WolfFloorPlanCanvas> r_wolf_floorplan_canvas("wolf_floorplan_canvas");

    F32 clampf(F32 v, F32 lo, F32 hi) { return llmax(lo, llmin(hi, v)); }
    F32 r2(F32 v) { return std::round(v * 100.f) / 100.f; }
    S32 cm(F32 v) { return (S32)std::lround(v * 100.f); }
    F32 q05(F32 v) { return std::round(v * 20.f) / 20.f; }

    std::string strOr(const LLSD& v, const std::string& fb)
    {
        return (v.isDefined() && !v.asString().empty()) ? v.asString() : fb;
    }
    F32 realOr(const LLSD& v, F32 fb) { return v.isDefined() ? (F32)v.asReal() : fb; }

    LLColor4 rgb(S32 r, S32 g, S32 b, F32 a = 1.f)
    {
        return LLColor4((F32)r / 255.f, (F32)g / 255.f, (F32)b / 255.f, a);
    }

    // Studio palette (clean architectural dark canvas + crisp bright daylight 3D preview)
    const LLColor4 COL_TB_BG      = rgb(24, 30, 39);
    const LLColor4 COL_TB_BORDER  = rgb(46, 56, 70);
    const LLColor4 COL_CARD_BG    = rgb(34, 42, 54);
    const LLColor4 COL_CARD_HOV   = rgb(46, 58, 74);
    const LLColor4 COL_TAB_ON     = rgb(56, 128, 198);
    const LLColor4 COL_TAB_OFF    = rgb(34, 42, 54);
    const LLColor4 COL_CANVAS_BG  = rgb(22, 28, 36);
    const LLColor4 COL_GRID_MINOR = rgb(34, 43, 55);
    const LLColor4 COL_GRID_MAJOR = rgb(48, 62, 78);
    const LLColor4 COL_ORIGIN     = rgb(76, 98, 124);
    const LLColor4 COL_ACCENT     = rgb(64, 156, 240);
    const LLColor4 COL_GOLD       = rgb(246, 198, 66);
    const LLColor4 COL_DANGER     = rgb(214, 72, 72);
    const LLColor4 COL_TEXT       = rgb(232, 238, 244);
    const LLColor4 COL_MUTED      = rgb(146, 162, 180);
    const LLColor4 COL_SKY_TOP    = rgb(134, 174, 214);
    const LLColor4 COL_SKY_BOT    = rgb(212, 228, 240);

    const std::array<const char*, 4> SWINGS = { "in_left", "in_right", "out_left", "out_right" };

    // ─── Vulkan-safe 100% LLRender::TRIANGLES drawing primitives (zero LLRender::LINES) ───

    inline void unbindTex()
    {
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }

    void fillRect(F32 x0, F32 y0, F32 x1, F32 y1, const LLColor4& col)
    {
        gGL.color4fv(col.mV);
        gGL.begin(LLRender::TRIANGLES);
        gGL.vertex2f(x0, y0); gGL.vertex2f(x1, y0); gGL.vertex2f(x1, y1);
        gGL.vertex2f(x0, y0); gGL.vertex2f(x1, y1); gGL.vertex2f(x0, y1);
        gGL.end();
    }

    void fillRectGradV(F32 x0, F32 y0, F32 x1, F32 y1, const LLColor4& bot, const LLColor4& top)
    {
        gGL.begin(LLRender::TRIANGLES);
        gGL.color4fv(top.mV); gGL.vertex2f(x0, y1);
        gGL.color4fv(bot.mV); gGL.vertex2f(x0, y0);
        gGL.color4fv(bot.mV); gGL.vertex2f(x1, y0);
        gGL.color4fv(top.mV); gGL.vertex2f(x0, y1);
        gGL.color4fv(bot.mV); gGL.vertex2f(x1, y0);
        gGL.color4fv(top.mV); gGL.vertex2f(x1, y1);
        gGL.end();
    }

    void strokeRect(F32 x0, F32 y0, F32 x1, F32 y1, F32 t, const LLColor4& col)
    {
        fillRect(x0, y1 - t, x1, y1, col);
        fillRect(x0, y0, x1, y0 + t, col);
        fillRect(x0, y0, x0 + t, y1, col);
        fillRect(x1 - t, y0, x1, y1, col);
    }

    void drawQuadLine(F32 x0, F32 y0, F32 x1, F32 y1, F32 thickPx, const LLColor4& col)
    {
        const F32 dx = x1 - x0, dy = y1 - y0;
        const F32 len = std::hypot(dx, dy);
        if (len < 0.05f) return;
        const F32 nx = -dy / len * thickPx * 0.5f;
        const F32 ny =  dx / len * thickPx * 0.5f;
        const F32 cx = dx / len * (thickPx * 0.25f);
        const F32 cy = dy / len * (thickPx * 0.25f);
        gGL.color4fv(col.mV);
        gGL.begin(LLRender::TRIANGLES);
        gGL.vertex2f(x0 - cx + nx, y0 - cy + ny);
        gGL.vertex2f(x0 - cx - nx, y0 - cy - ny);
        gGL.vertex2f(x1 + cx - nx, y1 + cy - ny);
        gGL.vertex2f(x0 - cx + nx, y0 - cy + ny);
        gGL.vertex2f(x1 + cx - nx, y1 + cy - ny);
        gGL.vertex2f(x1 + cx + nx, y1 + cy + ny);
        gGL.end();
    }

    void drawDashedQuadLine(F32 x0, F32 y0, F32 x1, F32 y1, F32 dashPx, F32 gapPx, F32 thickPx, const LLColor4& col)
    {
        const F32 dx = x1 - x0, dy = y1 - y0;
        const F32 len = std::hypot(dx, dy);
        if (len < 1.f) return;
        const F32 ux = dx / len, uy = dy / len;
        for (F32 s = 0.f; s < len; s += dashPx + gapPx)
        {
            const F32 e = llmin(len, s + dashPx);
            drawQuadLine(x0 + ux * s, y0 + uy * s, x0 + ux * e, y0 + uy * e, thickPx, col);
        }
    }

    void fillCircle(F32 cx, F32 cy, F32 r, const LLColor4& col, S32 segs = 14)
    {
        gGL.color4fv(col.mV);
        gGL.begin(LLRender::TRIANGLES);
        for (S32 i = 0; i < segs; ++i)
        {
            const F32 a0 = F_TWO_PI * (F32)i / (F32)segs;
            const F32 a1 = F_TWO_PI * (F32)(i + 1) / (F32)segs;
            gGL.vertex2f(cx, cy);
            gGL.vertex2f(cx + std::cos(a0) * r, cy + std::sin(a0) * r);
            gGL.vertex2f(cx + std::cos(a1) * r, cy + std::sin(a1) * r);
        }
        gGL.end();
    }

    void drawArcQuad(F32 cx, F32 cy, F32 r, F32 a0, F32 a1, F32 thickPx, const LLColor4& col, S32 segs = 10)
    {
        for (S32 i = 0; i < segs; ++i)
        {
            const F32 t0 = a0 + (a1 - a0) * (F32)i / (F32)segs;
            const F32 t1 = a0 + (a1 - a0) * (F32)(i + 1) / (F32)segs;
            drawQuadLine(cx + std::cos(t0) * r, cy + std::sin(t0) * r,
                         cx + std::cos(t1) * r, cy + std::sin(t1) * r, thickPx, col);
        }
    }

    void drawPillButton(const LLRect& r, const std::string& label, bool active, bool danger = false)
    {
        const LLColor4 bg = danger ? rgb(148, 44, 48) : (active ? COL_TAB_ON : rgb(40, 50, 64));
        const LLColor4 bd = danger ? rgb(208, 92, 92) : (active ? rgb(118, 186, 250) : rgb(70, 86, 106));
        unbindTex();
        fillRect((F32)r.mLeft, (F32)r.mBottom, (F32)r.mRight, (F32)r.mTop, bg);
        strokeRect((F32)r.mLeft, (F32)r.mBottom, (F32)r.mRight, (F32)r.mTop, 1.f, bd);
        LLFontGL::getFontSansSerifSmall()->renderUTF8(
            label, 0, (F32)r.getCenterX(), (F32)r.getCenterY(),
            active || danger ? LLColor4::white : COL_TEXT,
            LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }

    struct SegDist { F32 dist; F32 t; F32 x; F32 y; };
    SegDist distToSeg(F32 px, F32 py, F32 x0, F32 y0, F32 x1, F32 y1)
    {
        const F32 dx = x1 - x0, dy = y1 - y0;
        const F32 l2 = dx * dx + dy * dy;
        if (l2 < 1e-10f) return { std::hypot(px - x0, py - y0), 0.f, x0, y0 };
        const F32 t = clampf(((px - x0) * dx + (py - y0) * dy) / l2, 0.f, 1.f);
        const F32 x = x0 + t * dx, y = y0 + t * dy;
        return { std::hypot(px - x, py - y), t, x, y };
    }

    bool openingIsDoor(const std::string& kind)
    {
        return kind.find("door") != std::string::npos ||
               kind == "archway" ||
               kind == "roller_shutter" ||
               kind == "hangar_door" ||
               kind == "stage_arch" ||
               kind == "portcullis_gate";
    }

    bool isExteriorOkComp(const std::string& kind)
    {
        return kind == "exterior_lantern" ||
               kind == "round_turret" ||
               kind == "spire_turret" ||
               kind == "fort_curtain";
    }

    template <typename FloorT>
    void snapTurretToCorner(const FloorT* fl, const std::string& kind, F32& wx, F32& wy)
    {
        if (!fl || (kind != "round_turret" && kind != "spire_turret")) return;
        F32 bestX = wx, bestY = wy, bestD = 0.70f;
        for (const auto& r : fl->rooms)
        {
            if (r.kind != "room") continue;
            const F32 cx = (r.x0 + r.x1) * 0.5f, cy = (r.y0 + r.y1) * 0.5f;
            for (F32 rx : { r.x0, r.x1 })
            {
                for (F32 ry : { r.y0, r.y1 })
                {
                    const F32 tx = rx + (rx < cx ? -0.10f : 0.10f);
                    const F32 ty = ry + (ry < cy ? -0.10f : 0.10f);
                    const F32 d = std::hypot(wx - rx, wy - ry);
                    if (d < bestD) { bestD = d; bestX = r2(tx); bestY = r2(ty); }
                }
            }
        }
        wx = bestX;
        wy = bestY;
    }

    struct StairBodyBox { F32 cx, cy, hx, hy, yawDeg; };
    struct StairGeom2D
    {
        std::vector<StairBodyBox> boxes;
        StairBodyBox entryBox = { 0.f, 0.f, 0.f, 0.f, 0.f };
        bool hasEntryBox = false;
        std::vector<LLVector2> samples;
        LLVector2 entryPt;
        LLVector2 exitPt;
        F32 selHX = 2.25f;
        F32 selHY = 0.625f;
        F32 rad = 0.f;
    };

    StairGeom2D stairBodyBoxesAndSamples(const std::string& kind, F32 cx, F32 cy, F32 widthM, F32 lengthM, F32 yawDeg, F32 margin = 0.05f)
    {
        StairGeom2D out;
        const F32 w = (widthM > 0.f) ? widthM : 1.25f;
        const F32 L = (lengthM > 0.f) ? lengthM : 4.5f;
        const F32 rad = yawDeg * DEG_TO_RAD;
        const F32 ca = std::cos(rad), sa = std::sin(rad);
        auto wpt = [&](F32 lx, F32 ly) { return LLVector2(cx + ca * lx - sa * ly, cy + sa * lx + ca * ly); };
        if (kind == "spiral_stair")
        {
            const F32 r = llmax(1.30f, w * 1.15f);
            const F32 ri = llmax(0.2f, r - 0.08f);
            const LLVector2 eb = wpt(r + 0.50f, 0.05f);
            out.boxes = { { cx, cy, r + margin, r + margin, 0.f } };
            out.entryBox = { eb.mV[0], eb.mV[1], 0.50f, 0.45f, yawDeg };
            out.hasEntryBox = true;
            out.samples = { LLVector2(cx, cy), LLVector2(cx + ri, cy), LLVector2(cx - ri, cy), LLVector2(cx, cy + ri), LLVector2(cx, cy - ri) };
            out.entryPt = wpt(r + 0.90f, 0.25f);
            out.exitPt = wpt(r + 0.30f, 0.f);
            out.selHX = r; out.selHY = r; out.rad = r;
            return out;
        }
        if (kind == "l_stair")
        {
            const F32 hl = L * 0.5f, hw = w * 0.5f;
            const LLVector2 b1 = wpt(0.f, -hl + hw);
            const LLVector2 b2 = wpt(hl - hw, 0.f);
            const LLVector2 eb = wpt(-hl - 0.60f, -hl + hw);
            out.boxes = {
                { b1.mV[0], b1.mV[1], hl + margin, hw + margin, yawDeg },
                { b2.mV[0], b2.mV[1], hw + margin, hl + margin, yawDeg }
            };
            out.entryBox = { eb.mV[0], eb.mV[1], 0.58f, llmax(0.35f, hw - 0.06f), yawDeg };
            out.hasEntryBox = true;
            out.samples = {
                wpt(-hl + 0.08f, -hl + hw),
                wpt(hl - hw, -hl + hw),
                wpt(hl - hw, hl - 0.08f),
                wpt(0.f, -hl + hw),
                wpt(hl - hw, 0.f)
            };
            out.entryPt = wpt(-hl - 1.10f, -hl + hw);
            out.exitPt = wpt(hl - hw, hl + 0.30f);
            out.selHX = hl; out.selHY = hl; out.rad = 0.f;
            return out;
        }
        if (kind == "u_stair")
        {
            const F32 hl = llmax(0.1f, L * 0.5f - 0.08f);
            const F32 hw = llmax(0.1f, w * 0.55f - 0.08f);
            const LLVector2 eb = wpt(-L * 0.5f - 0.60f, -w * 0.27f);
            out.boxes = { { cx, cy, L * 0.5f + margin, w * 0.55f + margin, yawDeg } };
            out.entryBox = { eb.mV[0], eb.mV[1], 0.58f, llmax(0.32f, w * 0.24f), yawDeg };
            out.hasEntryBox = true;
            out.samples = { wpt(0.f, 0.f), wpt(-hl, -hw), wpt(hl, -hw), wpt(hl, hw), wpt(-hl, hw) };
            out.entryPt = wpt(-L * 0.5f - 1.10f, -w * 0.27f);
            out.exitPt = wpt(-L * 0.5f - 0.30f, w * 0.27f);
            out.selHX = L * 0.5f; out.selHY = w * 0.55f; out.rad = 0.f;
            return out;
        }
        const F32 hl = llmax(0.1f, L * 0.5f - 0.08f);
        const F32 hw = llmax(0.1f, w * 0.5f - 0.08f);
        const LLVector2 eb = wpt(-L * 0.5f - 0.60f, 0.f);
        out.boxes = { { cx, cy, L * 0.5f + margin, w * 0.5f + margin, yawDeg } };
        out.entryBox = { eb.mV[0], eb.mV[1], 0.58f, llmax(0.35f, w * 0.45f), yawDeg };
        out.hasEntryBox = true;
        out.samples = { wpt(0.f, 0.f), wpt(-hl, -hw), wpt(hl, -hw), wpt(hl, hw), wpt(-hl, hw) };
        out.entryPt = wpt(-L * 0.5f - 1.10f, 0.f);
        out.exitPt = wpt(L * 0.5f + 0.30f, 0.f);
        out.selHX = L * 0.5f; out.selHY = w * 0.5f; out.rad = 0.f;
        return out;
    }

    bool pointInRoomBlocks(F32 px, F32 py, const std::vector<WolfFloorPlanCanvas::RoomBlock>& blocks, F32 tol = 0.05f)
    {
        for (const auto& r : blocks)
        {
            const F32 x0 = llmin(r.x0, r.x1) - tol, x1 = llmax(r.x0, r.x1) + tol;
            const F32 y0 = llmin(r.y0, r.y1) - tol, y1 = llmax(r.y0, r.y1) + tol;
            if (px >= x0 && px <= x1 && py >= y0 && py <= y1) return true;
        }
        return false;
    }

    void drawDashedCircle(F32 cx, F32 cy, F32 r, F32 thickPx, const LLColor4& col, S32 segs = 32)
    {
        for (S32 i = 0; i < segs; i += 2)
        {
            const F32 a0 = F_TWO_PI * (F32)i / (F32)segs;
            const F32 a1 = F_TWO_PI * (F32)(i + 1) / (F32)segs;
            drawQuadLine(cx + std::cos(a0) * r, cy + std::sin(a0) * r,
                         cx + std::cos(a1) * r, cy + std::sin(a1) * r, thickPx, col);
        }
    }

    std::string toLowerAscii(const std::string& s)
    {
        std::string out = s;
        for (char& ch : out)
        {
            if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        }
        return out;
    }

    bool isBalconyBlock(const WolfFloorPlanCanvas::RoomBlock& rb, S32 floorLevel)
    {
        if (rb.kind != "deck") return false;
        if (floorLevel > 0) return true;
        const std::string lbl = toLowerAscii(rb.label);
        return lbl.find("balcony") != std::string::npos ||
               lbl.find("mezzanine") != std::string::npos ||
               lbl.find("gallery") != std::string::npos;
    }

    F32 mezzanineRiseM(F32 floorHeightM)
    {
        if (floorHeightM >= 4.5f)
            return clampf(floorHeightM * 0.48f, 2.20f, floorHeightM - 2.30f);
        return llmax(1.90f, floorHeightM * 0.50f);
    }

    bool isInteriorMezzanineDeck(const WolfFloorPlanCanvas::StudioFloor& sf, S32 floorLevel,
                                 const WolfFloorPlanCanvas::RoomBlock& dk)
    {
        if (dk.kind != "deck") return false;
        const F32 dx0 = llmin(dk.x0, dk.x1), dx1 = llmax(dk.x0, dk.x1);
        const F32 dy0 = llmin(dk.y0, dk.y1), dy1 = llmax(dk.y0, dk.y1);
        const F32 dkArea = (dx1 - dx0) * (dy1 - dy0);
        if (dkArea < 0.25f) return false;
        F32 ovArea = 0.f;
        for (const auto& r : sf.rooms)
        {
            if (r.kind != "room") continue;
            const F32 ix0 = llmax(dx0, llmin(r.x0, r.x1)), ix1 = llmin(dx1, llmax(r.x0, r.x1));
            const F32 iy0 = llmax(dy0, llmin(r.y0, r.y1)), iy1 = llmin(dy1, llmax(r.y0, r.y1));
            if (ix1 > ix0 && iy1 > iy0) ovArea += (ix1 - ix0) * (iy1 - iy0);
        }
        ovArea = llmin(ovArea, dkArea);
        if (isBalconyBlock(dk, floorLevel) && ovArea >= 0.50f * dkArea) return true;
        return ovArea >= 0.80f * dkArea;
    }

    F32 componentFloorOffsetZ(const WolfFloorPlanCanvas::StudioFloor& sf, S32 floorLevel, F32 cx, F32 cy)
    {
        for (const auto& dk : sf.rooms)
        {
            if (!isInteriorMezzanineDeck(sf, floorLevel, dk)) continue;
            const F32 dx0 = llmin(dk.x0, dk.x1), dx1 = llmax(dk.x0, dk.x1);
            const F32 dy0 = llmin(dk.y0, dk.y1), dy1 = llmax(dk.y0, dk.y1);
            if (cx >= dx0 - 0.15f && cx <= dx1 + 0.15f && cy >= dy0 - 0.15f && cy <= dy1 + 0.15f)
                return mezzanineRiseM(sf.heightM);
        }
        return 0.f;
    }
}

WolfFloorPlanCanvas::WolfFloorPlanCanvas(const Params& p)
    : LLView(p)
{
    initDefaultCatalogue();
    loadStarterCottage();
    fitView();
}

void WolfFloorPlanCanvas::initDefaultCatalogue()
{
    mWallMats = {
        { "render", "Painted Plaster / Render", "#ebe5d8" },
        { "brick_red", "Red Brick", "#c97a63" },
        { "brick_yellow", "Yellow Brick", "#d6be86" },
        { "brick_brown", "Brown Brick", "#9e7c64" },
        { "stone_ashlar", "Cut Ashlar Stone", "#cfc8b9" },
        { "stone_grey", "Grey Stone", "#a8abb0" },
        { "stone_rubble", "Fieldstone / Rubble", "#9c9488" },
        { "clapboard", "Painted Clapboard", "#dfe4e8" },
        { "timber_boards", "Timber Boards", "#9e7854" },
        { "half_timber", "Half-Timber Infill", "#e8e0cf" },
        { "adobe", "Adobe Stucco", "#d8c0a0" },
        { "concrete", "Architectural Concrete", "#b8bcbf" },
        { "plaster_in", "Interior Plaster", "#efeae0" },
        { "metal_brushed", "Brushed Metal", "#b8bec4" },
        { "wood_light", "Light Wood Panelling", "#c9a579" },
        { "wood_dark", "Dark Wood Panelling", "#6e5038" },
        { "coral_stone", "Warm Limestone", "#dcd1be" },
        { "flint", "Knapped Flint", "#8b8c88" },
        { "log", "Timber Log", "#8f6742" },
        { "corrugated_iron", "Corrugated Steel", "#878d94" },
        { "zinc", "Titanium / Hull Plating", "#8a949e" },
        { "copper", "Patina Copper", "#6fa193" },
        { "lead", "Dark Industrial Metal", "#626770" },
        { "stone_panel", "Architectural Stone Panel", "#cfc9be" },
        { "stone_rusticated", "Rusticated Civic Stone", "#c4bba8" },
        { "glass_curtain", "Curtain-Wall Glass", "#7fa4be" }
    };
    mFloorMats = {
        { "floorboards", "Wood Floorboards", "#b58b60" },
        { "flagstones", "Stone Flagstones", "#a8a49c" },
        { "concrete", "Polished Concrete", "#bcbec0" },
        { "render", "Tinted Terrazzo / Tile", "#e2ded5" },
        { "stone_ashlar", "Smooth Limestone", "#cfc7b8" },
        { "wood_light", "Pale Timber Deck", "#c9a87c" },
        { "wood_dark", "Dark Oak Deck", "#75553b" },
        { "plaster_in", "Bright Interior Ceiling", "#f4f1ea" },
        { "metal_brushed", "Brushed Steel Deckplate", "#9aa2ab" },
        { "zinc", "Station Deck Grating", "#7c858f" },
        { "wood_chestnut", "Auditorium Parquet", "#8d5b3c" }
    };
    mRoofMats = {
        { "slate", "Slate Shingles", "#5d6873" },
        { "clay_tile", "Terracotta Clay Tile", "#b86446" },
        { "pantile", "Curved Pantile", "#c26c48" },
        { "wood_shingle", "Cedar Wood Shingles", "#8c6d50" },
        { "stone_slate", "Heavy Stone Slate", "#7a7d80" },
        { "thatch", "Traditional Thatch", "#b59d6b" },
        { "zinc", "Standing-Seam Zinc", "#8a949e" },
        { "copper", "Patina Copper", "#6fa193" },
        { "corrugated_iron", "Corrugated Metal", "#878d94" },
        { "lead", "Flat Lead Seam", "#7d828a" },
        { "felt", "Flat Bitumen / Membrane", "#55585c" }
    };
    mTrimMats = {
        { "paint", "Painted Wood Trim", "#ece9e2" },
        { "oak_frame", "Oak Timber Frame", "#7d5939" },
        { "wood_dark", "Dark Wood", "#543d2a" },
        { "wood_light", "Light Wood", "#c6a278" },
        { "dressed_stone", "Dressed Stone", "#d4cec2" },
        { "iron", "Wrought Iron", "#3d4045" },
        { "metal_brushed", "Brushed Aluminium", "#bcc2c9" },
        { "door_panelled", "Panelled Door Wood", "#6e4e35" },
        { "door_plank", "Rustic Plank Door", "#7c5838" },
        { "door_glazed", "Glazed Panel Door", "#6e4e35" }
    };
    mOpeningSpecs = {
        { "single_door", "Single Door", "door", 1.1f, 2.4f, 0.0f },
        { "double_door", "Double Door", "door", 1.8f, 2.5f, 0.0f },
        { "french_door", "French Doors", "door", 1.6f, 2.4f, 0.0f },
        { "grand_door", "Grand Entrance Door", "door", 2.1f, 2.8f, 0.0f },
        { "shopfront_door", "Shopfront Door", "door", 2.8f, 2.8f, 0.0f },
        { "industrial_door", "Industrial Steel Door", "door", 1.3f, 2.4f, 0.0f },
        { "castle_door", "Castle Timber Door", "door", 1.8f, 2.6f, 0.0f },
        { "portcullis_gate", "Portcullis Gatehouse", "door", 3.0f, 3.4f, 0.0f },
        { "sliding_glass_door", "Sliding Glass Door", "door", 2.4f, 2.5f, 0.0f },
        { "archway", "Open Archway", "door", 1.5f, 2.5f, 0.0f },
        { "garage_door", "Garage Door", "door", 3.0f, 2.6f, 0.0f },
        { "roller_shutter", "Roller Shutter", "door", 4.2f, 3.6f, 0.0f },
        { "hangar_door", "Hangar Blast Door", "door", 6.0f, 4.4f, 0.0f },
        { "stage_arch", "Stage Proscenium", "door", 7.0f, 4.6f, 0.0f },
        { "casement_window", "Casement Window", "window", 1.2f, 1.4f, 0.95f },
        { "sash_window", "Double-Hung Sash", "window", 1.2f, 1.7f, 0.85f },
        { "picture_window", "Picture Window", "window", 2.2f, 1.6f, 0.85f },
        { "french_window", "French Window", "window", 1.6f, 2.2f, 0.15f },
        { "bay_window", "Bay Window", "window", 2.2f, 1.6f, 0.85f },
        { "arch_window", "Arched Window", "window", 1.4f, 1.8f, 0.85f },
        { "gothic_window", "Gothic Lancet Window", "window", 1.3f, 2.2f, 0.85f },
        { "leaded_window", "Leaded Diamond Window", "window", 1.5f, 1.5f, 0.90f },
        { "shutter_window", "Shuttered Window", "window", 1.2f, 1.5f, 0.90f },
        { "round_window", "Round Rose Window", "window", 1.4f, 1.4f, 1.20f },
        { "arrow_slit", "Castle Arrow Slit", "window", 0.65f, 1.7f, 1.05f },
        { "loft_window", "Industrial Loft Window", "window", 2.1f, 1.7f, 0.85f },
        { "curtain_wall", "Curtain-Wall Glazing", "window", 4.8f, 2.8f, 0.15f },
        { "viewport_window", "Orbital Viewport", "window", 2.6f, 1.6f, 1.0f }
    };
    mStairSpecs = {
        { "straight_stair", "Straight Stairs", 1.30f, 5.0f },
        { "l_stair", "L-Turn Stairs", 1.35f, 4.0f },
        { "u_stair", "U-Turn Stairs", 2.50f, 3.6f },
        { "spiral_stair", "Spiral Stairs", 1.35f, 2.8f }
    };
    mRoofStyles = {
        { "gable", "Gable" }, { "hip", "Hip" }, { "flat_parapet", "Flat Parapet" },
        { "mansard", "Mansard" }, { "shed", "Shed / Lean-to" }, { "gambrel", "Gambrel" },
        { "pagoda", "Swept Pagoda" }, { "dome", "Dome" },
        { "sawtooth", "Industrial Sawtooth" }, { "barrel_vault", "Barrel Vault" },
        { "space_hull", "Orbital Hull Deck" }, { "crenellated", "Castle Battlements" }
    };
    mComponentTypes = {
        { "fireplace", "Fireplace" }, { "column", "Column" },
        { "ceiling_light", "Ceiling Light" }, { "exterior_lantern", "Exterior Lantern" },
        { "stage_platform", "Stage Platform" }, { "seating_tier", "Auditorium Seating" },
        { "desk_cluster", "Office Desk Pod" }, { "meeting_table", "Boardroom Table" },
        { "machinery_unit", "Factory Machinery" }, { "storage_rack", "Cargo Rack" },
        { "console_bank", "Command Console" }, { "reactor_core", "Power Core" },
        { "feature_wall", "Sculpted Wall Panel" }, { "lounge_set", "Sofa & Lounge Set" },
        { "dining_set", "Dining Table & Chairs" }, { "cabinet_shelf", "Cabinet & Bookcase" },
        { "round_turret", "Round Battlement Turret" }, { "spire_turret", "Conical Spire Turret" },
        { "fort_curtain", "Fortified Curtain Wall" },
        { "floor_teleporter", "Teleporter Switch" }
    };
    mRailingStyles = { "wood", "iron", "glass", "stone", "none" };
    mThemes = {
        { "cottage", "Stone Cottage", "stone_rubble", "#cfc6b6", "gable", "clay_tile", "#b86446", "oak_frame", "#7d5939", "floorboards", "#b88e60" },
        { "brick", "Red Brick Home", "brick_red", "#c97a63", "hip", "slate", "#5d6873", "paint", "#ece9e2", "floorboards", "#b48a5c" },
        { "modern", "Modern Glass Villa", "concrete", "#dcdad4", "flat_parapet", "felt", "#55585c", "metal_brushed", "#454a52", "stone_ashlar", "#d8d2c6" },
        { "cabin", "Timber Log Cabin", "log", "#8f6742", "gable", "wood_shingle", "#7a5c42", "wood_dark", "#543d2a", "wood_dark", "#7d5b3e" },
        { "townhouse", "Townhouse", "brick_brown", "#9a745d", "mansard", "slate", "#58626e", "dressed_stone", "#d4cec2", "flagstones", "#a8a49c" },
        { "med", "Mediterranean Villa", "adobe", "#ead9be", "hip", "pantile", "#c46c44", "paint", "#f2eee6", "render", "#dfd2be" },
        { "theatre", "Grand Theatre", "stone_rusticated", "#c4bba8", "barrel_vault", "copper", "#6fa193", "dressed_stone", "#d4cec2", "wood_chestnut", "#7b4338" },
        { "office", "Corporate Glass Office", "glass_curtain", "#7fa4be", "flat_parapet", "felt", "#55585c", "metal_brushed", "#454a52", "concrete", "#c6c9ce" },
        { "factory", "Industrial Factory", "corrugated_iron", "#7d858e", "sawtooth", "corrugated_iron", "#747c85", "iron", "#3d4045", "concrete", "#9fa3a8" },
        { "station", "Orbital Space Station", "zinc", "#7d8894", "space_hull", "zinc", "#6c7682", "metal_brushed", "#8e9aa6", "zinc", "#6f7a86" },
        { "castle", "Medieval Castle", "stone_grey", "#9d9a93", "crenellated", "stone_slate", "#6d7178", "dressed_stone", "#c8c1b4", "flagstones", "#9c968c" }
    };
    rebuildPaletteCards();
}

void WolfFloorPlanCanvas::rebuildPaletteCards()
{
    mCards.clear();
    // Rooms tab (23 visual drag cards matching WolfStorm Studio v2: Homes, Theatres, Offices, Factories, Space Stations, Decks/Dividers)
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Living Room", "6.0 x 5.0 m", "#b88e60", 6.0f, 5.0f, "floorboards", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Kitchen", "4.5 x 4.0 m", "#b0aba0", 4.5f, 4.0f, "flagstones", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Bedroom", "4.5 x 4.0 m", "#c9a87c", 4.5f, 4.0f, "wood_light", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Bathroom", "3.0 x 2.5 m", "#9db4c4", 3.0f, 2.5f, "render", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Hallway", "5.0 x 2.0 m", "#a8845a", 5.0f, 2.0f, "floorboards", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Great Hall", "8.0 x 6.0 m", "#cfc7b8", 8.0f, 6.0f, "stone_ashlar", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "lwing", "", "L-Wing (Merge)", "4.0 x 3.5 m", "#e6b873", 4.0f, 3.5f, "floorboards", "wood", -1 });
    // Castles & Forts
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Guard Tower", "4.5 x 4.5 m", "#8f8a82", 4.5f, 4.5f, "flagstones", "stone", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Gatehouse", "6.0 x 5.0 m", "#9c9488", 6.0f, 5.0f, "flagstones", "stone", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Curtain Gallery", "10.0 x 3.0 m", "#8a867e", 10.0f, 3.0f, "flagstones", "stone", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Armoury / Dungeon", "6.0 x 5.0 m", "#74706a", 6.0f, 5.0f, "flagstones", "stone", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "deck", "", "Battlement Walk", "8.0 x 2.5 m", "#a8a298", 8.0f, 2.5f, "flagstones", "stone", -1 });
    // Theatres
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Auditorium", "14.0 x 12.0 m", "#8b4340", 14.0f, 12.0f, "wood_chestnut", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Stage House", "14.0 x 7.0 m", "#5e4334", 14.0f, 7.0f, "wood_dark", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Foyer / Lobby", "10.0 x 5.0 m", "#d8ceb8", 10.0f, 5.0f, "stone_ashlar", "stone", -1 });
    // Offices
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Open Office", "12.0 x 8.0 m", "#8aa4b8", 12.0f, 8.0f, "concrete", "glass", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Boardroom", "8.0 x 5.0 m", "#9c8364", 8.0f, 5.0f, "floorboards", "glass", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Reception", "8.0 x 6.0 m", "#bcc6d0", 8.0f, 6.0f, "stone_ashlar", "glass", -1 });
    // Factories
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Factory Floor", "16.0 x 12.0 m", "#7e8690", 16.0f, 12.0f, "concrete", "iron", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Warehouse Bay", "12.0 x 10.0 m", "#6c747e", 12.0f, 10.0f, "concrete", "iron", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Loading Bay", "8.0 x 6.0 m", "#606872", 8.0f, 6.0f, "concrete", "iron", -1 });
    // Space Stations
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Command Bridge", "10.0 x 10.0 m", "#5f84a6", 10.0f, 10.0f, "zinc", "glass", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Hangar Bay", "14.0 x 12.0 m", "#52606e", 14.0f, 12.0f, "zinc", "iron", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Habitat Wing", "8.0 x 6.0 m", "#8a9ca8", 8.0f, 6.0f, "metal_brushed", "glass", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "room", "", "Airlock Module", "6.0 x 4.0 m", "#667480", 6.0f, 4.0f, "metal_brushed", "iron", -1 });
    // Decks & Divider
    mCards.push_back({ ToolboxTab::Rooms, "deck", "", "Porch / Deck", "5.0 x 2.5 m", "#c9a67a", 5.0f, 2.5f, "wood_light", "wood", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "deck", "", "Balcony", "4.0 x 2.0 m", "#8ab4d0", 4.0f, 2.0f, "wood_light", "glass", -1 });
    mCards.push_back({ ToolboxTab::Rooms, "divider", "", "Divider Wall", "3.5 m interior", "#cfc6b6", 3.5f, 0.16f, "plaster_in", "wood", -1 });

    // Doors tab (14) and Windows tab (14)
    for (const auto& op : mOpeningSpecs)
    {
        const bool isDoor = (op.category == "door");
        mCards.push_back({
            isDoor ? ToolboxTab::Doors : ToolboxTab::Windows, isDoor ? "door" : "window", op.id, op.title,
            llformat("%.1f x %.1f m", op.widthM, op.heightM),
            isDoor ? "#8c6242" : "#74b6de",
            op.widthM, op.heightM, "", "", -1
        });
    }

    // Items (Teleporter + Stairs + Components) tab
    {
        const CompSpec csTp = componentSpec("floor_teleporter");
        mCards.push_back({
            ToolboxTab::Items, "comp", "floor_teleporter", "Teleporter Switch",
            "1-click wall switch",
            "#38bce0", csTp.defW, csTp.defD, "", "", -1
        });
    }
    for (const auto& st : mStairSpecs)
    {
        const std::string detail = (st.id == "spiral_stair")
            ? llformat("UP -> floor above | d=%.1fm", llmax(1.30f, st.widthM * 1.15f) * 2.f)
            : llformat("UP -> floor above | %.1fx%.1fm", st.widthM, st.lengthM);
        mCards.push_back({
            ToolboxTab::Items, "stair", st.id, st.title,
            detail,
            "#c6a278", st.widthM, st.lengthM, "", "", -1
        });
    }
    for (const auto& ct : mComponentTypes)
    {
        if (ct.first == "floor_teleporter") continue;
        const CompSpec cs = componentSpec(ct.first);
        const char* sw = (ct.first == "fireplace") ? "#b57452" :
                         (ct.first == "ceiling_light") ? "#f4dc84" :
                         (ct.first == "exterior_lantern") ? "#e8b454" :
                         (ct.first == "stage_platform") ? "#8d5b3c" :
                         (ct.first == "seating_tier") ? "#8e3a40" :
                         (ct.first == "desk_cluster") ? "#c9a87c" :
                         (ct.first == "meeting_table") ? "#6e4e35" :
                         (ct.first == "machinery_unit") ? "#586878" :
                         (ct.first == "storage_rack") ? "#74828e" :
                         (ct.first == "console_bank") ? "#5ea6d0" :
                         (ct.first == "feature_wall") ? "#d4cec2" :
                         (ct.first == "lounge_set") ? "#8c4c3c" :
                         (ct.first == "dining_set") ? "#7a5234" :
                         (ct.first == "cabinet_shelf") ? "#6e4e35" :
                         (ct.first == "round_turret" || ct.first == "spire_turret" || ct.first == "fort_curtain") ? "#9d9a93" :
                         (ct.first == "reactor_core") ? "#7cd8ff" : "#b8bdc2";
        const std::string detail = cs.resizable
            ? llformat("%.1f x %.1f m", cs.defW, cs.defD)
            : (ct.first == "ceiling_light" ? std::string("Ceiling fixture") : std::string("Wall fixture"));
        mCards.push_back({
            ToolboxTab::Items, "comp", ct.first, ct.second,
            detail, sw, cs.defW, cs.defD, "", "", -1
        });
    }

    // Themes tab
    for (S32 i = 0; i < (S32)mThemes.size(); ++i)
    {
        const auto& th = mThemes[i];
        mCards.push_back({
            ToolboxTab::Themes, "theme", th.id, th.title,
            th.roofStyle + " roof", th.extColor, 1.f, 1.f, th.floorMat, "", i
        });
    }
}

void WolfFloorPlanCanvas::setCatalogue(const LLSD& cat)
{
    if (!cat.isMap()) return;
    auto readMats = [](const LLSD& arr, std::vector<MatItem>& dst) {
        if (!arr.isArray() || arr.size() == 0) return;
        dst.clear();
        for (const LLSD& m : llsd::inArray(arr))
        {
            if (m.isMap() && !m["id"].asString().empty())
            {
                dst.push_back({ m["id"].asString(), strOr(m["title"], m["id"].asString()), strOr(m["default_color"], "#ebe5d8") });
            }
        }
    };
    readMats(cat["wall_materials"], mWallMats);
    readMats(cat["floor_materials"], mFloorMats);
    readMats(cat["roof_materials"], mRoofMats);
    readMats(cat["trim_materials"], mTrimMats);
    if (cat["opening_types"].isArray() && cat["opening_types"].size() > 0)
    {
        mOpeningSpecs.clear();
        for (const LLSD& o : llsd::inArray(cat["opening_types"]))
        {
            if (!o.isMap() || o["id"].asString().empty()) continue;
            mOpeningSpecs.push_back({ o["id"].asString(), strOr(o["title"], o["id"].asString()),
                                      strOr(o["category"], "door"), realOr(o["width_m"], 1.1f),
                                      realOr(o["height_m"], 2.4f), realOr(o["sill_m"], 0.0f) });
        }
    }
    if (cat["stair_types"].isArray() && cat["stair_types"].size() > 0)
    {
        mStairSpecs.clear();
        for (const LLSD& s : llsd::inArray(cat["stair_types"]))
        {
            if (!s.isMap() || s["id"].asString().empty()) continue;
            mStairSpecs.push_back({ s["id"].asString(), strOr(s["title"], s["id"].asString()),
                                    realOr(s["width_m"], 1.25f), realOr(s["length_m"], 4.5f) });
        }
    }
    if (cat["roof_styles"].isArray() && cat["roof_styles"].size() > 0)
    {
        mRoofStyles.clear();
        for (const LLSD& r : llsd::inArray(cat["roof_styles"]))
        {
            if (r.isMap() && !r["id"].asString().empty())
            {
                mRoofStyles.emplace_back(r["id"].asString(), strOr(r["title"], r["id"].asString()));
            }
        }
    }
    if (cat["component_types"].isArray() && cat["component_types"].size() > 0)
    {
        mComponentTypes.clear();
        for (const LLSD& c : llsd::inArray(cat["component_types"]))
        {
            if (c.isMap() && !c["id"].asString().empty())
            {
                mComponentTypes.emplace_back(c["id"].asString(), strOr(c["title"], c["id"].asString()));
            }
        }
    }
    if (cat["railing_styles"].isArray() && cat["railing_styles"].size() > 0)
    {
        mRailingStyles.clear();
        for (const LLSD& r : llsd::inArray(cat["railing_styles"]))
        {
            if (!r.asString().empty()) mRailingStyles.push_back(r.asString());
        }
    }
    rebuildPaletteCards();
    notifyChanged(false);
}

std::vector<std::string> WolfFloorPlanCanvas::templateTitles() const
{
    return {
        "Cozy Cottage",
        "Two-Storey Family House",
        "Modern Courtyard Villa",
        "Townhouse Shop & Flat",
        "Grand Playhouse Theatre",
        "Glass Curtain-Wall Office",
        "Industrial Factory & Warehouse",
        "Orbital Space Station Hub",
        "Medieval Castle Keep"
    };
}

void WolfFloorPlanCanvas::loadStarterCottage()
{
    mPlan = StudioPlan();
    mPlan.title = "Cozy Cottage";
    mPlan.extMat = "stone_rubble";
    mPlan.extColor = "#cfc6b6";
    mPlan.roof = { "gable", 32.0f, 0.55f, "clay_tile", "#b86446", "oak_frame", "#7d5939" };
    StudioFloor f;
    f.level = 0; f.heightM = 4.2f; f.slabThicknessM = 0.28f;
    f.rooms = {
        { "b0", "room", "Living Room", -6.0f, -4.5f, 1.5f, 4.5f, "", "floorboards", "#b88e60", "plaster_in", "#f2ece0", "plaster_in", "#f4f0e8", "wood" },
        { "b1", "room", "Kitchen",      1.5f, -4.5f, 6.0f, 4.5f, "", "flagstones",  "#b0aba0", "plaster_in", "#f4f1ea", "plaster_in", "#f4f0e8", "wood" },
        { "b2", "deck", "Front Porch", -5.0f, -7.0f, 5.0f, -4.5f, "", "wood_light", "#c9a67a", "plaster_in", "#f2ece0", "plaster_in", "#f4f0e8", "wood" }
    };
    f.openings = {
        { "o0", "single_door", -1.95f, -4.5f, 1.1f, 2.4f, 0.0f, "in_left", "door_plank", "#7c5838" },
        { "o1", "casement_window", -4.35f, -4.5f, 1.2f, 1.4f, 0.95f, "in_left", "paint", "#f0ece4" },
        { "o2", "casement_window", 3.75f, -4.5f, 1.2f, 1.4f, 0.95f, "in_left", "paint", "#f0ece4" },
        { "o3", "bay_window", -2.25f, 4.5f, 2.2f, 1.6f, 0.85f, "in_left", "paint", "#f0ece4" },
        { "o4", "archway", 1.5f, 0.0f, 1.6f, 2.5f, 0.0f, "in_left", "oak_frame", "#7d5939" }
    };
    f.components = {
        { "c0", "fireplace", -5.45f, 0.0f, 0.f, 0.f, 0.f, "stone_rubble", "#9e9688" },
        { "c1", "ceiling_light", -2.25f, 0.0f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c2", "ceiling_light", 3.75f, 0.0f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c3", "exterior_lantern", -0.8f, -4.85f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c4", "lounge_set", -2.25f, 1.8f, 90.f, 0.f, 0.f, "wood_dark", "#8c4c3c" },
        { "c5", "dining_set", 4.25f, 1.7f, 0.f, 0.f, 0.f, "wood_dark", "#7a5234" }
    };
    mPlan.floors.push_back(std::move(f));
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadStarterFamily()
{
    mPlan = StudioPlan();
    mPlan.title = "Two-Storey Family House";
    mPlan.extMat = "brick_red";
    mPlan.extColor = "#c97a63";
    mPlan.roof = { "hip", 28.0f, 0.6f, "slate", "#5d6873", "paint", "#ece9e2" };
    StudioFloor f0;
    f0.level = 0; f0.heightM = 4.0f; f0.slabThicknessM = 0.28f;
    f0.rooms = {
        { "b0", "room", "Living Hall",     -7.5f, -5.5f, 0.0f, 5.5f, "", "floorboards", "#b48a5c", "plaster_in", "#f0ece4", "plaster_in", "#f4f1ea", "wood" },
        { "b1", "room", "Garage & Utility", 0.0f, -5.5f, 7.5f, 5.5f, "", "concrete",    "#b6b9bd", "plaster_in", "#f0ece4", "plaster_in", "#f4f1ea", "wood" },
        { "b2", "deck", "Front Porch",     -6.0f, -8.0f, -0.5f, -5.5f, "", "wood_light", "#c4a176", "plaster_in", "#f0ece4", "plaster_in", "#f4f1ea", "wood" }
    };
    f0.openings = {
        { "o0", "double_door", -3.6f, -5.5f, 1.8f, 2.5f, 0.0f, "in_left", "door_panelled", "#543c2c" },
        { "o1", "garage_door", 3.9f, -5.5f, 3.2f, 2.6f, 0.0f, "in_left", "paint", "#e2dfd7" },
        { "o2", "sliding_glass_door", -3.75f, 5.5f, 2.4f, 2.5f, 0.0f, "in_left", "paint", "#ece9e2" },
        { "o3", "picture_window", -7.5f, 0.0f, 2.4f, 1.6f, 0.85f, "in_left", "paint", "#ece9e2" },
        { "o4", "single_door", 0.0f, -1.87f, 1.1f, 2.4f, 0.0f, "in_right", "door_panelled", "#7a583e" }
    };
    f0.components = {
        { "c0", "ceiling_light", -3.75f, -1.8f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c1", "ceiling_light", 3.75f, 0.0f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c2", "exterior_lantern", -2.0f, -5.85f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c3", "lounge_set", -4.2f, -1.8f, 0.f, 0.f, 0.f, "wood_dark", "#8c4c3c" },
        { "c4", "cabinet_shelf", 6.4f, 2.8f, -90.f, 0.f, 0.f, "wood_dark", "#6e4e35" },
        { "c5", "floor_teleporter", -1.30f, -5.32f, 0.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    StudioFloor f1;
    f1.level = 1; f1.heightM = 3.8f; f1.slabThicknessM = 0.25f;
    f1.rooms = {
        { "b0", "room", "Landing & Lounge", -7.5f, -5.5f, 0.0f, 5.5f, "", "floorboards", "#b48a5c", "plaster_in", "#f0ece4", "plaster_in", "#f4f1ea", "wood" },
        { "b1", "room", "Main Bedroom",      0.0f, -5.5f, 7.5f, 5.5f, "", "floorboards", "#c0996d", "plaster_in", "#f0ece4", "plaster_in", "#f4f1ea", "wood" },
        { "b2", "deck", "Balcony",          -6.0f, -7.5f, -0.5f, -5.5f, "", "wood_light", "#c6a278", "plaster_in", "#f0ece4", "plaster_in", "#f4f1ea", "glass" }
    };
    f1.openings = {
        { "o0", "sliding_glass_door", -3.75f, -5.5f, 1.8f, 2.4f, 0.0f, "in_left", "paint", "#ece9e2" },
        { "o1", "casement_window", 3.75f, -5.5f, 1.6f, 1.4f, 0.95f, "in_left", "paint", "#ece9e2" },
        { "o2", "arch_window", 3.75f, 5.5f, 1.6f, 1.8f, 0.85f, "in_left", "paint", "#ece9e2" },
        { "o3", "single_door", 0.0f, -1.87f, 1.1f, 2.4f, 0.0f, "in_left", "door_panelled", "#7a583e" }
    };
    f1.components = {
        { "c0", "ceiling_light", -3.75f, -2.2f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c1", "ceiling_light", 3.75f, 0.0f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c2", "floor_teleporter", -1.30f, -5.32f, 0.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    mPlan.floors = { std::move(f0), std::move(f1) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadStarterVilla()
{
    mPlan = StudioPlan();
    mPlan.title = "Modern Courtyard Villa";
    mPlan.extMat = "concrete";
    mPlan.extColor = "#dcdad4";
    mPlan.roof = { "flat_parapet", 10.0f, 0.6f, "felt", "#55585c", "metal_brushed", "#454a52" };
    StudioFloor f0;
    f0.level = 0; f0.heightM = 4.2f; f0.slabThicknessM = 0.28f;
    f0.rooms = {
        { "b0", "room", "Great Room",    -8.5f, -6.0f, 8.5f, 1.5f, "g0", "stone_ashlar", "#d8d2c6", "plaster_in", "#f5f4f0", "plaster_in", "#f6f5f2", "glass" },
        { "b1", "room", "Dining Wing",   -8.5f,  1.5f, 1.5f, 7.5f, "g0", "stone_ashlar", "#d8d2c6", "plaster_in", "#f5f4f0", "plaster_in", "#f6f5f2", "glass" },
        { "b2", "deck", "Courtyard Deck", 1.5f,  1.5f, 8.5f, 7.5f, "",   "wood_light",   "#c9a67a", "plaster_in", "#f5f4f0", "plaster_in", "#f6f5f2", "none" }
    };
    f0.openings = {
        { "o0", "sliding_glass_door", -0.85f, -6.0f, 3.2f, 2.5f, 0.0f, "in_left", "metal_brushed", "#454a52" },
        { "o1", "picture_window", 5.0f, 1.5f, 3.2f, 2.1f, 0.4f, "in_left", "metal_brushed", "#454a52" },
        { "o2", "sliding_glass_door", 1.5f, 4.5f, 2.4f, 2.5f, 0.0f, "in_left", "metal_brushed", "#454a52" },
        { "o3", "picture_window", -8.5f, 0.0f, 3.4f, 1.9f, 0.5f, "in_left", "metal_brushed", "#454a52" }
    };
    f0.components = {
        { "c1", "ceiling_light", -2.5f, -2.5f, 0.f, 0.f, 0.f, "metal_brushed", "#b0b6bd" },
        { "c2", "exterior_lantern", 2.5f, 1.9f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c3", "lounge_set", -4.6f, -2.6f, 0.f, 0.f, 0.f, "wood_dark", "#8c4c3c" },
        { "c4", "dining_set",  4.2f, -2.4f, 0.f, 0.f, 0.f, "wood_dark", "#7a5234" },
        { "c5", "floor_teleporter", -6.80f, -5.82f, 0.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    StudioFloor f1;
    f1.level = 1; f1.heightM = 3.8f; f1.slabThicknessM = 0.25f;
    f1.rooms = {
        { "b0", "room", "Upper Suite",  -8.5f, -6.0f, 1.5f, 7.5f, "", "floorboards", "#b08a60", "plaster_in", "#f2eee6", "plaster_in", "#f5f2eb", "glass" },
        { "b1", "deck", "Roof Terrace",  1.5f, -6.0f, 8.5f, 1.5f, "", "flagstones",  "#c8c4bc", "plaster_in", "#f2eee6", "plaster_in", "#f5f2eb", "glass" }
    };
    f1.openings = {
        { "o0", "sliding_glass_door", 1.5f, -2.25f, 2.4f, 2.5f, 0.0f, "in_left", "metal_brushed", "#454a52" },
        { "o1", "picture_window", -3.5f, -6.0f, 3.6f, 1.8f, 0.6f, "in_left", "metal_brushed", "#454a52" }
    };
    f1.components = {
        { "c0", "floor_teleporter", -6.80f, -5.82f, 0.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    mPlan.floors = { std::move(f0), std::move(f1) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadStarterTownhouse()
{
    mPlan = StudioPlan();
    mPlan.title = "Townhouse Shop & Flat";
    mPlan.extMat = "brick_brown";
    mPlan.extColor = "#9a745d";
    mPlan.roof = { "mansard", 42.0f, 0.45f, "slate", "#58626e", "dressed_stone", "#d4cec2" };
    StudioFloor f0;
    f0.level = 0; f0.heightM = 4.4f; f0.slabThicknessM = 0.25f;
    f0.rooms = { { "b0", "room", "Corner Shop", -4.5f, -7.0f, 4.5f, 7.0f, "", "flagstones", "#a8a49c", "plaster_in", "#f2eee6", "plaster_in", "#f5f2eb", "iron" } };
    f0.openings = {
        { "o0", "double_door", -1.8f, -7.0f, 1.6f, 2.5f, 0.0f, "in_left", "door_panelled", "#3d4c42" },
        { "o1", "picture_window", 1.98f, -7.0f, 2.8f, 2.2f, 0.45f, "in_left", "paint", "#3d4c42" },
        { "o2", "single_door", 0.0f, 7.0f, 1.1f, 2.4f, 0.0f, "in_left", "door_panelled", "#543c2c" }
    };
    f0.components = {
        { "c0", "ceiling_light", 0.0f, -1.8f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c1", "exterior_lantern", 0.0f, -7.4f, 0.f, 0.f, 0.f, "iron", "#3d4045" },
        { "c2", "cabinet_shelf", -3.5f, 0.2f, 90.f, 0.f, 0.f, "wood_dark", "#6e4e35" },
        { "c3", "floor_teleporter", 4.32f, -3.50f, 90.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    StudioFloor f1;
    f1.level = 1; f1.heightM = 3.8f; f1.slabThicknessM = 0.25f;
    f1.rooms = { { "b0", "room", "First-Floor Flat", -4.5f, -7.0f, 4.5f, 7.0f, "", "floorboards", "#b88e60", "plaster_in", "#f2eee6", "plaster_in", "#f5f2eb", "iron" } };
    f1.openings = {
        { "o0", "arch_window", -1.62f, -7.0f, 1.4f, 1.8f, 0.85f, "in_left", "paint", "#ece9e2" },
        { "o1", "arch_window",  1.62f, -7.0f, 1.4f, 1.8f, 0.85f, "in_left", "paint", "#ece9e2" }
    };
    f1.components = {
        { "c0", "floor_teleporter", 4.32f, -3.50f, 90.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    StudioFloor f2;
    f2.level = 2; f2.heightM = 3.6f; f2.slabThicknessM = 0.25f;
    f2.rooms = { { "b0", "room", "Attic Studio", -4.5f, -7.0f, 4.5f, 7.0f, "", "floorboards", "#b88e60", "plaster_in", "#f2eee6", "plaster_in", "#f5f2eb", "iron" } };
    f2.openings = { { "o0", "casement_window", 0.0f, -7.0f, 1.8f, 1.4f, 0.8f, "in_left", "paint", "#ece9e2" } };
    f2.components = {
        { "c0", "floor_teleporter", 4.32f, -3.50f, 90.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    mPlan.floors = { std::move(f0), std::move(f1), std::move(f2) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadStarterTheatre()
{
    mPlan = StudioPlan();
    mPlan.title = "Grand Playhouse Theatre";
    mPlan.extMat = "stone_rusticated";
    mPlan.extColor = "#c4bba8";
    mPlan.roof = { "barrel_vault", 28.0f, 0.6f, "copper", "#6fa193", "dressed_stone", "#d4cec2" };
    StudioFloor f0;
    f0.level = 0; f0.heightM = 8.0f; f0.slabThicknessM = 0.32f;
    f0.rooms = {
        { "b0", "room", "Foyer & Box Office",  -10.0f, -17.0f, 10.0f, -10.0f, "", "stone_ashlar",  "#dad2c4", "render", "#efe6d6", "render", "#f4ede0", "stone" },
        { "b1", "room", "Auditorium",          -10.0f, -10.0f, 10.0f,   7.5f, "", "wood_chestnut", "#7b4338", "render", "#efe6d6", "render", "#f4ede0", "wood" },
        { "b2", "room", "Stage House",         -10.0f,   7.5f, 10.0f,  16.0f, "", "wood_dark",     "#4f3a2c", "render", "#2e2a2d", "render", "#2b272a", "wood" },
        { "b3", "deck", "Dress Circle Balcony",-10.0f, -10.0f, 10.0f,  -5.0f, "", "wood_chestnut", "#7b4338", "render", "#efe6d6", "render", "#f4ede0", "wood" }
    };
    f0.openings = {
        { "o0", "grand_door",   0.0f, -17.0f,  2.6f, 3.2f, 0.0f, "in_left", "door_panelled", "#5e2b2b" },
        { "o1", "arch_window", -6.0f, -17.0f,  2.2f, 3.4f, 1.0f, "in_left", "dressed_stone", "#e2d9c8" },
        { "o2", "arch_window",  6.0f, -17.0f,  2.2f, 3.4f, 1.0f, "in_left", "dressed_stone", "#e2d9c8" },
        { "o3", "double_door",  0.0f, -10.0f,  2.4f, 2.6f, 0.0f, "in_left", "door_panelled", "#5e2b2b" },
        { "o4", "stage_arch",   0.0f,   7.5f, 11.0f, 5.8f, 0.0f, "in_left", "oak_frame",     "#8f6939" }
    };
    f0.components = {
        { "c0", "stage_platform", 0.0f,  11.6f, 0.f, 11.0f, 4.6f, "wood_chestnut", "#8d5b3c" },
        { "c1", "seating_tier",  -4.3f,   3.2f, 0.f,  6.4f, 3.4f, "wood_chestnut", "#7e2c32" },
        { "c2", "seating_tier",   4.3f,   3.2f, 0.f,  6.4f, 3.4f, "wood_chestnut", "#7e2c32" },
        { "c3", "seating_tier",  -4.3f,  -1.5f, 0.f,  6.4f, 3.4f, "wood_chestnut", "#7e2c32" },
        { "c4", "seating_tier",   4.3f,  -1.5f, 0.f,  6.4f, 3.4f, "wood_chestnut", "#7e2c32" },
        { "c5", "seating_tier",  -5.0f,  -7.6f, 0.f,  6.4f, 3.2f, "wood_chestnut", "#7e2c32" },
        { "c6", "seating_tier",   5.0f,  -7.6f, 0.f,  6.4f, 3.2f, "wood_chestnut", "#7e2c32" },
        { "c7", "ceiling_light",  0.0f, -13.5f, 0.f,  0.f,  0.f,  "iron",          "#3d4045" },
        { "c8", "ceiling_light",  0.0f,   0.8f, 0.f,  0.f,  0.f,  "iron",          "#3d4045" }
    };
    mPlan.floors = { std::move(f0) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadStarterOffice()
{
    mPlan = StudioPlan();
    mPlan.title = "Glass Curtain-Wall Office";
    mPlan.extMat = "glass_curtain";
    mPlan.extColor = "#7fa4be";
    mPlan.roof = { "flat_parapet", 8.0f, 0.5f, "felt", "#55585c", "metal_brushed", "#454a52" };
    StudioFloor f0;
    f0.level = 0; f0.heightM = 4.6f; f0.slabThicknessM = 0.25f;
    f0.rooms = { { "b0", "room", "Reception Lobby", -12.5f, -8.5f, 12.5f, 8.5f, "", "stone_ashlar", "#d6d8dc", "plaster_in", "#f2f3f5", "plaster_in", "#f4f5f7", "glass" } };
    f0.openings = {
        { "o0", "double_door", 0.0f, -8.5f, 2.4f, 2.6f, 0.0f, "in_left", "metal_brushed", "#454a52" },
        { "o1", "curtain_wall", -8.0f, -8.5f, 6.4f, 3.4f, 0.2f, "in_left", "metal_brushed", "#454a52" },
        { "o2", "curtain_wall",  8.0f, -8.5f, 6.4f, 3.4f, 0.2f, "in_left", "metal_brushed", "#454a52" },
        { "o3", "curtain_wall", 12.5f, 0.0f, 10.0f, 3.4f, 0.2f, "in_left", "metal_brushed", "#454a52" },
        { "o4", "curtain_wall", -12.5f, 0.0f, 10.0f, 3.4f, 0.2f, "in_left", "metal_brushed", "#454a52" }
    };
    f0.components = {
        { "c0", "desk_cluster", -5.0f, -1.5f, 0.f, 0.f, 0.f, "wood_light", "#c9a87c" },
        { "c1", "ceiling_light", 0.0f, 0.0f, 0.f, 0.f, 0.f, "metal_brushed", "#b0b6bd" },
        { "c2", "lounge_set", 5.2f, -2.8f, 0.f, 0.f, 0.f, "wood_dark", "#5e6a76" },
        { "c3", "floor_teleporter", 9.50f, 8.32f, 180.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    StudioFloor f1;
    f1.level = 1; f1.heightM = 4.2f; f1.slabThicknessM = 0.25f;
    f1.rooms = { { "b0", "room", "Open-Plan Offices", -12.5f, -8.5f, 12.5f, 8.5f, "", "concrete", "#c6c9ce", "plaster_in", "#f2f3f5", "plaster_in", "#f4f5f7", "glass" } };
    f1.openings = {
        { "o0", "curtain_wall", -5.5f, -8.5f, 9.0f, 3.0f, 0.25f, "in_left", "metal_brushed", "#454a52" },
        { "o1", "curtain_wall",  5.5f, -8.5f, 9.0f, 3.0f, 0.25f, "in_left", "metal_brushed", "#454a52" },
        { "o2", "curtain_wall",  0.0f,  8.5f, 12.0f, 3.0f, 0.25f, "in_left", "metal_brushed", "#454a52" }
    };
    f1.components = {
        { "c0", "desk_cluster", -6.2f, -2.5f, 0.f, 0.f, 0.f, "wood_light", "#c9a87c" },
        { "c1", "desk_cluster", -6.2f,  3.0f, 0.f, 0.f, 0.f, "wood_light", "#c9a87c" },
        { "c2", "desk_cluster",  1.2f, -2.5f, 0.f, 0.f, 0.f, "wood_light", "#c9a87c" },
        { "c3", "floor_teleporter", 9.50f, 8.32f, 180.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    StudioFloor f2;
    f2.level = 2; f2.heightM = 4.2f; f2.slabThicknessM = 0.25f;
    f2.rooms = { { "b0", "room", "Executive Boardroom", -12.5f, -8.5f, 12.5f, 8.5f, "", "floorboards", "#b08b63", "plaster_in", "#f2f3f5", "plaster_in", "#f4f5f7", "glass" } };
    f2.openings = {
        { "o0", "curtain_wall", 0.0f, -8.5f, 13.0f, 3.0f, 0.25f, "in_left", "metal_brushed", "#454a52" },
        { "o1", "curtain_wall", 0.0f,  8.5f, 13.0f, 3.0f, 0.25f, "in_left", "metal_brushed", "#454a52" }
    };
    f2.components = {
        { "c0", "meeting_table", -2.5f, 0.0f, 0.f, 0.f, 0.f, "wood_dark", "#5d432e" },
        { "c1", "meeting_table",  2.0f,  3.5f, 90.f, 0.f, 0.f, "wood_dark", "#5d432e" },
        { "c2", "floor_teleporter", 9.50f, 8.32f, 180.f, 0.f, 0.f, "metal_brushed", "#38bce0" }
    };
    mPlan.floors = { std::move(f0), std::move(f1), std::move(f2) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadStarterFactory()
{
    mPlan = StudioPlan();
    mPlan.title = "Industrial Factory & Warehouse";
    mPlan.extMat = "corrugated_iron";
    mPlan.extColor = "#7d858e";
    mPlan.roof = { "sawtooth", 28.0f, 0.5f, "corrugated_iron", "#747c85", "iron", "#3d4045" };
    StudioFloor f0;
    f0.level = 0; f0.heightM = 7.0f; f0.slabThicknessM = 0.32f;
    f0.rooms = {
        { "b0", "room", "Factory Floor", -18.5f, -8.5f, 6.0f, 8.5f, "", "concrete", "#9fa3a8", "concrete", "#b5b8bc", "lead", "#626770", "iron" },
        { "b1", "room", "Loading Bay",     6.0f, -8.5f, 18.5f, 1.5f, "", "concrete", "#90949a", "concrete", "#b5b8bc", "lead", "#626770", "iron" }
    };
    f0.openings = {
        { "o0", "roller_shutter", -11.15f, -8.5f, 4.6f, 4.0f, 0.0f, "up", "corrugated_iron", "#5f6870" },
        { "o1", "roller_shutter",  12.25f, -8.5f, 4.6f, 4.0f, 0.0f, "up", "corrugated_iron", "#5f6870" },
        { "o2", "single_door",      2.33f, -8.5f, 1.1f, 2.2f, 0.0f, "in_left", "iron", "#454a52" },
        { "o3", "loft_window",    -12.38f,  8.5f, 4.4f, 2.2f, 2.8f, "in_left", "iron", "#3d4045" },
        { "o4", "loft_window",     -0.12f,  8.5f, 4.4f, 2.2f, 2.8f, "in_left", "iron", "#3d4045" },
        { "o5", "roller_shutter",   6.0f,  -3.5f, 4.2f, 4.0f, 0.0f, "up", "corrugated_iron", "#5f6870" }
    };
    f0.components = {
        { "c0", "machinery_unit", -13.0f, 2.8f, 0.f, 0.f, 0.f, "iron", "#4f5c68" },
        { "c1", "machinery_unit",  -6.2f, 2.8f, 0.f, 0.f, 0.f, "iron", "#4f5c68" },
        { "c2", "storage_rack",    12.5f, -0.5f, 0.f, 0.f, 0.f, "metal_brushed", "#6a7480" },
        { "c3", "storage_rack",   -11.8f, -5.0f, 0.f, 0.f, 0.f, "metal_brushed", "#6a7480" },
        { "c4", "ceiling_light",   -6.2f, -1.0f, 0.f, 0.f, 0.f, "iron", "#3d4045" }
    };
    mPlan.floors = { std::move(f0) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadStarterStation()
{
    mPlan = StudioPlan();
    mPlan.title = "Orbital Space Station Hub";
    mPlan.extMat = "zinc";
    mPlan.extColor = "#7d8894";
    mPlan.roof = { "space_hull", 18.0f, 0.5f, "zinc", "#6c7682", "metal_brushed", "#8e9aa6" };
    StudioFloor f0;
    f0.level = 0; f0.heightM = 6.5f; f0.slabThicknessM = 0.35f;
    f0.rooms = {
        { "b0", "room", "Command Bridge",  -6.0f,  -6.0f,  6.0f,  6.0f, "", "zinc", "#6f7a86", "metal_brushed", "#b4bec8", "lead", "#505760", "glass" },
        { "b1", "room", "Habitat Wing",   -16.0f,  -3.5f, -6.0f,  3.5f, "", "metal_brushed", "#9ca6b0", "metal_brushed", "#c0cad2", "metal_brushed", "#b4bec8", "glass" },
        { "b2", "room", "Hangar Bay",       6.0f,  -7.5f, 23.5f,  7.5f, "", "zinc", "#5c646e", "zinc", "#84909c", "lead", "#485058", "iron" },
        { "b3", "room", "Docking Airlock", -3.5f, -11.0f,  3.5f, -6.0f, "", "metal_brushed", "#7e8690", "lead", "#6e7680", "lead", "#4e5660", "iron" }
    };
    f0.openings = {
        { "o0", "hangar_door",     23.5f,   0.0f, 9.0f, 4.8f, 0.0f, "slide", "metal_brushed", "#58626c" },
        { "o1", "viewport_window",  0.0f,   6.0f, 4.6f, 2.0f, 1.2f, "in_left", "metal_brushed", "#4e5864" },
        { "o2", "viewport_window",-16.0f,   0.0f, 3.4f, 1.6f, 1.1f, "in_left", "metal_brushed", "#4e5864" },
        { "o3", "double_door",      0.0f, -11.0f, 2.0f, 2.4f, 0.0f, "in_left", "metal_brushed", "#454a52" },
        { "o4", "double_door",      0.0f,  -6.0f, 2.0f, 2.4f, 0.0f, "in_left", "metal_brushed", "#454a52" },
        { "o5", "hangar_door",      6.0f,   0.0f, 5.0f, 3.6f, 0.0f, "slide", "metal_brushed", "#58626c" },
        { "o6", "double_door",     -6.0f,   0.0f, 2.0f, 2.4f, 0.0f, "in_left", "metal_brushed", "#454a52" }
    };
    f0.components = {
        { "c0", "reactor_core",  0.0f, 0.0f, 0.f, 0.f, 0.f, "metal_brushed", "#90b8d8" },
        { "c1", "console_bank",  0.0f, 4.2f, 0.f, 0.f, 0.f, "metal_brushed", "#5e6a76" },
        { "c2", "console_bank", -3.4f, 2.6f, 90.f, 0.f, 0.f, "metal_brushed", "#5e6a76" },
        { "c3", "storage_rack", 14.5f, 5.2f, 0.f, 0.f, 0.f, "metal_brushed", "#6a7480" },
        { "c4", "dining_set",  -11.2f, 0.0f, 0.f, 0.f, 0.f, "metal_brushed", "#7a8694" }
    };
    mPlan.floors = { std::move(f0) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadStarterCastle()
{
    mPlan = StudioPlan();
    mPlan.title = "Medieval Castle Keep";
    mPlan.extMat = "stone_grey";
    mPlan.extColor = "#9d9a93";
    mPlan.roof = { "crenellated", 10.0f, 0.45f, "stone_slate", "#6d7178", "dressed_stone", "#c8c1b4" };
    StudioFloor f0;
    f0.level = 0; f0.heightM = 5.2f; f0.slabThicknessM = 0.36f;
    f0.rooms = {
        { "b0", "room", "Great Hall",      -8.5f, -5.0f,  8.5f,  6.5f, "", "flagstones", "#9c968c", "render", "#dfd7c8", "wood_dark", "#58422f", "stone" },
        { "b1", "room", "SW Guard Tower", -11.0f, -8.0f, -5.0f, -5.0f, "", "flagstones", "#8f8a82", "render", "#d8d0c0", "wood_dark", "#58422f", "stone" },
        { "b2", "room", "SE Guard Tower",   5.0f, -8.0f, 11.0f, -5.0f, "", "flagstones", "#8f8a82", "render", "#d8d0c0", "wood_dark", "#58422f", "stone" },
        { "b3", "deck", "Porch / Deck",    -5.0f, -8.0f,  5.0f, -5.0f, "", "flagstones", "#948f87", "render", "#dfd7c8", "wood_dark", "#58422f", "stone" }
    };
    f0.openings = {
        { "o0", "portcullis_gate",  0.0f, -5.0f,  3.0f,  3.4f, 0.0f, "slide",   "dressed_stone", "#c8c1b4" },
        { "o1", "arch_window",     -8.0f, -8.0f,  1.2f,  1.9f, 1.2f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o2", "arch_window",      8.0f, -8.0f,  1.2f,  1.9f, 1.2f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o3", "arrow_slit",     -11.0f, -6.5f,  0.65f, 1.7f, 1.1f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o4", "arrow_slit",      11.0f, -6.5f,  0.65f, 1.7f, 1.1f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o5", "arch_window",     -8.5f,  0.75f, 1.3f,  2.1f, 1.2f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o6", "arch_window",      8.5f,  0.75f, 1.3f,  2.1f, 1.2f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o7", "arch_window",     -4.4f,  6.5f,  1.4f,  2.2f, 1.2f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o8", "arch_window",      4.4f,  6.5f,  1.4f,  2.2f, 1.2f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o9", "archway",         -6.75f,-5.0f,  1.5f,  2.5f, 0.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o10","archway",          6.75f,-5.0f,  1.5f,  2.5f, 0.0f, "in_left", "dressed_stone", "#c8c1b4" }
    };
    f0.components = {
        { "c0", "fireplace",         0.0f,  5.75f, -90.f, 1.15f, 2.6f,  "dressed_stone", "#9e988e" },
        { "c1", "dining_set",        0.0f, -0.2f,    0.f, 4.2f,  2.4f,  "wood_dark",     "#5e4028" },
        { "c2", "cabinet_shelf",     6.0f,  5.5f,  180.f, 2.2f,  0.85f, "wood_dark",     "#4f3622" },
        { "c3", "column",           -4.6f, -1.8f,    0.f, 0.65f, 0.65f, "dressed_stone", "#bfb8ac" },
        { "c4", "column",            4.6f, -1.8f,    0.f, 0.65f, 0.65f, "dressed_stone", "#bfb8ac" },
        { "c5", "ceiling_light",     0.0f,  0.5f,    0.f, 0.f,   0.f,   "iron",          "#3d4045" },
        { "c6", "exterior_lantern", -2.2f, -5.4f,    0.f, 0.f,   0.f,   "iron",          "#3d4045" },
        { "c7", "exterior_lantern",  2.2f, -5.4f,    0.f, 0.f,   0.f,   "iron",          "#3d4045" },
        { "c8", "round_turret",    -11.1f, -8.1f,    0.f, 3.6f,  3.6f,  "dressed_stone", "#9d9a93" },
        { "c9", "round_turret",     11.1f, -8.1f,    0.f, 3.6f,  3.6f,  "dressed_stone", "#9d9a93" },
        { "c10","spire_turret",     -8.6f,  6.6f,    0.f, 3.4f,  3.4f,  "dressed_stone", "#9d9a93" },
        { "c11","spire_turret",      8.6f,  6.6f,    0.f, 3.4f,  3.4f,  "dressed_stone", "#9d9a93" },
        { "c12","floor_teleporter", -8.32f,  4.20f,  -90.f, 0.f,   0.f,   "metal_brushed", "#38bce0" }
    };
    StudioFloor f1;
    f1.level = 1; f1.heightM = 4.4f; f1.slabThicknessM = 0.30f;
    f1.rooms = {
        { "b0", "room", "Lord's Solar",    -8.5f, -5.0f,  8.5f,  6.5f, "", "floorboards", "#9a7450", "render", "#e2dacb", "wood_dark", "#58422f", "stone" },
        { "b1", "room", "SW Watch Tower", -11.0f, -8.0f, -5.0f, -5.0f, "", "flagstones",  "#8f8a82", "render", "#d8d0c0", "wood_dark", "#58422f", "stone" },
        { "b2", "room", "SE Watch Tower",   5.0f, -8.0f, 11.0f, -5.0f, "", "flagstones",  "#8f8a82", "render", "#d8d0c0", "wood_dark", "#58422f", "stone" },
        { "b3", "deck", "Balcony",         -5.0f, -7.5f,  5.0f, -5.0f, "", "flagstones",  "#948f87", "render", "#dfd7c8", "wood_dark", "#58422f", "stone" }
    };
    f1.openings = {
        { "o0", "castle_door",  0.0f, -5.0f,  1.8f,  2.6f, 0.0f, "in_left", "door_plank",    "#5c3f28" },
        { "o1", "arch_window", -8.0f, -8.0f,  1.2f,  1.7f, 1.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o2", "arch_window",  8.0f, -8.0f,  1.2f,  1.7f, 1.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o3", "arrow_slit", -11.0f, -6.5f,  0.65f, 1.7f, 1.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o4", "arrow_slit",  11.0f, -6.5f,  0.65f, 1.7f, 1.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o5", "arch_window", -8.5f,  0.75f, 1.3f,  1.9f, 1.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o6", "arch_window",  8.5f,  0.75f, 1.3f,  1.9f, 1.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o7", "arch_window", -4.4f,  6.5f,  1.4f,  1.9f, 1.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o8", "arch_window",  4.4f,  6.5f,  1.4f,  1.9f, 1.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o9", "archway",     -6.75f,-5.0f,  1.5f,  2.4f, 0.0f, "in_left", "dressed_stone", "#c8c1b4" },
        { "o10","archway",      6.75f,-5.0f,  1.5f,  2.4f, 0.0f, "in_left", "dressed_stone", "#c8c1b4" }
    };
    f1.components = {
        { "c0", "lounge_set",        3.5f, 0.5f, 0.f, 3.4f, 2.3f, "wood_dark",     "#7a3030" },
        { "c1", "ceiling_light",     3.0f, 0.5f, 0.f, 0.f,  0.f,  "iron",          "#3d4045" },
        { "c2", "floor_teleporter", -8.32f, 4.20f, -90.f, 0.f,  0.f,  "metal_brushed", "#38bce0" }
    };
    mPlan.floors = { std::move(f0), std::move(f1) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

void WolfFloorPlanCanvas::loadBlankPlan()
{
    mPlan = StudioPlan();
    mPlan.title = "My Custom House";
    mPlan.extMat = "render";
    mPlan.extColor = "#ebe5d8";
    mPlan.roof = { "gable", 30.0f, 0.55f, "slate", "#5d6873", "paint", "#ece9e2" };
    StudioFloor f;
    f.level = 0; f.heightM = 4.0f; f.slabThicknessM = 0.28f;
    mPlan.floors = { std::move(f) };
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

bool WolfFloorPlanCanvas::loadTemplate(S32 idx)
{
    pushUndoSnapshot();
    if (idx == -1) loadBlankPlan();
    else if (idx == 0) loadStarterCottage();
    else if (idx == 1) loadStarterFamily();
    else if (idx == 2) loadStarterVilla();
    else if (idx == 3) loadStarterTownhouse();
    else if (idx == 4) loadStarterTheatre();
    else if (idx == 5) loadStarterOffice();
    else if (idx == 6) loadStarterFactory();
    else if (idx == 7) loadStarterStation();
    else if (idx == 8) loadStarterCastle();
    else return false;
    fitView();
    emitStatus("Loaded \"" + mPlan.title + "\".");
    notifyChanged(true);
    return true;
}

void WolfFloorPlanCanvas::clearToBlank()
{
    pushUndoSnapshot();
    loadBlankPlan();
    fitView();
    emitStatus("Cleared floor plan. Press Undo to restore.");
    notifyChanged(true);
}

void WolfFloorPlanCanvas::applyTheme(S32 idx)
{
    if (idx < 0 || idx >= (S32)mThemes.size()) return;
    pushUndoSnapshot();
    const HouseTheme& th = mThemes[idx];
    mPlan.extMat = th.extMat;
    mPlan.extColor = th.extColor;
    mPlan.roof.style = th.roofStyle;
    mPlan.roof.mat = th.roofMat;
    mPlan.roof.color = th.roofColor;
    mPlan.roof.trimMat = th.trimMat;
    mPlan.roof.trimColor = th.trimColor;
    for (auto& fl : mPlan.floors)
    {
        for (auto& r : fl.rooms)
        {
            if (r.kind == "room")
            {
                r.floorMat = th.floorMat;
                r.floorColor = th.floorColor;
            }
        }
    }
    emitStatus("Applied theme: " + th.title);
    notifyChanged(true);
}

// ─── Exact Integer-Centimetre Room-Block -> wolf_floorplan_v1 Compiler ───

WolfFloorPlanCanvas::CompiledFloor WolfFloorPlanCanvas::compileFloor(const StudioFloor& sf) const
{
    CompiledFloor out;
    out.level = sf.level;
    out.heightM = sf.heightM;
    out.slabThicknessM = sf.slabThicknessM;

    struct BoxCm { const RoomBlock* src; S32 x0, y0, x1, y1; };
    std::vector<BoxCm> boxes;
    std::vector<S32> xs, ys;
    for (const auto& r : sf.rooms)
    {
        if (r.kind != "room") continue;
        BoxCm b{ &r, cm(llmin(r.x0, r.x1)), cm(llmin(r.y0, r.y1)), cm(llmax(r.x0, r.x1)), cm(llmax(r.y0, r.y1)) };
        if (b.x1 - b.x0 < 20 || b.y1 - b.y0 < 20) continue;
        xs.push_back(b.x0); xs.push_back(b.x1);
        ys.push_back(b.y0); ys.push_back(b.y1);
        boxes.push_back(b);
    }
    // Cluster-snap slightly misaligned adjacent room coordinates (<= 18 cm) so walls weld crisply
    auto clusterCoords = [](std::vector<S32>& vals, S32 tolCm) -> std::map<S32, S32> {
        std::sort(vals.begin(), vals.end());
        vals.erase(std::unique(vals.begin(), vals.end()), vals.end());
        std::map<S32, S32> cmap;
        std::vector<S32> cluster;
        auto flush = [&]() {
            if (cluster.empty()) return;
            const S32 canon = cluster.front();
            for (S32 v : cluster) cmap[v] = canon;
            cluster.clear();
        };
        for (S32 v : vals)
        {
            if (cluster.empty() || v - cluster.back() <= tolCm) cluster.push_back(v);
            else { flush(); cluster.push_back(v); }
        }
        flush();
        return cmap;
    };
    const auto xMap = clusterCoords(xs, 18);
    const auto yMap = clusterCoords(ys, 18);
    xs.clear(); ys.clear();
    for (auto& b : boxes)
    {
        const S32 nx0 = xMap.at(b.x0), nx1 = xMap.at(b.x1);
        const S32 ny0 = yMap.at(b.y0), ny1 = yMap.at(b.y1);
        if (nx1 - nx0 >= 20) { b.x0 = nx0; b.x1 = nx1; }
        if (ny1 - ny0 >= 20) { b.y0 = ny0; b.y1 = ny1; }
        xs.push_back(b.x0); xs.push_back(b.x1);
        ys.push_back(b.y0); ys.push_back(b.y1);
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

    auto roomAt = [&](F32 cx, F32 cy) -> const BoxCm* {
        for (S32 i = (S32)boxes.size() - 1; i >= 0; --i)
        {
            const BoxCm& b = boxes[i];
            if (cx > (F32)b.x0 && cx < (F32)b.x1 && cy > (F32)b.y0 && cy < (F32)b.y1) return &b;
        }
        return nullptr;
    };
    auto sameSpace = [](const BoxCm* a, const BoxCm* b) -> bool {
        if (!a || !b) return false;
        return a->src->id == b->src->id || (!a->src->mergeGroup.empty() && a->src->mergeGroup == b->src->mergeGroup);
    };

    struct RawSeg
    {
        S32 ax, ay, bx, by;
        char dir;
        bool ext;
        F32 thick;
        std::string ma, ca, mb, cb;
    };
    std::vector<RawSeg> segs;

    // CCW exterior perimeter: +ey (LEFT of v0->v1) is interior (mat_a), -ey (RIGHT) is exterior (mat_b)
    for (S32 y : ys)
    {
        for (size_t i = 0; i + 1 < xs.size(); ++i)
        {
            const S32 xa = xs[i], xb = xs[i + 1];
            if (xb <= xa) continue;
            const F32 mx = 0.5f * (F32)(xa + xb);
            const BoxCm* rN = roomAt(mx, (F32)y + 1.f);
            const BoxCm* rS = roomAt(mx, (F32)y - 1.f);
            if ((!rN && !rS) || sameSpace(rN, rS)) continue;
            if (rN && !rS)
                segs.push_back({ xa, y, xb, y, 'E', true, 0.28f, rN->src->wallMat, rN->src->wallColor, mPlan.extMat, mPlan.extColor });
            else if (!rN && rS)
                segs.push_back({ xb, y, xa, y, 'W', true, 0.28f, rS->src->wallMat, rS->src->wallColor, mPlan.extMat, mPlan.extColor });
            else
                segs.push_back({ xa, y, xb, y, 'E', false, 0.16f, rN->src->wallMat, rN->src->wallColor, rS->src->wallMat, rS->src->wallColor });
        }
    }
    for (S32 x : xs)
    {
        for (size_t j = 0; j + 1 < ys.size(); ++j)
        {
            const S32 ya = ys[j], yb = ys[j + 1];
            if (yb <= ya) continue;
            const F32 my = 0.5f * (F32)(ya + yb);
            const BoxCm* rE = roomAt((F32)x + 1.f, my);
            const BoxCm* rW = roomAt((F32)x - 1.f, my);
            if ((!rE && !rW) || sameSpace(rE, rW)) continue;
            if (rE && !rW)
                segs.push_back({ x, yb, x, ya, 'S', true, 0.28f, rE->src->wallMat, rE->src->wallColor, mPlan.extMat, mPlan.extColor });
            else if (!rE && rW)
                segs.push_back({ x, ya, x, yb, 'N', true, 0.28f, rW->src->wallMat, rW->src->wallColor, mPlan.extMat, mPlan.extColor });
            else
                segs.push_back({ x, ya, x, yb, 'N', false, 0.16f, rW->src->wallMat, rW->src->wallColor, rE->src->wallMat, rE->src->wallColor });
        }
    }

    // Coalesce collinear segments ONLY across degree-2 vertices (preserves T-junctions)
    bool merged = true;
    while (merged)
    {
        merged = false;
        std::map<std::pair<S32, S32>, S32> deg;
        for (const auto& s : segs)
        {
            deg[{ s.ax, s.ay }]++;
            deg[{ s.bx, s.by }]++;
        }
        for (size_t i = 0; i < segs.size() && !merged; ++i)
        {
            if (deg[{ segs[i].bx, segs[i].by }] != 2) continue;
            for (size_t j = 0; j < segs.size(); ++j)
            {
                if (i == j) continue;
                const RawSeg& a = segs[i];
                const RawSeg& b = segs[j];
                if (b.ax == a.bx && b.ay == a.by && b.dir == a.dir && b.ext == a.ext &&
                    std::fabs(b.thick - a.thick) < 0.001f &&
                    b.ma == a.ma && b.ca == a.ca && b.mb == a.mb && b.cb == a.cb)
                {
                    segs[i].bx = b.bx;
                    segs[i].by = b.by;
                    segs.erase(segs.begin() + (ptrdiff_t)j);
                    merged = true;
                    break;
                }
            }
        }
    }

    std::map<std::pair<S32, S32>, S32> vertIdx;
    auto getV = [&](S32 xcm, S32 ycm) -> S32 {
        auto it = vertIdx.find({ xcm, ycm });
        if (it != vertIdx.end()) return it->second;
        const S32 id = (S32)out.vertices.size();
        out.vertices.emplace_back(r2((F32)xcm / 100.f), r2((F32)ycm / 100.f));
        vertIdx[{ xcm, ycm }] = id;
        return id;
    };

    for (size_t i = 0; i < segs.size(); ++i)
    {
        const RawSeg& s = segs[i];
        const S32 v0 = getV(s.ax, s.ay);
        const S32 v1 = getV(s.bx, s.by);
        out.wallV0.push_back(v0);
        out.wallV1.push_back(v1);
        out.walls.push_back({
            "w" + std::to_string(i),
            out.vertices[v0].mV[0], out.vertices[v0].mV[1],
            out.vertices[v1].mV[0], out.vertices[v1].mV[1],
            s.thick, s.ext, s.ma, s.ca, s.mb, s.cb
        });
    }

    auto snapV = [&](F32 xm, F32 ym) -> S32 {
        for (size_t i = 0; i < out.vertices.size(); ++i)
        {
            if (std::hypot(out.vertices[i].mV[0] - xm, out.vertices[i].mV[1] - ym) <= 0.12f) return (S32)i;
        }
        // Split host wall segment at T-junction when a divider endpoint lands on its interior
        for (size_t wi = 0; wi < out.walls.size(); ++wi)
        {
            const CompiledWall w = out.walls[wi];
            const F32 L = std::hypot(w.x1 - w.x0, w.y1 - w.y0);
            if (L < 0.25f) continue;
            const SegDist d = distToSeg(xm, ym, w.x0, w.y0, w.x1, w.y1);
            if (d.dist <= 0.12f && d.t * L > 0.08f && d.t * L < L - 0.08f)
            {
                const F32 px = w.x0 + (w.x1 - w.x0) * d.t;
                const F32 py = w.y0 + (w.y1 - w.y0) * d.t;
                const S32 vSplit = getV(cm(px), cm(py));
                const S32 oldV1 = out.wallV1[wi];
                if (vSplit != out.wallV0[wi] && vSplit != oldV1)
                {
                    out.wallV1[wi] = vSplit;
                    out.walls[wi].x1 = out.vertices[vSplit].mV[0];
                    out.walls[wi].y1 = out.vertices[vSplit].mV[1];
                    out.wallV0.push_back(vSplit);
                    out.wallV1.push_back(oldV1);
                    out.walls.push_back({
                        "w" + std::to_string(out.walls.size()),
                        out.vertices[vSplit].mV[0], out.vertices[vSplit].mV[1],
                        out.vertices[oldV1].mV[0], out.vertices[oldV1].mV[1],
                        w.thicknessM, w.exterior, w.matA, w.colorA, w.matB, w.colorB
                    });
                }
                return vSplit;
            }
        }
        return getV(cm(xm), cm(ym));
    };

    for (const auto& dv : sf.dividers)
    {
        if (std::hypot(dv.x1 - dv.x0, dv.y1 - dv.y0) < 0.3f) continue;
        const S32 v0 = snapV(dv.x0, dv.y0);
        const S32 v1 = snapV(dv.x1, dv.y1);
        out.wallV0.push_back(v0);
        out.wallV1.push_back(v1);
        out.walls.push_back({
            "w" + std::to_string(out.walls.size()),
            out.vertices[v0].mV[0], out.vertices[v0].mV[1],
            out.vertices[v1].mV[0], out.vertices[v1].mV[1],
            dv.thicknessM, false, dv.mat, dv.color, dv.mat, dv.color
        });
    }

    // Project openings onto nearest valid compiled wall
    for (const auto& op : sf.openings)
    {
        S32 bestWall = -1;
        F32 bestT = 0.5f;
        F32 bestDist = 0.55f;
        for (size_t wi = 0; wi < out.walls.size(); ++wi)
        {
            const CompiledWall& w = out.walls[wi];
            const F32 L = std::hypot(w.x1 - w.x0, w.y1 - w.y0);
            if (L < op.widthM + 0.12f) continue;
            const SegDist d = distToSeg(op.x, op.y, w.x0, w.y0, w.x1, w.y1);
            if (d.dist < bestDist)
            {
                bestDist = d.dist;
                const F32 halfT = clampf((op.widthM * 0.5f) / L + 0.03f, 0.05f, 0.48f);
                bestWall = (S32)wi;
                bestT = clampf(d.t, halfT, 1.f - halfT);
            }
        }
        if (bestWall >= 0)
        {
            out.openings.push_back({
                "o" + std::to_string(out.openings.size()), bestWall, op.kind, r2(bestT),
                r2(op.widthM), r2(op.heightM), r2(op.sillM), op.swing, op.mat, op.color
            });
        }
    }

    // One room pin per distinct room or merge group
    std::set<std::string> seen;
    for (const auto& b : boxes)
    {
        const std::string key = b.src->mergeGroup.empty() ? ("r:" + b.src->id) : ("g:" + b.src->mergeGroup);
        if (!seen.insert(key).second) continue;
        out.pins.push_back({
            b.src->label,
            r2((F32)(b.x0 + b.x1) * 0.005f),
            r2((F32)(b.y0 + b.y1) * 0.005f),
            b.src->floorMat, b.src->floorColor,
            b.src->ceilingMat, b.src->ceilingColor
        });
    }
    return out;
}

void WolfFloorPlanCanvas::recomputeCompiled()
{
    mCompiled.clear();
    mCompiled.reserve(mPlan.floors.size());
    for (size_t i = 0; i < mPlan.floors.size(); ++i)
    {
        mPlan.floors[i].level = (S32)i;
        mCompiled.push_back(compileFloor(mPlan.floors[i]));
    }
    mDirty3D = true;
}

// ─── Real-time 3D Dollhouse / Full-Roof Mesh Builder ───

void WolfFloorPlanCanvas::rebuild3DMesh()
{
    mMesh3D.clear();
    mDirty3D = false;

    auto addTri = [&](const LLVector3& a, const LLVector3& b, const LLVector3& c,
                      const LLColor4& col, F32 alpha = 1.f, bool twoSided = false) {
        mMesh3D.push_back({ a, b, c, col, alpha, twoSided });
    };
    auto addSubdividedQuad = [&](LLVector3 p0, LLVector3 p1, LLVector3 p2, LLVector3 p3,
                                 const LLColor4& col, F32 maxStepM = 1.2f,
                                 bool twoSided = false,
                                 const LLVector3& expectedOutward = LLVector3::zero,
                                 F32 alpha = 1.f) {
        if (expectedOutward.lengthSquared() > 1e-6f)
        {
            const LLVector3 n = (p1 - p0) % (p2 - p0);
            if (n * expectedOutward < 0.f) std::swap(p1, p3);
        }
        const F32 lenU = llmax((p1 - p0).length(), (p2 - p3).length());
        const F32 lenV = llmax((p3 - p0).length(), (p2 - p1).length());
        const F32 step = llmax(0.25f, maxStepM);
        const S32 nu = llclamp((S32)std::ceil(lenU / step), 1, 24);
        const S32 nv = llclamp((S32)std::ceil(lenV / step), 1, 16);
        auto bilerp = [&](F32 u, F32 v) -> LLVector3 {
            const LLVector3 b0 = p0 + (p1 - p0) * u;
            const LLVector3 b1 = p3 + (p2 - p3) * u;
            return b0 + (b1 - b0) * v;
        };
        for (S32 iv = 0; iv < nv; ++iv)
        {
            const F32 v0 = (F32)iv / (F32)nv;
            const F32 v1 = (F32)(iv + 1) / (F32)nv;
            for (S32 iu = 0; iu < nu; ++iu)
            {
                const F32 u0 = (F32)iu / (F32)nu;
                const F32 u1 = (F32)(iu + 1) / (F32)nu;
                const LLVector3 q00 = bilerp(u0, v0);
                const LLVector3 q10 = bilerp(u1, v0);
                const LLVector3 q11 = bilerp(u1, v1);
                const LLVector3 q01 = bilerp(u0, v1);
                addTri(q00, q10, q11, col, alpha, twoSided);
                addTri(q00, q11, q01, col, alpha, twoSided);
            }
        }
    };
    auto addBox = [&](F32 x0, F32 y0, F32 z0, F32 x1, F32 y1, F32 z1,
                      const LLColor4& col, F32 alpha = 1.f, F32 maxStepM = 1.6f) {
        if (x1 < x0) std::swap(x0, x1);
        if (y1 < y0) std::swap(y0, y1);
        if (z1 < z0) std::swap(z0, z1);
        const LLVector3 p000(x0,y0,z0), p100(x1,y0,z0), p110(x1,y1,z0), p010(x0,y1,z0);
        const LLVector3 p001(x0,y0,z1), p101(x1,y0,z1), p111(x1,y1,z1), p011(x0,y1,z1);
        addSubdividedQuad(p001, p101, p111, p011, col, maxStepM, false, LLVector3( 0.f,  0.f,  1.f), alpha); // top
        addSubdividedQuad(p000, p010, p110, p100, col, maxStepM, false, LLVector3( 0.f,  0.f, -1.f), alpha); // bottom
        addSubdividedQuad(p000, p100, p101, p001, col, maxStepM, false, LLVector3( 0.f, -1.f,  0.f), alpha); // south
        addSubdividedQuad(p110, p010, p011, p111, col, maxStepM, false, LLVector3( 0.f,  1.f,  0.f), alpha); // north
        addSubdividedQuad(p100, p110, p111, p101, col, maxStepM, false, LLVector3( 1.f,  0.f,  0.f), alpha); // east
        addSubdividedQuad(p010, p000, p001, p011, col, maxStepM, false, LLVector3(-1.f,  0.f,  0.f), alpha); // west
    };
    auto addWallPrism = [&](F32 ax, F32 ay, F32 bx, F32 by, F32 z0, F32 z1, F32 thick,
                            const LLColor4& colA, const LLColor4& colB,
                            F32 alpha = 1.f, bool twoSided = false) {
        const F32 dx = bx - ax, dy = by - ay;
        const F32 L = std::hypot(dx, dy);
        if (L < 0.02f || z1 <= z0 + 0.01f) return;
        const F32 tx = dx / L, ty = dy / L;
        const F32 ux = -ty, uy = tx; // LEFT (+ey = interior = mat_a)
        const F32 nx = ux * thick * 0.5f, ny = uy * thick * 0.5f;
        const LLVector3 l00(ax + nx, ay + ny, z0), l10(bx + nx, by + ny, z0), l11(bx + nx, by + ny, z1), l01(ax + nx, ay + ny, z1);
        const LLVector3 r00(ax - nx, ay - ny, z0), r10(bx - nx, by - ny, z0), r11(bx - nx, by - ny, z1), r01(ax - nx, ay - ny, z1);
        const LLVector3 nLeft(ux, uy, 0.f), nRight(-ux, -uy, 0.f), nTop(0.f, 0.f, 1.f), nEnd0(-tx, -ty, 0.f), nEnd1(tx, ty, 0.f);
        addSubdividedQuad(l00, l10, l11, l01, colA, 1.2f, twoSided, nLeft,  alpha); // left (+ey = mat_a)
        addSubdividedQuad(r10, r00, r01, r11, colB, 1.2f, twoSided, nRight, alpha); // right (-ey = mat_b)
        addSubdividedQuad(l01, l11, r11, r01, colB, 1.2f, twoSided, nTop,   alpha); // top cap
        addSubdividedQuad(r00, l00, l01, r01, colB, 1.2f, twoSided, nEnd0,  alpha); // end 0
        addSubdividedQuad(l10, r10, r11, l11, colB, 1.2f, twoSided, nEnd1,  alpha); // end 1
    };

    LLVector3 lo(F32_MAX, F32_MAX, 0.f), hi(-F32_MAX, -F32_MAX, 3.f);
    auto expand = [&](F32 x, F32 y, F32 z) {
        lo.mV[0] = llmin(lo.mV[0], x); lo.mV[1] = llmin(lo.mV[1], y); lo.mV[2] = llmin(lo.mV[2], z);
        hi.mV[0] = llmax(hi.mV[0], x); hi.mV[1] = llmax(hi.mV[1], y); hi.mV[2] = llmax(hi.mV[2], z);
    };

    bool anyGeom = false;
    F32 zBase = 0.f;
    F32 topLoX = F32_MAX, topLoY = F32_MAX, topHiX = -F32_MAX, topHiY = -F32_MAX;
    bool hasTopRooms = false;

    for (size_t fi = 0; fi < mPlan.floors.size(); ++fi)
    {
        const StudioFloor& sf = mPlan.floors[fi];
        const CompiledFloor& cf = mCompiled[fi];
        const bool isTop = (fi + 1 == mPlan.floors.size());
        const F32 wallH = (mDollhouse && isTop) ? (sf.heightM * 0.72f) : sf.heightM;

        // Rooms & Decks (no grass/ground lawn slab: building sits directly on region terrain)
        auto edgeAgainstWall = [&](F32 ax, F32 ay, F32 bx, F32 by) -> bool {
            if (cf.walls.empty()) return false;
            S32 hits = 0;
            for (S32 k = 0; k < 5; ++k)
            {
                const F32 t = 0.1f + 0.2f * (F32)k;
                const F32 px = ax + (bx - ax) * t;
                const F32 py = ay + (by - ay) * t;
                for (const auto& w : cf.walls)
                {
                    if (distToSeg(px, py, w.x0, w.y0, w.x1, w.y1).dist <= 0.34f) { hits++; break; }
                }
            }
            return hits >= 3;
        };
        auto ptNearWall = [&](F32 px, F32 py) -> bool {
            for (const auto& w : cf.walls)
            {
                if (distToSeg(px, py, w.x0, w.y0, w.x1, w.y1).dist <= 0.36f) return true;
            }
            return false;
        };
        struct StairHole3D { F32 x0, y0, x1, y1, cx, cy, hx, hy, exitYawDeg; };
        std::vector<StairHole3D> stairHoles3D;
        if (fi > 0)
        {
            const StudioFloor& prevFl = mPlan.floors[fi - 1];
            for (const auto& pst : prevFl.stairs)
            {
                // Skip stairs that only serve a lower-floor mezzanine deck
                bool nearLowerMezz = false;
                for (const auto& dk : prevFl.rooms)
                {
                    if (!isInteriorMezzanineDeck(prevFl, (S32)(fi - 1), dk)) continue;
                    const F32 dx0 = llmin(dk.x0, dk.x1), dx1 = llmax(dk.x0, dk.x1);
                    const F32 dy0 = llmin(dk.y0, dk.y1), dy1 = llmax(dk.y0, dk.y1);
                    if (pst.x >= dx0 - 1.2f && pst.x <= dx1 + 1.2f && pst.y >= dy0 - 1.2f && pst.y <= dy1 + 1.2f)
                    { nearLowerMezz = true; break; }
                }
                if (nearLowerMezz) continue;
                const StairGeom2D sg = stairBodyBoxesAndSamples(pst.kind, pst.x, pst.y, pst.widthM, pst.lengthM, pst.yawDeg, 0.f);
                const F32 rad = pst.yawDeg * DEG_TO_RAD;
                const F32 ca = std::fabs(std::cos(rad)), sa = std::fabs(std::sin(rad));
                const F32 ahx = (pst.kind == "spiral_stair" ? sg.selHX : (sg.selHX * ca + sg.selHY * sa)) + 0.05f;
                const F32 ahy = (pst.kind == "spiral_stair" ? sg.selHY : (sg.selHX * sa + sg.selHY * ca)) + 0.05f;
                const F32 exitYaw = (pst.kind == "l_stair") ? (pst.yawDeg + 90.f)
                                  : (pst.kind == "u_stair") ? (pst.yawDeg + 180.f) : pst.yawDeg;
                stairHoles3D.push_back({ pst.x - ahx, pst.y - ahy, pst.x + ahx, pst.y + ahy, pst.x, pst.y, ahx, ahy, exitYaw });
            }
        }
        auto addSplitSlab = [&](F32 sx0, F32 sy0, F32 sx1, F32 sy1, F32 sz0, F32 sz1, const LLColor4& col) {
            struct Rect2 { F32 x0, y0, x1, y1; };
            std::vector<Rect2> rects = { { sx0, sy0, sx1, sy1 } };
            for (const auto& h : stairHoles3D)
            {
                std::vector<Rect2> next;
                for (const auto& r : rects)
                {
                    const F32 ix0 = llmax(r.x0, h.x0), ix1 = llmin(r.x1, h.x1);
                    const F32 iy0 = llmax(r.y0, h.y0), iy1 = llmin(r.y1, h.y1);
                    if (ix1 <= ix0 + 0.05f || iy1 <= iy0 + 0.05f) { next.push_back(r); continue; }
                    if (iy0 > r.y0 + 0.05f) next.push_back({ r.x0, r.y0, r.x1, iy0 });
                    if (iy1 < r.y1 - 0.05f) next.push_back({ r.x0, iy1, r.x1, r.y1 });
                    if (ix0 > r.x0 + 0.05f) next.push_back({ r.x0, iy0, ix0, iy1 });
                    if (ix1 < r.x1 - 0.05f) next.push_back({ ix1, iy0, r.x1, iy1 });
                }
                rects.swap(next);
            }
            for (const auto& r : rects)
            {
                addBox(r.x0, r.y0, sz0, r.x1, r.y1, sz1, col, 1.f, 1.8f);
            }
        };
        // 3-sided guardrail rim around upper-floor stairwell cutouts (open on the +localX stair arrival landing)
        const LLColor4 railCol = rgb(198, 162, 120);
        for (const auto& h : stairHoles3D)
        {
            const F32 rad = h.exitYawDeg * DEG_TO_RAD;
            const F32 ca = std::cos(rad), sa = std::sin(rad);
            // Determine which axis-aligned cutout side faces closest to stair arrival (+localX = (ca, sa))
            const bool openE = (std::fabs(ca) >= std::fabs(sa) && ca >= 0.f);
            const bool openW = (std::fabs(ca) >= std::fabs(sa) && ca < 0.f);
            const bool openN = (std::fabs(sa) >  std::fabs(ca) && sa >= 0.f);
            const bool openS = (std::fabs(sa) >  std::fabs(ca) && sa < 0.f);
            if (!openS) addBox(h.x0, h.y0, zBase, h.x1, h.y0 + 0.07f, zBase + 0.95f, railCol, 1.f, 1.8f);
            if (!openN) addBox(h.x0, h.y1 - 0.07f, zBase, h.x1, h.y1, zBase + 0.95f, railCol, 1.f, 1.8f);
            if (!openW) addBox(h.x0, h.y0, zBase, h.x0 + 0.07f, h.y1, zBase + 0.95f, railCol, 1.f, 1.8f);
            if (!openE) addBox(h.x1 - 0.07f, h.y0, zBase, h.x1, h.y1, zBase + 0.95f, railCol, 1.f, 1.8f);
        }
        for (const auto& rb : sf.rooms)
        {
            const F32 x0 = llmin(rb.x0, rb.x1), x1 = llmax(rb.x0, rb.x1);
            const F32 y0 = llmin(rb.y0, rb.y1), y1 = llmax(rb.y0, rb.y1);
            const bool isMezz = (rb.kind == "deck") && isInteriorMezzanineDeck(sf, (S32)fi, rb);
            const F32 rbZ = isMezz ? (zBase + llmin(mezzanineRiseM(sf.heightM), llmax(0.5f, wallH - 0.6f))) : zBase;
            const LLColor4 fc = hexToColor(rb.floorColor, rgb(184, 142, 96));
            anyGeom = true;
            if (!isMezz && !stairHoles3D.empty() && rb.kind == "room")
                addSplitSlab(x0, y0, x1, y1, rbZ - 0.14f, rbZ, fc);
            else
                addBox(x0, y0, rbZ - (isMezz ? 0.18f : 0.14f), x1, y1, rbZ, fc, 1.f, 1.8f);
            expand(x0, y0, zBase); expand(x1, y1, zBase + wallH);
            if (rb.kind == "room" && isTop)
            {
                hasTopRooms = true;
                topLoX = llmin(topLoX, x0); topLoY = llmin(topLoY, y0);
                topHiX = llmax(topHiX, x1); topHiY = llmax(topHiY, y1);
            }
            if (rb.kind == "deck")
            {
                const F32 edges[4][4] = {
                    { x0, y0, x1, y0 }, { x1, y0, x1, y1 },
                    { x1, y1, x0, y1 }, { x0, y1, x0, y0 }
                };
                if (rb.railing != "none")
                {
                    const LLColor4 rc = (rb.railing == "iron") ? rgb(56, 62, 70) :
                                        (rb.railing == "stone") ? rgb(190, 184, 174) :
                                        (rb.railing == "glass") ? rgb(148, 198, 224) :
                                        hexToColor(mPlan.roof.trimColor, rgb(125, 89, 57));
                    const F32 rh = 0.95f;
                    const F32 al = (rb.railing == "glass") ? 0.45f : 1.f;
                    const bool ts = (rb.railing == "glass");
                    for (int ei = 0; ei < 4; ++ei)
                    {
                        const F32 ex0 = edges[ei][0], ey0 = edges[ei][1], ex1 = edges[ei][2], ey1 = edges[ei][3];
                        if (isMezz && edgeAgainstWall(ex0, ey0, ex1, ey1)) continue;
                        if (!isMezz && ei == 2 && edgeAgainstWall(ex0, ey0, ex1, ey1)) continue;
                        if (rb.railing == "glass" || rb.railing == "stone")
                        {
                            addWallPrism(ex0, ey0, ex1, ey1, rbZ, rbZ + rh, 0.08f, rc, rc, al, ts);
                            addWallPrism(ex0, ey0, ex1, ey1, rbZ + rh - 0.06f, rbZ + rh, 0.09f, rgb(86, 94, 104), rgb(86, 94, 104), 1.f, false);
                        }
                        else
                        {
                            addWallPrism(ex0, ey0, ex1, ey1, rbZ + rh - 0.09f, rbZ + rh, 0.10f, rc, rc);
                            addBox(ex0 - 0.06f, ey0 - 0.06f, rbZ, ex0 + 0.06f, ey0 + 0.06f, rbZ + rh, rc);
                            addBox(ex1 - 0.06f, ey1 - 0.06f, rbZ, ex1 + 0.06f, ey1 + 0.06f, rbZ + rh, rc);
                        }
                    }
                }
                if (isMezz)
                {
                    const LLColor4 colC = hexToColor(mPlan.roof.trimColor, rgb(186, 178, 166));
                    for (int ei = 0; ei < 4; ++ei)
                    {
                        const F32 ex0 = edges[ei][0], ey0 = edges[ei][1], ex1 = edges[ei][2], ey1 = edges[ei][3];
                        if (edgeAgainstWall(ex0, ey0, ex1, ey1)) continue;
                        const F32 flen = std::hypot(ex1 - ex0, ey1 - ey0);
                        const S32 nSp = llmax(1, (S32)std::ceil(flen / 6.5f));
                        for (S32 k = 0; k <= nSp; ++k)
                        {
                            const F32 t = (F32)k / (F32)nSp;
                            const F32 px = ex0 + (ex1 - ex0) * t;
                            const F32 py = ey0 + (ey1 - ey0) * t;
                            if (!ptNearWall(px, py))
                                addBox(px - 0.10f, py - 0.10f, zBase, px + 0.10f, py + 0.10f, rbZ - 0.18f, colC);
                        }
                    }
                    // Preview access stair when no user stair exists on this floor
                    if (sf.stairs.empty())
                    {
                        for (int ei = 0; ei < 4; ++ei)
                        {
                            const F32 ex0 = edges[ei][0], ey0 = edges[ei][1], ex1 = edges[ei][2], ey1 = edges[ei][3];
                            if (edgeAgainstWall(ex0, ey0, ex1, ey1)) continue;
                            const F32 flen = std::hypot(ex1 - ex0, ey1 - ey0);
                            if (flen < 1.6f) continue;
                            const F32 tx = (ex1 - ex0) / flen, ty = (ey1 - ey0) / flen;
                            F32 nx = -ty, ny = tx;
                            const F32 mx = 0.5f * (ex0 + ex1), my = 0.5f * (ey0 + ey1);
                            if (mx + nx * 0.4f > x0 && mx + nx * 0.4f < x1 && my + ny * 0.4f > y0 && my + ny * 0.4f < y1)
                            { nx = -nx; ny = -ny; }
                            const F32 run = clampf((rbZ - zBase) * 1.05f, 2.2f, 3.8f);
                            const F32 sx0 = ex0 + tx * 0.72f + nx * run;
                            const F32 sy0 = ey0 + ty * 0.72f + ny * run;
                            const F32 sx1 = ex0 + tx * 0.72f;
                            const F32 sy1 = ey0 + ty * 0.72f;
                            const LLColor4 sc = rgb(198, 162, 120);
                            for (S32 si = 0; si < 8; ++si)
                            {
                                const F32 u0 = (F32)si / 8.f, u1 = (F32)(si + 1) / 8.f;
                                const F32 paX = sx0 + (sx1 - sx0) * u0, paY = sy0 + (sy1 - sy0) * u0;
                                const F32 pbX = sx0 + (sx1 - sx0) * u1, pbY = sy0 + (sy1 - sy0) * u1;
                                addWallPrism(paX, paY, pbX, pbY, zBase + (rbZ - zBase) * u0, zBase + (rbZ - zBase) * u1, 1.1f, sc, sc);
                            }
                            break;
                        }
                    }
                }
            }
        }

        // Walls cut cleanly around openings
        const LLColor4 glassCol = rgb(140, 198, 232);
        for (size_t wi = 0; wi < cf.walls.size(); ++wi)
        {
            const CompiledWall& w = cf.walls[wi];
            const F32 L = std::hypot(w.x1 - w.x0, w.y1 - w.y0);
            if (L < 0.05f) continue;
            const LLColor4 colA = hexToColor(w.colorA, rgb(238, 232, 220));
            const LLColor4 colB = hexToColor(w.colorB, rgb(206, 198, 182));

            std::vector<const CompiledOpening*> ops;
            for (const auto& op : cf.openings)
            {
                if (op.wallIdx == (S32)wi) ops.push_back(&op);
            }
            std::sort(ops.begin(), ops.end(), [](const CompiledOpening* a, const CompiledOpening* b) { return a->t < b->t; });

            F32 cursor = 0.f;
            for (const CompiledOpening* op : ops)
            {
                const F32 s0 = clampf(op->t * L - op->widthM * 0.5f, cursor, L);
                const F32 s1 = clampf(op->t * L + op->widthM * 0.5f, s0, L);
                if (s0 > cursor + 0.04f)
                {
                    const F32 f0 = cursor / L, f1 = s0 / L;
                    addWallPrism(w.x0 + (w.x1 - w.x0) * f0, w.y0 + (w.y1 - w.y0) * f0,
                                 w.x0 + (w.x1 - w.x0) * f1, w.y0 + (w.y1 - w.y0) * f1,
                                 zBase, zBase + wallH, w.thicknessM, colA, colB);
                }
                const F32 fs0 = s0 / L, fs1 = s1 / L;
                const F32 ox0 = w.x0 + (w.x1 - w.x0) * fs0, oy0 = w.y0 + (w.y1 - w.y0) * fs0;
                const F32 ox1 = w.x0 + (w.x1 - w.x0) * fs1, oy1 = w.y0 + (w.y1 - w.y0) * fs1;
                const F32 sill = llmin(op->sillM, wallH);
                const F32 head = llmin(op->sillM + op->heightM, wallH);
                if (sill > 0.05f)
                    addWallPrism(ox0, oy0, ox1, oy1, zBase, zBase + sill, w.thicknessM, colA, colB);
                if (wallH > head + 0.05f)
                    addWallPrism(ox0, oy0, ox1, oy1, zBase + head, zBase + wallH, w.thicknessM, colA, colB);
                if (op->kind == "sliding_glass_door")
                {
                    // Closed 2-panel framed glass patio door with center interlock stile & top track
                    const F32 dx = ox1 - ox0, dy = oy1 - oy0;
                    const F32 opLen = std::hypot(dx, dy);
                    if (opLen > 0.2f)
                    {
                        const F32 ux = dx / opLen, uy = dy / opLen;
                        const F32 nx = -uy * 0.025f, ny = ux * 0.025f;
                        const F32 leafW = opLen * 0.50f;
                        const F32 midX = ox0 + ux * leafW, midY = oy0 + uy * leafW;
                        addWallPrism(ox0 - nx, oy0 - ny, midX - nx, midY - ny, zBase + sill, zBase + head, 0.05f, glassCol, glassCol, 0.62f, true);
                        addWallPrism(midX + nx, midY + ny, ox1 + nx, oy1 + ny, zBase + sill, zBase + head, 0.05f, glassCol, glassCol, 0.68f, true);
                        const LLColor4 frameC = hexToColor(op->color, rgb(210, 214, 220));
                        addWallPrism(midX - ux * 0.035f, midY - uy * 0.035f, midX + ux * 0.035f, midY + uy * 0.035f, zBase + sill, zBase + head, 0.08f, frameC, frameC, 1.f, false);
                        addWallPrism(ox0, oy0, ox1, oy1, llmax(zBase + sill, zBase + head - 0.07f), zBase + head, 0.11f, frameC, frameC, 1.f, false);
                    }
                }
                else if (op->kind == "portcullis_gate")
                {
                    const F32 dx = ox1 - ox0, dy = oy1 - oy0;
                    const F32 opLen = std::hypot(dx, dy);
                    if (opLen > 0.2f)
                    {
                        const F32 ux = dx / opLen, uy = dy / opLen;
                        const LLColor4 stoneC = rgb(192, 184, 170);
                        const LLColor4 ironC = rgb(48, 52, 58);
                        addWallPrism(ox0, oy0, ox1, oy1, llmax(zBase + sill, zBase + head - 0.28f), zBase + head + 0.12f, w.thicknessM + 0.22f, stoneC, stoneC, 1.f, false);
                        const S32 nBars = llmax(4, (S32)std::round(opLen / 0.34f));
                        for (S32 bi = 0; bi <= nBars; ++bi)
                        {
                            const F32 s = opLen * ((F32)bi / (F32)nBars);
                            addWallPrism(ox0 + ux * (s - 0.03f), oy0 + uy * (s - 0.03f), ox0 + ux * (s + 0.03f), oy0 + uy * (s + 0.03f), zBase + sill, zBase + head, 0.09f, ironC, ironC, 1.f, false);
                        }
                        for (F32 rz = zBase + sill + 0.45f; rz < zBase + head - 0.2f; rz += 0.55f)
                            addWallPrism(ox0, oy0, ox1, oy1, rz, rz + 0.06f, 0.10f, ironC, ironC, 1.f, false);
                    }
                }
                else if (op->kind == "arrow_slit")
                {
                    const F32 dx = ox1 - ox0, dy = oy1 - oy0;
                    const F32 opLen = std::hypot(dx, dy);
                    const LLColor4 stoneC = rgb(188, 182, 170);
                    addWallPrism(ox0, oy0, ox1, oy1, zBase + sill, zBase + head, w.thicknessM + 0.04f, stoneC, stoneC, 1.f, false);
                    if (opLen > 0.1f)
                    {
                        const F32 mx = 0.5f * (ox0 + ox1), my = 0.5f * (oy0 + oy1);
                        const F32 ux = dx / opLen, uy = dy / opLen;
                        addWallPrism(mx - ux * 0.06f, my - uy * 0.06f, mx + ux * 0.06f, my + uy * 0.06f, zBase + sill + 0.14f, zBase + head - 0.14f, w.thicknessM + 0.07f, rgb(28, 30, 36), rgb(28, 30, 36), 1.f, false);
                    }
                }
                else if (op->kind != "archway" && op->kind != "stage_arch")
                {
                    const bool isGlass = (op->kind == "curtain_wall" ||
                                          op->kind == "viewport_window" ||
                                          !openingIsDoor(op->kind));
                    const LLColor4 fillC = isGlass
                        ? (op->kind == "viewport_window" ? rgb(104, 182, 232) : glassCol)
                        : hexToColor(op->color, rgb(120, 86, 56));
                    addWallPrism(ox0, oy0, ox1, oy1, zBase + sill, zBase + head,
                                 isGlass ? 0.06f : 0.10f, fillC, fillC, isGlass ? 0.58f : 1.f, isGlass);
                }
                cursor = s1;
            }
            if (cursor < L - 0.04f)
            {
                const F32 f0 = cursor / L;
                addWallPrism(w.x0 + (w.x1 - w.x0) * f0, w.y0 + (w.y1 - w.y0) * f0,
                             w.x1, w.y1, zBase, zBase + wallH, w.thicknessM, colA, colB);
            }
        }

        // Helper: add a yaw-rotated vertical box with outward CCW normals (for rotated stairs/furniture/equipment)
        auto addRotBox = [&](F32 cx, F32 cy, F32 z0, F32 z1, F32 hx, F32 hy, F32 yawDeg,
                             const LLColor4& col, F32 alpha = 1.f, F32 maxStepM = 1.6f) {
            if (z1 <= z0 + 0.01f) return;
            const F32 rad = yawDeg * DEG_TO_RAD;
            const F32 c = std::cos(rad), s = std::sin(rad);
            auto pt = [&](F32 lx, F32 ly, F32 z) { return LLVector3(cx + lx * c - ly * s, cy + lx * s + ly * c, z); };
            auto nrm = [&](F32 nx, F32 ny, F32 nz) { return LLVector3(nx * c - ny * s, nx * s + ny * c, nz); };
            const LLVector3 p000 = pt(-hx, -hy, z0), p100 = pt(hx, -hy, z0), p110 = pt(hx, hy, z0), p010 = pt(-hx, hy, z0);
            const LLVector3 p001 = pt(-hx, -hy, z1), p101 = pt(hx, -hy, z1), p111 = pt(hx, hy, z1), p011 = pt(-hx, hy, z1);
            addSubdividedQuad(p001, p101, p111, p011, col, maxStepM, false, LLVector3(0.f, 0.f, 1.f), alpha);
            addSubdividedQuad(p000, p010, p110, p100, col, maxStepM, false, LLVector3(0.f, 0.f, -1.f), alpha);
            addSubdividedQuad(p000, p100, p101, p001, col, maxStepM, false, nrm(0.f, -1.f, 0.f), alpha);
            addSubdividedQuad(p110, p010, p011, p111, col, maxStepM, false, nrm(0.f, 1.f, 0.f), alpha);
            addSubdividedQuad(p100, p110, p111, p101, col, maxStepM, false, nrm(1.f, 0.f, 0.f), alpha);
            addSubdividedQuad(p010, p000, p001, p011, col, maxStepM, false, nrm(-1.f, 0.f, 0.f), alpha);
        };

        // Stairs (true geometry: 360° spiral around pole, 2-flight L/U stairs, straight flight)
        for (const auto& st : sf.stairs)
        {
            const LLColor4 sc = hexToColor(st.color, rgb(198, 162, 120));
            const F32 hM = llmin(wallH, sf.heightM);
            const F32 rad = st.yawDeg * DEG_TO_RAD;
            const F32 ca = std::cos(rad), sa = std::sin(rad);
            auto off = [&](F32 lx, F32 ly) { return LLVector2(st.x + lx * ca - ly * sa, st.y + lx * sa + ly * ca); };
            if (st.kind == "spiral_stair")
            {
                const F32 rSp = llmax(1.30f, st.widthM * 1.15f);
                addRotBox(st.x, st.y, zBase, zBase + hM, 0.12f, 0.12f, 0.f, rgb(90, 74, 60), 1.f, 2.0f);
                const S32 n = 12;
                for (S32 i = 0; i < n; ++i)
                {
                    const F32 aDeg = st.yawDeg + 360.f * ((F32)i + 0.5f) / (F32)n;
                    const F32 aRad = aDeg * DEG_TO_RAD;
                    const F32 stepX = st.x + std::cos(aRad) * rSp * 0.52f;
                    const F32 stepY = st.y + std::sin(aRad) * rSp * 0.52f;
                    const F32 tz = zBase + hM * ((F32)(i + 1) / (F32)n);
                    addRotBox(stepX, stepY, tz - 0.12f, tz, rSp * 0.44f, llmax(0.16f, rSp * 0.25f), aDeg, sc, 1.f, 2.0f);
                }
            }
            else if (st.kind == "l_stair")
            {
                const F32 w = st.widthM, L = st.lengthM, hl = L * 0.5f, hw = w * 0.5f;
                const F32 run = llmax(0.4f, L - w);
                for (S32 i = 0; i < 5; ++i)
                {
                    const F32 f1 = ((F32)i + 0.5f) / 5.f;
                    const LLVector2 p = off(-hl + run * f1, -hl + hw);
                    const F32 tz = zBase + hM * 0.5f * f1;
                    addRotBox(p.mV[0], p.mV[1], tz - 0.16f, tz, run * 0.105f, hw, st.yawDeg, sc, 1.f, 2.0f);
                }
                const LLVector2 ld = off(hl - hw, -hl + hw);
                const F32 ltz = zBase + hM * 0.5f;
                addRotBox(ld.mV[0], ld.mV[1], ltz - 0.20f, ltz, hw, hw, st.yawDeg, sc, 1.f, 2.0f);
                for (S32 i = 0; i < 5; ++i)
                {
                    const F32 f2 = ((F32)i + 0.5f) / 5.f;
                    const LLVector2 p = off(hl - hw, -hl + w + run * f2);
                    const F32 tz = zBase + hM * (0.5f + 0.5f * f2);
                    addRotBox(p.mV[0], p.mV[1], tz - 0.16f, tz, hw, llmax(0.125f, run * 0.105f), st.yawDeg, sc, 1.f, 2.0f);
                }
            }
            else if (st.kind == "u_stair")
            {
                const F32 w = st.widthM, L = st.lengthM, hw = w * 0.27f;
                const F32 ld_ = llmin(0.85f, w * 0.38f);
                const F32 fLen = llmax(0.4f, L - ld_);
                for (S32 i = 0; i < 5; ++i)
                {
                    const F32 f1 = ((F32)i + 0.5f) / 5.f;
                    const LLVector2 p = off(-L * 0.5f + fLen * f1, -hw);
                    const F32 tz = zBase + hM * 0.5f * f1;
                    addRotBox(p.mV[0], p.mV[1], tz - 0.16f, tz, fLen * 0.105f, w * 0.24f, st.yawDeg, sc, 1.f, 2.0f);
                }
                const LLVector2 ld = off(L * 0.5f - ld_ * 0.5f, 0.f);
                const F32 ltz = zBase + hM * 0.5f;
                addRotBox(ld.mV[0], ld.mV[1], ltz - 0.20f, ltz, ld_ * 0.5f, w * 0.52f, st.yawDeg, sc, 1.f, 2.0f);
                for (S32 i = 0; i < 5; ++i)
                {
                    const F32 f2 = ((F32)i + 0.5f) / 5.f;
                    const LLVector2 p = off(L * 0.5f - ld_ - fLen * f2, hw);
                    const F32 tz = zBase + hM * (0.5f + 0.5f * f2);
                    addRotBox(p.mV[0], p.mV[1], tz - 0.16f, tz, fLen * 0.105f, w * 0.24f, st.yawDeg, sc, 1.f, 2.0f);
                }
            }
            else
            {
                const S32 steps = 8;
                const F32 stepLen = st.lengthM / (F32)steps;
                for (S32 i = 0; i < steps; ++i)
                {
                    const F32 f = (F32)i / (F32)steps;
                    const F32 localX = -st.lengthM * 0.5f + st.lengthM * (f + 0.5f / (F32)steps);
                    const F32 cx = st.x + ca * localX, cy = st.y + sa * localX;
                    const F32 tz = zBase + (f + 1.f / (F32)steps) * hM;
                    addRotBox(cx, cy, zBase, tz, stepLen * 0.52f, st.widthM * 0.48f, st.yawDeg, sc, 1.f, 2.0f);
                }
            }
        }

    // Components (original + Theatre / Office / Factory / Space Station equipment, respecting yawDeg, stretched widthM/depthM & mezzanine elevation)
        const F32 savedZBase = zBase;
        const F32 savedWallH = wallH;
        for (const auto& c : sf.components)
        {
            const F32 mezzOff = (c.kind == "ceiling_light" || isExteriorOkComp(c.kind)) ? 0.f
                : llmin(componentFloorOffsetZ(sf, (S32)fi, c.x, c.y), llmax(0.f, savedWallH - 0.8f));
            const F32 zBase = savedZBase + mezzOff;
            const F32 wallH = llmax(1.0f, savedWallH - mezzOff);
            const LLColor4 cc = hexToColor(c.color, rgb(156, 148, 136));
            const F32 yaw = c.yawDeg;
            const F32 rad = yaw * DEG_TO_RAD;
            const F32 cyr = std::cos(rad), syr = std::sin(rad);
            auto off = [&](F32 lx, F32 ly) { return LLVector2(c.x + lx * cyr - ly * syr, c.y + lx * syr + ly * cyr); };
            F32 hx = 0.6f, hy = 0.6f, ch = 1.4f;
            componentInstanceHalfExtents(c, hx, hy, ch);
            const F32 cw = hx * 2.f, cd = hy * 2.f;
            if (c.kind == "fireplace")
            {
                addRotBox(c.x, c.y, zBase, zBase + llmin(wallH, 2.2f), hx, hy, yaw, cc);
                addRotBox(c.x, c.y, zBase + llmin(wallH, 1.32f), zBase + llmin(wallH, 1.46f), hx + 0.05f, hy + 0.08f, yaw, rgb(198, 188, 174));
            }
            else if (c.kind == "column")
                addRotBox(c.x, c.y, zBase, zBase + wallH, hx * 0.85f, hy * 0.85f, yaw, cc);
            else if (c.kind == "ceiling_light")
                addBox(c.x - 0.22f, c.y - 0.22f, zBase + wallH - 0.14f, c.x + 0.22f, c.y + 0.22f, zBase + wallH, rgb(252, 232, 148));
            else if (c.kind == "exterior_lantern")
                addBox(c.x - 0.12f, c.y - 0.12f, zBase + 1.6f, c.x + 0.12f, c.y + 0.12f, zBase + 2.0f, rgb(246, 198, 92));
            else if (c.kind == "stage_platform")
            {
                addRotBox(c.x, c.y, zBase, zBase + llmin(wallH, 0.85f), hx, hy, yaw, cc);
                const LLVector2 ap = off(0.f, -(hy + 0.16f));
                addRotBox(ap.mV[0], ap.mV[1], zBase, zBase + llmin(wallH, 0.85f), hx * 0.78f, 0.18f, yaw, cc);
                const F32 stepHX = llmin(hx * 0.65f, llmax(0.8f, hx * 0.43f));
                const LLVector2 stp = off(0.f, -(hy + 0.45f));
                addRotBox(stp.mV[0], stp.mV[1], zBase, zBase + llmin(wallH, 0.40f), stepHX, 0.25f, yaw, rgb(192, 166, 134));
            }
            else if (c.kind == "seating_tier")
            {
                // yaw = 0 faces +Y (toward stage): row 0 (lowest) at +Y, row n-1 (highest) at -Y, individual armchairs
                const S32 nRows = llclamp((S32)std::round(cd / 0.86f), 2, 12);
                const F32 rowStep = cd / (F32)nRows;
                const F32 maxH = llmax(0.8f, wallH - 0.2f);
                const F32 riseStep = clampf((maxH - 0.25f) / (F32)llmax(1, nRows - 1), 0.08f, 0.22f);
                const S32 nSeats = llclamp((S32)std::round(cw / 0.78f), 2, 14);
                const F32 seatStep = (cw - 0.18f) / (F32)nSeats;
                const LLColor4 riserCol = rgb(74, 53, 37);
                const LLColor4 armCol = rgb(62, 44, 32);
                const LLColor4 backCol(cc.mV[0] * 0.84f, cc.mV[1] * 0.84f, cc.mV[2] * 0.84f, 1.f);
                for (S32 row = 0; row < nRows; ++row)
                {
                    const F32 ly = hy - ((F32)row + 0.5f) * rowStep;
                    const LLVector2 rc = off(0.f, ly);
                    const F32 rh = llmin(wallH - 0.35f, 0.18f + (F32)row * riseStep);
                    addRotBox(rc.mV[0], rc.mV[1], zBase, zBase + rh, hx, rowStep * 0.48f, yaw, riserCol);
                    for (S32 si = 0; si < nSeats; ++si)
                    {
                        const F32 lx = -(cw - 0.18f) * 0.5f + ((F32)si + 0.5f) * seatStep;
                        const LLVector2 sc = off(lx, ly + rowStep * 0.04f);
                        addRotBox(sc.mV[0], sc.mV[1], zBase + rh, zBase + llmin(wallH, rh + 0.28f), seatStep * 0.38f, llmin(0.25f, rowStep * 0.29f), yaw, cc);
                        const LLVector2 bc = off(lx, ly - rowStep * 0.24f);
                        addRotBox(bc.mV[0], bc.mV[1], zBase + rh + 0.22f, zBase + llmin(wallH, rh + 0.76f), seatStep * 0.37f, 0.06f, yaw, backCol);
                        const LLVector2 ac = off(lx - seatStep * 0.38f, ly + rowStep * 0.02f);
                        addRotBox(ac.mV[0], ac.mV[1], zBase + rh + 0.16f, zBase + llmin(wallH, rh + 0.42f), 0.035f, llmin(0.23f, rowStep * 0.27f), yaw, armCol);
                    }
                }
            }
            else if (c.kind == "lounge_set")
            {
                const LLVector2 sf_c = off(0.f, -hy * 0.56f);
                addRotBox(sf_c.mV[0], sf_c.mV[1], zBase, zBase + 0.72f, llmin(1.1f, hx * 0.68f), 0.42f, yaw, cc);
                const LLVector2 tb_c = off(0.f, hy * 0.44f);
                addRotBox(tb_c.mV[0], tb_c.mV[1], zBase, zBase + 0.50f, llmin(0.8f, hx * 0.48f), 0.32f, yaw, rgb(141, 100, 66));
                if (cw >= 2.6f)
                {
                    for (F32 side : { -1.f, 1.f })
                    {
                        const LLVector2 ac = off(side * hx * 0.76f, hy * 0.32f);
                        addRotBox(ac.mV[0], ac.mV[1], zBase, zBase + 0.78f, 0.39f, 0.38f, yaw, cc);
                    }
                }
            }
            else if (c.kind == "dining_set")
            {
                addRotBox(c.x, c.y, zBase, zBase + 0.78f, hx * 0.76f, hy * 0.52f, yaw, cc);
                const S32 nCh = llclamp((S32)std::round(cw / 0.85f), 2, 8);
                for (S32 ci = 0; ci < nCh; ++ci)
                {
                    const F32 lx = -hx * 0.68f + (hx * 1.36f) * (((F32)ci + 0.5f) / (F32)nCh);
                    for (F32 sy : { -1.f, 1.f })
                    {
                        const LLVector2 cp = off(lx, sy * hy * 0.76f);
                        addRotBox(cp.mV[0], cp.mV[1], zBase, zBase + 0.82f, 0.24f, 0.23f, yaw, rgb(90, 63, 45));
                    }
                }
            }
            else if (c.kind == "cabinet_shelf")
                addRotBox(c.x, c.y, zBase, zBase + llmin(wallH, 2.5f), hx, hy, yaw, cc);
            else if (c.kind == "feature_wall")
                addRotBox(c.x, c.y, zBase, zBase + llmin(wallH, 3.0f), hx, hy, yaw, cc);
            else if (c.kind == "desk_cluster")
            {
                addRotBox(c.x, c.y, zBase, zBase + 0.78f, hx, hy, yaw, cc);
                addRotBox(c.x, c.y, zBase + 0.78f, zBase + 1.05f, llmax(0.3f, hx - 0.05f), 0.06f, yaw, rgb(120, 142, 162));
            }
            else if (c.kind == "meeting_table")
            {
                const F32 pedHX = llmax(0.30f, hx * 0.35f);
                const F32 pedHY = llmin(0.48f, llmax(0.18f, hy * 0.62f));
                addRotBox(c.x, c.y, zBase, zBase + 0.70f, pedHX, pedHY, yaw, rgb(70, 76, 84));
                addRotBox(c.x, c.y, zBase + 0.70f, zBase + 0.82f, hx, hy, yaw, cc);
            }
            else if (c.kind == "machinery_unit")
            {
                addRotBox(c.x, c.y, zBase, zBase + llmin(wallH, 2.2f), hx, hy, yaw, cc);
                const LLVector2 sc = off(hx * 0.55f, 0.f);
                const F32 dR = clampf(llmin(cw, cd) * 0.13f, 0.16f, 0.55f);
                addRotBox(sc.mV[0], sc.mV[1], zBase + llmin(wallH, 2.2f), zBase + llmin(wallH, 3.1f), dR, dR, yaw, rgb(92, 102, 114));
            }
            else if (c.kind == "storage_rack")
            {
                const F32 h = llmin(wallH, 2.7f);
                const F32 uxOff = llmax(0.25f, hx - 0.08f);
                const LLVector2 u0 = off(-uxOff, 0.f), u1 = off(uxOff, 0.f);
                addRotBox(u0.mV[0], u0.mV[1], zBase, zBase + h, 0.06f, hy, yaw, rgb(78, 86, 96));
                addRotBox(u1.mV[0], u1.mV[1], zBase, zBase + h, 0.06f, hy, yaw, rgb(78, 86, 96));
                for (S32 lv = 1; lv <= 3; ++lv)
                {
                    const F32 sz = zBase + h * ((F32)lv / 3.6f);
                    addRotBox(c.x, c.y, sz, sz + 0.12f, llmax(0.25f, hx - 0.04f), llmax(0.18f, hy - 0.03f), yaw, cc);
                }
            }
            else if (c.kind == "console_bank")
            {
                addRotBox(c.x, c.y, zBase, zBase + 1.0f, hx, hy, yaw, cc);
                const LLVector2 sc = off(0.f, -hy * 0.14f);
                addRotBox(sc.mV[0], sc.mV[1], zBase + 1.0f, zBase + 1.3f, llmax(0.35f, hx - 0.18f), 0.12f, yaw, rgb(92, 198, 240));
            }
            else if (c.kind == "round_turret" || c.kind == "spire_turret")
            {
                const F32 rT = llmax(0.95f, llmin(cw, cd) * 0.48f);
                F32 totalH = 0.f;
                for (const auto& fl_ : mPlan.floors) totalH += fl_.heightM;
                const F32 tH = llmax(wallH + 1.2f, (totalH - savedZBase) + (c.kind == "round_turret" ? 1.8f : 1.4f));
                const F32 zTop = savedZBase + tH;
                const S32 seg = 12;
                const LLColor4 capCol = rgb(200, 193, 180);
                for (S32 k = 0; k < seg; ++k)
                {
                    const F32 a0 = (F_TWO_PI * k) / (F32)seg;
                    const F32 a1 = (F_TWO_PI * (k + 1)) / (F32)seg;
                    const F32 am = 0.5f * (a0 + a1);
                    const LLVector3 p00(c.x + std::cos(a0) * rT, c.y + std::sin(a0) * rT, savedZBase);
                    const LLVector3 p10(c.x + std::cos(a1) * rT, c.y + std::sin(a1) * rT, savedZBase);
                    const LLVector3 p11(c.x + std::cos(a1) * rT, c.y + std::sin(a1) * rT, zTop);
                    const LLVector3 p01(c.x + std::cos(a0) * rT, c.y + std::sin(a0) * rT, zTop);
                    addSubdividedQuad(p00, p10, p11, p01, cc, 2.0f, false, LLVector3(std::cos(am), std::sin(am), 0.f), 1.f);
                    const LLVector3 cTop(c.x, c.y, zTop);
                    addSubdividedQuad(cTop, LLVector3(c.x + std::cos(a0) * (rT + 0.16f), c.y + std::sin(a0) * (rT + 0.16f), zTop),
                                      LLVector3(c.x + std::cos(a1) * (rT + 0.16f), c.y + std::sin(a1) * (rT + 0.16f), zTop), cTop,
                                      capCol, 2.0f, false, LLVector3(0.f, 0.f, 1.f), 1.f);
                    if (c.kind == "spire_turret")
                    {
                        const F32 spH = llmax(2.4f, rT * 2.1f);
                        const LLColor4 roofC = hexToColor(mPlan.roof.color, rgb(109, 113, 120));
                        const LLVector3 r0(c.x + std::cos(a0) * (rT + 0.34f), c.y + std::sin(a0) * (rT + 0.34f), zTop + 0.08f);
                        const LLVector3 r1(c.x + std::cos(a1) * (rT + 0.34f), c.y + std::sin(a1) * (rT + 0.34f), zTop + 0.08f);
                        const LLVector3 apex(c.x, c.y, zTop + 0.08f + spH);
                        LLVector3 nrm(std::cos(am), std::sin(am), (rT + 0.34f) / spH);
                        nrm.normalize();
                        addSubdividedQuad(r0, r1, apex, apex, roofC, 2.0f, false, nrm, 1.f);
                    }
                }
                if (c.kind == "round_turret")
                {
                    for (S32 mi = 0; mi < 10; ++mi)
                    {
                        const F32 ma = (F_TWO_PI * (mi + 0.5f)) / 10.f;
                        addRotBox(c.x + std::cos(ma) * (rT + 0.02f), c.y + std::sin(ma) * (rT + 0.02f), zTop, zTop + 0.90f, 0.28f, 0.16f, ma * RAD_TO_DEG + 90.f, cc);
                    }
                }
            }
            else if (c.kind == "fort_curtain")
            {
                const F32 wH = llmax(3.4f, wallH * 0.86f);
                addRotBox(c.x, c.y, savedZBase, savedZBase + wH, hx, hy, yaw, cc);
                const S32 nM = llmax(1, (S32)(cw / 1.9f));
                const F32 mw = llmin(1.1f, (cw / (F32)nM) * 0.60f) * 0.5f;
                for (S32 mi = 0; mi < nM; ++mi)
                {
                    const F32 lx = -cw * 0.5f + (cw * ((F32)mi + 0.5f)) / (F32)nM;
                    const LLVector2 mp = off(lx, -hy + 0.18f);
                    addRotBox(mp.mV[0], mp.mV[1], savedZBase + wH, savedZBase + wH + 1.05f, mw, 0.17f, yaw, cc);
                }
            }
            else if (c.kind == "floor_teleporter")
            {
                const F32 zSw = zBase + 1.35f;
                addRotBox(c.x, c.y, zSw - 0.19f, zSw + 0.19f, 0.13f, 0.025f, yaw, rgb(52, 66, 78));
                const LLVector2 bp = off(0.f, 0.025f);
                const bool hasUp = (fi + 1 < mPlan.floors.size());
                const bool hasDn = (fi > 0);
                if (hasUp && hasDn)
                {
                    addRotBox(bp.mV[0], bp.mV[1], zSw + 0.02f, zSw + 0.14f, 0.08f, 0.02f, yaw, rgb(56, 188, 224));
                    addRotBox(bp.mV[0], bp.mV[1], zSw - 0.14f, zSw - 0.02f, 0.08f, 0.02f, yaw, rgb(232, 160, 56));
                }
                else
                {
                    const bool isUp = hasUp || !hasDn;
                    addRotBox(bp.mV[0], bp.mV[1], zSw - 0.10f, zSw + 0.10f, 0.08f, 0.02f, yaw,
                              isUp ? rgb(56, 188, 224) : rgb(232, 160, 56));
                }
            }
            else if (c.kind == "reactor_core")
            {
                const F32 h = llmin(wallH, 3.6f);
                const F32 chx = hx * 0.65f, chy = hy * 0.65f;
                addRotBox(c.x, c.y, zBase, zBase + 0.65f, hx, hy, yaw, rgb(72, 82, 92));
                addRotBox(c.x, c.y, zBase + 0.65f, zBase + h - 0.5f, chx, chy, yaw, rgb(120, 214, 250));
                addRotBox(c.x, c.y, zBase + h - 0.5f, zBase + h, hx, hy, yaw, rgb(72, 82, 92));
            }
        }

        zBase += sf.heightM;
    }

    // Roof (Full Roof mode only, footprint-aware on non-rectangular layouts)
    if (!mDollhouse && hasTopRooms)
    {
        const F32 ov = llmax(0.1f, mPlan.roof.overhangM);
        const LLColor4 rc = hexToColor(mPlan.roof.color, rgb(184, 100, 70));
        const LLColor4 gc = hexToColor(mPlan.extColor, rgb(206, 198, 182));
        const LLColor4 tc = hexToColor(mPlan.roof.trimColor, rgb(120, 130, 142));
        const std::string& st = mPlan.roof.style;

        auto drawWingRoof = [&](F32 rLoX, F32 rLoY, F32 rHiX, F32 rHiY) {
            const F32 x0 = rLoX - ov, x1 = rHiX + ov;
            const F32 y0 = rLoY - ov, y1 = rHiY + ov;
            const F32 mx = 0.5f * (x0 + x1), my = 0.5f * (y0 + y1);
            const F32 span = llmin(x1 - x0, y1 - y0);
            const F32 rise = clampf(std::tan(clampf(mPlan.roof.pitchDeg, 6.f, 58.f) * DEG_TO_RAD) * span * 0.5f, 0.45f, 5.2f);
            const LLVector3 p00(x0,y0,zBase), p10(x1,y0,zBase), p11(x1,y1,zBase), p01(x0,y1,zBase);

            if (st == "flat_parapet")
            {
                addBox(x0 + 0.15f, y0 + 0.15f, zBase, x1 - 0.15f, y1 - 0.15f, zBase + 0.25f, rc);
                addWallPrism(x0, y0, x1, y0, zBase, zBase + 0.55f, 0.22f, gc, gc);
                addWallPrism(x1, y0, x1, y1, zBase, zBase + 0.55f, 0.22f, gc, gc);
                addWallPrism(x1, y1, x0, y1, zBase, zBase + 0.55f, 0.22f, gc, gc);
                addWallPrism(x0, y1, x0, y0, zBase, zBase + 0.55f, 0.22f, gc, gc);
                expand(x0, y0, zBase + 0.6f); expand(x1, y1, zBase + 0.6f);
            }
            else if (st == "crenellated")
            {
                const F32 zDeck = zBase + 0.30f;
                const F32 pt = 0.34f, bh = 0.56f, mh = 0.60f;
                addBox(x0, y0, zBase, x1, y1, zDeck, rc);
                addWallPrism(x0, y0, x1, y0, zDeck, zDeck + bh, pt, tc, tc);
                addWallPrism(x1, y0, x1, y1, zDeck, zDeck + bh, pt, tc, tc);
                addWallPrism(x1, y1, x0, y1, zDeck, zDeck + bh, pt, tc, tc);
                addWallPrism(x0, y1, x0, y0, zDeck, zDeck + bh, pt, tc, tc);
                const F32 rw = x1 - x0, rd = y1 - y0;
                const S32 nX = llmax(2, (S32)std::floor(rw / 1.9f));
                for (S32 i = 0; i < nX; ++i)
                {
                    const F32 mcx = x0 + rw * (((F32)i + 0.5f) / (F32)nX);
                    const F32 mhw = llmin(0.55f, (rw / (F32)nX) * 0.29f);
                    addBox(mcx - mhw, y0, zDeck + bh, mcx + mhw, y0 + pt, zDeck + bh + mh, tc);
                    addBox(mcx - mhw, y1 - pt, zDeck + bh, mcx + mhw, y1, zDeck + bh + mh, tc);
                }
                const S32 nY = llmax(2, (S32)std::floor(rd / 1.9f));
                for (S32 j = 0; j < nY; ++j)
                {
                    const F32 mcy = y0 + rd * (((F32)j + 0.5f) / (F32)nY);
                    const F32 mhd = llmin(0.55f, (rd / (F32)nY) * 0.29f);
                    addBox(x0, mcy - mhd, zDeck + bh, x0 + pt, mcy + mhd, zDeck + bh + mh, tc);
                    addBox(x1 - pt, mcy - mhd, zDeck + bh, x1, mcy + mhd, zDeck + bh + mh, tc);
                }
                for (F32 sx : { x0, x1 - 0.82f })
                    for (F32 sy : { y0, y1 - 0.82f })
                        addBox(sx, sy, zDeck, sx + 0.82f, sy + 0.82f, zDeck + 1.85f, tc);
                expand(x0, y0, zDeck + 1.9f); expand(x1, y1, zDeck + 1.9f);
            }
            else if (st == "sawtooth")
            {
                const S32 bays = llclamp((S32)std::round((x1 - x0) / 7.5f), 2, 5);
                const F32 bw = (x1 - x0) / (F32)bays;
                const F32 sh = clampf(rise * 0.7f, 1.2f, 2.8f);
                for (S32 i = 0; i < bays; ++i)
                {
                    const F32 bx0 = x0 + (F32)i * bw;
                    const F32 bx1 = bx0 + bw;
                    const LLVector3 s00(bx0, y0, zBase), s10(bx1, y0, zBase), s11(bx1, y1, zBase), s01(bx0, y1, zBase);
                    const LLVector3 t0(bx1, y0, zBase + sh), t1(bx1, y1, zBase + sh);
                    addSubdividedQuad(s00, t0, t1, s01, rc, 1.6f, true, LLVector3(-sh, 0.f, bw));
                    addSubdividedQuad(s10, s11, t1, t0, rgb(148, 204, 236), 1.6f, true, LLVector3(1.f, 0.f, 0.f), 0.72f);
                    addTri(s00, s10, t0, gc, 1.f, true);
                    addTri(s11, s01, t1, gc, 1.f, true);
                }
                expand(x1, y1, zBase + sh);
            }
            else if (st == "barrel_vault")
            {
                const S32 segs = 12;
                const bool alongX = ((x1 - x0) >= (y1 - y0));
                const F32 rArch = (alongX ? (y1 - y0) : (x1 - x0)) * 0.5f;
                const F32 vh = clampf(rArch * 0.65f, 1.5f, 5.5f);
                for (S32 i = 0; i < segs; ++i)
                {
                    const F32 a0 = F_PI * (F32)i / (F32)segs;
                    const F32 a1 = F_PI * (F32)(i + 1) / (F32)segs;
                    if (alongX)
                    {
                        const F32 ay0 = my - std::cos(a0) * rArch, az0 = zBase + std::sin(a0) * vh;
                        const F32 ay1 = my - std::cos(a1) * rArch, az1 = zBase + std::sin(a1) * vh;
                        const LLVector3 q0(x0, ay0, az0), q1(x1, ay0, az0), q2(x1, ay1, az1), q3(x0, ay1, az1);
                        const LLVector3 outN(0.f, -std::cos(0.5f * (a0 + a1)), std::sin(0.5f * (a0 + a1)));
                        addSubdividedQuad(q0, q1, q2, q3, rc, 2.0f, true, outN);
                        addTri(LLVector3(x0, my, zBase), q3, q0, gc, 1.f, true);
                        addTri(LLVector3(x1, my, zBase), q1, q2, gc, 1.f, true);
                    }
                    else
                    {
                        const F32 ax0 = mx - std::cos(a0) * rArch, az0 = zBase + std::sin(a0) * vh;
                        const F32 ax1 = mx - std::cos(a1) * rArch, az1 = zBase + std::sin(a1) * vh;
                        const LLVector3 q0(ax0, y0, az0), q1(ax1, y0, az1), q2(ax1, y1, az1), q3(ax0, y1, az0);
                        const LLVector3 outN(-std::cos(0.5f * (a0 + a1)), 0.f, std::sin(0.5f * (a0 + a1)));
                        addSubdividedQuad(q0, q1, q2, q3, rc, 2.0f, true, outN);
                        addTri(LLVector3(mx, y0, zBase), q0, q1, gc, 1.f, true);
                        addTri(LLVector3(mx, y1, zBase), q2, q3, gc, 1.f, true);
                    }
                }
                expand(mx, my, zBase + vh);
            }
            else if (st == "space_hull")
            {
                const F32 inset = clampf(span * 0.14f, 0.8f, 2.4f);
                const F32 deckH = clampf(rise * 0.45f, 0.8f, 1.8f);
                const LLVector3 q00(x0 + inset, y0 + inset, zBase + deckH), q10(x1 - inset, y0 + inset, zBase + deckH);
                const LLVector3 q11(x1 - inset, y1 - inset, zBase + deckH), q01(x0 + inset, y1 - inset, zBase + deckH);
                addSubdividedQuad(p00, p10, q10, q00, rc, 2.0f, true, LLVector3(0.f, -1.f, 0.7f));
                addSubdividedQuad(p10, p11, q11, q10, rc, 2.0f, true, LLVector3(1.f, 0.f, 0.7f));
                addSubdividedQuad(p11, p01, q01, q11, rc, 2.0f, true, LLVector3(0.f, 1.f, 0.7f));
                addSubdividedQuad(p01, p00, q00, q01, rc, 2.0f, true, LLVector3(-1.f, 0.f, 0.7f));
                addSubdividedQuad(q00, q10, q11, q01, tc, 2.0f, true, LLVector3(0.f, 0.f, 1.f));
                addBox(x0 + inset * 0.9f, my - 0.55f, zBase + deckH, x1 - inset * 0.9f, my + 0.55f, zBase + deckH + 0.45f, rgb(86, 98, 112));
                addBox(x0 + inset * 1.1f, my - 0.12f, zBase + deckH + 0.45f, x1 - inset * 1.1f, my + 0.12f, zBase + deckH + 0.56f, rgb(110, 210, 250));
                expand(mx, my, zBase + deckH + 0.6f);
            }
            else if (st == "shed")
            {
                const LLVector3 t0(x0, y1, zBase + rise), t1(x1, y1, zBase + rise);
                addSubdividedQuad(p00, p10, t1, t0, rc, 1.8f, true, LLVector3(0.f, -rise, y1 - y0));
                addTri(p00, t0, p01, gc, 1.f, true);
                addTri(p10, p11, t1, gc, 1.f, true);
                addSubdividedQuad(p11, p01, t0, t1, gc, 1.8f, true, LLVector3(0.f, 1.f, 0.f));
                expand(mx, my, zBase + rise);
            }
            else if (st == "hip" || st == "mansard" || st == "pagoda" || st == "dome")
            {
                const F32 inset = (st == "mansard") ? span * 0.22f :
                                  (st == "dome") ? span * 0.34f : span * 0.42f;
                const F32 topZ = zBase + (st == "mansard" ? rise * 0.72f : rise);
                const LLVector3 q00(x0 + inset, y0 + inset, topZ), q10(x1 - inset, y0 + inset, topZ);
                const LLVector3 q11(x1 - inset, y1 - inset, topZ), q01(x0 + inset, y1 - inset, topZ);
                addSubdividedQuad(p00, p10, q10, q00, rc, 1.8f, true, LLVector3(0.f, -1.f, 0.7f));
                addSubdividedQuad(p10, p11, q11, q10, rc, 1.8f, true, LLVector3(1.f, 0.f, 0.7f));
                addSubdividedQuad(p11, p01, q01, q11, rc, 1.8f, true, LLVector3(0.f, 1.f, 0.7f));
                addSubdividedQuad(p01, p00, q00, q01, rc, 1.8f, true, LLVector3(-1.f, 0.f, 0.7f));
                addSubdividedQuad(q00, q10, q11, q01, st == "mansard" ? rgb(92, 98, 106) : rc, 1.8f, true, LLVector3(0.f, 0.f, 1.f));
                if (st == "dome")
                {
                    const F32 dIn = inset * 0.5f;
                    const F32 dTop = topZ + rise * 0.4f;
                    addBox(q00.mV[0] + dIn * 0.3f, q00.mV[1] + dIn * 0.3f, topZ,
                           q11.mV[0] - dIn * 0.3f, q11.mV[1] - dIn * 0.3f, dTop, rc, 1.f, 1.8f);
                    expand(mx, my, dTop);
                }
                else
                {
                    expand(mx, my, topZ);
                }
            }
            else
            {
                const LLVector3 r0(x0, my, zBase + rise), r1(x1, my, zBase + rise);
                addSubdividedQuad(p00, p10, r1, r0, rc, 1.8f, true, LLVector3(0.f, -rise, my - y0));
                addSubdividedQuad(p11, p01, r0, r1, rc, 1.8f, true, LLVector3(0.f,  rise, my - y0));
                addTri(p00, r0, p01, gc, 1.f, true);
                addTri(p10, p11, r1, gc, 1.f, true);
                expand(mx, my, zBase + rise);
            }
        };

        const StudioFloor& topFl = mPlan.floors.back();
        F32 roomAreaSum = 0.f;
        S32 topRoomCount = 0;
        for (const auto& rb : topFl.rooms)
        {
            if (rb.kind != "room") continue;
            roomAreaSum += std::fabs(rb.x1 - rb.x0) * std::fabs(rb.y1 - rb.y0);
            topRoomCount++;
        }
        const F32 bboxArea = llmax(1.f, (topHiX - topLoX) * (topHiY - topLoY));
        if (topRoomCount >= 2 && roomAreaSum < 0.88f * bboxArea)
        {
            for (const auto& rb : topFl.rooms)
            {
                if (rb.kind != "room") continue;
                drawWingRoof(llmin(rb.x0, rb.x1), llmin(rb.y0, rb.y1), llmax(rb.x0, rb.x1), llmax(rb.y0, rb.y1));
            }
        }
        else
        {
            drawWingRoof(topLoX, topLoY, topHiX, topHiY);
        }
    }

    if (!anyGeom)
    {
        if (!mDragIn3D || mRadius3D <= 0.1f)
        {
            mCenter3D.set(0.f, 0.f, 1.5f);
            mRadius3D = 8.f;
        }
        return;
    }

    if (!mDragIn3D || mRadius3D <= 0.1f)
    {
        mCenter3D = (lo + hi) * 0.5f;
        const LLVector3 ext = hi - lo;
        mRadius3D = llmax(0.55f * std::hypot(ext.mV[0], ext.mV[1]), 0.6f * ext.mV[2], 3.f);
    }
}

// ─── Layout & Coordinate Transforms ───

WolfFloorPlanCanvas::Layout WolfFloorPlanCanvas::computeLayout() const
{
    const LLRect r = getLocalRect();
    Layout lay;
    lay.toolbox = LLRect(r.mLeft, r.mTop, llmin(r.mLeft + TOOLBOX_W, r.mRight), r.mBottom);
    const S32 stageL = lay.toolbox.mRight;
    lay.header = LLRect(stageL, r.mTop, r.mRight, llmax(r.mBottom, r.mTop - HEADER_H));
    const S32 stageT = lay.header.mBottom;
    const S32 stageW = llmax(0, r.mRight - stageL);

    if (mViewMode == ViewMode::Only2D)
    {
        lay.view2D = LLRect(stageL, stageT, r.mRight, r.mBottom);
        lay.view3D = LLRect(0, 0, 0, 0);
    }
    else if (mViewMode == ViewMode::Only3D)
    {
        lay.view2D = LLRect(0, 0, 0, 0);
        lay.view3D = LLRect(stageL, stageT, r.mRight, r.mBottom);
    }
    else
    {
        const S32 splitX = stageL + (S32)((F32)stageW * 0.58f);
        lay.view2D = LLRect(stageL, stageT, splitX, r.mBottom);
        lay.view3D = LLRect(splitX, stageT, r.mRight, r.mBottom);
    }
    return lay;
}

LLVector2 WolfFloorPlanCanvas::worldToScreen(const LLRect& vp, F32 wx, F32 wy) const
{
    return LLVector2((F32)vp.getCenterX() + (wx - mPanX) * mZoom,
                     (F32)vp.getCenterY() + (wy - mPanY) * mZoom);
}

LLVector2 WolfFloorPlanCanvas::screenToWorld(const LLRect& vp, S32 sx, S32 sy) const
{
    return LLVector2(mPanX + ((F32)sx - (F32)vp.getCenterX()) / llmax(mZoom, 1.f),
                     mPanY + ((F32)sy - (F32)vp.getCenterY()) / llmax(mZoom, 1.f));
}

F32 WolfFloorPlanCanvas::floorBaseZ(S32 floorIdx) const
{
    F32 z = 0.f;
    const S32 lim = llmin(floorIdx, (S32)mPlan.floors.size());
    for (S32 i = 0; i < lim; ++i) z += mPlan.floors[i].heightM;
    return z;
}

// static
WolfFloorPlanCanvas::CompSpec WolfFloorPlanCanvas::componentSpec(const std::string& kind)
{
    if (kind == "stage_platform")   return { kind, "Stage Platform",      5.60f, 3.40f, 2.00f, 28.0f, 1.50f, 20.0f, 0.85f, true };
    if (kind == "seating_tier")     return { kind, "Auditorium Seating",  4.20f, 2.20f, 1.60f, 24.0f, 1.40f, 16.0f, 1.00f, true };
    if (kind == "desk_cluster")     return { kind, "Office Desk Pod",     3.00f, 1.80f, 1.20f, 16.0f, 0.80f, 10.0f, 1.05f, true };
    if (kind == "meeting_table")    return { kind, "Boardroom Table",     4.00f, 1.50f, 1.40f, 18.0f, 0.90f, 8.0f,  0.82f, true };
    if (kind == "machinery_unit")   return { kind, "Factory Machinery",   3.20f, 1.80f, 1.20f, 18.0f, 1.00f, 12.0f, 2.20f, true };
    if (kind == "storage_rack")     return { kind, "Cargo Rack",          3.40f, 1.10f, 1.20f, 20.0f, 0.60f, 6.0f,  2.70f, true };
    if (kind == "console_bank")     return { kind, "Command Console",     2.80f, 1.10f, 1.00f, 16.0f, 0.60f, 6.0f,  1.30f, true };
    if (kind == "fireplace")        return { kind, "Fireplace",           0.76f, 1.46f, 0.50f, 4.0f,  0.80f, 6.0f,  2.20f, true };
    if (kind == "column")           return { kind, "Column",              0.44f, 0.44f, 0.30f, 4.0f,  0.30f, 4.0f,  3.00f, true };
    if (kind == "reactor_core")     return { kind, "Power Core",          2.00f, 2.00f, 1.00f, 12.0f, 1.00f, 12.0f, 3.60f, true };
    if (kind == "ceiling_light")    return { kind, "Ceiling Light",       0.44f, 0.44f, 0.44f, 0.44f, 0.44f, 0.44f, 0.25f, false };
    if (kind == "exterior_lantern") return { kind, "Exterior Lantern",    0.44f, 0.44f, 0.44f, 0.44f, 0.44f, 0.44f, 0.50f, false };
    if (kind == "feature_wall")     return { kind, "Sculpted Wall Panel", 3.00f, 0.35f, 1.50f, 18.0f, 0.20f, 0.80f, 3.00f, true };
    if (kind == "lounge_set")       return { kind, "Sofa & Lounge Set",   3.20f, 2.20f, 2.00f, 8.0f,  1.40f, 5.0f,  0.95f, true };
    if (kind == "dining_set")       return { kind, "Dining Table & Chairs", 2.60f, 1.80f, 1.60f, 8.0f, 1.30f, 3.5f, 0.95f, true };
    if (kind == "cabinet_shelf")    return { kind, "Cabinet & Bookcase",  1.80f, 0.85f, 1.00f, 8.0f,  0.50f, 1.4f,  2.60f, true };
    if (kind == "round_turret")     return { kind, "Round Battlement Turret", 3.40f, 3.40f, 2.00f, 9.0f, 2.00f, 9.0f, 7.50f, true };
    if (kind == "spire_turret")     return { kind, "Conical Spire Turret",    3.20f, 3.20f, 2.00f, 9.0f, 2.00f, 9.0f, 9.00f, true };
    if (kind == "fort_curtain")     return { kind, "Fortified Curtain Wall",  6.00f, 1.60f, 2.40f, 22.0f, 1.00f, 3.6f, 4.80f, true };
    if (kind == "floor_teleporter") return { kind, "Teleporter Switch",       0.36f, 0.08f, 0.36f, 0.36f, 0.08f, 0.08f, 0.38f, false };
    return { kind, kind, 1.20f, 1.20f, 0.50f, 12.0f, 0.50f, 12.0f, 1.40f, true };
}

// static
bool WolfFloorPlanCanvas::componentIsResizable(const std::string& kind)
{
    return componentSpec(kind).resizable;
}

// static
void WolfFloorPlanCanvas::componentHalfExtents(const std::string& kind, F32& outHX, F32& outHY, F32& outH)
{
    const CompSpec cs = componentSpec(kind);
    outHX = cs.defW * 0.5f;
    outHY = cs.defD * 0.5f;
    outH = cs.heightM;
}

// static
void WolfFloorPlanCanvas::componentInstanceHalfExtents(const CompItem& c, F32& outHX, F32& outHY, F32& outH)
{
    const CompSpec cs = componentSpec(c.kind);
    const F32 w = (cs.resizable && c.widthM > 0.f) ? clampf(c.widthM, cs.minW, cs.maxW) : cs.defW;
    const F32 d = (cs.resizable && c.depthM > 0.f) ? clampf(c.depthM, cs.minD, cs.maxD) : cs.defD;
    outHX = w * 0.5f;
    outHY = d * 0.5f;
    outH = cs.heightM;
}

// static
void WolfFloorPlanCanvas::stairHalfExtents(const std::string& kind, F32 widthM, F32 lengthM, S32 zone, F32& outHX, F32& outHY)
{
    // zone: 0 = body, 1 = apron (placement check against doors/upper holes), 2 = upper_keep (hole on floor above)
    if (kind == "spiral_stair")
    {
        const F32 rad = llmax(1.30f, widthM * 1.15f);
        const F32 r = (zone == 2) ? (rad + 0.35f) :
                      (zone == 1) ? (rad + 0.25f) : rad;
        outHX = r; outHY = r;
        return;
    }
    if (kind == "l_stair")
    {
        if (zone == 2)      { outHX = lengthM * 0.5f + 0.55f; outHY = lengthM * 0.5f + 0.55f; }
        else if (zone == 1) { outHX = lengthM * 0.5f + 0.45f; outHY = lengthM * 0.5f + 0.45f; }
        else                { outHX = lengthM * 0.5f;         outHY = lengthM * 0.5f; }
        return;
    }
    if (kind == "u_stair")
    {
        if (zone == 2)      { outHX = lengthM * 0.5f + 0.55f; outHY = widthM * 0.55f + 0.25f; }
        else if (zone == 1) { outHX = lengthM * 0.5f + 0.45f; outHY = widthM * 0.55f + 0.15f; }
        else                { outHX = lengthM * 0.5f;         outHY = widthM * 0.55f; }
        return;
    }
    if (zone == 2)      { outHX = lengthM * 0.5f + 0.55f; outHY = widthM * 0.5f + 0.25f; }
    else if (zone == 1) { outHX = lengthM * 0.5f + 0.45f; outHY = widthM * 0.5f + 0.15f; }
    else                { outHX = lengthM * 0.5f;         outHY = widthM * 0.5f; }
}

// static
bool WolfFloorPlanCanvas::obbOverlap2D(F32 cx0, F32 cy0, F32 hx0, F32 hy0, F32 deg0,
                                       F32 cx1, F32 cy1, F32 hx1, F32 hy1, F32 deg1)
{
    const F32 a0 = deg0 * DEG_TO_RAD, a1 = deg1 * DEG_TO_RAD;
    const F32 c0 = std::cos(a0), s0 = std::sin(a0);
    const F32 c1 = std::cos(a1), s1 = std::sin(a1);
    const F32 dx = cx1 - cx0, dy = cy1 - cy0;
    const F32 axes[4][2] = { { c0, s0 }, { -s0, c0 }, { c1, s1 }, { -s1, c1 } };
    for (int i = 0; i < 4; ++i)
    {
        const F32 ax = axes[i][0], ay = axes[i][1];
        const F32 dist = std::fabs(dx * ax + dy * ay);
        const F32 r0 = hx0 * std::fabs(c0 * ax + s0 * ay) + hy0 * std::fabs(-s0 * ax + c0 * ay);
        const F32 r1 = hx1 * std::fabs(c1 * ax + s1 * ay) + hy1 * std::fabs(-s1 * ax + c1 * ay);
        if (dist >= r0 + r1) return false;
    }
    return true;
}

void WolfFloorPlanCanvas::collectKeepClearZones(S32 floorIdx, std::vector<KeepClearZone>& out) const
{
    out.clear();
    if (floorIdx < 0 || floorIdx >= (S32)mPlan.floors.size() || floorIdx >= (S32)mCompiled.size()) return;
    const StudioFloor& fl = mPlan.floors[floorIdx];
    const CompiledFloor& cf = mCompiled[floorIdx];
    for (const auto& op : fl.openings)
    {
        if (!openingIsDoor(op.kind)) continue;
        F32 angDeg = 0.f, bestD = 0.85f;
        for (const auto& w : cf.walls)
        {
            const SegDist sd = distToSeg(op.x, op.y, w.x0, w.y0, w.x1, w.y1);
            if (sd.dist < bestD) { bestD = sd.dist; angDeg = std::atan2(w.y1 - w.y0, w.x1 - w.x0) * RAD_TO_DEG; }
        }
        out.push_back({ op.x, op.y, op.widthM * 0.5f + 0.35f, 1.45f, op.widthM * 0.5f + 0.15f, 0.45f, angDeg, true });
    }
    if (floorIdx > 0)
    {
        for (const auto& pst : mPlan.floors[floorIdx - 1].stairs)
        {
            F32 uhx = 0.f, uhy = 0.f;
            stairHalfExtents(pst.kind, pst.widthM, pst.lengthM, 2, uhx, uhy);
            out.push_back({ pst.x, pst.y, uhx, uhy, uhx, uhy, pst.yawDeg, false, pst.kind, pst.widthM, pst.lengthM });
        }
    }
}

bool WolfFloorPlanCanvas::isPoseBlockedByPassages(S32 floorIdx, F32 cx, F32 cy, F32 hx, F32 hy, F32 yawDeg,
                                                  bool mouthOnly, const std::string& excludeStairId,
                                                  std::string* outReason,
                                                  const std::string& stairKind, F32 stairWidthM, F32 stairLengthM,
                                                  bool ignoreFloorStairs,
                                                  bool tightDoors,
                                                  const RoomBlock* reqUpRoom) const
{
    const bool isNew = (excludeStairId == "__new__");
    const StairItem* foundSt = nullptr;
    std::string skind;
    F32 sw = 1.25f, sL = 4.5f;
    if (!excludeStairId.empty() && floorIdx >= 0 && floorIdx < (S32)mPlan.floors.size())
    {
        if (!isNew)
        {
            for (const auto& s : mPlan.floors[floorIdx].stairs) { if (s.id == excludeStairId) { foundSt = &s; break; } }
        }
        skind = !stairKind.empty() ? stairKind : (foundSt ? foundSt->kind : std::string("straight_stair"));
        sw = (stairWidthM > 0.f) ? stairWidthM : (foundSt ? foundSt->widthM : 1.25f);
        sL = (stairLengthM > 0.f) ? stairLengthM : (foundSt ? foundSt->lengthM : 4.5f);
    }
    const bool useTight = (tightDoors && !excludeStairId.empty() && skind == "straight_stair");
    std::vector<KeepClearZone> zones;
    collectKeepClearZones(floorIdx, zones);
    for (const auto& z : zones)
    {
        if (useTight && z.isDoor) continue;
        const F32 zhx = (z.isDoor && mouthOnly) ? z.mhx : z.hx;
        const F32 zhy = (z.isDoor && mouthOnly) ? z.mhy : z.hy;
        if (obbOverlap2D(cx, cy, hx, hy, yawDeg, z.cx, z.cy, zhx, zhy, z.yawDeg))
        {
            if (outReason) *outReason = z.isDoor ? "doorway" : "stairwell";
            return true;
        }
    }
    if (floorIdx < 0 || floorIdx >= (S32)mPlan.floors.size()) return false;
    const StudioFloor& fl = mPlan.floors[floorIdx];
    if (!excludeStairId.empty())
    {
        const StairGeom2D cand = stairBodyBoxesAndSamples(skind, cx, cy, sw, sL, yawDeg, 0.05f);
        if (useTight)
        {
            const F32 rad = yawDeg * DEG_TO_RAD;
            const F32 lcx = cx - std::cos(rad) * 0.24f * sL;
            const F32 lcy = cy - std::sin(rad) * 0.24f * sL;
            for (const auto& z : zones)
            {
                if (!z.isDoor) continue;
                if (obbOverlap2D(lcx, lcy, 0.26f * sL, sw * 0.5f, yawDeg, z.cx, z.cy, z.hx, z.hy, z.yawDeg) ||
                    obbOverlap2D(cx, cy, sL * 0.5f, sw * 0.5f, yawDeg, z.cx, z.cy, z.mhx, 0.20f, z.yawDeg))
                {
                    if (outReason) *outReason = "doorway";
                    return true;
                }
            }
        }
        // Other stairs on starting floor
        for (const auto& st : fl.stairs)
        {
            if (!isNew && st.id == excludeStairId) continue;
            const StairGeom2D other = stairBodyBoxesAndSamples(st.kind, st.x, st.y, st.widthM, st.lengthM, st.yawDeg, 0.05f);
            for (const auto& b0 : cand.boxes)
            {
                for (const auto& b1 : other.boxes)
                {
                    if (obbOverlap2D(b0.cx, b0.cy, b0.hx, b0.hy, b0.yawDeg, b1.cx, b1.cy, b1.hx, b1.hy, b1.yawDeg))
                    {
                        if (outReason) *outReason = "stair";
                        return true;
                    }
                }
            }
        }
        // Walls on starting floor
        if (floorIdx < (S32)mCompiled.size())
        {
            for (const auto& b : cand.boxes)
            {
                for (const auto& w : mCompiled[floorIdx].walls)
                {
                    const F32 dx = w.x1 - w.x0, dy = w.y1 - w.y0, Lw = std::hypot(dx, dy);
                    if (Lw < 0.1f) continue;
                    const F32 ang = std::atan2(dy, dx) * RAD_TO_DEG;
                    if (obbOverlap2D(b.cx, b.cy, b.hx, b.hy, b.yawDeg,
                                     0.5f * (w.x0 + w.x1), 0.5f * (w.y0 + w.y1),
                                     Lw * 0.5f, w.thicknessM * 0.5f, ang))
                    {
                        if (outReason) *outReason = "wall";
                        return true;
                    }
                }
            }
        }
        // Fixed structural components on starting floor
        for (const auto& fc : fl.components)
        {
            if (fc.kind != "fireplace" && fc.kind != "column" && fc.kind != "round_turret" && fc.kind != "spire_turret" && fc.kind != "fort_curtain") continue;
            F32 fhx = 0.6f, fhy = 0.6f, fh = 1.4f;
            componentInstanceHalfExtents(fc, fhx, fhy, fh);
            if (fc.kind == "round_turret" || fc.kind == "spire_turret") { fhx *= 0.65f; fhy *= 0.65f; }
            for (const auto& b : cand.boxes)
            {
                if (obbOverlap2D(b.cx, b.cy, b.hx, b.hy, b.yawDeg, fc.x, fc.y, fhx, fhy, fc.yawDeg))
                {
                    if (outReason) *outReason = fc.kind;
                    return true;
                }
            }
        }
        // Bottom-entry landing clearance against starting-floor walls
        if (cand.hasEntryBox && floorIdx < (S32)mCompiled.size())
        {
            for (const auto& w : mCompiled[floorIdx].walls)
            {
                const F32 dx = w.x1 - w.x0, dy = w.y1 - w.y0, Lw = std::hypot(dx, dy);
                if (Lw < 0.1f) continue;
                const F32 ang = std::atan2(dy, dx) * RAD_TO_DEG;
                if (obbOverlap2D(cand.entryBox.cx, cand.entryBox.cy, cand.entryBox.hx, cand.entryBox.hy, cand.entryBox.yawDeg,
                                 0.5f * (w.x0 + w.x1), 0.5f * (w.y0 + w.y1),
                                 Lw * 0.5f, w.thicknessM * 0.5f, ang))
                {
                    if (outReason) *outReason = "stair entry wall";
                    return true;
                }
            }
        }
        // Room containment on starting floor (including bottom entry landing pad)
        std::vector<RoomBlock> curRooms;
        for (const auto& r : fl.rooms) { if (r.kind == "room") curRooms.push_back(r); }
        if (!curRooms.empty())
        {
            for (const auto& pt : cand.samples)
            {
                if (!pointInRoomBlocks(pt.mV[0], pt.mV[1], curRooms, 0.05f))
                {
                    if (outReason) *outReason = "outside room";
                    return true;
                }
            }
            if (cand.hasEntryBox && !pointInRoomBlocks(cand.entryPt.mV[0], cand.entryPt.mV[1], curRooms, 0.05f))
            {
                if (outReason) *outReason = "stair entry outside room";
                return true;
            }
        }
        // Upper arrival floor walls, containment (incl. exit landing), and doorways
        bool nearCurMezz = false;
        for (const auto& r : fl.rooms)
        {
            if (!isInteriorMezzanineDeck(fl, floorIdx, r)) continue;
            const F32 x0 = llmin(r.x0, r.x1) - 1.2f, x1 = llmax(r.x0, r.x1) + 1.2f;
            const F32 y0 = llmin(r.y0, r.y1) - 1.2f, y1 = llmax(r.y0, r.y1) + 1.2f;
            if (cx >= x0 && cx <= x1 && cy >= y0 && cy <= y1) { nearCurMezz = true; break; }
        }
        if (floorIdx + 1 < (S32)mPlan.floors.size() && !nearCurMezz)
        {
            const StudioFloor& nextFl = mPlan.floors[floorIdx + 1];
            if (floorIdx + 1 < (S32)mCompiled.size())
            {
                for (const auto& b : cand.boxes)
                {
                    for (const auto& w : mCompiled[floorIdx + 1].walls)
                    {
                        const F32 dx = w.x1 - w.x0, dy = w.y1 - w.y0, Lw = std::hypot(dx, dy);
                        if (Lw < 0.1f) continue;
                        const F32 ang = std::atan2(dy, dx) * RAD_TO_DEG;
                        if (obbOverlap2D(b.cx, b.cy, b.hx, b.hy, b.yawDeg,
                                         0.5f * (w.x0 + w.x1), 0.5f * (w.y0 + w.y1),
                                         Lw * 0.5f, w.thicknessM * 0.5f, ang))
                        {
                            if (outReason) *outReason = "upper wall";
                            return true;
                        }
                    }
                }
            }
            std::vector<RoomBlock> nextRooms;
            if (reqUpRoom)
            {
                nextRooms.push_back(*reqUpRoom);
            }
            else
            {
                for (const auto& r : nextFl.rooms)
                {
                    if (r.kind == "room" || isInteriorMezzanineDeck(nextFl, floorIdx + 1, r))
                        nextRooms.push_back(r);
                }
            }
            if (!nextRooms.empty())
            {
                for (const auto& pt : cand.samples)
                {
                    if (!pointInRoomBlocks(pt.mV[0], pt.mV[1], nextRooms, 0.05f))
                    {
                        if (outReason) *outReason = "outside upper floor";
                        return true;
                    }
                }
                if (!pointInRoomBlocks(cand.exitPt.mV[0], cand.exitPt.mV[1], nextRooms, 0.05f))
                {
                    if (outReason) *outReason = "upper landing";
                    return true;
                }
            }
            std::vector<KeepClearZone> nextZones;
            collectKeepClearZones(floorIdx + 1, nextZones);
            for (const auto& dz : nextZones)
            {
                if (!dz.isDoor) continue;
                if (obbOverlap2D(cx, cy, hx, hy, yawDeg, dz.cx, dz.cy, dz.hx, dz.hy, dz.yawDeg))
                {
                    if (outReason) *outReason = "upper doorway";
                    return true;
                }
            }
        }
    }
    else if (!mouthOnly && !ignoreFloorStairs)
    {
        for (const auto& st : fl.stairs)
        {
            const StairGeom2D sb = stairBodyBoxesAndSamples(st.kind, st.x, st.y, st.widthM, st.lengthM, st.yawDeg, 0.05f);
            for (const auto& b : sb.boxes)
            {
                if (obbOverlap2D(cx, cy, hx, hy, yawDeg, b.cx, b.cy, b.hx, b.hy, b.yawDeg))
                {
                    if (outReason) *outReason = "stair";
                    return true;
                }
            }
        }
    }
    return false;
}

bool WolfFloorPlanCanvas::resolveClearPose(S32 floorIdx, F32 reqX, F32 reqY, F32 hx, F32 hy, F32 bodyHX, F32 bodyHY,
                                           F32 yawDeg, bool mouthOnly, bool clampInside,
                                           const std::string& excludeStairId,
                                           F32& outX, F32& outY, bool& outNudged,
                                           const std::string& stairKind, F32 stairWidthM, F32 stairLengthM,
                                           F32* outYawDeg) const
{
    outX = reqX; outY = reqY; outNudged = false;
    if (outYawDeg) *outYawDeg = yawDeg;
    if (!isPoseBlockedByPassages(floorIdx, reqX, reqY, hx, hy, yawDeg, mouthOnly, excludeStairId, nullptr, stairKind, stairWidthM, stairLengthM, false))
        return true;

    F32 fminx = F32_MAX, fmaxx = -F32_MAX, fminy = F32_MAX, fmaxy = -F32_MAX;
    bool hasBounds = false;
    if (floorIdx >= 0 && floorIdx < (S32)mPlan.floors.size())
    {
        for (const auto& rb : mPlan.floors[floorIdx].rooms)
        {
            if (rb.kind != "room") continue;
            fminx = llmin(fminx, llmin(rb.x0, rb.x1)); fmaxx = llmax(fmaxx, llmax(rb.x0, rb.x1));
            fminy = llmin(fminy, llmin(rb.y0, rb.y1)); fmaxy = llmax(fmaxy, llmax(rb.y0, rb.y1));
            hasBounds = true;
        }
    }
    const F32 a = yawDeg * DEG_TO_RAD;
    const F32 ca = std::fabs(std::cos(a)), sa = std::fabs(std::sin(a));
    const F32 ax = bodyHX * ca + bodyHY * sa, ay = bodyHX * sa + bodyHY * ca;
    const F32 loX = fminx + ax + 0.2f, hiX = fmaxx - ax - 0.2f;
    const F32 loY = fminy + ay + 0.2f, hiY = fmaxy - ay - 0.2f;
    // For stairs, exact per-room containment & wall checks guide placement across L-shapes and cantilevers
    const bool canClamp = excludeStairId.empty() && clampInside && hasBounds && (loX <= hiX) && (loY <= hiY);

    constexpr F32 STEP = 0.25f;
    constexpr S32 MAX_RING = 44; // 11.0 m
    auto searchRings = [&](bool skipFloorStairs, const std::vector<F32>& candYaws, bool tightDoors, const RoomBlock* reqUpRoom) -> bool {
        for (S32 ring = 1; ring <= MAX_RING; ++ring)
        {
            bool found = false;
            F32 bestD2 = F32_MAX, bestX = reqX, bestY = reqY, bestYaw = yawDeg;
            for (S32 gx = -ring; gx <= ring; ++gx)
            {
                for (S32 gy = -ring; gy <= ring; ++gy)
                {
                    if (llmax(std::abs(gx), std::abs(gy)) != ring) continue;
                    const F32 nx = reqX + (F32)gx * STEP;
                    const F32 ny = reqY + (F32)gy * STEP;
                    if (canClamp && (nx < loX || nx > hiX || ny < loY || ny > hiY)) continue;
                    if (std::fabs(nx) > MAX_COORD_M || std::fabs(ny) > MAX_COORD_M) continue;
                    const F32 d2 = (nx - reqX) * (nx - reqX) + (ny - reqY) * (ny - reqY);
                    if (d2 >= bestD2) continue;
                    for (F32 tryYaw : candYaws)
                    {
                        if (!isPoseBlockedByPassages(floorIdx, nx, ny, hx, hy, tryYaw, mouthOnly, excludeStairId, nullptr, stairKind, stairWidthM, stairLengthM, skipFloorStairs, tightDoors, reqUpRoom))
                        {
                            bestD2 = d2; bestX = nx; bestY = ny; bestYaw = tryYaw; found = true;
                            break;
                        }
                    }
                }
            }
            if (found)
            {
                outX = r2(bestX); outY = r2(bestY); outNudged = true;
                if (outYawDeg) *outYawDeg = bestYaw;
                return true;
            }
        }
        return false;
    };
    if (!excludeStairId.empty())
    {
        auto norm360 = [](F32 d) { F32 r = std::fmod(d, 360.f); return (r < 0.f) ? (r + 360.f) : r; };
        std::vector<F32> altYaws;
        if (outYawDeg && stairKind != "spiral_stair")
            altYaws = { norm360(yawDeg + 90.f), norm360(yawDeg + 270.f), norm360(yawDeg + 180.f) };
        auto tryPass = [&](bool tightDoors, const RoomBlock* reqUpRoom) -> bool {
            if (!isPoseBlockedByPassages(floorIdx, reqX, reqY, hx, hy, yawDeg, mouthOnly, excludeStairId, nullptr, stairKind, stairWidthM, stairLengthM, false, tightDoors, reqUpRoom))
            {
                outX = reqX; outY = reqY; outNudged = true;
                if (outYawDeg) *outYawDeg = yawDeg;
                return true;
            }
            if (searchRings(false, { yawDeg }, tightDoors, reqUpRoom)) return true;
            if (!altYaws.empty())
            {
                for (F32 ayaw : altYaws)
                {
                    if (!isPoseBlockedByPassages(floorIdx, reqX, reqY, hx, hy, ayaw, mouthOnly, excludeStairId, nullptr, stairKind, stairWidthM, stairLengthM, false, tightDoors, reqUpRoom))
                    {
                        outX = reqX; outY = reqY; outNudged = true;
                        if (outYawDeg) *outYawDeg = ayaw;
                        return true;
                    }
                }
                if (searchRings(false, altYaws, tightDoors, reqUpRoom)) return true;
            }
            return false;
        };
        const RoomBlock* origUpRoom = nullptr;
        if (floorIdx >= 0 && floorIdx + 1 < (S32)mPlan.floors.size())
        {
            const StudioFloor& nextFl = mPlan.floors[floorIdx + 1];
            for (const auto& r : nextFl.rooms)
            {
                if (r.kind != "room" && !isInteriorMezzanineDeck(nextFl, floorIdx + 1, r)) continue;
                const F32 rx0 = llmin(r.x0, r.x1) - 0.05f, rx1 = llmax(r.x0, r.x1) + 0.05f;
                const F32 ry0 = llmin(r.y0, r.y1) - 0.05f, ry1 = llmax(r.y0, r.y1) + 0.05f;
                if (reqX >= rx0 && reqX <= rx1 && reqY >= ry0 && reqY <= ry1) { origUpRoom = &r; break; }
            }
        }
        if (origUpRoom)
        {
            const bool isNarrowHall = llmin(std::fabs(origUpRoom->x1 - origUpRoom->x0), std::fabs(origUpRoom->y1 - origUpRoom->y0)) <= 2.6f;
            if (tryPass(false, origUpRoom)) return true;
            if (isNarrowHall && tryPass(true, origUpRoom)) return true;
        }
        if (tryPass(false, nullptr)) return true;
        return false;
    }
    if (searchRings(false, { yawDeg }, false, nullptr)) return true;
    // Option A fallback: oversized movable interior components never remain stuck blocking a doorway/upper stairwell
    if (!mouthOnly && floorIdx >= 0 && floorIdx < (S32)mPlan.floors.size() &&
        !mPlan.floors[floorIdx].stairs.empty() &&
        isPoseBlockedByPassages(floorIdx, reqX, reqY, hx, hy, yawDeg, mouthOnly, std::string(), nullptr, std::string(), 0.f, 0.f, true))
    {
        if (searchRings(true, { yawDeg }, false, nullptr)) return true;
    }
    return false;
}

bool WolfFloorPlanCanvas::snapTeleporterToWall(S32 floorIdx, F32 reqX, F32 reqY, F32& outX, F32& outY, F32& outYawDeg) const
{
    outX = r2(reqX); outY = r2(reqY); outYawDeg = 0.f;
    if (floorIdx < 0 || floorIdx >= (S32)mPlan.floors.size()) return false;
    const StudioFloor& fl = mPlan.floors[floorIdx];
    const CompiledFloor cf = compileFloor(fl);
    if (cf.walls.empty()) return false;

    std::vector<RoomBlock> rooms;
    for (const auto& r : fl.rooms) if (r.kind == "room") rooms.push_back(r);

    auto subtractIntervals = [](F32 baseLo, F32 baseHi, const std::vector<std::pair<F32, F32>>& forb) {
        std::vector<std::pair<F32, F32>> free = { { baseLo, baseHi } };
        for (const auto& iv : forb)
        {
            std::vector<std::pair<F32, F32>> nxt;
            for (const auto& cur : free)
            {
                if (iv.second <= cur.first || iv.first >= cur.second)
                {
                    nxt.push_back(cur);
                }
                else
                {
                    if (iv.first > cur.first) nxt.push_back({ cur.first, iv.first });
                    if (iv.second < cur.second) nxt.push_back({ iv.second, cur.second });
                }
            }
            free.swap(nxt);
        }
        std::vector<std::pair<F32, F32>> out;
        for (const auto& cur : free) if (cur.second >= cur.first) out.push_back(cur);
        return out;
    };

    for (S32 passIdx = 0; passIdx < 2; ++passIdx)
    {
        bool found = false;
        F32 bestScore = F32_MAX;
        for (S32 wi = 0; wi < (S32)cf.walls.size(); ++wi)
        {
            const CompiledWall& wl = cf.walls[wi];
            const F32 dx = wl.x1 - wl.x0, dy = wl.y1 - wl.y0;
            const F32 L = std::hypot(dx, dy);
            if (L < 0.70f) continue;
            const F32 exX = dx / L, exY = dy / L;
            const F32 eyX = -exY, eyY = exX;
            const F32 tw = wl.thicknessM > 0.f ? wl.thicknessM : 0.28f;
            const F32 midX = 0.5f * (wl.x0 + wl.x1), midY = 0.5f * (wl.y0 + wl.y1);
            std::vector<F32> sgns;
            if (wl.exterior)
            {
                F32 sgn = 1.f;
                if (!rooms.empty() &&
                    !pointInRoomBlocks(midX + eyX * 0.30f, midY + eyY * 0.30f, rooms, 0.02f) &&
                    pointInRoomBlocks(midX - eyX * 0.30f, midY - eyY * 0.30f, rooms, 0.02f))
                {
                    sgn = -1.f;
                }
                sgns.push_back(sgn);
            }
            else
            {
                if (!rooms.empty())
                {
                    for (F32 s : { 1.f, -1.f })
                        if (pointInRoomBlocks(midX + s * eyX * 0.25f, midY + s * eyY * 0.25f, rooms, 0.02f))
                            sgns.push_back(s);
                }
                if (sgns.empty()) { sgns.push_back(1.f); sgns.push_back(-1.f); }
            }

            std::vector<std::pair<F32, F32>> forb;
            for (const auto& op : cf.openings)
            {
                if (op.wallIdx != wi) continue;
                const F32 sOp = op.t * L;
                const F32 hw = op.widthM * 0.5f;
                const F32 pad = (passIdx == 0) ? (openingIsDoor(op.kind) ? 0.56f : 0.30f) : 0.26f;
                forb.push_back({ sOp - hw - pad, sOp + hw + pad });
            }
            const F32 endM = llmin(0.42f, L * 0.35f);
            const auto free = subtractIntervals(endM, L - endM, forb);
            if (free.empty()) continue;

            const F32 sProj = (reqX - wl.x0) * exX + (reqY - wl.y0) * exY;
            F32 sClamped = free[0].first, bestSd = F32_MAX;
            for (const auto& iv : free)
            {
                const F32 sc = clampf(sProj, iv.first, iv.second);
                const F32 sd = std::fabs(sc - sProj);
                if (sd < bestSd) { bestSd = sd; sClamped = sc; }
            }
            const F32 pwX = wl.x0 + exX * sClamped, pwY = wl.y0 + exY * sClamped;
            for (F32 sgn : sgns)
            {
                const F32 nx = sgn * eyX, ny = sgn * eyY;
                const F32 fx = pwX + nx * (tw * 0.5f), fy = pwY + ny * (tw * 0.5f);
                const F32 sx = fx + nx * 0.04f, sy = fy + ny * 0.04f;
                F32 d2 = (reqX - sx) * (reqX - sx) + (reqY - sy) * (reqY - sy);
                if (!wl.exterior && ((reqX - pwX) * nx + (reqY - pwY) * ny) < 0.f) d2 += 0.08f;
                if (d2 < bestScore)
                {
                    bestScore = d2;
                    outX = r2(sx);
                    outY = r2(sy);
                    outYawDeg = std::round(std::atan2(-nx, ny) * RAD_TO_DEG * 10.f) * 0.1f;
                    found = true;
                }
            }
        }
        if (found) return true;
    }
    return false;
}

S32 WolfFloorPlanCanvas::deconflictFloorObstacles(S32 floorIdx)
{
    if (floorIdx < 0 || floorIdx >= (S32)mPlan.floors.size()) return 0;
    StudioFloor& fl = mPlan.floors[floorIdx];
    S32 moved = 0;
    for (auto& st : fl.stairs)
    {
        F32 shx = 0.f, shy = 0.f, bhx = 0.f, bhy = 0.f;
        stairHalfExtents(st.kind, st.widthM, st.lengthM, 1, shx, shy);
        stairHalfExtents(st.kind, st.widthM, st.lengthM, 0, bhx, bhy);
        F32 nx = st.x, ny = st.y, nyaw = st.yawDeg;
        bool nudged = false;
        if (resolveClearPose(floorIdx, st.x, st.y, shx, shy, bhx, bhy, st.yawDeg, false, true, st.id, nx, ny, nudged, st.kind, st.widthM, st.lengthM, &nyaw) && nudged)
        {
            st.x = nx; st.y = ny; st.yawDeg = nyaw; moved++;
        }
    }
    for (auto& c : fl.components)
    {
        if (c.kind == "ceiling_light") continue;
        if (c.kind == "floor_teleporter")
        {
            F32 sx = c.x, sy = c.y, syaw = c.yawDeg;
            if (snapTeleporterToWall(floorIdx, c.x, c.y, sx, sy, syaw))
            {
                if (std::hypot(sx - c.x, sy - c.y) > 0.06f) moved++;
                c.x = sx; c.y = sy; c.yawDeg = syaw;
            }
            continue;
        }
        F32 hx = 0.f, hy = 0.f, h = 0.f;
        componentInstanceHalfExtents(c, hx, hy, h);
        const bool isLantern = isExteriorOkComp(c.kind);
        F32 nx = c.x, ny = c.y;
        bool nudged = false;
        if (resolveClearPose(floorIdx, c.x, c.y, hx, hy, hx, hy, c.yawDeg, isLantern, !isLantern, std::string(), nx, ny, nudged) && nudged)
        {
            c.x = nx; c.y = ny; moved++;
        }
    }
    return moved;
}

bool WolfFloorPlanCanvas::rayFromScreen3D(const LLRect& vp, S32 sx, S32 sy, LLVector3& outOrigin, LLVector3& outDir) const
{
    if (vp.getWidth() <= 2 || vp.getHeight() <= 2) return false;
    if (mDirty3D) const_cast<WolfFloorPlanCanvas*>(this)->rebuild3DMesh();
    const F32 ca = std::cos(mYaw3D), sa = std::sin(mYaw3D);
    const F32 cp = std::cos(mPitch3D), sp = std::sin(mPitch3D);
    const F32 denom = llmax(0.15f, mRadius3D * (cp + sp * 0.7f));
    const F32 pxPerM = 0.44f * (F32)llmin(vp.getWidth(), vp.getHeight()) * mZoom3D / denom;
    if (pxPerM < 1e-4f) return false;
    const F32 cx = (F32)vp.getCenterX(), cy = (F32)vp.getCenterY() - 8.f;
    const F32 x1 = ((F32)sx - cx) / pxPerM;
    const F32 z2 = ((F32)sy - cy) / pxPerM;
    const F32 y1_0 = z2 * sp;
    const F32 pz_0 = z2 * cp;
    outOrigin = mCenter3D + LLVector3(x1 * ca + y1_0 * sa, -x1 * sa + y1_0 * ca, pz_0);
    outDir = LLVector3(cp * sa, cp * ca, -sp);
    return true;
}

bool WolfFloorPlanCanvas::screenToPlane3D(const LLRect& vp, S32 sx, S32 sy, F32 planeZ, LLVector2& outWorld) const
{
    LLVector3 orig, dir;
    if (!rayFromScreen3D(vp, sx, sy, orig, dir)) return false;
    if (std::fabs(dir.mV[2]) < 0.04f) return false;
    const F32 t = (planeZ - orig.mV[2]) / dir.mV[2];
    const F32 wx = orig.mV[0] + dir.mV[0] * t;
    const F32 wy = orig.mV[1] + dir.mV[1] * t;
    outWorld.set(clampf(wx, -MAX_COORD_M, MAX_COORD_M), clampf(wy, -MAX_COORD_M, MAX_COORD_M));
    return true;
}

bool WolfFloorPlanCanvas::screenToWorld3D(const LLRect& vp, S32 sx, S32 sy, LLVector2& outWorld) const
{
    return screenToPlane3D(vp, sx, sy, floorBaseZ(mFloorIdx), outWorld);
}

namespace
{
    // Exact orthographic slab test allowing negative t (objects closer to viewer than mCenter3D).
    bool intersectRayOBB(const LLVector3& orig, const LLVector3& dir,
                         F32 cx, F32 cy, F32 z0, F32 z1, F32 hx, F32 hy, F32 yawRad,
                         F32& outT)
    {
        const F32 ca = std::cos(-yawRad), sa = std::sin(-yawRad);
        const F32 oxw = orig.mV[0] - cx, oyw = orig.mV[1] - cy;
        const F32 lox = oxw * ca - oyw * sa, loy = oxw * sa + oyw * ca, loz = orig.mV[2];
        const F32 ldx = dir.mV[0] * ca - dir.mV[1] * sa, ldy = dir.mV[0] * sa + dir.mV[1] * ca, ldz = dir.mV[2];
        F32 tmin = -F32_MAX, tmax = F32_MAX;
        auto slab = [&](F32 o, F32 d, F32 lo, F32 hi) -> bool {
            if (std::fabs(d) < 1e-6f) return o >= lo && o <= hi;
            F32 t1 = (lo - o) / d, t2 = (hi - o) / d;
            if (t1 > t2) std::swap(t1, t2);
            tmin = llmax(tmin, t1);
            tmax = llmin(tmax, t2);
            return tmin <= tmax;
        };
        if (!slab(lox, ldx, -hx, hx)) return false;
        if (!slab(loy, ldy, -hy, hy)) return false;
        if (!slab(loz, ldz, z0, z1)) return false;
        outT = tmin;
        return true;
    }
}

bool WolfFloorPlanCanvas::raycastWall3D(const LLRect& vp, S32 sx, S32 sy, LLVector2& outWallXY) const
{
    if (mFloorIdx < 0 || mFloorIdx >= (S32)mCompiled.size() || mFloorIdx >= (S32)mPlan.floors.size()) return false;
    LLVector3 orig, dir;
    if (!rayFromScreen3D(vp, sx, sy, orig, dir)) return false;
    const StudioFloor& sf = mPlan.floors[mFloorIdx];
    const CompiledFloor& cf = mCompiled[mFloorIdx];
    const F32 zBase = floorBaseZ(mFloorIdx);
    const bool isTop = (mFloorIdx + 1 == (S32)mPlan.floors.size());
    const F32 wallH = (mDollhouse && isTop) ? (sf.heightM * 0.72f) : sf.heightM;

    F32 bestT = F32_MAX;
    bool hit = false;
    LLVector2 bestXY;
    for (const auto& w : cf.walls)
    {
        const F32 L = std::hypot(w.x1 - w.x0, w.y1 - w.y0);
        if (L < 0.05f) continue;
        const F32 yaw = std::atan2(w.y1 - w.y0, w.x1 - w.x0);
        const F32 mx = 0.5f * (w.x0 + w.x1), my = 0.5f * (w.y0 + w.y1);
        F32 tHit = F32_MAX;
        if (intersectRayOBB(orig, dir, mx, my, zBase, zBase + wallH, L * 0.5f, llmax(0.20f, w.thicknessM * 0.7f), yaw, tHit) && tHit < bestT)
        {
            bestT = tHit;
            const LLVector3 p = orig + dir * tHit;
            const SegDist sd = distToSeg(p.mV[0], p.mV[1], w.x0, w.y0, w.x1, w.y1);
            bestXY.set(clampf(sd.x, -MAX_COORD_M, MAX_COORD_M), clampf(sd.y, -MAX_COORD_M, MAX_COORD_M));
            hit = true;
        }
    }
    if (hit) outWallXY = bestXY;
    return hit;
}

WolfFloorPlanCanvas::Selection WolfFloorPlanCanvas::hitTest3D(const LLRect& vp, S32 sx, S32 sy, LLVector3& outHitPos) const
{
    const StudioFloor* fl = currentFloor();
    if (!fl || mFloorIdx < 0 || mFloorIdx >= (S32)mCompiled.size()) return {};
    LLVector3 orig, dir;
    if (!rayFromScreen3D(vp, sx, sy, orig, dir)) return {};
    const F32 zBase = floorBaseZ(mFloorIdx);
    const bool isTop = (mFloorIdx + 1 == (S32)mPlan.floors.size());
    const F32 wallH = (mDollhouse && isTop) ? (fl->heightM * 0.72f) : fl->heightM;
    const CompiledFloor& cf = mCompiled[mFloorIdx];

    // Tier 1: openings, components, stairs, dividers (closest hit wins; never shadowed by floor slab)
    Selection bestSel;
    F32 bestT = F32_MAX;
    auto tryHit = [&](SelKind k, const std::string& id, F32 t) {
        if (t < bestT) { bestT = t; bestSel = { k, id }; }
    };

    for (const auto& op : fl->openings)
    {
        F32 ang = 0.f, bestD = 0.85f;
        for (const auto& w : cf.walls)
        {
            const SegDist sd = distToSeg(op.x, op.y, w.x0, w.y0, w.x1, w.y1);
            if (sd.dist < bestD) { bestD = sd.dist; ang = std::atan2(w.y1 - w.y0, w.x1 - w.x0); }
        }
        F32 t = 0.f;
        const F32 z0 = zBase + llmin(op.sillM, wallH);
        const F32 z1 = llmax(z0 + 0.3f, zBase + llmin(wallH, op.sillM + op.heightM));
        if (intersectRayOBB(orig, dir, op.x, op.y, z0, z1, op.widthM * 0.5f + 0.15f, 0.30f, ang, t))
            tryHit(SelKind::Opening, op.id, t);
    }
    for (const auto& c : fl->components)
    {
        F32 hx = 0.6f, hy = 0.6f, ch = 1.4f;
        componentInstanceHalfExtents(c, hx, hy, ch);
        hx = llmax(hx, 0.45f); hy = llmax(hy, 0.45f);
        const F32 mezzOff = (c.kind == "ceiling_light" || isExteriorOkComp(c.kind)) ? 0.f
            : llmin(componentFloorOffsetZ(*fl, mFloorIdx, c.x, c.y), llmax(0.f, wallH - 0.8f));
        F32 z0 = zBase + mezzOff, z1 = z0 + llmin(llmax(1.0f, wallH - mezzOff), ch);
        if (c.kind == "ceiling_light") { z0 = zBase + llmax(0.1f, wallH - 0.5f); z1 = zBase + wallH + 0.1f; }
        else if (c.kind == "exterior_lantern") { z0 = zBase + 1.4f; z1 = zBase + 2.15f; }
        else if (c.kind == "floor_teleporter") { z0 = zBase + mezzOff + 1.10f; z1 = zBase + mezzOff + 1.60f; }
        F32 t = 0.f;
        if (intersectRayOBB(orig, dir, c.x, c.y, z0, z1, hx, hy, c.yawDeg * DEG_TO_RAD, t))
            tryHit(SelKind::Component, c.id, t);
    }
    for (const auto& st : fl->stairs)
    {
        const StairGeom2D sg = stairBodyBoxesAndSamples(st.kind, st.x, st.y, st.widthM, st.lengthM, st.yawDeg, 0.f);
        F32 t = 0.f;
        if (intersectRayOBB(orig, dir, st.x, st.y, zBase, zBase + llmin(wallH, fl->heightM),
                            sg.selHX + 0.1f, sg.selHY + 0.1f, st.yawDeg * DEG_TO_RAD, t))
            tryHit(SelKind::Stair, st.id, t);
    }
    for (const auto& dv : fl->dividers)
    {
        const F32 L = std::hypot(dv.x1 - dv.x0, dv.y1 - dv.y0);
        if (L < 0.1f) continue;
        F32 t = 0.f;
        if (intersectRayOBB(orig, dir, 0.5f * (dv.x0 + dv.x1), 0.5f * (dv.y0 + dv.y1), zBase, zBase + wallH,
                            L * 0.5f, llmax(0.18f, dv.thicknessM), std::atan2(dv.y1 - dv.y0, dv.x1 - dv.x0), t))
            tryHit(SelKind::Divider, dv.id, t);
    }

    // Tier 2: elevated mezzanine decks first, then ground room floor slabs & exterior decks
    if (bestSel.kind == SelKind::Nothing)
    {
        for (const auto& rb : fl->rooms)
        {
            if (rb.kind != "deck" || !isInteriorMezzanineDeck(*fl, mFloorIdx, rb)) continue;
            const F32 x0 = llmin(rb.x0, rb.x1), x1 = llmax(rb.x0, rb.x1);
            const F32 y0 = llmin(rb.y0, rb.y1), y1 = llmax(rb.y0, rb.y1);
            const F32 rbZ = zBase + llmin(mezzanineRiseM(fl->heightM), llmax(0.5f, wallH - 0.6f));
            F32 t = 0.f;
            if (intersectRayOBB(orig, dir, 0.5f * (x0 + x1), 0.5f * (y0 + y1), rbZ - 0.24f, rbZ + 0.18f,
                                0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.f, t))
                tryHit(SelKind::RoomBlock, rb.id, t);
        }
    }
    if (bestSel.kind == SelKind::Nothing)
    {
        for (const auto& rb : fl->rooms)
        {
            if (rb.kind == "deck" && isInteriorMezzanineDeck(*fl, mFloorIdx, rb)) continue;
            const F32 x0 = llmin(rb.x0, rb.x1), x1 = llmax(rb.x0, rb.x1);
            const F32 y0 = llmin(rb.y0, rb.y1), y1 = llmax(rb.y0, rb.y1);
            F32 t = 0.f;
            if (intersectRayOBB(orig, dir, 0.5f * (x0 + x1), 0.5f * (y0 + y1), zBase - 0.22f, zBase + 0.22f,
                                0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.f, t))
                tryHit(SelKind::RoomBlock, rb.id, t);
        }
    }

    if (bestSel.kind != SelKind::Nothing)
    {
        outHitPos = orig + dir * bestT;
        outHitPos.mV[2] = clampf(outHitPos.mV[2], zBase, zBase + fl->heightM);
    }
    return bestSel;
}

F32 WolfFloorPlanCanvas::maxToolboxScroll() const
{
    const LLRect tb = computeLayout().toolbox;
    S32 count = 0;
    for (const auto& c : mCards) if (c.tab == mTab) count++;
    if (count <= 0) return 0.f;
    const S32 contentH = count * (CARD_H + CARD_GAP) - CARD_GAP;
    const S32 availH = llmax(40, tb.getHeight() - HEADER_H - 22 - 8);
    return llmax(0.f, (F32)(contentH - availH));
}

bool WolfFloorPlanCanvas::computeDragDropTarget(const Layout& lay, S32 cardIdx, S32 sx, S32 sy, LLVector2& outWorld) const
{
    if (lay.view2D.getWidth() > 2 && lay.view2D.pointInRect(sx, sy))
    {
        outWorld = screenToWorld(lay.view2D, sx, sy);
        return true;
    }
    if (lay.view3D.getWidth() > 2 && lay.view3D.pointInRect(sx, sy))
    {
        if (cardIdx >= 0 && cardIdx < (S32)mCards.size())
        {
            const std::string& k = mCards[cardIdx].kind;
            if (k == "door" || k == "window")
            {
                if (raycastWall3D(lay.view3D, sx, sy, outWorld))
                {
                    return true;
                }
            }
        }
        return screenToWorld3D(lay.view3D, sx, sy, outWorld);
    }
    return false;
}

void WolfFloorPlanCanvas::computeCardPreviewPose(const PaletteCard& dc, F32 rawWX, F32 rawWY,
                                                 F32& outCX, F32& outCY, F32& outHX, F32& outHY,
                                                 F32& outZ0, F32& outZ1, F32& outYawRad, bool& outValid) const
{
    outValid = false;
    outYawRad = 0.f;
    if (dc.kind == "theme") return;
    const StudioFloor* fl = currentFloor();
    if (!fl) return;
    const F32 zBase = floorBaseZ(mFloorIdx);
    const bool isTop = (mFloorIdx + 1 == (S32)mPlan.floors.size());
    const F32 wallH = (mDollhouse && isTop) ? (fl->heightM * 0.72f) : fl->heightM;

    if (dc.kind == "room" || dc.kind == "lwing" || dc.kind == "deck")
    {
        const F32 hw = dc.w * 0.5f, hd = dc.d * 0.5f;
        F32 cx = q05(rawWX), cy = q05(rawWY);
        F32 x0 = cx - hw, x1 = cx + hw, y0 = cy - hd, y1 = cy + hd, sn = 0.f;
        if (snapEdge(*fl, "", true, x0, sn)) { const F32 dx = sn - x0; x0 += dx; x1 += dx; }
        else if (snapEdge(*fl, "", true, x1, sn)) { const F32 dx = sn - x1; x0 += dx; x1 += dx; }
        if (snapEdge(*fl, "", false, y0, sn)) { const F32 dy = sn - y0; y0 += dy; y1 += dy; }
        else if (snapEdge(*fl, "", false, y1, sn)) { const F32 dy = sn - y1; y0 += dy; y1 += dy; }
        outCX = clampf(r2(0.5f * (x0 + x1)), -MAX_COORD_M, MAX_COORD_M);
        outCY = clampf(r2(0.5f * (y0 + y1)), -MAX_COORD_M, MAX_COORD_M);
        outHX = hw; outHY = hd;
        outZ0 = zBase + 0.02f;
        outZ1 = zBase + (dc.kind == "deck" ? 0.9f : wallH);
        outValid = true;
    }
    else if (dc.kind == "door" || dc.kind == "window")
    {
        if (mFloorIdx < 0 || mFloorIdx >= (S32)mCompiled.size() || mCompiled[mFloorIdx].walls.empty()) return;
        F32 sillM = (dc.kind == "window") ? 0.85f : 0.f;
        for (const auto& sp : mOpeningSpecs)
        {
            if (sp.id == dc.subId) { sillM = sp.sillM; break; }
        }
        F32 bestD = 999.f, bestX = rawWX, bestY = rawWY, bestAng = 0.f;
        for (const auto& w : mCompiled[mFloorIdx].walls)
        {
            const SegDist sd = distToSeg(rawWX, rawWY, w.x0, w.y0, w.x1, w.y1);
            if (sd.dist < bestD)
            {
                bestD = sd.dist;
                bestX = sd.x;
                bestY = sd.y;
                bestAng = std::atan2(w.y1 - w.y0, w.x1 - w.x0);
            }
        }
        if (bestD > 6.0f) return;
        outCX = r2(bestX); outCY = r2(bestY);
        outHX = dc.w * 0.5f; outHY = 0.22f;
        outYawRad = bestAng;
        outZ0 = zBase + llmin(sillM, wallH);
        outZ1 = llmax(outZ0 + 0.3f, zBase + llmin(wallH, sillM + dc.d));
        outValid = true;
    }
    else if (dc.kind == "comp")
    {
        F32 ch = 1.4f;
        componentHalfExtents(dc.subId, outHX, outHY, ch);
        outCX = r2(q05(rawWX)); outCY = r2(q05(rawWY));
        const F32 mezzOff = (dc.subId == "ceiling_light" || isExteriorOkComp(dc.subId)) ? 0.f
            : llmin(componentFloorOffsetZ(*fl, mFloorIdx, outCX, outCY), llmax(0.f, wallH - 0.8f));
        outZ0 = zBase + mezzOff + 0.02f;
        outZ1 = zBase + mezzOff + llmin(llmax(1.0f, wallH - mezzOff), ch);
        if (dc.subId == "ceiling_light") { outZ0 = zBase + llmax(0.1f, wallH - 0.25f); outZ1 = zBase + wallH; }
        else if (dc.subId == "exterior_lantern") { outZ0 = zBase + 1.55f; outZ1 = zBase + 2.05f; }
        else if (dc.subId == "floor_teleporter") { outZ0 = zBase + mezzOff + 1.16f; outZ1 = zBase + mezzOff + 1.54f; }
        if (dc.subId == "floor_teleporter")
        {
            F32 sx = outCX, sy = outCY, syaw = 0.f;
            if (snapTeleporterToWall(mFloorIdx, rawWX, rawWY, sx, sy, syaw)) { outCX = sx; outCY = sy; }
        }
        else if (dc.subId != "ceiling_light")
        {
            const bool isLantern = isExteriorOkComp(dc.subId);
            F32 nx = outCX, ny = outCY;
            bool nudged = false;
            if (resolveClearPose(mFloorIdx, outCX, outCY, outHX, outHY, outHX, outHY, 0.f, isLantern, !isLantern, std::string(), nx, ny, nudged))
            {
                outCX = nx; outCY = ny;
            }
        }
        outValid = true;
    }
    else if (dc.kind == "stair")
    {
        outCX = r2(q05(rawWX)); outCY = r2(q05(rawWY));
        const StairGeom2D sg = stairBodyBoxesAndSamples(dc.subId, outCX, outCY, dc.w, dc.d, 0.f, 0.f);
        outHX = sg.selHX; outHY = sg.selHY;
        outZ0 = zBase + 0.02f; outZ1 = zBase + wallH;
        S32 targetFloorIdx = mFloorIdx;
        const bool isTopFloor = (mFloorIdx + 1 == (S32)mPlan.floors.size());
        bool nearTopMezz = false;
        for (const auto& dk : fl->rooms)
        {
            if (!isInteriorMezzanineDeck(*fl, mFloorIdx, dk)) continue;
            const F32 dx0 = llmin(dk.x0, dk.x1), dx1 = llmax(dk.x0, dk.x1);
            const F32 dy0 = llmin(dk.y0, dk.y1), dy1 = llmax(dk.y0, dk.y1);
            if (outCX >= dx0 - 4.0f && outCX <= dx1 + 4.0f && outCY >= dy0 - 4.0f && outCY <= dy1 + 4.0f)
            { nearTopMezz = true; break; }
        }
        if (isTopFloor && mPlan.floors.size() >= 2 && !nearTopMezz && !mPlan.floors[mFloorIdx - 1].rooms.empty())
        {
            targetFloorIdx = mFloorIdx - 1;
            outZ0 = floorBaseZ(targetFloorIdx) + 0.02f;
            outZ1 = floorBaseZ(targetFloorIdx) + mPlan.floors[targetFloorIdx].heightM;
        }
        F32 shx = 0.f, shy = 0.f, bhx = 0.f, bhy = 0.f;
        stairHalfExtents(dc.subId, dc.w, dc.d, 1, shx, shy);
        stairHalfExtents(dc.subId, dc.w, dc.d, 0, bhx, bhy);
        F32 nx = outCX, ny = outCY, nyaw = 0.f;
        bool nudged = false;
        if (resolveClearPose(targetFloorIdx, outCX, outCY, shx, shy, bhx, bhy, 0.f, false, true, "__new__", nx, ny, nudged, dc.subId, dc.w, dc.d, &nyaw))
        {
            outCX = nx; outCY = ny; outYawRad = nyaw * DEG_TO_RAD;
        }
        outValid = true;
    }
    else if (dc.kind == "divider")
    {
        outCX = q05(rawWX); outCY = q05(rawWY);
        outHX = dc.w * 0.5f; outHY = 0.16f;
        outZ0 = zBase + 0.02f; outZ1 = zBase + wallH;
        outValid = true;
    }
}

void WolfFloorPlanCanvas::fitView()
{
    const StudioFloor* fl = currentFloor();
    if (!fl || (fl->rooms.empty() && fl->dividers.empty()))
    {
        mPanX = 0.f; mPanY = 0.f; mZoom = 24.f;
        return;
    }
    F32 x0 = F32_MAX, y0 = F32_MAX, x1 = -F32_MAX, y1 = -F32_MAX;
    for (const auto& rb : fl->rooms)
    {
        x0 = llmin(x0, llmin(rb.x0, rb.x1)); x1 = llmax(x1, llmax(rb.x0, rb.x1));
        y0 = llmin(y0, llmin(rb.y0, rb.y1)); y1 = llmax(y1, llmax(rb.y0, rb.y1));
    }
    for (const auto& dv : fl->dividers)
    {
        x0 = llmin(x0, llmin(dv.x0, dv.x1)); x1 = llmax(x1, llmax(dv.x0, dv.x1));
        y0 = llmin(y0, llmin(dv.y0, dv.y1)); y1 = llmax(y1, llmax(dv.y0, dv.y1));
    }
    mPanX = 0.5f * (x0 + x1);
    mPanY = 0.5f * (y0 + y1);
    const Layout lay = computeLayout();
    const F32 vw = (F32)llmax(200, lay.view2D.getWidth() > 0 ? lay.view2D.getWidth() : 460);
    const F32 vh = (F32)llmax(200, lay.view2D.getHeight() > 0 ? lay.view2D.getHeight() : 380);
    const F32 bw = llmax(4.f, x1 - x0 + 3.f);
    const F32 bh = llmax(4.f, y1 - y0 + 3.f);
    mZoom = clampf(llmin(vw / bw, vh / bh), 10.f, 44.f);
}

// ─── Drawing ───

void WolfFloorPlanCanvas::draw()
{
    const LLRect r = getLocalRect();
    LLLocalClipRect clip(r);
    const Layout lay = computeLayout();

    unbindTex();
    fillRect((F32)r.mLeft, (F32)r.mBottom, (F32)r.mRight, (F32)r.mTop, COL_CANVAS_BG);

    drawToolbox(lay);
    drawHeaderBar(lay);
    if (lay.view2D.getWidth() > 2) draw2DStage(lay.view2D);
    if (lay.view3D.getWidth() > 2) draw3DStage(lay.view3D);
    if (lay.view2D.getWidth() > 2 && lay.view3D.getWidth() > 2)
    {
        unbindTex();
        fillRect((F32)lay.view2D.mRight - 1.f, (F32)r.mBottom, (F32)lay.view2D.mRight + 1.f, (F32)lay.header.mBottom, COL_TB_BORDER);
    }
    if (mDragMode == DragMode::ToolboxDrag) drawDragGhost();
    LLView::draw();
}

void WolfFloorPlanCanvas::drawCardIcon(const PaletteCard& c, F32 cx, F32 cy, F32 s) const
{
    const LLColor4 sw = hexToColor(c.swatch, rgb(180, 146, 102));
    unbindTex();
    if (c.kind == "room" || c.kind == "deck")
    {
        fillRect(cx - s, cy - s * 0.72f, cx + s, cy + s * 0.72f, sw);
        strokeRect(cx - s, cy - s * 0.72f, cx + s, cy + s * 0.72f, 1.5f, rgb(228, 236, 244));
        if (c.kind == "deck")
        {
            drawQuadLine(cx - s, cy - s * 0.25f, cx + s, cy - s * 0.25f, 1.f, rgb(70, 52, 32));
            drawQuadLine(cx - s, cy + s * 0.25f, cx + s, cy + s * 0.25f, 1.f, rgb(70, 52, 32));
        }
    }
    else if (c.kind == "lwing")
    {
        fillRect(cx - s, cy - s * 0.75f, cx + s, cy, sw);
        fillRect(cx - s, cy, cx, cy + s * 0.75f, sw);
        strokeRect(cx - s, cy - s * 0.75f, cx + s, cy, 1.f, COL_GOLD);
    }
    else if (c.kind == "divider")
    {
        drawQuadLine(cx - s, cy, cx + s, cy, 5.f, sw);
        fillCircle(cx - s, cy, 2.5f, COL_GOLD, 8);
        fillCircle(cx + s, cy, 2.5f, COL_GOLD, 8);
    }
    else if (c.kind == "door")
    {
        drawQuadLine(cx - s, cy - s * 0.4f, cx + s * 0.6f, cy - s * 0.4f, 2.5f, rgb(180, 190, 200));
        drawQuadLine(cx - s * 0.6f, cy - s * 0.4f, cx - s * 0.6f, cy + s * 0.65f, 2.5f, sw);
        drawArcQuad(cx - s * 0.6f, cy - s * 0.4f, s * 1.0f, 0.f, F_PI_BY_TWO, 1.2f, COL_ACCENT, 8);
    }
    else if (c.kind == "window")
    {
        drawQuadLine(cx - s, cy, cx + s, cy, 6.f, rgb(224, 232, 240));
        drawQuadLine(cx - s * 0.85f, cy, cx + s * 0.85f, cy, 3.f, sw);
    }
    else if (c.kind == "stair")
    {
        for (S32 i = 0; i < 4; ++i)
        {
            const F32 y = cy - s * 0.7f + (F32)i * s * 0.46f;
            fillRect(cx - s * 0.8f, y, cx + s * 0.8f, y + s * 0.25f, sw);
        }
    }
    else if (c.kind == "theme")
    {
        fillRect(cx - s, cy - s * 0.7f, cx + s, cy + s * 0.1f, sw);
        const LLColor4 rc = hexToColor(mThemes[c.themeIdx].roofColor, rgb(180, 100, 70));
        gGL.color4fv(rc.mV);
        gGL.begin(LLRender::TRIANGLES);
        gGL.vertex2f(cx - s * 1.1f, cy + s * 0.1f);
        gGL.vertex2f(cx + s * 1.1f, cy + s * 0.1f);
        gGL.vertex2f(cx, cy + s * 0.85f);
        gGL.end();
    }
    else
    {
        fillCircle(cx, cy, s * 0.68f, sw, 10);
    }
}

void WolfFloorPlanCanvas::drawToolbox(const Layout& lay)
{
    const LLRect& tb = lay.toolbox;
    LLLocalClipRect clip(tb);
    unbindTex();
    fillRect((F32)tb.mLeft, (F32)tb.mBottom, (F32)tb.mRight, (F32)tb.mTop, COL_TB_BG);
    fillRect((F32)tb.mRight - 1.f, (F32)tb.mBottom, (F32)tb.mRight, (F32)tb.mTop, COL_TB_BORDER);

    // 5 category tabs at top
    static const char* TAB_LABELS[5] = { "Rooms", "Doors", "Windows", "Items", "Themes" };
    const S32 tabW = tb.getWidth() / 5;
    for (S32 i = 0; i < 5; ++i)
    {
        const S32 x0 = tb.mLeft + i * tabW + 1;
        const S32 x1 = (i == 4) ? tb.mRight - 2 : (tb.mLeft + (i + 1) * tabW - 1);
        const bool on = ((S32)mTab == i);
        unbindTex();
        fillRect((F32)x0, (F32)(tb.mTop - HEADER_H + 3), (F32)x1, (F32)(tb.mTop - 3), on ? COL_TAB_ON : COL_TAB_OFF);
        LLFontGL::getFontSansSerifSmall()->renderUTF8(
            std::string(TAB_LABELS[i]), 0, 0.5f * (F32)(x0 + x1), (F32)(tb.mTop - HEADER_H / 2),
            on ? LLColor4::white : COL_MUTED, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }

    // Hint line
    LLFontGL::getFontSansSerifSmall()->renderUTF8(
        std::string(mTab == ToolboxTab::Themes ? "Click a style to apply:" : "Drag onto 2D/3D or click:"),
        0, (F32)(tb.mLeft + 8), (F32)(tb.mTop - HEADER_H - 10), COL_MUTED, LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);

    // Card list clipped cleanly below hint line
    const S32 listClipTop = tb.mTop - HEADER_H - 18;
    const F32 maxSc = maxToolboxScroll();
    mToolboxScroll = clampf(mToolboxScroll, 0.f, maxSc);
    LLRect cardsClip(tb.mLeft, listClipTop, tb.mRight, tb.mBottom);
    {
        LLLocalClipRect listClip(cardsClip);
        const F32 listTop = (F32)(tb.mTop - HEADER_H - 22) + mToolboxScroll;
        const F32 cardRight = (maxSc > 0.f) ? ((F32)tb.mRight - 9.f) : ((F32)tb.mRight - 6.f);
        F32 y = listTop;
        for (size_t i = 0; i < mCards.size(); ++i)
        {
            const PaletteCard& c = mCards[i];
            if (c.tab != mTab) continue;
            const F32 cy0 = y - (F32)CARD_H;
            const F32 cy1 = y;
            if (cy1 >= (F32)tb.mBottom && cy0 <= (F32)listClipTop)
            {
                const bool hov = ((S32)i == mHoverCard);
                unbindTex();
                fillRect((F32)tb.mLeft + 6.f, cy0, cardRight, cy1, hov ? COL_CARD_HOV : COL_CARD_BG);
                strokeRect((F32)tb.mLeft + 6.f, cy0, cardRight, cy1, 1.f, hov ? COL_ACCENT : COL_TB_BORDER);
                drawCardIcon(c, (F32)tb.mLeft + 26.f, 0.5f * (cy0 + cy1), 10.5f);
                LLFontGL::getFontSansSerifSmallBold()->renderUTF8(
                    c.label, 0, (F32)tb.mLeft + 46.f, cy1 - 12.f, COL_TEXT, LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
                LLFontGL::getFontSansSerifSmall()->renderUTF8(
                    c.detail, 0, (F32)tb.mLeft + 46.f, cy0 + 11.f, COL_MUTED, LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
            }
            y -= (F32)(CARD_H + CARD_GAP);
        }

        // Scrollbar track + thumb when toolbox list overflows
        if (maxSc > 0.f)
        {
            const F32 trackTop = (F32)(listClipTop - 4);
            const F32 trackBot = (F32)(tb.mBottom + 4);
            const F32 trackH = llmax(16.f, trackTop - trackBot);
            const F32 visibleFrac = clampf(trackH / (trackH + maxSc), 0.14f, 0.92f);
            const F32 thumbH = trackH * visibleFrac;
            const F32 scrollFrac = clampf(mToolboxScroll / maxSc, 0.f, 1.f);
            const F32 thumbTop = trackTop - scrollFrac * (trackH - thumbH);
            unbindTex();
            fillRect((F32)tb.mRight - 5.f, trackBot, (F32)tb.mRight - 2.f, trackTop, rgb(18, 24, 32));
            fillRect((F32)tb.mRight - 5.f, thumbTop - thumbH, (F32)tb.mRight - 2.f, thumbTop, rgb(92, 118, 148));
        }
    }
}

void WolfFloorPlanCanvas::drawHeaderBar(const Layout& lay)
{
    const LLRect& hd = lay.header;
    unbindTex();
    fillRect((F32)hd.mLeft, (F32)hd.mBottom, (F32)hd.mRight, (F32)hd.mTop, rgb(28, 36, 46));
    fillRect((F32)hd.mLeft, (F32)hd.mBottom, (F32)hd.mRight, (F32)hd.mBottom + 1.f, COL_TB_BORDER);

    S32 x = hd.mLeft + 6;
    const S32 by0 = hd.mBottom + 4, by1 = hd.mTop - 4;
    auto nextBtn = [&](S32 w) -> LLRect {
        LLRect rr(x, by1, x + w, by0);
        x += w + 4;
        return rr;
    };
    mBtnSplit = nextBtn(48);
    mBtn2D = nextBtn(32);
    mBtn3D = nextBtn(32);
    x += 6;
    mBtnDollhouse = nextBtn(72);
    mBtnGhost = nextBtn(54);
    mBtnFit = nextBtn(36);

    drawPillButton(mBtnSplit, "Split", mViewMode == ViewMode::Split);
    drawPillButton(mBtn2D, "2D", mViewMode == ViewMode::Only2D);
    drawPillButton(mBtn3D, "3D", mViewMode == ViewMode::Only3D);
    drawPillButton(mBtnDollhouse, mDollhouse ? "Dollhouse" : "Full Roof", mDollhouse);
    drawPillButton(mBtnGhost, "Below", mShowGhost);
    drawPillButton(mBtnFit, "Fit", false);

    if (hd.mRight - x > 140)
    {
        LLFontGL::getFontSansSerifSmall()->renderUTF8(
            std::string("Drag rooms to snap & auto-merge  |  Drag 3D to orbit"),
            0, (F32)(hd.mRight - 8), (F32)hd.getCenterY(), COL_MUTED, LLFontGL::RIGHT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }
}

void WolfFloorPlanCanvas::draw2DStage(const LLRect& vp)
{
    LLLocalClipRect clip(vp);
    unbindTex();
    fillRect((F32)vp.mLeft, (F32)vp.mBottom, (F32)vp.mRight, (F32)vp.mTop, COL_CANVAS_BG);

    // 1 m minor / 5 m major grid using thin TRIANGLES quads
    const LLVector2 wMin = screenToWorld(vp, vp.mLeft, vp.mBottom);
    const LLVector2 wMax = screenToWorld(vp, vp.mRight, vp.mTop);
    const S32 gx0 = (S32)std::floor(llmin(wMin.mV[0], wMax.mV[0])) - 1;
    const S32 gx1 = (S32)std::ceil(llmax(wMin.mV[0], wMax.mV[0])) + 1;
    const S32 gy0 = (S32)std::floor(llmin(wMin.mV[1], wMax.mV[1])) - 1;
    const S32 gy1 = (S32)std::ceil(llmax(wMin.mV[1], wMax.mV[1])) + 1;
    for (S32 x = gx0; x <= gx1; ++x)
    {
        const F32 sx = worldToScreen(vp, (F32)x, 0.f).mV[0];
        const bool orig = (x == 0), maj = (x % 5 == 0);
        fillRect(sx - (orig ? 1.f : 0.5f), (F32)vp.mBottom, sx + (orig ? 1.f : 0.5f), (F32)vp.mTop,
                 orig ? COL_ORIGIN : (maj ? COL_GRID_MAJOR : COL_GRID_MINOR));
    }
    for (S32 y = gy0; y <= gy1; ++y)
    {
        const F32 sy = worldToScreen(vp, 0.f, (F32)y).mV[1];
        const bool orig = (y == 0), maj = (y % 5 == 0);
        fillRect((F32)vp.mLeft, sy - (orig ? 1.f : 0.5f), (F32)vp.mRight, sy + (orig ? 1.f : 0.5f),
                 orig ? COL_ORIGIN : (maj ? COL_GRID_MAJOR : COL_GRID_MINOR));
    }

    // Onion-skin floor below
    if (mShowGhost && mFloorIdx > 0 && mFloorIdx - 1 < (S32)mCompiled.size())
    {
        const CompiledFloor& below = mCompiled[mFloorIdx - 1];
        const LLColor4 gcol = rgb(120, 168, 224, 0.35f);
        for (const auto& w : below.walls)
        {
            const LLVector2 p0 = worldToScreen(vp, w.x0, w.y0);
            const LLVector2 p1 = worldToScreen(vp, w.x1, w.y1);
            drawDashedQuadLine(p0.mV[0], p0.mV[1], p1.mV[0], p1.mV[1], 7.f, 5.f, 2.f, gcol);
        }
    }

    const StudioFloor* fl = currentFloor();
    if (!fl) return;
    const CompiledFloor& cf = mCompiled[mFloorIdx];

    // Exterior decks first (behind rooms & walls)
    auto drawDeck2D = [&](const RoomBlock& rb, bool isMezz) {
        const LLVector2 a = worldToScreen(vp, llmin(rb.x0, rb.x1), llmin(rb.y0, rb.y1));
        const LLVector2 b = worldToScreen(vp, llmax(rb.x0, rb.x1), llmax(rb.y0, rb.y1));
        const LLColor4 fc = hexToColor(rb.floorColor, rgb(201, 166, 122));
        unbindTex();
        fillRect(a.mV[0], a.mV[1], b.mV[0], b.mV[1], LLColor4(fc.mV[0], fc.mV[1], fc.mV[2], isMezz ? 0.52f : 0.42f));
        // Timber plank lines
        for (F32 py = a.mV[1] + 8.f; py < b.mV[1]; py += 8.f)
        {
            fillRect(a.mV[0], py, b.mV[0], py + 1.f, LLColor4(0.18f, 0.12f, 0.08f, 0.28f));
        }
        const bool sel = (mSel.kind == SelKind::RoomBlock && mSel.id == rb.id);
        strokeRect(a.mV[0], a.mV[1], b.mV[0], b.mV[1], sel ? 2.5f : (isMezz ? 2.0f : 1.5f),
                   sel ? COL_GOLD : (isMezz ? rgb(148, 208, 246) : fc));
        LLFontGL::getFontSansSerifSmall()->renderUTF8(
            isMezz ? (rb.label + " (Mezzanine)") : rb.label, 0,
            0.5f * (a.mV[0] + b.mV[0]), 0.5f * (a.mV[1] + b.mV[1]) + 6.f,
            COL_TEXT, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        LLFontGL::getFontSansSerifSmall()->renderUTF8(
            isMezz
                ? llformat("%.1f x %.1f m (+%.1fm, %s)", std::fabs(rb.x1 - rb.x0), std::fabs(rb.y1 - rb.y0), mezzanineRiseM(fl->heightM), rb.railing.c_str())
                : llformat("%.1f x %.1f m (%s)", std::fabs(rb.x1 - rb.x0), std::fabs(rb.y1 - rb.y0), rb.railing.c_str()),
            0, 0.5f * (a.mV[0] + b.mV[0]), 0.5f * (a.mV[1] + b.mV[1]) - 7.f,
            COL_MUTED, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    };
    for (const auto& rb : fl->rooms)
    {
        if (rb.kind != "deck" || isInteriorMezzanineDeck(*fl, mFloorIdx, rb)) continue;
        drawDeck2D(rb, false);
    }

    // Room fills
    for (const auto& rb : fl->rooms)
    {
        if (rb.kind != "room") continue;
        const LLVector2 a = worldToScreen(vp, llmin(rb.x0, rb.x1), llmin(rb.y0, rb.y1));
        const LLVector2 b = worldToScreen(vp, llmax(rb.x0, rb.x1), llmax(rb.y0, rb.y1));
        const LLColor4 fc = hexToColor(rb.floorColor, rgb(184, 142, 96));
        unbindTex();
        fillRect(a.mV[0], a.mV[1], b.mV[0], b.mV[1], LLColor4(fc.mV[0], fc.mV[1], fc.mV[2], 0.36f));
        if (!rb.mergeGroup.empty())
        {
            strokeRect(a.mV[0] + 2.f, a.mV[1] + 2.f, b.mV[0] - 2.f, b.mV[1] - 2.f, 1.f, LLColor4(COL_GOLD.mV[0], COL_GOLD.mV[1], COL_GOLD.mV[2], 0.45f));
        }
        const bool sel = (mSel.kind == SelKind::RoomBlock && mSel.id == rb.id);
        const bool hov = (mHoverSel.kind == SelKind::RoomBlock && mHoverSel.id == rb.id);
        if (sel || hov)
        {
            strokeRect(a.mV[0], a.mV[1], b.mV[0], b.mV[1], sel ? 2.5f : 1.5f, sel ? COL_GOLD : COL_ACCENT);
        }
        const F32 rw = std::fabs(rb.x1 - rb.x0), rd = std::fabs(rb.y1 - rb.y0);
        const F32 cx = 0.5f * (a.mV[0] + b.mV[0]), cy = 0.5f * (a.mV[1] + b.mV[1]);
        LLFontGL::getFontSansSerifSmallBold()->renderUTF8(
            rb.mergeGroup.empty() ? rb.label : (rb.label + " (Merged)"),
            0, cx, cy + 7.f, COL_TEXT, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        LLFontGL::getFontSansSerifSmall()->renderUTF8(
            llformat("%.1f x %.1f m  (%.1f m2)", rw, rd, rw * rd),
            0, cx, cy - 7.f, COL_MUTED, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }

    // Interior mezzanine balconies drawn on top of rooms (below walls & furniture)
    for (const auto& rb : fl->rooms)
    {
        if (rb.kind != "deck" || !isInteriorMezzanineDeck(*fl, mFloorIdx, rb)) continue;
        drawDeck2D(rb, true);
    }

    // Compiled thick exterior / thin interior walls
    unbindTex();
    const LLColor4 extCol = hexToColor(mPlan.extColor, rgb(206, 198, 182));
    for (const auto& w : cf.walls)
    {
        const LLVector2 p0 = worldToScreen(vp, w.x0, w.y0);
        const LLVector2 p1 = worldToScreen(vp, w.x1, w.y1);
        const F32 pxT = llmax(w.exterior ? 5.5f : 3.2f, w.thicknessM * mZoom);
        drawQuadLine(p0.mV[0], p0.mV[1], p1.mV[0], p1.mV[1], pxT, w.exterior ? extCol : rgb(228, 224, 214));
        if (w.exterior)
        {
            drawQuadLine(p0.mV[0], p0.mV[1], p1.mV[0], p1.mV[1], llmax(1.5f, pxT - 3.f), rgb(64, 72, 84));
        }
    }

    // Free divider walls
    for (const auto& dv : fl->dividers)
    {
        const LLVector2 p0 = worldToScreen(vp, dv.x0, dv.y0);
        const LLVector2 p1 = worldToScreen(vp, dv.x1, dv.y1);
        const bool sel = (mSel.kind == SelKind::Divider && mSel.id == dv.id);
        drawQuadLine(p0.mV[0], p0.mV[1], p1.mV[0], p1.mV[1], llmax(4.f, dv.thicknessM * mZoom), sel ? COL_GOLD : rgb(222, 212, 194));
        if (sel)
        {
            fillCircle(p0.mV[0], p0.mV[1], 5.f, COL_GOLD, 10);
            fillCircle(p1.mV[0], p1.mV[1], 5.f, COL_GOLD, 10);
        }
    }

    // Openings drawn cleanly on top of walls
    for (const auto& op : fl->openings)
    {
        // Find host wall angle
        F32 ang = 0.f;
        F32 bestD = 0.8f;
        for (const auto& w : cf.walls)
        {
            const SegDist sd = distToSeg(op.x, op.y, w.x0, w.y0, w.x1, w.y1);
            if (sd.dist < bestD)
            {
                bestD = sd.dist;
                ang = std::atan2(w.y1 - w.y0, w.x1 - w.x0);
            }
        }
        const LLVector2 p = worldToScreen(vp, op.x, op.y);
        const F32 halfPx = llmax(8.f, op.widthM * 0.5f * mZoom);
        const F32 ux = std::cos(ang), uy = std::sin(ang);
        const F32 nx = -uy, ny = ux;
        const bool sel = (mSel.kind == SelKind::Opening && mSel.id == op.id);
        const bool isDoor = openingIsDoor(op.kind);

        // Cut gap
        drawQuadLine(p.mV[0] - ux * halfPx, p.mV[1] - uy * halfPx,
                     p.mV[0] + ux * halfPx, p.mV[1] + uy * halfPx,
                     llmax(8.f, 0.34f * mZoom), COL_CANVAS_BG);
        if (isDoor)
        {
            if (op.kind == "archway" || op.kind == "stage_arch")
            {
                drawDashedQuadLine(p.mV[0] - ux * halfPx, p.mV[1] - uy * halfPx,
                                   p.mV[0] + ux * halfPx, p.mV[1] + uy * halfPx,
                                   op.kind == "stage_arch" ? 7.f : 4.f, 3.f,
                                   op.kind == "stage_arch" ? 3.f : 2.f,
                                   sel ? COL_GOLD : (op.kind == "stage_arch" ? rgb(218, 168, 92) : COL_ACCENT));
            }
            else if (op.kind == "portcullis_gate")
            {
                drawQuadLine(p.mV[0] - ux * halfPx, p.mV[1] - uy * halfPx,
                             p.mV[0] + ux * halfPx, p.mV[1] + uy * halfPx, 3.f, sel ? COL_GOLD : rgb(186, 178, 164));
                const S32 nBars = llmax(4, (S32)(halfPx * 0.45f));
                for (S32 bi = 0; bi <= nBars; ++bi)
                {
                    const F32 s = -halfPx + (2.f * halfPx * (F32)bi) / (F32)nBars;
                    const F32 bx = p.mV[0] + ux * s, by = p.mV[1] + uy * s;
                    drawQuadLine(bx - nx * 5.f, by - ny * 5.f, bx + nx * 5.f, by + ny * 5.f, 1.8f, sel ? COL_GOLD : rgb(220, 168, 112));
                }
            }
            else if (op.kind == "sliding_glass_door")
            {
                // Bi-parting twin glass door leaves parting symmetrically from center
                drawQuadLine(p.mV[0] - ux * halfPx, p.mV[1] - uy * halfPx,
                             p.mV[0] - ux * 1.5f, p.mV[1] - uy * 1.5f, 3.8f, sel ? COL_GOLD : rgb(120, 198, 240));
                drawQuadLine(p.mV[0] + ux * 1.5f, p.mV[1] + uy * 1.5f,
                             p.mV[0] + ux * halfPx, p.mV[1] + uy * halfPx, 3.8f, sel ? COL_GOLD : rgb(120, 198, 240));
            }
            else if (op.kind == "garage_door" ||
                     op.kind == "roller_shutter" || op.kind == "hangar_door")
            {
                const LLColor4 doorCol = sel ? COL_GOLD :
                    (op.kind == "hangar_door" ? rgb(138, 162, 184) :
                     op.kind == "roller_shutter" ? rgb(164, 174, 184) : rgb(210, 206, 196));
                drawQuadLine(p.mV[0] - ux * halfPx, p.mV[1] - uy * halfPx,
                             p.mV[0] + ux * halfPx, p.mV[1] + uy * halfPx,
                             (op.kind == "hangar_door" || op.kind == "roller_shutter") ? 5.5f : 4.f, doorCol);
            }
            else
            {
                const F32 side = (op.swing.find("out_") == 0) ? -1.f : 1.f;
                const bool right = (op.swing.find("_right") != std::string::npos);
                const F32 hx = p.mV[0] + ux * (right ? halfPx : -halfPx);
                const F32 hy = p.mV[1] + uy * (right ? halfPx : -halfPx);
                const F32 rPx = halfPx * 1.6f;
                drawQuadLine(hx, hy, hx + nx * side * rPx, hy + ny * side * rPx, 3.f, sel ? COL_GOLD : rgb(220, 168, 112));
                const F32 aStart = right ? ang + F_PI : ang;
                const F32 aEnd = right ? aStart - side * F_PI_BY_TWO : aStart + side * F_PI_BY_TWO;
                drawArcQuad(hx, hy, rPx, aStart, aEnd, 1.3f, sel ? COL_GOLD : COL_ACCENT, 10);
            }
        }
        else
        {
            drawQuadLine(p.mV[0] - ux * halfPx, p.mV[1] - uy * halfPx,
                         p.mV[0] + ux * halfPx, p.mV[1] + uy * halfPx,
                         llmax(6.f, 0.2f * mZoom), sel ? COL_GOLD : rgb(224, 232, 240));
            drawQuadLine(p.mV[0] - ux * (halfPx - 1.f), p.mV[1] - uy * (halfPx - 1.f),
                         p.mV[0] + ux * (halfPx - 1.f), p.mV[1] + uy * (halfPx - 1.f),
                         llmax(3.f, 0.1f * mZoom), rgb(96, 186, 238));
        }
    }

    // Keep-clear aprons for doorways & upper-floor stairwell cutouts (dashed amber, red on encroachment)
    std::vector<KeepClearZone> keepZones;
    collectKeepClearZones(mFloorIdx, keepZones);
    auto drawKeepApron = [&](const KeepClearZone& kz, bool blocked) {
        const LLVector2 c = worldToScreen(vp, kz.cx, kz.cy);
        const F32 hx = kz.hx * mZoom, hy = kz.hy * mZoom;
        const F32 rad = kz.yawDeg * DEG_TO_RAD;
        const F32 ca = std::cos(rad), sa = std::sin(rad);
        auto pt = [&](F32 lx, F32 ly) { return LLVector2(c.mV[0] + lx * ca - ly * sa, c.mV[1] + lx * sa + ly * ca); };
        const LLVector2 q0 = pt(-hx, -hy), q1 = pt(hx, -hy), q2 = pt(hx, hy), q3 = pt(-hx, hy);
        const LLColor4 lc = blocked ? COL_DANGER : (kz.isDoor ? rgb(246, 198, 66, 0.65f) : rgb(130, 192, 248, 0.85f));
        const bool isSpiralHole = (!kz.isDoor && kz.stairKind == "spiral_stair");
        const bool isLHole = (!kz.isDoor && kz.stairKind == "l_stair");
        unbindTex();
        if (isSpiralHole)
        {
            const F32 rPx = llmax(12.f, hx);
            fillCircle(c.mV[0], c.mV[1], rPx, LLColor4(lc.mV[0], lc.mV[1], lc.mV[2], blocked ? 0.22f : 0.14f), 32);
            drawDashedCircle(c.mV[0], c.mV[1], rPx, blocked ? 2.f : 1.3f, lc, 32);
            const LLColor4 treadCol = blocked ? rgb(255, 130, 130, 0.45f) : rgb(180, 218, 255, 0.42f);
            for (S32 gi = 0; gi < 12; ++gi)
            {
                const F32 a = F_TWO_PI * (F32)gi / 12.f;
                drawQuadLine(c.mV[0] + std::cos(a) * rPx * 0.16f, c.mV[1] + std::sin(a) * rPx * 0.16f,
                             c.mV[0] + std::cos(a) * rPx, c.mV[1] + std::sin(a) * rPx, 1.f, treadCol);
            }
            const LLColor4 lblBg = rgb(16, 22, 30, 0.80f);
            fillRect(c.mV[0] - 42.f, c.mV[1] - 14.f, c.mV[0] + 42.f, c.mV[1] + 14.f, lblBg);
            LLFontGL::getFontSansSerifSmall()->renderUTF8(
                blocked ? "BLOCKED" : "STAIRWELL", 0, c.mV[0], c.mV[1] + 6.f,
                blocked ? rgb(255, 176, 176) : rgb(214, 236, 255),
                LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
            LLFontGL::getFontSansSerifSmall()->renderUTF8(
                llformat("DOWN to L%d", llmax(0, mFloorIdx - 1)), 0, c.mV[0], c.mV[1] - 7.f,
                blocked ? rgb(255, 200, 200) : rgb(169, 212, 255),
                LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
            return;
        }
        if (isLHole)
        {
            const F32 pad = 0.25f * mZoom;
            const F32 hl = kz.stairL * 0.5f * mZoom + pad;
            const F32 wF = kz.stairW * mZoom + pad * 2.f;
            const LLVector2 f1_0 = pt(-hl, -hl), f1_1 = pt(hl, -hl), f1_2 = pt(hl, -hl + wF), f1_3 = pt(-hl, -hl + wF);
            const LLVector2 f2_0 = pt(hl - wF, -hl + wF), f2_1 = pt(hl, -hl + wF), f2_2 = pt(hl, hl), f2_3 = pt(hl - wF, hl);
            gGL.color4f(lc.mV[0], lc.mV[1], lc.mV[2], blocked ? 0.22f : 0.14f);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(f1_0.mV[0], f1_0.mV[1]); gGL.vertex2f(f1_1.mV[0], f1_1.mV[1]); gGL.vertex2f(f1_2.mV[0], f1_2.mV[1]);
            gGL.vertex2f(f1_0.mV[0], f1_0.mV[1]); gGL.vertex2f(f1_2.mV[0], f1_2.mV[1]); gGL.vertex2f(f1_3.mV[0], f1_3.mV[1]);
            gGL.vertex2f(f2_0.mV[0], f2_0.mV[1]); gGL.vertex2f(f2_1.mV[0], f2_1.mV[1]); gGL.vertex2f(f2_2.mV[0], f2_2.mV[1]);
            gGL.vertex2f(f2_0.mV[0], f2_0.mV[1]); gGL.vertex2f(f2_2.mV[0], f2_2.mV[1]); gGL.vertex2f(f2_3.mV[0], f2_3.mV[1]);
            gGL.end();
            const LLVector2 ol[6] = { pt(-hl, -hl), pt(hl, -hl), pt(hl, hl), pt(hl - wF, hl), pt(hl - wF, -hl + wF), pt(-hl, -hl + wF) };
            for (S32 ei = 0; ei < 6; ++ei)
            {
                const LLVector2& qa = ol[ei], qb = ol[(ei + 1) % 6];
                drawDashedQuadLine(qa.mV[0], qa.mV[1], qb.mV[0], qb.mV[1], 5.f, 4.f, blocked ? 2.f : 1.3f, lc);
            }
            const LLVector2 lblP = pt(hl - wF * 0.5f, -hl + wF * 0.5f);
            fillRect(lblP.mV[0] - 42.f, lblP.mV[1] - 14.f, lblP.mV[0] + 42.f, lblP.mV[1] + 14.f, rgb(16, 22, 30, 0.80f));
            LLFontGL::getFontSansSerifSmall()->renderUTF8(
                blocked ? "BLOCKED" : "STAIRWELL", 0, lblP.mV[0], lblP.mV[1] + 6.f,
                blocked ? rgb(255, 176, 176) : rgb(214, 236, 255),
                LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
            LLFontGL::getFontSansSerifSmall()->renderUTF8(
                llformat("DOWN to L%d", llmax(0, mFloorIdx - 1)), 0, lblP.mV[0], lblP.mV[1] - 7.f,
                blocked ? rgb(255, 200, 200) : rgb(169, 212, 255),
                LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
            return;
        }
        gGL.color4f(lc.mV[0], lc.mV[1], lc.mV[2], blocked ? 0.22f : (kz.isDoor ? 0.07f : 0.14f));
        gGL.begin(LLRender::TRIANGLES);
        gGL.vertex2f(q0.mV[0], q0.mV[1]); gGL.vertex2f(q1.mV[0], q1.mV[1]); gGL.vertex2f(q2.mV[0], q2.mV[1]);
        gGL.vertex2f(q0.mV[0], q0.mV[1]); gGL.vertex2f(q2.mV[0], q2.mV[1]); gGL.vertex2f(q3.mV[0], q3.mV[1]);
        gGL.end();
        drawDashedQuadLine(q0.mV[0], q0.mV[1], q1.mV[0], q1.mV[1], 5.f, 4.f, blocked ? 2.f : 1.3f, lc);
        drawDashedQuadLine(q1.mV[0], q1.mV[1], q2.mV[0], q2.mV[1], 5.f, 4.f, blocked ? 2.f : 1.3f, lc);
        drawDashedQuadLine(q2.mV[0], q2.mV[1], q3.mV[0], q3.mV[1], 5.f, 4.f, blocked ? 2.f : 1.3f, lc);
        drawDashedQuadLine(q3.mV[0], q3.mV[1], q0.mV[0], q0.mV[1], 5.f, 4.f, blocked ? 2.f : 1.3f, lc);
        if (!kz.isDoor)
        {
            const LLColor4 treadCol = blocked ? rgb(255, 130, 130, 0.45f) : rgb(180, 218, 255, 0.42f);
            for (S32 gi = 1; gi < 7; ++gi)
            {
                const F32 lx = -hx * 0.78f + (2.f * hx * 0.78f) * ((F32)gi / 7.f);
                const LLVector2 g0 = pt(lx, -hy * 0.70f), g1 = pt(lx, hy * 0.70f);
                drawQuadLine(g0.mV[0], g0.mV[1], g1.mV[0], g1.mV[1], 1.f, treadCol);
            }
            const LLColor4 lblBg = rgb(16, 22, 30, 0.80f);
            fillRect(c.mV[0] - 42.f, c.mV[1] - 14.f, c.mV[0] + 42.f, c.mV[1] + 14.f, lblBg);
            LLFontGL::getFontSansSerifSmall()->renderUTF8(
                blocked ? "BLOCKED" : "STAIRWELL", 0, c.mV[0], c.mV[1] + 6.f,
                blocked ? rgb(255, 176, 176) : rgb(214, 236, 255),
                LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
            LLFontGL::getFontSansSerifSmall()->renderUTF8(
                llformat("DOWN to L%d", llmax(0, mFloorIdx - 1)), 0, c.mV[0], c.mV[1] - 7.f,
                blocked ? rgb(255, 200, 200) : rgb(169, 212, 255),
                LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        }
    };
    for (const auto& kz : keepZones)
    {
        bool blocked = false;
        for (const auto& st : fl->stairs)
        {
            F32 shx = 0.f, shy = 0.f;
            stairHalfExtents(st.kind, st.widthM, st.lengthM, 1, shx, shy);
            if (obbOverlap2D(st.x, st.y, shx, shy, st.yawDeg, kz.cx, kz.cy, kz.hx, kz.hy, kz.yawDeg)) { blocked = true; break; }
        }
        if (!blocked)
        {
            for (const auto& c : fl->components)
            {
                if (c.kind == "ceiling_light") continue;
                F32 chx = 0.f, chy = 0.f, ch = 0.f;
                componentInstanceHalfExtents(c, chx, chy, ch);
                const bool isLantern = isExteriorOkComp(c.kind);
                const F32 zhx = (kz.isDoor && isLantern) ? kz.mhx : kz.hx;
                const F32 zhy = (kz.isDoor && isLantern) ? kz.mhy : kz.hy;
                if (obbOverlap2D(c.x, c.y, chx, chy, c.yawDeg, kz.cx, kz.cy, zhx, zhy, kz.yawDeg)) { blocked = true; break; }
            }
        }
        if (!blocked)
        {
            if (mDragMode == DragMode::ToolboxDrag && mDragHasDropTarget && mDragCardIdx >= 0 && mDragCardIdx < (S32)mCards.size())
            {
                const PaletteCard& dc = mCards[mDragCardIdx];
                const F32 rx = q05(mDragDropWorld.mV[0]), ry = q05(mDragDropWorld.mV[1]);
                if (dc.kind == "stair")
                {
                    F32 shx = 0.f, shy = 0.f;
                    stairHalfExtents(dc.subId, dc.w, dc.d, 1, shx, shy);
                    if (obbOverlap2D(rx, ry, shx, shy, 0.f, kz.cx, kz.cy, kz.hx, kz.hy, kz.yawDeg)) blocked = true;
                }
                else if (dc.kind == "comp" && dc.subId != "ceiling_light")
                {
                    F32 chx = 0.f, chy = 0.f, ch = 0.f;
                    componentHalfExtents(dc.subId, chx, chy, ch);
                    const bool isLantern = isExteriorOkComp(dc.subId);
                    const F32 zhx = (kz.isDoor && isLantern) ? kz.mhx : kz.hx;
                    const F32 zhy = (kz.isDoor && isLantern) ? kz.mhy : kz.hy;
                    if (obbOverlap2D(rx, ry, chx, chy, 0.f, kz.cx, kz.cy, zhx, zhy, kz.yawDeg)) blocked = true;
                }
            }
            else if (mDragMode == DragMode::MoveStair)
            {
                if (const StairItem* st = findStair(mSel.id))
                {
                    F32 shx = 0.f, shy = 0.f;
                    stairHalfExtents(st->kind, st->widthM, st->lengthM, 1, shx, shy);
                    const F32 rx = q05(mDragOrigX0 + (mHoverWorld.mV[0] - mDragStartWorld.mV[0]));
                    const F32 ry = q05(mDragOrigY0 + (mHoverWorld.mV[1] - mDragStartWorld.mV[1]));
                    if (obbOverlap2D(rx, ry, shx, shy, st->yawDeg, kz.cx, kz.cy, kz.hx, kz.hy, kz.yawDeg)) blocked = true;
                }
            }
            else if (mDragMode == DragMode::MoveComp)
            {
                if (const CompItem* c = findComponent(mSel.id))
                {
                    if (c->kind != "ceiling_light")
                    {
                        F32 chx = 0.f, chy = 0.f, ch = 0.f;
                        componentInstanceHalfExtents(*c, chx, chy, ch);
                        const bool isLantern = isExteriorOkComp(c->kind);
                        const F32 zhx = (kz.isDoor && isLantern) ? kz.mhx : kz.hx;
                        const F32 zhy = (kz.isDoor && isLantern) ? kz.mhy : kz.hy;
                        const F32 rx = q05(mDragOrigX0 + (mHoverWorld.mV[0] - mDragStartWorld.mV[0]));
                        const F32 ry = q05(mDragOrigY0 + (mHoverWorld.mV[1] - mDragStartWorld.mV[1]));
                        if (obbOverlap2D(rx, ry, chx, chy, c->yawDeg, kz.cx, kz.cy, zhx, zhy, kz.yawDeg)) blocked = true;
                    }
                }
            }
            else if (mDragMode == DragMode::ResizeComp)
            {
                if (const CompItem* c = findComponent(mSel.id))
                {
                    if (c->kind != "ceiling_light")
                    {
                        const CompSpec cs = componentSpec(c->kind);
                        const F32 rad = -c->yawDeg * DEG_TO_RAD;
                        const F32 ca = std::cos(rad), sa = std::sin(rad);
                        const F32 dx = mHoverWorld.mV[0] - mDragOrigX0, dy = mHoverWorld.mV[1] - mDragOrigY0;
                        const F32 lx = dx * ca - dy * sa, ly = dx * sa + dy * ca;
                        const bool mvW = (mDragHandle == 0 || mDragHandle == 4 || mDragHandle == 6);
                        const bool mvE = (mDragHandle == 1 || mDragHandle == 5 || mDragHandle == 7);
                        const bool mvS = (mDragHandle == 2 || mDragHandle == 4 || mDragHandle == 5);
                        const bool mvN = (mDragHandle == 3 || mDragHandle == 6 || mDragHandle == 7);
                        F32 l0 = -mDragOrigX1 * 0.5f, l1 = mDragOrigX1 * 0.5f;
                        F32 b0 = -mDragOrigY1 * 0.5f, b1 = mDragOrigY1 * 0.5f;
                        if (mvW) l0 = llmin(std::round(lx * 4.f) * 0.25f, l1 - cs.minW);
                        if (mvE) l1 = llmax(std::round(lx * 4.f) * 0.25f, l0 + cs.minW);
                        if (mvS) b0 = llmin(std::round(ly * 4.f) * 0.25f, b1 - cs.minD);
                        if (mvN) b1 = llmax(std::round(ly * 4.f) * 0.25f, b0 + cs.minD);
                        const F32 nw = clampf(l1 - l0, cs.minW, cs.maxW);
                        const F32 nd = clampf(b1 - b0, cs.minD, cs.maxD);
                        const F32 clx = mvW ? (l1 - nw * 0.5f) : (mvE ? (l0 + nw * 0.5f) : 0.f);
                        const F32 cly = mvS ? (b1 - nd * 0.5f) : (mvN ? (b0 + nd * 0.5f) : 0.f);
                        const F32 wr = c->yawDeg * DEG_TO_RAD;
                        const F32 wxC = mDragOrigX0 + clx * std::cos(wr) - cly * std::sin(wr);
                        const F32 wyC = mDragOrigY0 + clx * std::sin(wr) + cly * std::cos(wr);
                        const bool isLantern = isExteriorOkComp(c->kind);
                        const F32 zhx = (kz.isDoor && isLantern) ? kz.mhx : kz.hx;
                        const F32 zhy = (kz.isDoor && isLantern) ? kz.mhy : kz.hy;
                        if (obbOverlap2D(wxC, wyC, nw * 0.5f, nd * 0.5f, c->yawDeg, kz.cx, kz.cy, zhx, zhy, kz.yawDeg)) blocked = true;
                    }
                }
            }
            else if (mDragMode == DragMode::ResizeStair)
            {
                if (const StairItem* st = findStair(mSel.id))
                {
                    const F32 rad = -st->yawDeg * DEG_TO_RAD;
                    const F32 ca = std::cos(rad), sa = std::sin(rad);
                    const F32 dx = mHoverWorld.mV[0] - mDragOrigX0, dy = mHoverWorld.mV[1] - mDragOrigY0;
                    const F32 lx = dx * ca - dy * sa, ly = dx * sa + dy * ca;
                    const bool mvW = (mDragHandle == 0 || mDragHandle == 4 || mDragHandle == 6);
                    const bool mvE = (mDragHandle == 1 || mDragHandle == 5 || mDragHandle == 7);
                    const bool mvS = (mDragHandle == 2 || mDragHandle == 4 || mDragHandle == 5);
                    const bool mvN = (mDragHandle == 3 || mDragHandle == 6 || mDragHandle == 7);
                    F32 l0 = -mDragOrigX1 * 0.5f, l1 = mDragOrigX1 * 0.5f;
                    F32 b0 = -mDragOrigY1 * 0.5f, b1 = mDragOrigY1 * 0.5f;
                    if (mvW) l0 = llmin(std::round(lx * 4.f) * 0.25f, l1 - 1.8f);
                    if (mvE) l1 = llmax(std::round(lx * 4.f) * 0.25f, l0 + 1.8f);
                    if (mvS) b0 = llmin(std::round(ly * 4.f) * 0.25f, b1 - 0.9f);
                    if (mvN) b1 = llmax(std::round(ly * 4.f) * 0.25f, b0 + 0.9f);
                    const F32 nl = clampf(l1 - l0, 1.8f, 9.0f);
                    const F32 nw = clampf(b1 - b0, 0.9f, 4.0f);
                    const F32 clx = mvW ? (l1 - nl * 0.5f) : (mvE ? (l0 + nl * 0.5f) : 0.f);
                    const F32 cly = mvS ? (b1 - nw * 0.5f) : (mvN ? (b0 + nw * 0.5f) : 0.f);
                    const F32 wr = st->yawDeg * DEG_TO_RAD;
                    const F32 wxC = mDragOrigX0 + clx * std::cos(wr) - cly * std::sin(wr);
                    const F32 wyC = mDragOrigY0 + clx * std::sin(wr) + cly * std::cos(wr);
                    const bool isSpiral = (st->kind == "spiral_stair");
                    const F32 candW = isSpiral ? r2(clampf(llmax(nl, nw) * 0.5f, 1.30f, 3.2f) / 1.15f) : nw;
                    const F32 candL = isSpiral ? r2(llmax(1.30f, candW * 1.15f) * 2.f) : nl;
                    F32 shx = 0.f, shy = 0.f;
                    stairHalfExtents(st->kind, candW, candL, 1, shx, shy);
                    if (obbOverlap2D(wxC, wyC, shx, shy, st->yawDeg, kz.cx, kz.cy, kz.hx, kz.hy, kz.yawDeg)) blocked = true;
                }
            }
            else if (mDragMode == DragMode::RotateComp)
            {
                if (const CompItem* c = findComponent(mSel.id))
                {
                    if (c->kind != "ceiling_light")
                    {
                        F32 chx = 0.f, chy = 0.f, ch = 0.f;
                        componentInstanceHalfExtents(*c, chx, chy, ch);
                        const bool isLantern = isExteriorOkComp(c->kind);
                        const F32 zhx = (kz.isDoor && isLantern) ? kz.mhx : kz.hx;
                        const F32 zhy = (kz.isDoor && isLantern) ? kz.mhy : kz.hy;
                        if (obbOverlap2D(c->x, c->y, chx, chy, mDragRotHoverDeg, kz.cx, kz.cy, zhx, zhy, kz.yawDeg)) blocked = true;
                    }
                }
            }
            else if (mDragMode == DragMode::RotateStair)
            {
                if (const StairItem* st = findStair(mSel.id))
                {
                    F32 shx = 0.f, shy = 0.f;
                    stairHalfExtents(st->kind, st->widthM, st->lengthM, 1, shx, shy);
                    if (obbOverlap2D(st->x, st->y, shx, shy, mDragRotHoverDeg, kz.cx, kz.cy, kz.hx, kz.hy, kz.yawDeg)) blocked = true;
                }
            }
        }
        drawKeepApron(kz, blocked);
    }

    // Stairs (yaw=0 runs along local +X with lengthM, width along local Y with widthM)
    const bool hasFloorAbove = (mFloorIdx + 1 < (S32)mPlan.floors.size());
    for (const auto& st : fl->stairs)
    {
        const LLVector2 c = worldToScreen(vp, st.x, st.y);
        const F32 hl = st.lengthM * 0.5f * mZoom, hw = st.widthM * 0.5f * mZoom;
        const F32 rad = st.yawDeg * DEG_TO_RAD;
        const F32 ca = std::cos(rad), sa = std::sin(rad);
        const bool sel = (mSel.kind == SelKind::Stair && mSel.id == st.id);
        bool nearMezz = false;
        for (const auto& dk : fl->rooms)
        {
            if (!isInteriorMezzanineDeck(*fl, mFloorIdx, dk)) continue;
            const F32 dx0 = llmin(dk.x0, dk.x1), dx1 = llmax(dk.x0, dk.x1);
            const F32 dy0 = llmin(dk.y0, dk.y1), dy1 = llmax(dk.y0, dk.y1);
            if (st.x >= dx0 - 1.2f && st.x <= dx1 + 1.2f && st.y >= dy0 - 1.2f && st.y <= dy1 + 1.2f)
            { nearMezz = true; break; }
        }
        const bool needsFloor = (!hasFloorAbove && !nearMezz);
        auto pt = [&](F32 lx, F32 ly) { return LLVector2(c.mV[0] + lx * ca - ly * sa, c.mV[1] + lx * sa + ly * ca); };
        const LLColor4 sc = sel ? COL_GOLD : (needsFloor ? rgb(245, 176, 66) : rgb(206, 174, 132));
        const LLColor4 scFill(sc.mV[0], sc.mV[1], sc.mV[2], 0.35f);
        unbindTex();
        if (st.kind == "spiral_stair")
        {
            const F32 radPx = llmax(1.30f, st.widthM * 1.15f) * mZoom;
            const F32 polePx = llmax(2.5f, 0.14f * mZoom);
            fillCircle(c.mV[0], c.mV[1], radPx, scFill, 28);
            drawArcQuad(c.mV[0], c.mV[1], radPx, 0.f, F_TWO_PI, sel ? 2.2f : 1.5f, sc, 28);
            for (S32 i = 0; i < 12; ++i)
            {
                const F32 a = rad + F_TWO_PI * (F32)i / 12.f;
                drawQuadLine(c.mV[0] + std::cos(a) * polePx, c.mV[1] + std::sin(a) * polePx,
                             c.mV[0] + std::cos(a) * radPx, c.mV[1] + std::sin(a) * radPx, 1.1f, sc);
            }
            fillCircle(c.mV[0], c.mV[1], polePx, rgb(60, 48, 38), 14);
            drawArcQuad(c.mV[0], c.mV[1], radPx * 0.62f, rad + F_PI * 0.15f, rad + F_PI * 1.85f, 1.8f, LLColor4::white, 20);
            const LLVector2 a0 = pt(radPx * 0.62f, 0.f), a1 = pt(radPx * 0.90f, 0.f);
            const LLVector2 aw0 = pt(radPx * 0.74f, -radPx * 0.16f), aw1 = pt(radPx * 0.74f, radPx * 0.16f);
            drawQuadLine(a0.mV[0], a0.mV[1], a1.mV[0], a1.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a1.mV[0], a1.mV[1], aw0.mV[0], aw0.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a1.mV[0], a1.mV[1], aw1.mV[0], aw1.mV[1], 1.8f, LLColor4::white);
        }
        else if (st.kind == "l_stair")
        {
            const F32 wF = st.widthM * mZoom;
            const LLVector2 f1_0 = pt(-hl, -hl), f1_1 = pt(hl, -hl), f1_2 = pt(hl, -hl + wF), f1_3 = pt(-hl, -hl + wF);
            const LLVector2 f2_0 = pt(hl - wF, -hl + wF), f2_1 = pt(hl, -hl + wF), f2_2 = pt(hl, hl), f2_3 = pt(hl - wF, hl);
            gGL.color4fv(scFill.mV);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(f1_0.mV[0], f1_0.mV[1]); gGL.vertex2f(f1_1.mV[0], f1_1.mV[1]); gGL.vertex2f(f1_2.mV[0], f1_2.mV[1]);
            gGL.vertex2f(f1_0.mV[0], f1_0.mV[1]); gGL.vertex2f(f1_2.mV[0], f1_2.mV[1]); gGL.vertex2f(f1_3.mV[0], f1_3.mV[1]);
            gGL.vertex2f(f2_0.mV[0], f2_0.mV[1]); gGL.vertex2f(f2_1.mV[0], f2_1.mV[1]); gGL.vertex2f(f2_2.mV[0], f2_2.mV[1]);
            gGL.vertex2f(f2_0.mV[0], f2_0.mV[1]); gGL.vertex2f(f2_2.mV[0], f2_2.mV[1]); gGL.vertex2f(f2_3.mV[0], f2_3.mV[1]);
            gGL.end();
            const LLVector2 outline[6] = { pt(-hl, -hl), pt(hl, -hl), pt(hl, hl), pt(hl - wF, hl), pt(hl - wF, -hl + wF), pt(-hl, -hl + wF) };
            for (S32 ei = 0; ei < 6; ++ei)
            {
                const LLVector2& qa = outline[ei], qb = outline[(ei + 1) % 6];
                drawQuadLine(qa.mV[0], qa.mV[1], qb.mV[0], qb.mV[1], sel ? 2.2f : 1.5f, sc);
            }
            for (S32 i = 1; i < 6; ++i)
            {
                const F32 tx = -hl + ((hl * 2.f - wF) * (F32)i) / 6.f;
                const LLVector2 t0 = pt(tx, -hl), t1 = pt(tx, -hl + wF);
                drawQuadLine(t0.mV[0], t0.mV[1], t1.mV[0], t1.mV[1], 1.2f, sc);
            }
            for (S32 i = 1; i < 6; ++i)
            {
                const F32 ty = -hl + wF + ((hl * 2.f - wF) * (F32)i) / 6.f;
                const LLVector2 t0 = pt(hl - wF, ty), t1 = pt(hl, ty);
                drawQuadLine(t0.mV[0], t0.mV[1], t1.mV[0], t1.mV[1], 1.2f, sc);
            }
            const F32 midX = hl - wF * 0.5f, midY = -hl + wF * 0.5f;
            const LLVector2 a0 = pt(-hl * 0.72f, midY), a1 = pt(midX, midY), a2 = pt(midX, hl * 0.85f);
            const LLVector2 aw0 = pt(midX - wF * 0.18f, hl * 0.62f), aw1 = pt(midX + wF * 0.18f, hl * 0.62f);
            drawQuadLine(a0.mV[0], a0.mV[1], a1.mV[0], a1.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a1.mV[0], a1.mV[1], a2.mV[0], a2.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a2.mV[0], a2.mV[1], aw0.mV[0], aw0.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a2.mV[0], a2.mV[1], aw1.mV[0], aw1.mV[1], 1.8f, LLColor4::white);
        }
        else if (st.kind == "u_stair")
        {
            const F32 wF = st.widthM * mZoom, hh = wF * 0.55f;
            const LLVector2 p0 = pt(-hl, -hh), p1 = pt(hl, -hh), p2 = pt(hl, hh), p3 = pt(-hl, hh);
            gGL.color4fv(scFill.mV);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(p0.mV[0], p0.mV[1]); gGL.vertex2f(p1.mV[0], p1.mV[1]); gGL.vertex2f(p2.mV[0], p2.mV[1]);
            gGL.vertex2f(p0.mV[0], p0.mV[1]); gGL.vertex2f(p2.mV[0], p2.mV[1]); gGL.vertex2f(p3.mV[0], p3.mV[1]);
            gGL.end();
            drawQuadLine(p0.mV[0], p0.mV[1], p1.mV[0], p1.mV[1], sel ? 2.2f : 1.5f, sc);
            drawQuadLine(p1.mV[0], p1.mV[1], p2.mV[0], p2.mV[1], sel ? 2.2f : 1.5f, sc);
            drawQuadLine(p2.mV[0], p2.mV[1], p3.mV[0], p3.mV[1], sel ? 2.2f : 1.5f, sc);
            drawQuadLine(p3.mV[0], p3.mV[1], p0.mV[0], p0.mV[1], sel ? 2.2f : 1.5f, sc);
            for (S32 i = 1; i < 6; ++i)
            {
                const F32 tx = -hl + ((2.f * hl - wF * 0.45f) * (F32)i) / 6.f;
                const LLVector2 t0 = pt(tx, -hh), t1 = pt(tx, hh);
                drawQuadLine(t0.mV[0], t0.mV[1], t1.mV[0], t1.mV[1], 1.2f, sc);
            }
            const LLVector2 mid0 = pt(-hl, 0.f), mid1 = pt(hl - wF * 0.45f, 0.f);
            drawQuadLine(mid0.mV[0], mid0.mV[1], mid1.mV[0], mid1.mV[1], 1.3f, sc);
            const LLVector2 a0 = pt(-hl * 0.75f, -hh * 0.48f), a1 = pt(hl * 0.72f, -hh * 0.48f);
            const LLVector2 a2 = pt(hl * 0.72f, hh * 0.48f), a3 = pt(-hl * 0.75f, hh * 0.48f);
            const LLVector2 aw0 = pt(-hl * 0.52f, hh * 0.72f), aw1 = pt(-hl * 0.52f, hh * 0.24f);
            drawQuadLine(a0.mV[0], a0.mV[1], a1.mV[0], a1.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a1.mV[0], a1.mV[1], a2.mV[0], a2.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a2.mV[0], a2.mV[1], a3.mV[0], a3.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a3.mV[0], a3.mV[1], aw0.mV[0], aw0.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a3.mV[0], a3.mV[1], aw1.mV[0], aw1.mV[1], 1.8f, LLColor4::white);
        }
        else
        {
            const LLVector2 p0 = pt(-hl, -hw), p1 = pt(hl, -hw), p2 = pt(hl, hw), p3 = pt(-hl, hw);
            gGL.color4fv(scFill.mV);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(p0.mV[0], p0.mV[1]); gGL.vertex2f(p1.mV[0], p1.mV[1]); gGL.vertex2f(p2.mV[0], p2.mV[1]);
            gGL.vertex2f(p0.mV[0], p0.mV[1]); gGL.vertex2f(p2.mV[0], p2.mV[1]); gGL.vertex2f(p3.mV[0], p3.mV[1]);
            gGL.end();
            for (S32 i = 0; i <= 7; ++i)
            {
                const F32 lx = -hl + (2.f * hl) * (F32)i / 7.f;
                const LLVector2 t0 = pt(lx, -hw), t1 = pt(lx, hw);
                drawQuadLine(t0.mV[0], t0.mV[1], t1.mV[0], t1.mV[1], 1.4f, sc);
            }
            const LLVector2 a0 = pt(-hl * 0.6f, 0.f), a1 = pt(hl * 0.6f, 0.f);
            const LLVector2 aw0 = pt(hl * 0.34f, -hw * 0.38f), aw1 = pt(hl * 0.34f, hw * 0.38f);
            drawQuadLine(a0.mV[0], a0.mV[1], a1.mV[0], a1.mV[1], 2.f, LLColor4::white);
            drawQuadLine(a1.mV[0], a1.mV[1], aw0.mV[0], aw0.mV[1], 1.8f, LLColor4::white);
            drawQuadLine(a1.mV[0], a1.mV[1], aw1.mV[0], aw1.mV[1], 1.8f, LLColor4::white);
        }
        const std::string stairLbl = hasFloorAbove ? llformat("UP -> L%d", mFloorIdx + 1)
                                   : (nearMezz ? std::string("UP -> Mezz") : std::string("ADD +FLOOR"));
        const F32 pw = needsFloor ? 40.f : 34.f;
        fillRect(c.mV[0] - pw, c.mV[1] - 8.f, c.mV[0] + pw, c.mV[1] + 8.f, rgb(18, 24, 32, 0.86f));
        LLFontGL::getFontSansSerifSmall()->renderUTF8(
            stairLbl, 0, c.mV[0], c.mV[1],
            needsFloor ? rgb(255, 204, 102) : LLColor4::white,
            LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }

    // Components (original + Theatre / Office / Factory / Space Station footprints, rotated by yawDeg)
    for (const auto& c : fl->components)
    {
        const LLVector2 p = worldToScreen(vp, c.x, c.y);
        const bool sel = (mSel.kind == SelKind::Component && mSel.id == c.id);
        const bool hov = (mHoverSel.kind == SelKind::Component && mHoverSel.id == c.id);
        const LLColor4 cc = sel ? COL_GOLD : hexToColor(c.color, rgb(220, 180, 100));
        const F32 rad = c.yawDeg * DEG_TO_RAD;
        const F32 ca = std::cos(rad), sa = std::sin(rad);
        auto drawRotFill = [&](F32 hxM, F32 hyM, const LLColor4& fillC, const LLColor4& edgeC, F32 thick) {
            const F32 hx = hxM * mZoom, hy = hyM * mZoom;
            auto pt = [&](F32 lx, F32 ly) { return LLVector2(p.mV[0] + lx * ca - ly * sa, p.mV[1] + lx * sa + ly * ca); };
            const LLVector2 q0 = pt(-hx, -hy), q1 = pt(hx, -hy), q2 = pt(hx, hy), q3 = pt(-hx, hy);
            unbindTex();
            gGL.color4fv(fillC.mV);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(q0.mV[0], q0.mV[1]); gGL.vertex2f(q1.mV[0], q1.mV[1]); gGL.vertex2f(q2.mV[0], q2.mV[1]);
            gGL.vertex2f(q0.mV[0], q0.mV[1]); gGL.vertex2f(q2.mV[0], q2.mV[1]); gGL.vertex2f(q3.mV[0], q3.mV[1]);
            gGL.end();
            drawQuadLine(q0.mV[0], q0.mV[1], q1.mV[0], q1.mV[1], thick, edgeC);
            drawQuadLine(q1.mV[0], q1.mV[1], q2.mV[0], q2.mV[1], thick, edgeC);
            drawQuadLine(q2.mV[0], q2.mV[1], q3.mV[0], q3.mV[1], thick, edgeC);
            drawQuadLine(q3.mV[0], q3.mV[1], q0.mV[0], q0.mV[1], thick, edgeC);
        };
        const LLColor4 outline = sel ? COL_GOLD : (hov ? COL_ACCENT : rgb(226, 214, 194));
        const F32 edgeT = sel ? 2.2f : (hov ? 1.8f : 1.2f);
        F32 ihx = 0.6f, ihy = 0.6f, ich = 1.4f;
        componentInstanceHalfExtents(c, ihx, ihy, ich);
        unbindTex();
        if (c.kind == "fireplace")
        {
            drawRotFill(ihx, ihy, rgb(172, 108, 72), sel ? COL_GOLD : (hov ? COL_ACCENT : rgb(240, 210, 178)), edgeT);
            // Warm hearth facing indicator along local +X
            const F32 hx = ihx * mZoom, hy = ihy * 0.62f * mZoom;
            drawQuadLine(p.mV[0] + hx * ca - (-hy) * sa, p.mV[1] + hx * sa + (-hy) * ca,
                         p.mV[0] + hx * ca - (hy) * sa, p.mV[1] + hx * sa + (hy) * ca, 3.0f, rgb(252, 176, 74));
        }
        else if (c.kind == "ceiling_light")
            fillCircle(p.mV[0], p.mV[1], 6.f, sel ? COL_GOLD : rgb(248, 224, 128), 10);
        else if (c.kind == "exterior_lantern")
            fillCircle(p.mV[0], p.mV[1], 5.f, sel ? COL_GOLD : rgb(244, 182, 74), 10);
        else if (c.kind == "stage_platform")
        {
            drawRotFill(ihx, ihy, LLColor4(cc.mV[0], cc.mV[1], cc.mV[2], 0.72f), sel ? COL_GOLD : (hov ? COL_ACCENT : rgb(232, 198, 152)), edgeT);
            // Front step apron on local -Y facing the audience
            const F32 sw = llmin(ihx * 0.65f, llmax(0.8f, ihx * 0.40f)) * mZoom;
            const F32 ay0 = -ihy * mZoom, ay1 = -(ihy + 0.35f) * mZoom;
            auto pt = [&](F32 lx, F32 ly) { return LLVector2(p.mV[0] + lx * ca - ly * sa, p.mV[1] + lx * sa + ly * ca); };
            const LLVector2 s0 = pt(-sw, ay1), s1 = pt(sw, ay1), s2 = pt(sw, ay0), s3 = pt(-sw, ay0);
            unbindTex();
            gGL.color4f(0.95f, 0.80f, 0.56f, 0.85f);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(s0.mV[0], s0.mV[1]); gGL.vertex2f(s1.mV[0], s1.mV[1]); gGL.vertex2f(s2.mV[0], s2.mV[1]);
            gGL.vertex2f(s0.mV[0], s0.mV[1]); gGL.vertex2f(s2.mV[0], s2.mV[1]); gGL.vertex2f(s3.mV[0], s3.mV[1]);
            gGL.end();
        }
        else if (c.kind == "seating_tier")
        {
            drawRotFill(ihx, ihy, LLColor4(cc.mV[0], cc.mV[1], cc.mV[2], 0.68f), sel ? COL_GOLD : (hov ? COL_ACCENT : rgb(218, 140, 144)), edgeT);
            const S32 nRows = llclamp((S32)std::round((ihy * 2.f) / 0.78f), 2, 14);
            for (S32 row = 1; row < nRows; ++row)
            {
                const F32 ly = (-ihy + (ihy * 2.f) * ((F32)row / (F32)nRows)) * mZoom;
                const F32 hx = llmax(0.2f, ihx - 0.05f) * mZoom;
                drawQuadLine(p.mV[0] - hx * ca - ly * sa, p.mV[1] - hx * sa + ly * ca,
                             p.mV[0] + hx * ca - ly * sa, p.mV[1] + hx * sa + ly * ca, 1.3f, rgb(228, 198, 188));
            }
            // Facing arrow pointing toward local +Y (front / stage)
            auto pt = [&](F32 lx, F32 ly) { return LLVector2(p.mV[0] + lx * ca - ly * sa, p.mV[1] + lx * sa + ly * ca); };
            const F32 ay0 = -ihy * 0.40f * mZoom, ay1 = ihy * 0.62f * mZoom;
            const F32 aw = llmin(ihx * 0.35f * mZoom, 9.f);
            const LLVector2 t0 = pt(0.f, ay0), t1 = pt(0.f, ay1);
            const LLVector2 wl = pt(-aw, ay1 - aw), wr = pt(aw, ay1 - aw);
            drawQuadLine(t0.mV[0], t0.mV[1], t1.mV[0], t1.mV[1], 2.2f, COL_GOLD);
            drawQuadLine(t1.mV[0], t1.mV[1], wl.mV[0], wl.mV[1], 2.2f, COL_GOLD);
            drawQuadLine(t1.mV[0], t1.mV[1], wr.mV[0], wr.mV[1], 2.2f, COL_GOLD);
        }
        else if (c.kind == "desk_cluster")
        {
            drawRotFill(ihx, ihy, LLColor4(cc.mV[0], cc.mV[1], cc.mV[2], 0.72f), outline, edgeT);
            const F32 hx = llmax(0.2f, ihx - 0.05f) * mZoom;
            drawQuadLine(p.mV[0] - hx * ca, p.mV[1] - hx * sa, p.mV[0] + hx * ca, p.mV[1] + hx * sa, 2.f, rgb(120, 142, 162));
        }
        else if (c.kind == "meeting_table" || c.kind == "dining_set" || c.kind == "lounge_set")
            drawRotFill(ihx, ihy, LLColor4(cc.mV[0], cc.mV[1], cc.mV[2], 0.78f), outline, edgeT);
        else if (c.kind == "cabinet_shelf" || c.kind == "feature_wall")
        {
            drawRotFill(ihx, ihy, LLColor4(cc.mV[0], cc.mV[1], cc.mV[2], 0.80f), outline, edgeT);
            const F32 hx = llmax(0.2f, ihx - 0.06f) * mZoom;
            drawQuadLine(p.mV[0] - hx * ca, p.mV[1] - hx * sa, p.mV[0] + hx * ca, p.mV[1] + hx * sa, 1.5f, rgb(244, 234, 218));
        }
        else if (c.kind == "machinery_unit")
        {
            drawRotFill(ihx, ihy, LLColor4(cc.mV[0], cc.mV[1], cc.mV[2], 0.82f), outline, edgeT);
            const F32 ox = ihx * 0.55f * mZoom;
            fillCircle(p.mV[0] + ox * ca, p.mV[1] + ox * sa, llmax(3.f, llmin(ihx, ihy) * 0.30f * mZoom), rgb(132, 144, 158), 10);
        }
        else if (c.kind == "storage_rack")
            drawRotFill(ihx, ihy, LLColor4(cc.mV[0], cc.mV[1], cc.mV[2], 0.72f), outline, edgeT);
        else if (c.kind == "console_bank")
        {
            drawRotFill(ihx, ihy, LLColor4(cc.mV[0], cc.mV[1], cc.mV[2], 0.8f), sel ? COL_GOLD : (hov ? COL_ACCENT : rgb(146, 216, 248)), edgeT);
            auto pt = [&](F32 lx, F32 ly) { return LLVector2(p.mV[0] + lx * ca - ly * sa, p.mV[1] + lx * sa + ly * ca); };
            const F32 hx = llmax(0.2f, ihx - 0.15f) * mZoom;
            const F32 sy = ihy * 0.48f * mZoom;
            const LLVector2 s0 = pt(-hx, sy), s1 = pt(hx, sy);
            drawQuadLine(s0.mV[0], s0.mV[1], s1.mV[0], s1.mV[1], 3.0f, rgb(96, 206, 248));
            const LLVector2 a0 = pt(0.f, -ihy * 0.35f * mZoom), a1 = pt(0.f, ihy * 0.72f * mZoom);
            drawQuadLine(a0.mV[0], a0.mV[1], a1.mV[0], a1.mV[1], 1.8f, COL_GOLD);
        }
        else if (c.kind == "round_turret" || c.kind == "spire_turret")
        {
            const F32 r = llmax(10.f, llmin(ihx, ihy) * mZoom);
            fillCircle(p.mV[0], p.mV[1], r, cc, 16);
            drawArcQuad(p.mV[0], p.mV[1], r, 0.f, F_TWO_PI, edgeT, outline, 16);
            drawArcQuad(p.mV[0], p.mV[1], r * 0.72f, 0.f, F_TWO_PI, 1.2f, rgb(244, 239, 230), 14);
            if (c.kind == "round_turret")
            {
                for (S32 k = 0; k < 8; ++k)
                {
                    const F32 a = (F_TWO_PI * k) / 8.f;
                    drawQuadLine(p.mV[0] + std::cos(a) * r * 0.78f, p.mV[1] + std::sin(a) * r * 0.78f,
                                 p.mV[0] + std::cos(a) * (r + 2.5f), p.mV[1] + std::sin(a) * (r + 2.5f), 2.f, rgb(244, 239, 230));
                }
            }
            else
            {
                drawQuadLine(p.mV[0] - r * 0.75f, p.mV[1], p.mV[0] + r * 0.75f, p.mV[1], 1.2f, rgb(244, 239, 230));
                drawQuadLine(p.mV[0], p.mV[1] - r * 0.75f, p.mV[0], p.mV[1] + r * 0.75f, 1.2f, rgb(244, 239, 230));
                fillCircle(p.mV[0], p.mV[1], llmax(2.5f, r * 0.14f), COL_GOLD, 8);
            }
        }
        else if (c.kind == "fort_curtain")
        {
            drawRotFill(ihx, ihy, cc, outline, edgeT);
            auto pt = [&](F32 lx, F32 ly) { return LLVector2(p.mV[0] + lx * ca - ly * sa, p.mV[1] + lx * sa + ly * ca); };
            const S32 nM = llmax(2, (S32)(ihx * 2.f / 1.8f));
            for (S32 mi = 0; mi < nM; ++mi)
            {
                const F32 lx = (-ihx + (2.f * ihx * ((F32)mi + 0.5f)) / (F32)nM) * mZoom;
                const LLVector2 m0 = pt(lx - 3.f, -ihy * mZoom), m1 = pt(lx + 3.f, -ihy * mZoom);
                drawQuadLine(m0.mV[0], m0.mV[1], m1.mV[0], m1.mV[1], 4.f, rgb(208, 200, 188));
            }
        }
        else if (c.kind == "floor_teleporter")
        {
            const F32 wPx = llmax(18.f, ihx * 2.f * mZoom);
            const F32 dPx = llmax(7.f, ihy * 2.f * mZoom);
            auto pt = [&](F32 lx, F32 ly) { return LLVector2(p.mV[0] + lx * ca - ly * sa, p.mV[1] + lx * sa + ly * ca); };
            drawRotFill(wPx * 0.5f / mZoom, dPx * 0.5f / mZoom, rgb(36, 52, 64), sel ? COL_GOLD : rgb(56, 188, 224), sel ? 2.4f : 1.6f);
            const LLVector2 bUp0 = pt(-wPx * 0.22f, 0.f), bUp1 = pt(-wPx * 0.04f, 0.f);
            const LLVector2 bDn0 = pt(wPx * 0.04f, 0.f), bDn1 = pt(wPx * 0.22f, 0.f);
            drawQuadLine(bUp0.mV[0], bUp0.mV[1], bUp1.mV[0], bUp1.mV[1], llmax(3.f, dPx * 0.45f), rgb(56, 188, 224));
            drawQuadLine(bDn0.mV[0], bDn0.mV[1], bDn1.mV[0], bDn1.mV[1], llmax(3.f, dPx * 0.45f), rgb(232, 160, 56));
            const LLVector2 a0 = pt(-3.5f, dPx * 0.5f + 1.f), a1 = pt(3.5f, dPx * 0.5f + 1.f), atip = pt(0.f, dPx * 0.5f + 6.f);
            unbindTex();
            gGL.color4fv(rgb(56, 188, 224).mV);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(a0.mV[0], a0.mV[1]); gGL.vertex2f(a1.mV[0], a1.mV[1]); gGL.vertex2f(atip.mV[0], atip.mV[1]);
            gGL.end();
            if (mZoom >= 13.f)
            {
                const LLVector2 lblP = pt(0.f, dPx * 0.5f + 13.f);
                LLFontGL::getFontSansSerifSmall()->renderUTF8(
                    std::string("TP"), 0, lblP.mV[0], lblP.mV[1], LLColor4::white,
                    LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
            }
        }
        else if (c.kind == "reactor_core")
        {
            const F32 r = llmax(7.f, llmin(ihx, ihy) * mZoom);
            if (std::fabs(ihx - ihy) > 0.08f)
                drawRotFill(ihx, ihy, rgb(76, 86, 98), sel ? COL_GOLD : (hov ? COL_ACCENT : rgb(120, 214, 250)), edgeT);
            else
                fillCircle(p.mV[0], p.mV[1], r, rgb(76, 86, 98), 8);
            fillCircle(p.mV[0], p.mV[1], r * 0.6f, rgb(120, 214, 250), 10);
            if (sel || hov) strokeRect(p.mV[0] - r, p.mV[1] - r, p.mV[0] + r, p.mV[1] + r, edgeT, sel ? COL_GOLD : COL_ACCENT);
        }
        else if (c.kind == "column")
        {
            if (std::fabs(ihx - ihy) > 0.08f || ihx > 0.35f)
                drawRotFill(ihx, ihy, cc, outline, edgeT);
            else
                fillCircle(p.mV[0], p.mV[1], llmax(5.f, ihx * mZoom), cc, 10);
        }
        else
            fillCircle(p.mV[0], p.mV[1], 6.f, cc, 10);
        if ((sel || hov) && (c.kind == "ceiling_light" || c.kind == "exterior_lantern" || (c.kind == "column" && std::fabs(ihx - ihy) <= 0.08f && ihx <= 0.35f)))
            strokeRect(p.mV[0] - 9.f, p.mV[1] - 9.f, p.mV[0] + 9.f, p.mV[1] + 9.f, edgeT, sel ? COL_GOLD : COL_ACCENT);
        // Live W x D dimension label on selected resizable items or wide stages/seating
        if (componentIsResizable(c.kind) && (sel || (ihx * 2.f * mZoom >= 72.f && (c.kind == "stage_platform" || c.kind == "seating_tier"))))
        {
            const std::string dim = llformat("%.1f x %.1f m", ihx * 2.f, ihy * 2.f);
            LLFontGL::getFontSansSerifSmall()->renderUTF8(
                dim, 0, p.mV[0], p.mV[1], LLColor4::white, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        }
    }

    // Live 2D drop footprint preview when dragging a card from the toolbox
    if (mDragMode == DragMode::ToolboxDrag && mDragHasDropTarget && mDragCardIdx >= 0 && mDragCardIdx < (S32)mCards.size())
    {
        const PaletteCard& dc = mCards[mDragCardIdx];
        F32 cx = 0.f, cy = 0.f, hw = 0.f, hd = 0.f, z0 = 0.f, z1 = 0.f, yawR = 0.f;
        bool valid = false;
        computeCardPreviewPose(dc, mDragDropWorld.mV[0], mDragDropWorld.mV[1], cx, cy, hw, hd, z0, z1, yawR, valid);
        if (valid)
        {
            const LLVector2 sc = worldToScreen(vp, cx, cy);
            const F32 hxPx = hw * mZoom, hyPx = hd * mZoom;
            const F32 c = std::cos(yawR), s = std::sin(yawR);
            auto pt = [&](F32 lx, F32 ly) { return LLVector2(sc.mV[0] + lx * c - ly * s, sc.mV[1] + lx * s + ly * c); };
            const LLVector2 q0 = pt(-hxPx, -hyPx), q1 = pt(hxPx, -hyPx), q2 = pt(hxPx, hyPx), q3 = pt(-hxPx, hyPx);
            unbindTex();
            if (dc.kind == "stair" && dc.subId == "spiral_stair")
            {
                fillCircle(sc.mV[0], sc.mV[1], hxPx, LLColor4(COL_GOLD.mV[0], COL_GOLD.mV[1], COL_GOLD.mV[2], 0.24f), 28);
                drawArcQuad(sc.mV[0], sc.mV[1], hxPx, 0.f, F_TWO_PI, 2.f, COL_GOLD, 28);
            }
            else
            {
                gGL.color4f(COL_GOLD.mV[0], COL_GOLD.mV[1], COL_GOLD.mV[2], 0.24f);
                gGL.begin(LLRender::TRIANGLES);
                gGL.vertex2f(q0.mV[0], q0.mV[1]); gGL.vertex2f(q1.mV[0], q1.mV[1]); gGL.vertex2f(q2.mV[0], q2.mV[1]);
                gGL.vertex2f(q0.mV[0], q0.mV[1]); gGL.vertex2f(q2.mV[0], q2.mV[1]); gGL.vertex2f(q3.mV[0], q3.mV[1]);
                gGL.end();
                drawQuadLine(q0.mV[0], q0.mV[1], q1.mV[0], q1.mV[1], 2.f, COL_GOLD);
                drawQuadLine(q1.mV[0], q1.mV[1], q2.mV[0], q2.mV[1], 2.f, COL_GOLD);
                drawQuadLine(q2.mV[0], q2.mV[1], q3.mV[0], q3.mV[1], 2.f, COL_GOLD);
                drawQuadLine(q3.mV[0], q3.mV[1], q0.mV[0], q0.mV[1], 2.f, COL_GOLD);
            }
            LLFontGL::getFontSansSerifSmallBold()->renderUTF8(
                dc.label, 0, sc.mV[0], sc.mV[1], LLColor4::white, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        }
    }

    // Magnetic alignment guides
    unbindTex();
    for (const auto& g : mGuides)
    {
        if (g.vertical)
        {
            const F32 sx = worldToScreen(vp, g.pos, 0.f).mV[0];
            drawDashedQuadLine(sx, (F32)vp.mBottom, sx, (F32)vp.mTop, 6.f, 4.f, 1.5f, COL_GOLD);
        }
        else
        {
            const F32 sy = worldToScreen(vp, 0.f, g.pos).mV[1];
            drawDashedQuadLine((F32)vp.mLeft, sy, (F32)vp.mRight, sy, 6.f, 4.f, 1.5f, COL_GOLD);
        }
    }

    // 8 Push-pull resize handles on selected RoomBlock
    if (mSel.kind == SelKind::RoomBlock)
    {
        if (const RoomBlock* rb = findRoomBlock(mSel.id))
        {
            const LLVector2 a = worldToScreen(vp, llmin(rb->x0, rb->x1), llmin(rb->y0, rb->y1));
            const LLVector2 b = worldToScreen(vp, llmax(rb->x0, rb->x1), llmax(rb->y0, rb->y1));
            const F32 mx = 0.5f * (a.mV[0] + b.mV[0]), my = 0.5f * (a.mV[1] + b.mV[1]);
            unbindTex();
            // 4 edge pill bars (W, E, S, N)
            fillRect(a.mV[0] - 4.f, my - 11.f, a.mV[0] + 4.f, my + 11.f, COL_GOLD);
            fillRect(b.mV[0] - 4.f, my - 11.f, b.mV[0] + 4.f, my + 11.f, COL_GOLD);
            fillRect(mx - 11.f, a.mV[1] - 4.f, mx + 11.f, a.mV[1] + 4.f, COL_GOLD);
            fillRect(mx - 11.f, b.mV[1] - 4.f, mx + 11.f, b.mV[1] + 4.f, COL_GOLD);
            // 4 corner squares (SW, SE, NW, NE)
            const F32 cs = 5.f;
            fillRect(a.mV[0] - cs, a.mV[1] - cs, a.mV[0] + cs, a.mV[1] + cs, LLColor4::white);
            fillRect(b.mV[0] - cs, a.mV[1] - cs, b.mV[0] + cs, a.mV[1] + cs, LLColor4::white);
            fillRect(a.mV[0] - cs, b.mV[1] - cs, a.mV[0] + cs, b.mV[1] + cs, LLColor4::white);
            fillRect(b.mV[0] - cs, b.mV[1] - cs, b.mV[0] + cs, b.mV[1] + cs, LLColor4::white);
        }
    }

    // 8 rotated push-pull resize handles on selected resizable Component or Stair
    auto drawOBBHandles = [&](F32 cx, F32 cy, F32 hxM, F32 hyM, F32 yawDeg) {
        const LLVector2 sc = worldToScreen(vp, cx, cy);
        const F32 hx = hxM * mZoom, hy = hyM * mZoom;
        const F32 rad = yawDeg * DEG_TO_RAD;
        const F32 ca = std::cos(rad), sa = std::sin(rad);
        auto pt = [&](F32 lx, F32 ly) { return LLVector2(sc.mV[0] + lx * ca - ly * sa, sc.mV[1] + lx * sa + ly * ca); };
        auto drawHandleBox = [&](const LLVector2& cPt, F32 hw, F32 hh, const LLColor4& col) {
            const LLVector2 p0(cPt.mV[0] - hw * ca + hh * sa, cPt.mV[1] - hw * sa - hh * ca);
            const LLVector2 p1(cPt.mV[0] + hw * ca + hh * sa, cPt.mV[1] + hw * sa - hh * ca);
            const LLVector2 p2(cPt.mV[0] + hw * ca - hh * sa, cPt.mV[1] + hw * sa + hh * ca);
            const LLVector2 p3(cPt.mV[0] - hw * ca - hh * sa, cPt.mV[1] - hw * sa + hh * ca);
            gGL.color4fv(col.mV);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(p0.mV[0], p0.mV[1]); gGL.vertex2f(p1.mV[0], p1.mV[1]); gGL.vertex2f(p2.mV[0], p2.mV[1]);
            gGL.vertex2f(p0.mV[0], p0.mV[1]); gGL.vertex2f(p2.mV[0], p2.mV[1]); gGL.vertex2f(p3.mV[0], p3.mV[1]);
            gGL.end();
        };
        unbindTex();
        // 4 rotated edge pill bars (W, E, S, N)
        drawHandleBox(pt(-hx, 0.f), 4.f, 9.f, COL_GOLD);
        drawHandleBox(pt(hx, 0.f),  4.f, 9.f, COL_GOLD);
        drawHandleBox(pt(0.f, -hy), 9.f, 4.f, COL_GOLD);
        drawHandleBox(pt(0.f, hy),  9.f, 4.f, COL_GOLD);
        // 4 rotated corner squares (SW, SE, NW, NE)
        drawHandleBox(pt(-hx, -hy), 4.5f, 4.5f, LLColor4::white);
        drawHandleBox(pt(hx, -hy),  4.5f, 4.5f, LLColor4::white);
        drawHandleBox(pt(-hx, hy),  4.5f, 4.5f, LLColor4::white);
        drawHandleBox(pt(hx, hy),   4.5f, 4.5f, LLColor4::white);
    };
    auto drawRotKnob = [&](F32 cx, F32 cy, F32 hxM, F32 hyM, F32 yawDeg, bool alongX) {
        const LLVector2 sc = worldToScreen(vp, cx, cy);
        const F32 rad = yawDeg * DEG_TO_RAD;
        const F32 ca = std::cos(rad), sa = std::sin(rad);
        auto pt = [&](F32 lx, F32 ly) { return LLVector2(sc.mV[0] + lx * ca - ly * sa, sc.mV[1] + lx * sa + ly * ca); };
        const F32 stem = 24.f;
        const LLVector2 base = alongX ? pt(hxM * mZoom, 0.f) : pt(0.f, hyM * mZoom);
        const LLVector2 tip = alongX ? pt(hxM * mZoom + stem, 0.f) : pt(0.f, hyM * mZoom + stem);
        unbindTex();
        drawQuadLine(base.mV[0], base.mV[1], tip.mV[0], tip.mV[1], 2.2f, COL_GOLD);
        fillCircle(tip.mV[0], tip.mV[1], 6.5f, COL_GOLD, 12);
        fillCircle(tip.mV[0], tip.mV[1], 2.4f, rgb(22, 28, 36), 8);
    };
    if (mSel.kind == SelKind::Component)
    {
        if (const CompItem* c = findComponent(mSel.id))
        {
            F32 hx = 0.f, hy = 0.f, ch = 0.f;
            componentInstanceHalfExtents(*c, hx, hy, ch);
            if (componentIsResizable(c->kind))
                drawOBBHandles(c->x, c->y, hx, hy, c->yawDeg);
            if (c->kind != "ceiling_light" && c->kind != "floor_teleporter")
                drawRotKnob(c->x, c->y, hx, hy, c->yawDeg, false);
        }
    }
    else if (mSel.kind == SelKind::Stair)
    {
        if (const StairItem* st = findStair(mSel.id))
        {
            const StairGeom2D sg = stairBodyBoxesAndSamples(st->kind, st->x, st->y, st->widthM, st->lengthM, st->yawDeg, 0.f);
            drawOBBHandles(st->x, st->y, sg.selHX, sg.selHY, st->yawDeg);
            drawRotKnob(st->x, st->y, sg.selHX, sg.selHY, st->yawDeg, true);
            const LLVector2 sc = worldToScreen(vp, st->x, st->y);
            const std::string dimLbl = (st->kind == "spiral_stair")
                ? llformat("d=%.1f m", sg.rad * 2.f)
                : llformat("%.1f x %.1f m", st->lengthM, st->widthM);
            LLFontGL::getFontSansSerifSmall()->renderUTF8(
                dimLbl, 0, sc.mV[0], sc.mV[1],
                LLColor4::white, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        }
    }

    drawQuickBar(vp);
}

void WolfFloorPlanCanvas::buildQuickButtons(const LLRect& vp, std::vector<QuickBtn>& out) const
{
    out.clear();
    if (mSel.kind == SelKind::Nothing) return;
    std::vector<std::pair<std::string, std::string>> defs;
    if (mSel.kind == SelKind::RoomBlock)
    {
        const RoomBlock* rb = nullptr;
        if (const StudioFloor* fl = currentFloor())
        {
            for (const auto& r : fl->rooms) if (r.id == mSel.id) { rb = &r; break; }
        }
        if (!rb) return;
        defs.push_back({ "Dup", "dup" });
        if (rb->kind == "room") defs.push_back({ rb->mergeGroup.empty() ? "Merge" : "Split", "merge" });
        else defs.push_back({ "Rail", "rail" });
        defs.push_back({ "Del", "del" });
    }
    else if (mSel.kind == SelKind::Opening)
    {
        defs.push_back({ "Flip", "flip" });
        defs.push_back({ "Del", "del" });
    }
    else if (mSel.kind == SelKind::Stair || mSel.kind == SelKind::Component)
    {
        defs.push_back({ "Rot 90", "flip" });
        defs.push_back({ "Flip 180", "rot180" });
        defs.push_back({ "Del", "del" });
    }
    else if (mSel.kind == SelKind::Divider)
    {
        defs.push_back({ "Del", "del" });
    }
    S32 totalW = 0;
    auto btnW = [](const std::string& lbl) -> S32 { return lbl.size() > 6 ? 64 : (lbl.size() > 4 ? 54 : 44); };
    for (const auto& d : defs) totalW += btnW(d.first) + 4;
    S32 x = vp.getCenterX() - totalW / 2;
    const S32 y0 = vp.mBottom + 10, y1 = vp.mBottom + 32;
    for (const auto& d : defs)
    {
        const S32 w = btnW(d.first);
        out.push_back({ LLRect(x, y1, x + w, y0), d.first, d.second, d.second == "del" });
        x += w + 4;
    }
}

void WolfFloorPlanCanvas::drawQuickBar(const LLRect& vp)
{
    std::vector<QuickBtn> btns;
    buildQuickButtons(vp, btns);
    if (btns.empty()) return;
    const S32 x0 = btns.front().rect.mLeft - 6;
    const S32 x1 = btns.back().rect.mRight + 6;
    const S32 y0 = btns.front().rect.mBottom - 4;
    const S32 y1 = btns.front().rect.mTop + 4;
    unbindTex();
    fillRect((F32)x0, (F32)y0, (F32)x1, (F32)y1, rgb(18, 24, 32, 0.92f));
    strokeRect((F32)x0, (F32)y0, (F32)x1, (F32)y1, 1.f, COL_TB_BORDER);
    for (const auto& b : btns) drawPillButton(b.rect, b.label, false, b.danger);
}

void WolfFloorPlanCanvas::draw3DStage(const LLRect& vp)
{
    LLLocalClipRect clip(vp);
    if (mDirty3D) rebuild3DMesh();

    unbindTex();
    fillRectGradV((F32)vp.mLeft, (F32)vp.mBottom, (F32)vp.mRight, (F32)vp.mTop, COL_SKY_BOT, COL_SKY_TOP);

    const F32 ca = std::cos(mYaw3D), sa = std::sin(mYaw3D);
    const F32 cp = std::cos(mPitch3D), sp = std::sin(mPitch3D);
    const F32 pxPerM = 0.44f * (F32)llmin(vp.getWidth(), vp.getHeight()) * mZoom3D / (mRadius3D * (cp + sp * 0.7f));
    const F32 cx = (F32)vp.getCenterX(), cy = (F32)vp.getCenterY() - 8.f;

    auto project = [&](const LLVector3& v) -> LLVector3 {
        const LLVector3 p = v - mCenter3D;
        const F32 x1 = p.mV[0] * ca - p.mV[1] * sa;
        const F32 y1 = p.mV[0] * sa + p.mV[1] * ca;
        const F32 y2 = y1 * cp - p.mV[2] * sp;
        const F32 z2 = y1 * sp + p.mV[2] * cp;
        return LLVector3(cx + x1 * pxPerM, cy + z2 * pxPerM, y2);
    };

    if (!mMesh3D.empty())
    {
        struct SortTri { F32 depth; LLVector3 a, b, c; LLColor4 col; F32 alpha; };
        std::vector<SortTri> tris;
        tris.reserve(mMesh3D.size());
        LLVector3 light(-0.45f, -0.55f, 0.7f);
        light.normalize();

        for (const auto& t : mMesh3D)
        {
            const LLVector3 pa = project(t.a), pb = project(t.b), pc = project(t.c);
            const F32 cross = (pb.mV[0] - pa.mV[0]) * (pc.mV[1] - pa.mV[1]) -
                              (pb.mV[1] - pa.mV[1]) * (pc.mV[0] - pa.mV[0]);
            if (!t.twoSided && cross <= 0.f) continue;
            LLVector3 n = (t.b - t.a) % (t.c - t.a);
            n.normalize();
            const F32 shade = 0.56f + 0.44f * std::fabs(n * light);
            const LLColor4 sc(t.col.mV[0] * shade, t.col.mV[1] * shade, t.col.mV[2] * shade, t.alpha);
            tris.push_back({ (pa.mV[2] + pb.mV[2] + pc.mV[2]), pa, pb, pc, sc, t.alpha });
        }
        std::sort(tris.begin(), tris.end(), [](const SortTri& l, const SortTri& r) { return l.depth > r.depth; });

        unbindTex();
        gGL.begin(LLRender::TRIANGLES);
        for (const auto& st : tris)
        {
            gGL.color4fv(st.col.mV);
            gGL.vertex2f(st.a.mV[0], st.a.mV[1]);
            gGL.vertex2f(st.b.mV[0], st.b.mV[1]);
            gGL.vertex2f(st.c.mV[0], st.c.mV[1]);
        }
        gGL.end();
    }
    else
    {
        LLFontGL::getFontSansSerif()->renderUTF8(
            std::string("Drop rooms here or on 2D plan"), 0, (F32)vp.getCenterX(), (F32)vp.getCenterY(),
            rgb(40, 52, 68), LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }

    auto drawWireBox3D = [&](F32 cxW, F32 cyW, F32 z0, F32 z1, F32 hx, F32 hy, F32 yawRad,
                             const LLColor4& lineCol, F32 fillAlpha = 0.f, F32 thick = 2.f) {
        const F32 c = std::cos(yawRad), s = std::sin(yawRad);
        auto wp = [&](F32 lx, F32 ly, F32 z) { return project(LLVector3(cxW + lx * c - ly * s, cyW + lx * s + ly * c, z)); };
        const LLVector3 b0 = wp(-hx, -hy, z0), b1 = wp(hx, -hy, z0), b2 = wp(hx, hy, z0), b3 = wp(-hx, hy, z0);
        const LLVector3 t0 = wp(-hx, -hy, z1), t1 = wp(hx, -hy, z1), t2 = wp(hx, hy, z1), t3 = wp(-hx, hy, z1);
        unbindTex();
        if (fillAlpha > 0.01f)
        {
            gGL.color4f(lineCol.mV[0], lineCol.mV[1], lineCol.mV[2], fillAlpha);
            gGL.begin(LLRender::TRIANGLES);
            gGL.vertex2f(b0.mV[0], b0.mV[1]); gGL.vertex2f(b1.mV[0], b1.mV[1]); gGL.vertex2f(b2.mV[0], b2.mV[1]);
            gGL.vertex2f(b0.mV[0], b0.mV[1]); gGL.vertex2f(b2.mV[0], b2.mV[1]); gGL.vertex2f(b3.mV[0], b3.mV[1]);
            gGL.end();
        }
        auto edge = [&](const LLVector3& a, const LLVector3& b) { drawQuadLine(a.mV[0], a.mV[1], b.mV[0], b.mV[1], thick, lineCol); };
        edge(b0, b1); edge(b1, b2); edge(b2, b3); edge(b3, b0);
        edge(t0, t1); edge(t1, t2); edge(t2, t3); edge(t3, t0);
        edge(b0, t0); edge(b1, t1); edge(b2, t2); edge(b3, t3);
    };

    // 3D selection wireframe highlight on active floor
    if (mSel.kind != SelKind::Nothing && mFloorIdx >= 0 && mFloorIdx < (S32)mPlan.floors.size() && mFloorIdx < (S32)mCompiled.size())
    {
        const StudioFloor& sf = mPlan.floors[mFloorIdx];
        const CompiledFloor& cf = mCompiled[mFloorIdx];
        const F32 zBase = floorBaseZ(mFloorIdx);
        const bool isTop = (mFloorIdx + 1 == (S32)mPlan.floors.size());
        const F32 wallH = (mDollhouse && isTop) ? (sf.heightM * 0.72f) : sf.heightM;
        if (mSel.kind == SelKind::RoomBlock)
        {
            if (const RoomBlock* rb = findRoomBlock(mSel.id))
                drawWireBox3D(0.5f * (rb->x0 + rb->x1), 0.5f * (rb->y0 + rb->y1), zBase, zBase + 0.22f,
                              0.5f * std::fabs(rb->x1 - rb->x0), 0.5f * std::fabs(rb->y1 - rb->y0), 0.f, COL_GOLD, 0.14f, 2.f);
        }
        else if (mSel.kind == SelKind::Component)
        {
            if (const CompItem* c = findComponent(mSel.id))
            {
                F32 hx = 0.6f, hy = 0.6f, ch = 1.4f;
                componentInstanceHalfExtents(*c, hx, hy, ch);
                F32 z0 = zBase, z1 = zBase + llmin(wallH, ch);
                if (c->kind == "ceiling_light") { z0 = zBase + llmax(0.1f, wallH - 0.22f); z1 = zBase + wallH; }
                else if (c->kind == "exterior_lantern") { z0 = zBase + 1.55f; z1 = zBase + 2.05f; }
                else if (c->kind == "floor_teleporter")
                {
                    const F32 mezzOff = llmin(componentFloorOffsetZ(sf, mFloorIdx, c->x, c->y), llmax(0.f, wallH - 0.8f));
                    z0 = zBase + mezzOff + 1.15f; z1 = zBase + mezzOff + 1.55f;
                }
                drawWireBox3D(c->x, c->y, z0, z1, hx + 0.08f, hy + 0.08f, c->yawDeg * DEG_TO_RAD, COL_GOLD, 0.12f, 2.f);
            }
        }
        else if (mSel.kind == SelKind::Stair)
        {
            if (const StairItem* st = findStair(mSel.id))
                drawWireBox3D(st->x, st->y, zBase, zBase + llmin(wallH, sf.heightM),
                              st->lengthM * 0.5f, st->widthM * 0.5f, st->yawDeg * DEG_TO_RAD, COL_GOLD, 0.12f, 2.f);
        }
        else if (mSel.kind == SelKind::Opening)
        {
            if (const WallOpening* op = findOpening(mSel.id))
            {
                F32 ang = 0.f, bestD = 0.85f;
                for (const auto& w : cf.walls)
                {
                    const SegDist sd = distToSeg(op->x, op->y, w.x0, w.y0, w.x1, w.y1);
                    if (sd.dist < bestD) { bestD = sd.dist; ang = std::atan2(w.y1 - w.y0, w.x1 - w.x0); }
                }
                const F32 z0 = zBase + llmin(op->sillM, wallH);
                const F32 z1 = llmax(z0 + 0.3f, zBase + llmin(wallH, op->sillM + op->heightM));
                drawWireBox3D(op->x, op->y, z0, z1, op->widthM * 0.5f + 0.08f, 0.22f, ang, COL_GOLD, 0.14f, 2.2f);
            }
        }
        else if (mSel.kind == SelKind::Divider)
        {
            if (const DividerWall* dv = findDivider(mSel.id))
            {
                const F32 L = std::hypot(dv->x1 - dv->x0, dv->y1 - dv->y0);
                if (L > 0.1f)
                    drawWireBox3D(0.5f * (dv->x0 + dv->x1), 0.5f * (dv->y0 + dv->y1), zBase, zBase + wallH,
                                  L * 0.5f, llmax(0.14f, dv->thicknessM * 0.7f), std::atan2(dv->y1 - dv->y0, dv->x1 - dv->x0), COL_GOLD, 0.1f, 2.f);
            }
        }
    }

    // Live 3D full-volume drop preview (works even on an empty plot)
    if (mDragMode == DragMode::ToolboxDrag && mDragHasDropTarget && mDragCardIdx >= 0 && mDragCardIdx < (S32)mCards.size())
    {
        const PaletteCard& dc = mCards[mDragCardIdx];
        F32 cxW = 0.f, cyW = 0.f, hx = 0.f, hy = 0.f, z0 = 0.f, z1 = 0.f, yawR = 0.f;
        bool valid = false;
        computeCardPreviewPose(dc, mDragDropWorld.mV[0], mDragDropWorld.mV[1], cxW, cyW, hx, hy, z0, z1, yawR, valid);
        if (valid)
        {
            drawWireBox3D(cxW, cyW, z0, z1, hx, hy, yawR, COL_GOLD, 0.26f, 2.f);
        }
    }

    // Subtle badge in top-left of 3D pane
    unbindTex();
    fillRect((F32)vp.mLeft + 8.f, (F32)vp.mTop - 24.f, (F32)vp.mLeft + 114.f, (F32)vp.mTop - 6.f, rgb(22, 30, 42, 0.78f));
    LLFontGL::getFontSansSerifSmall()->renderUTF8(
        std::string(mDollhouse ? "Live 3D Dollhouse" : "Live 3D Full Roof"),
        0, (F32)vp.mLeft + 61.f, (F32)vp.mTop - 15.f, LLColor4::white, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);

    if (mViewMode == ViewMode::Only3D)
    {
        drawQuickBar(vp);
    }
}

void WolfFloorPlanCanvas::drawDragGhost()
{
    if (mDragCardIdx < 0 || mDragCardIdx >= (S32)mCards.size()) return;
    const PaletteCard& c = mCards[mDragCardIdx];
    const Layout lay = computeLayout();
    if (mDragHasDropTarget && lay.view2D.getWidth() > 2 && lay.view2D.pointInRect(mLastMouseX, mLastMouseY))
    {
        F32 cx = 0.f, cy = 0.f, hx = 0.f, hy = 0.f, z0 = 0.f, z1 = 0.f, yawR = 0.f;
        bool valid = false;
        computeCardPreviewPose(c, mDragDropWorld.mV[0], mDragDropWorld.mV[1], cx, cy, hx, hy, z0, z1, yawR, valid);
        if (valid) return;
    }
    const LLRect bounds = getLocalRect();
    const F32 pillW = 112.f, pillH = 22.f;
    const F32 x0 = clampf((F32)mLastMouseX + 14.f, (F32)bounds.mLeft + 2.f, llmax((F32)bounds.mLeft + 2.f, (F32)bounds.mRight - pillW - 2.f));
    const F32 y1 = clampf((F32)mLastMouseY - 14.f, (F32)bounds.mBottom + pillH + 2.f, (F32)bounds.mTop - 2.f);
    const F32 y0 = y1 - pillH;
    const LLColor4 sw = hexToColor(c.swatch, COL_ACCENT);
    unbindTex();
    fillRect(x0, y0, x0 + pillW, y1, rgb(22, 28, 36, 0.92f));
    fillRect(x0, y0, x0 + 5.f, y1, sw);
    strokeRect(x0, y0, x0 + pillW, y1, 1.5f, COL_GOLD);
    LLFontGL::getFontSansSerifSmallBold()->renderUTF8(
        c.label, 0, x0 + 10.f, 0.5f * (y0 + y1), LLColor4::white, LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
}

// ─── Hit Testing & Snap Helpers ───

S32 WolfFloorPlanCanvas::hitToolboxTab(const LLRect& tb, S32 x, S32 y) const
{
    if (y < tb.mTop - HEADER_H || y > tb.mTop) return -1;
    const S32 tabW = llmax(1, tb.getWidth() / 5);
    return llclamp((x - tb.mLeft) / tabW, 0, 4);
}

S32 WolfFloorPlanCanvas::hitPaletteCard(const LLRect& tb, S32 x, S32 y) const
{
    if (x < tb.mLeft + 4 || x > tb.mRight - 4 || y > tb.mTop - HEADER_H - 18 || y < tb.mBottom) return -1;
    const F32 halfGap = (F32)CARD_GAP * 0.5f;
    F32 cy = (F32)(tb.mTop - HEADER_H - 22) + mToolboxScroll;
    for (size_t i = 0; i < mCards.size(); ++i)
    {
        if (mCards[i].tab != mTab) continue;
        if ((F32)y <= cy + halfGap && (F32)y >= cy - (F32)CARD_H - halfGap) return (S32)i;
        cy -= (F32)(CARD_H + CARD_GAP);
    }
    return -1;
}

S32 WolfFloorPlanCanvas::hitResizeHandle(const LLRect& vp, const RoomBlock& rb, S32 sx, S32 sy) const
{
    const LLVector2 a = worldToScreen(vp, llmin(rb.x0, rb.x1), llmin(rb.y0, rb.y1));
    const LLVector2 b = worldToScreen(vp, llmax(rb.x0, rb.x1), llmax(rb.y0, rb.y1));
    const F32 px = (F32)sx, py = (F32)sy;
    const F32 hr = 9.f;
    // Corners first (4=SW,5=SE,6=NW,7=NE)
    if (std::hypot(px - a.mV[0], py - a.mV[1]) <= hr) return 4;
    if (std::hypot(px - b.mV[0], py - a.mV[1]) <= hr) return 5;
    if (std::hypot(px - a.mV[0], py - b.mV[1]) <= hr) return 6;
    if (std::hypot(px - b.mV[0], py - b.mV[1]) <= hr) return 7;
    // Edges (0=W,1=E,2=S,3=N)
    if (std::fabs(px - a.mV[0]) <= 8.f && py >= a.mV[1] && py <= b.mV[1]) return 0;
    if (std::fabs(px - b.mV[0]) <= 8.f && py >= a.mV[1] && py <= b.mV[1]) return 1;
    if (std::fabs(py - a.mV[1]) <= 8.f && px >= a.mV[0] && px <= b.mV[0]) return 2;
    if (std::fabs(py - b.mV[1]) <= 8.f && px >= a.mV[0] && px <= b.mV[0]) return 3;
    return -1;
}

S32 WolfFloorPlanCanvas::hitOBBResizeHandle(const LLRect& vp, F32 cx, F32 cy, F32 hxM, F32 hyM, F32 yawDeg, S32 sx, S32 sy) const
{
    const LLVector2 sc = worldToScreen(vp, cx, cy);
    const F32 hx = hxM * mZoom, hy = hyM * mZoom;
    const F32 rad = yawDeg * DEG_TO_RAD;
    const F32 ca = std::cos(rad), sa = std::sin(rad);
    auto pt = [&](F32 lx, F32 ly) { return LLVector2(sc.mV[0] + lx * ca - ly * sa, sc.mV[1] + lx * sa + ly * ca); };
    const F32 px = (F32)sx, py = (F32)sy;
    const F32 hr = 10.f;
    // Corners first (4=SW, 5=SE, 6=NW, 7=NE)
    if (std::hypot(px - pt(-hx, -hy).mV[0], py - pt(-hx, -hy).mV[1]) <= hr) return 4;
    if (std::hypot(px - pt(hx, -hy).mV[0],  py - pt(hx, -hy).mV[1])  <= hr) return 5;
    if (std::hypot(px - pt(-hx, hy).mV[0],  py - pt(-hx, hy).mV[1])  <= hr) return 6;
    if (std::hypot(px - pt(hx, hy).mV[0],   py - pt(hx, hy).mV[1])   <= hr) return 7;
    // Mid-edges (0=W, 1=E, 2=S, 3=N)
    if (std::hypot(px - pt(-hx, 0.f).mV[0], py - pt(-hx, 0.f).mV[1]) <= hr) return 0;
    if (std::hypot(px - pt(hx, 0.f).mV[0],  py - pt(hx, 0.f).mV[1])  <= hr) return 1;
    if (std::hypot(px - pt(0.f, -hy).mV[0], py - pt(0.f, -hy).mV[1]) <= hr) return 2;
    if (std::hypot(px - pt(0.f, hy).mV[0],  py - pt(0.f, hy).mV[1])  <= hr) return 3;
    return -1;
}

bool WolfFloorPlanCanvas::hitOBBRotateHandle(const LLRect& vp, F32 cx, F32 cy, F32 hxM, F32 hyM, F32 yawDeg, bool alongX, S32 sx, S32 sy) const
{
    const LLVector2 sc = worldToScreen(vp, cx, cy);
    const F32 rad = yawDeg * DEG_TO_RAD;
    const F32 ca = std::cos(rad), sa = std::sin(rad);
    auto pt = [&](F32 lx, F32 ly) { return LLVector2(sc.mV[0] + lx * ca - ly * sa, sc.mV[1] + lx * sa + ly * ca); };
    const F32 stem = 24.f;
    const LLVector2 tip = alongX ? pt(hxM * mZoom + stem, 0.f) : pt(0.f, hyM * mZoom + stem);
    return std::hypot((F32)sx - tip.mV[0], (F32)sy - tip.mV[1]) <= 11.f;
}

S32 WolfFloorPlanCanvas::hitDividerEndpoint(const LLRect& vp, const DividerWall& dv, S32 sx, S32 sy) const
{
    const LLVector2 p0 = worldToScreen(vp, dv.x0, dv.y0);
    const LLVector2 p1 = worldToScreen(vp, dv.x1, dv.y1);
    if (std::hypot((F32)sx - p0.mV[0], (F32)sy - p0.mV[1]) <= 9.f) return 0;
    if (std::hypot((F32)sx - p1.mV[0], (F32)sy - p1.mV[1]) <= 9.f) return 1;
    return -1;
}

WolfFloorPlanCanvas::Selection WolfFloorPlanCanvas::hitTest2D(const LLRect& vp, S32 sx, S32 sy) const
{
    const StudioFloor* fl = currentFloor();
    if (!fl) return {};
    const LLVector2 w = screenToWorld(vp, sx, sy);

    // Openings first (highest priority on walls)
    for (S32 i = (S32)fl->openings.size() - 1; i >= 0; --i)
    {
        const auto& op = fl->openings[i];
        if (std::hypot(w.mV[0] - op.x, w.mV[1] - op.y) <= llmax(0.55f, op.widthM * 0.55f))
            return { SelKind::Opening, op.id };
    }
    // Components (local rotated footprint matching drawn 2D/3D size)
    const F32 minCompR = 10.f / llmax(mZoom, 1.f);
    for (S32 i = (S32)fl->components.size() - 1; i >= 0; --i)
    {
        const auto& c = fl->components[i];
        F32 hx = 0.6f, hy = 0.6f, ch = 1.4f;
        componentInstanceHalfExtents(c, hx, hy, ch);
        const F32 rad = -c.yawDeg * DEG_TO_RAD;
        const F32 dx = w.mV[0] - c.x, dy = w.mV[1] - c.y;
        const F32 lx = dx * std::cos(rad) - dy * std::sin(rad);
        const F32 ly = dx * std::sin(rad) + dy * std::cos(rad);
        if (std::fabs(lx) <= llmax(hx, minCompR) && std::fabs(ly) <= llmax(hy, minCompR))
            return { SelKind::Component, c.id };
    }
    // Stairs (true geometry: circular for spiral_stair, selHX/selHY for L/U/straight)
    for (S32 i = (S32)fl->stairs.size() - 1; i >= 0; --i)
    {
        const auto& st = fl->stairs[i];
        const StairGeom2D sg = stairBodyBoxesAndSamples(st.kind, st.x, st.y, st.widthM, st.lengthM, st.yawDeg, 0.f);
        if (st.kind == "spiral_stair")
        {
            if (std::hypot(w.mV[0] - st.x, w.mV[1] - st.y) <= sg.rad + 0.15f)
                return { SelKind::Stair, st.id };
            continue;
        }
        const F32 rad = -st.yawDeg * DEG_TO_RAD;
        const F32 dx = w.mV[0] - st.x, dy = w.mV[1] - st.y;
        const F32 lx = dx * std::cos(rad) - dy * std::sin(rad);
        const F32 ly = dx * std::sin(rad) + dy * std::cos(rad);
        if (std::fabs(lx) <= sg.selHX + 0.15f && std::fabs(ly) <= sg.selHY + 0.15f)
            return { SelKind::Stair, st.id };
    }
    // Divider walls
    for (S32 i = (S32)fl->dividers.size() - 1; i >= 0; --i)
    {
        const auto& dv = fl->dividers[i];
        if (distToSeg(w.mV[0], w.mV[1], dv.x0, dv.y0, dv.x1, dv.y1).dist <= 0.4f)
            return { SelKind::Divider, dv.id };
    }
    // Decks/balconies before rooms so interior mezzanine balconies are always clickable
    for (S32 pass = 0; pass < 2; ++pass)
    {
        for (S32 i = (S32)fl->rooms.size() - 1; i >= 0; --i)
        {
            const auto& rb = fl->rooms[i];
            if ((pass == 0) != (rb.kind == "deck")) continue;
            if (w.mV[0] >= llmin(rb.x0, rb.x1) && w.mV[0] <= llmax(rb.x0, rb.x1) &&
                w.mV[1] >= llmin(rb.y0, rb.y1) && w.mV[1] <= llmax(rb.y0, rb.y1))
                return { SelKind::RoomBlock, rb.id };
        }
    }
    return {};
}

bool WolfFloorPlanCanvas::snapEdge(const StudioFloor& fl, const std::string& excludeId, bool vertical, F32 val, F32& outVal) const
{
    F32 bestDist = SNAP_MAGNET_M;
    F32 best = val;
    bool hit = false;
    for (const auto& r : fl.rooms)
    {
        if (r.id == excludeId) continue;
        const F32 c0 = vertical ? r.x0 : r.y0;
        const F32 c1 = vertical ? r.x1 : r.y1;
        if (std::fabs(val - c0) < bestDist) { bestDist = std::fabs(val - c0); best = c0; hit = true; }
        if (std::fabs(val - c1) < bestDist) { bestDist = std::fabs(val - c1); best = c1; hit = true; }
    }
    outVal = hit ? best : q05(val);
    return hit;
}

void WolfFloorPlanCanvas::clampOpeningToNearestWall(WallOpening& op, const StudioFloor& fl) const
{
    const CompiledFloor cf = compileFloor(fl);
    F32 bestD = 999.f;
    F32 bx = op.x, by = op.y;
    for (const auto& w : cf.walls)
    {
        const SegDist d = distToSeg(op.x, op.y, w.x0, w.y0, w.x1, w.y1);
        if (d.dist < bestD)
        {
            bestD = d.dist;
            bx = r2(d.x);
            by = r2(d.y);
        }
    }
    if (bestD < 6.5f) { op.x = bx; op.y = by; }
}

void WolfFloorPlanCanvas::moveHostedOpenings(const StudioFloor& fl, const RoomBlock& before, const RoomBlock& after)
{
    StudioFloor* mutFl = currentFloor();
    if (!mutFl) return;
    (void)fl;
    const F32 bx0 = llmin(before.x0, before.x1), bx1 = llmax(before.x0, before.x1);
    const F32 by0 = llmin(before.y0, before.y1), by1 = llmax(before.y0, before.y1);
    const F32 ax0 = llmin(after.x0, after.x1), ax1 = llmax(after.x0, after.x1);
    const F32 ay0 = llmin(after.y0, after.y1), ay1 = llmax(after.y0, after.y1);
    for (auto& op : mutFl->openings)
    {
        if (std::fabs(op.y - by0) < 0.14f && op.x >= bx0 - 0.1f && op.x <= bx1 + 0.1f) op.y = ay0;
        else if (std::fabs(op.y - by1) < 0.14f && op.x >= bx0 - 0.1f && op.x <= bx1 + 0.1f) op.y = ay1;
        else if (std::fabs(op.x - bx0) < 0.14f && op.y >= by0 - 0.1f && op.y <= by1 + 0.1f) op.x = ax0;
        else if (std::fabs(op.x - bx1) < 0.14f && op.y >= by0 - 0.1f && op.y <= by1 + 0.1f) op.x = ax1;
    }
}

void WolfFloorPlanCanvas::placeCardAt(const PaletteCard& card, F32 wx, F32 wy)
{
    if (card.kind == "theme")
    {
        applyTheme(card.themeIdx);
        return;
    }
    StudioFloor* fl = currentFloor();
    if (!fl) return;
    if (card.kind == "door" || card.kind == "window")
    {
        const CompiledFloor cf = compileFloor(*fl);
        if (cf.walls.empty())
        {
            emitStatus("Add a room first, then drop doors or windows onto a wall.", true);
            return;
        }
        F32 bestD = 999.f;
        for (const auto& w : cf.walls)
        {
            bestD = llmin(bestD, distToSeg(wx, wy, w.x0, w.y0, w.x1, w.y1).dist);
        }
        if (bestD > 6.0f)
        {
            emitStatus("Drop doors and windows onto a room wall.", true);
            return;
        }
    }
    pushUndoSnapshot();

    if (card.kind == "room" || card.kind == "lwing" || card.kind == "deck")
    {
        RoomBlock rb;
        rb.id = nextId("b");
        rb.kind = (card.kind == "deck") ? "deck" : "room";
        rb.label = (card.kind == "lwing") ? "Open Wing" : card.label;
        rb.floorMat = card.floorMat.empty() ? "floorboards" : card.floorMat;
        rb.floorColor = card.swatch;
        if (card.label == "Bathroom") { rb.floorColor = "#dce2e6"; rb.wallMat = "render"; rb.wallColor = "#e8eef2"; }
        else if (card.label == "Auditorium") { rb.floorColor = "#7b4338"; rb.wallMat = "wood_dark"; rb.wallColor = "#684232"; }
        else if (card.label == "Stage House") { rb.floorColor = "#4f3a2c"; rb.wallMat = "plaster_in"; rb.wallColor = "#2c282b"; }
        else if (card.label == "Foyer / Lobby") { rb.floorColor = "#dad2c4"; rb.wallMat = "plaster_in"; rb.wallColor = "#efe8dc"; }
        else if (card.label == "Open Office") { rb.floorColor = "#c6c9ce"; rb.wallMat = "plaster_in"; rb.wallColor = "#f2f3f5"; }
        else if (card.label == "Boardroom") { rb.floorColor = "#b08b63"; rb.wallMat = "plaster_in"; rb.wallColor = "#f0f1f3"; }
        else if (card.label == "Reception") { rb.floorColor = "#d6d8dc"; rb.wallMat = "stone_panel"; rb.wallColor = "#e4e6ea"; }
        else if (card.label == "Factory Floor") { rb.floorColor = "#9fa3a8"; rb.wallMat = "concrete"; rb.wallColor = "#b5b8bc"; }
        else if (card.label == "Warehouse Bay") { rb.floorColor = "#90949a"; rb.wallMat = "concrete"; rb.wallColor = "#b0b4b8"; }
        else if (card.label == "Loading Bay") { rb.floorColor = "#868b92"; rb.wallMat = "concrete"; rb.wallColor = "#a8acb2"; }
        else if (card.label == "Command Bridge") { rb.floorColor = "#6f7a86"; rb.wallMat = "metal_brushed"; rb.wallColor = "#b4bec8"; }
        else if (card.label == "Hangar Bay") { rb.floorColor = "#5c646e"; rb.wallMat = "zinc"; rb.wallColor = "#84909c"; }
        else if (card.label == "Habitat Wing") { rb.floorColor = "#9ca6b0"; rb.wallMat = "metal_brushed"; rb.wallColor = "#c0cad2"; }
        else if (card.label == "Airlock Module") { rb.floorColor = "#7e8690"; rb.wallMat = "lead"; rb.wallColor = "#6e7680"; }
        rb.railing = card.railing.empty() ? "wood" : card.railing;
        F32 cx = q05(wx), cy = q05(wy);
        F32 x0 = cx - card.w * 0.5f, x1 = cx + card.w * 0.5f;
        F32 y0 = cy - card.d * 0.5f, y1 = cy + card.d * 0.5f;
        F32 snapped = 0.f;
        if (snapEdge(*fl, "", true, x0, snapped)) { const F32 dx = snapped - x0; x0 += dx; x1 += dx; }
        else if (snapEdge(*fl, "", true, x1, snapped)) { const F32 dx = snapped - x1; x0 += dx; x1 += dx; }
        if (snapEdge(*fl, "", false, y0, snapped)) { const F32 dy = snapped - y0; y0 += dy; y1 += dy; }
        else if (snapEdge(*fl, "", false, y1, snapped)) { const F32 dy = snapped - y1; y0 += dy; y1 += dy; }
        rb.x0 = clampf(r2(x0), -MAX_COORD_M, MAX_COORD_M);
        rb.y0 = clampf(r2(y0), -MAX_COORD_M, MAX_COORD_M);
        rb.x1 = clampf(r2(x1), -MAX_COORD_M, MAX_COORD_M);
        rb.y1 = clampf(r2(y1), -MAX_COORD_M, MAX_COORD_M);
        if (card.kind == "lwing")
        {
            for (auto& existing : fl->rooms)
            {
                if (existing.kind == "room")
                {
                    if (existing.mergeGroup.empty()) existing.mergeGroup = nextId("g");
                    rb.mergeGroup = existing.mergeGroup;
                    break;
                }
            }
        }
        fl->rooms.push_back(rb);
        if (rb.kind == "room" && mFloorIdx > 0 && mPlan.floors.size() >= 2 && mPlan.optTeleporters)
        {
            ensureFloorTeleporters();
        }
        recomputeCompiled();
        S32 moved = 0;
        if (mFloorIdx > 0) moved = deconflictFloorObstacles(mFloorIdx - 1);
        mSel = { SelKind::RoomBlock, rb.id };
        emitStatus(moved > 0
            ? llformat("Placed %s (moved %d stair/item(s) on floor below clear of walls).", rb.label.c_str(), moved)
            : ("Placed " + rb.label + " (drag edges to resize)."));
    }
    else if (card.kind == "divider")
    {
        DividerWall dv;
        dv.id = nextId("d");
        dv.x0 = q05(wx - card.w * 0.5f); dv.y0 = q05(wy);
        dv.x1 = q05(wx + card.w * 0.5f); dv.y1 = q05(wy);
        fl->dividers.push_back(dv);
        recomputeCompiled();
        S32 moved = deconflictFloorObstacles(mFloorIdx);
        if (mFloorIdx > 0) moved += deconflictFloorObstacles(mFloorIdx - 1);
        mSel = { SelKind::Divider, dv.id };
        emitStatus(moved > 0
            ? llformat("Placed interior divider wall (moved %d item(s) clear of wall).", moved)
            : "Placed interior divider wall.");
    }
    else if (card.kind == "door" || card.kind == "window")
    {
        WallOpening op;
        op.id = nextId("o");
        op.kind = card.subId;
        op.x = r2(wx); op.y = r2(wy);
        op.widthM = card.w; op.heightM = card.d;
        for (const auto& sp : mOpeningSpecs)
        {
            if (sp.id == card.subId) { op.sillM = sp.sillM; break; }
        }
        op.mat = (card.kind == "door") ? "door_panelled" : "paint";
        op.color = (card.kind == "door") ? "#6e4e35" : "#ece9e2";
        clampOpeningToNearestWall(op, *fl);
        fl->openings.push_back(op);
        S32 moved = 0;
        if (card.kind == "door")
        {
            recomputeCompiled();
            moved = deconflictFloorObstacles(mFloorIdx);
            if (mFloorIdx > 0) moved += deconflictFloorObstacles(mFloorIdx - 1);
        }
        mSel = { SelKind::Opening, op.id };
        emitStatus(moved > 0
            ? llformat("Placed %s on nearest wall (moved %d item(s) clear of doorway).", card.label.c_str(), moved)
            : ("Placed " + card.label + " on nearest wall."));
    }
    else if (card.kind == "stair")
    {
        F32 shx = 0.f, shy = 0.f, bhx = 0.f, bhy = 0.f;
        stairHalfExtents(card.subId, card.w, card.d, 1, shx, shy);
        stairHalfExtents(card.subId, card.w, card.d, 0, bhx, bhy);
        F32 nx = r2(q05(wx)), ny = r2(q05(wy));
        S32 targetFloorIdx = mFloorIdx;
        bool relocatedDown = false;
        const bool isTopFloor = (mFloorIdx + 1 == (S32)mPlan.floors.size());
        bool nearTopMezz = false;
        for (const auto& dk : fl->rooms)
        {
            if (!isInteriorMezzanineDeck(*fl, mFloorIdx, dk)) continue;
            const F32 dx0 = llmin(dk.x0, dk.x1), dx1 = llmax(dk.x0, dk.x1);
            const F32 dy0 = llmin(dk.y0, dk.y1), dy1 = llmax(dk.y0, dk.y1);
            if (nx >= dx0 - 4.0f && nx <= dx1 + 4.0f && ny >= dy0 - 4.0f && ny <= dy1 + 4.0f)
            { nearTopMezz = true; break; }
        }
        if (isTopFloor && mPlan.floors.size() >= 2 && !nearTopMezz && !mPlan.floors[mFloorIdx - 1].rooms.empty())
        {
            targetFloorIdx = mFloorIdx - 1;
            relocatedDown = true;
        }
        bool nudged = false;
        F32 nyaw = 0.f;
        if (!resolveClearPose(targetFloorIdx, nx, ny, shx, shy, bhx, bhy, 0.f, false, true, "__new__", nx, ny, nudged, card.subId, card.w, card.d, &nyaw))
        {
            mUndoStack.pop_back();
            emitStatus("Cannot place stairs here — it would block a doorway or stairwell.", true);
            return;
        }
        StairItem st;
        st.id = nextId("s");
        st.kind = card.subId;
        st.x = nx; st.y = ny; st.yawDeg = nyaw;
        st.widthM = card.w; st.lengthM = card.d;
        mPlan.floors[targetFloorIdx].stairs.push_back(st);
        if (targetFloorIdx + 1 < (S32)mPlan.floors.size())
            deconflictFloorObstacles(targetFloorIdx + 1);
        mFloorIdx = targetFloorIdx;
        mSel = { SelKind::Stair, st.id };
        if (relocatedDown)
        {
            emitStatus(llformat("Placed %s on L%d climbing UP to L%d (stairwell cut in L%d)%s.",
                                card.label.c_str(), targetFloorIdx, targetFloorIdx + 1, targetFloorIdx + 1,
                                nudged ? " — moved clear of doorway" : ""));
        }
        else if (isTopFloor && mPlan.floors.size() == 1 && !nearTopMezz)
        {
            emitStatus("Placed " + card.label + " on L0 — click '+ Floor' to add L1 above these stairs.");
        }
        else
        {
            emitStatus(nudged ? ("Placed " + card.label + " (moved clear of doorway / stairwell).") : ("Placed " + card.label + "."));
        }
    }
    else if (card.kind == "comp")
    {
        F32 nx = r2(q05(wx)), ny = r2(q05(wy)), cYaw = 0.f;
        snapTurretToCorner(fl, card.subId, nx, ny);
        bool nudged = false;
        if (card.subId == "floor_teleporter")
        {
            snapTeleporterToWall(mFloorIdx, wx, wy, nx, ny, cYaw);
        }
        else if (card.subId != "ceiling_light")
        {
            F32 hx = 0.f, hy = 0.f, ch = 1.4f;
            componentHalfExtents(card.subId, hx, hy, ch);
            const bool isLantern = isExteriorOkComp(card.subId);
            if (!resolveClearPose(mFloorIdx, nx, ny, hx, hy, hx, hy, 0.f, isLantern, !isLantern, std::string(), nx, ny, nudged))
            {
                mUndoStack.pop_back();
                emitStatus("Cannot place " + card.label + " here — it would block a doorway or stairwell.", true);
                return;
            }
        }
        const CompSpec cs = componentSpec(card.subId);
        CompItem c;
        c.id = nextId("c");
        c.kind = card.subId;
        c.x = nx; c.y = ny; c.yawDeg = cYaw;
        c.widthM = cs.defW;
        c.depthM = cs.defD;
        if (c.kind == "stage_platform" || c.kind == "seating_tier" || c.kind == "meeting_table") c.mat = "wood_dark";
        else if (c.kind == "desk_cluster") c.mat = "wood_light";
        else if (c.kind == "storage_rack" || c.kind == "console_bank" || c.kind == "reactor_core" || c.kind == "floor_teleporter") c.mat = "metal_brushed";
        else if (c.kind == "fireplace" || c.kind == "column" || c.kind == "round_turret" || c.kind == "spire_turret" || c.kind == "fort_curtain") c.mat = "dressed_stone";
        else c.mat = "iron";
        c.color = card.swatch;
        fl->components.push_back(c);
        if (c.kind == "floor_teleporter")
        {
            mPlan.optTeleporters = true;
        }
        mSel = { SelKind::Component, c.id };
        emitStatus(nudged ? ("Placed " + card.label + " (moved clear of doorway / stairwell).") : ("Placed " + card.label + "."));
    }
    notifyChanged(true);
}

void WolfFloorPlanCanvas::quickPlaceCard(const PaletteCard& card)
{
    if (card.kind == "theme")
    {
        applyTheme(card.themeIdx);
        return;
    }
    StudioFloor* fl = currentFloor();
    if (!fl) return;

    if (card.kind == "room" || card.kind == "lwing" || card.kind == "deck")
    {
        if (fl->rooms.empty())
        {
            placeCardAt(card, 0.f, 0.f);
            return;
        }
        F32 maxX = -F32_MAX, minY = F32_MAX, refCY = 0.f;
        for (const auto& r : fl->rooms)
        {
            const F32 rx1 = llmax(r.x0, r.x1);
            if (rx1 > maxX)
            {
                maxX = rx1;
                refCY = 0.5f * (r.y0 + r.y1);
            }
            minY = llmin(minY, llmin(r.y0, r.y1));
        }
        F32 px = maxX + card.w * 0.5f;
        F32 py = refCY;
        if (px + card.w * 0.5f > MAX_COORD_M)
        {
            px = 0.f;
            py = clampf(minY - card.d * 0.5f, -MAX_COORD_M + card.d * 0.5f, MAX_COORD_M);
        }
        placeCardAt(card, px, py);
        return;
    }

    if (card.kind == "door" || card.kind == "window")
    {
        if (mFloorIdx >= 0 && mFloorIdx < (S32)mCompiled.size() && !mCompiled[mFloorIdx].walls.empty())
        {
            const auto& walls = mCompiled[mFloorIdx].walls;
            const CompiledWall* bestExt = nullptr;
            const CompiledWall* bestAny = nullptr;
            F32 bestExtLen = 0.f, bestAnyLen = 0.f;
            for (const auto& w : walls)
            {
                const F32 L = std::hypot(w.x1 - w.x0, w.y1 - w.y0);
                if (L > bestAnyLen) { bestAnyLen = L; bestAny = &w; }
                if (w.exterior && L > bestExtLen) { bestExtLen = L; bestExt = &w; }
            }
            const CompiledWall* target = bestExt ? bestExt : bestAny;
            if (target)
            {
                placeCardAt(card, 0.5f * (target->x0 + target->x1), 0.5f * (target->y0 + target->y1));
                return;
            }
        }
        placeCardAt(card, mPanX, mPanY);
        return;
    }

    // stair / comp / divider: place at center of selected room, else first room, else pan center
    if (mSel.kind == SelKind::RoomBlock)
    {
        if (const RoomBlock* rb = findRoomBlock(mSel.id))
        {
            placeCardAt(card, 0.5f * (rb->x0 + rb->x1), 0.5f * (rb->y0 + rb->y1));
            return;
        }
    }
    if (!fl->rooms.empty())
    {
        const RoomBlock& rb = fl->rooms.front();
        placeCardAt(card, 0.5f * (rb.x0 + rb.x1), 0.5f * (rb.y0 + rb.y1));
        return;
    }
    placeCardAt(card, mPanX, mPanY);
}

// ─── Mouse & Keyboard Events ───

bool WolfFloorPlanCanvas::handleMouseDown(S32 x, S32 y, MASK mask)
{
    mLastMouseX = x; mLastMouseY = y;
    mDragStartX = x; mDragStartY = y;
    mDragMoved = false;
    mDragUndoSaved = false;
    mDragIn3D = false;
    mGuides.clear();
    gFocusMgr.setKeyboardFocus(this);
    const Layout lay = computeLayout();

    // Header bar pills
    if (lay.header.pointInRect(x, y))
    {
        if (mBtnSplit.pointInRect(x, y)) setViewMode(ViewMode::Split);
        else if (mBtn2D.pointInRect(x, y)) setViewMode(ViewMode::Only2D);
        else if (mBtn3D.pointInRect(x, y)) setViewMode(ViewMode::Only3D);
        else if (mBtnDollhouse.pointInRect(x, y)) setDollhouse(!mDollhouse);
        else if (mBtnGhost.pointInRect(x, y)) setShowGhost(!mShowGhost);
        else if (mBtnFit.pointInRect(x, y)) fitView();
        return true;
    }

    // Toolbox tabs / scrollbar / drag-and-drop cards
    if (lay.toolbox.pointInRect(x, y))
    {
        const S32 tabHit = hitToolboxTab(lay.toolbox, x, y);
        if (tabHit >= 0)
        {
            mTab = (ToolboxTab)tabHit;
            mToolboxScroll = 0.f;
            return true;
        }
        if (maxToolboxScroll() > 0.f && x >= lay.toolbox.mRight - 10 &&
            y <= lay.toolbox.mTop - HEADER_H - 18 && y >= lay.toolbox.mBottom)
        {
            mDragMode = DragMode::ToolboxScroll;
            mDragScrollStart = mToolboxScroll;
            gFocusMgr.setMouseCapture(this);
            return true;
        }
        const S32 ci = hitPaletteCard(lay.toolbox, x, y);
        if (ci >= 0)
        {
            mDragMode = DragMode::ToolboxDrag;
            mDragCardIdx = ci;
            mDragHasDropTarget = false;
            gFocusMgr.setMouseCapture(this);
            return true;
        }
        return true;
    }

    // 3D Viewport: pick & drag placed objects on left-click, orbit on sky/empty or Shift+drag
    if (lay.view3D.getWidth() > 2 && lay.view3D.pointInRect(x, y))
    {
        if (mViewMode == ViewMode::Only3D)
        {
            std::vector<QuickBtn> btns;
            buildQuickButtons(lay.view3D, btns);
            for (const auto& b : btns)
            {
                if (b.rect.pointInRect(x, y))
                {
                    if (b.action == "dup") duplicateSelected();
                    else if (b.action == "merge") toggleMergeSelected();
                    else if (b.action == "rail") cycleDeckRailing();
                    else if (b.action == "flip") flipOrRotateSelected();
                    else if (b.action == "rot180") rotateSelectedBy(180.f);
                    else if (b.action == "del") deleteSelected();
                    return true;
                }
            }
        }
        if ((mask & MASK_SHIFT) == 0)
        {
            LLVector3 hitPos;
            const Selection hit = hitTest3D(lay.view3D, x, y, hitPos);
            if (hit.kind != SelKind::Nothing)
            {
                mSel = hit;
                mDragIn3D = true;
                mDragPlaneZ = hitPos.mV[2];
                if (!screenToPlane3D(lay.view3D, x, y, mDragPlaneZ, mDragStartWorld))
                    mDragStartWorld.set(hitPos.mV[0], hitPos.mV[1]);
                if (hit.kind == SelKind::RoomBlock)
                {
                    if (const RoomBlock* rb = findRoomBlock(hit.id))
                    {
                        mDragMode = DragMode::MoveBlock;
                        mDragBeforeBlock = *rb;
                        mDragOrigX0 = rb->x0; mDragOrigY0 = rb->y0; mDragOrigX1 = rb->x1; mDragOrigY1 = rb->y1;
                    }
                }
                else if (hit.kind == SelKind::Opening)
                {
                    mDragMode = DragMode::MoveOpening;
                }
                else if (hit.kind == SelKind::Stair)
                {
                    if (const StairItem* st = findStair(hit.id)) { mDragOrigX0 = st->x; mDragOrigY0 = st->y; }
                    mDragMode = DragMode::MoveStair;
                }
                else if (hit.kind == SelKind::Component)
                {
                    if (const CompItem* c = findComponent(hit.id)) { mDragOrigX0 = c->x; mDragOrigY0 = c->y; }
                    mDragMode = DragMode::MoveComp;
                }
                else if (hit.kind == SelKind::Divider)
                {
                    if (const DividerWall* dv = findDivider(hit.id)) { mDragOrigX0 = dv->x0; mDragOrigY0 = dv->y0; mDragOrigX1 = dv->x1; mDragOrigY1 = dv->y1; }
                    mDragMode = DragMode::MoveDivider;
                }
                gFocusMgr.setMouseCapture(this);
                notifyChanged(false);
                return true;
            }
        }
        mDragMode = DragMode::Orbit3D;
        gFocusMgr.setMouseCapture(this);
        return true;
    }

    // 2D Stage
    if (lay.view2D.getWidth() > 2 && lay.view2D.pointInRect(x, y))
    {
        // Quick action pill bar
        std::vector<QuickBtn> btns;
        buildQuickButtons(lay.view2D, btns);
        for (const auto& b : btns)
        {
            if (b.rect.pointInRect(x, y))
            {
                if (b.action == "dup") duplicateSelected();
                else if (b.action == "merge") toggleMergeSelected();
                else if (b.action == "rail") cycleDeckRailing();
                else if (b.action == "flip") flipOrRotateSelected();
                else if (b.action == "rot180") rotateSelectedBy(180.f);
                else if (b.action == "del") deleteSelected();
                return true;
            }
        }

        const LLVector2 w = screenToWorld(lay.view2D, x, y);
        mDragStartWorld = w;

        // Rotation knob on selected Component or Stair (highest priority so drag rotates smoothly)
        if (mSel.kind == SelKind::Component)
        {
            if (const CompItem* c = findComponent(mSel.id))
            {
                if (c->kind != "ceiling_light" && c->kind != "floor_teleporter")
                {
                    F32 hx = 0.f, hy = 0.f, ch = 0.f;
                    componentInstanceHalfExtents(*c, hx, hy, ch);
                    if (hitOBBRotateHandle(lay.view2D, c->x, c->y, hx, hy, c->yawDeg, false, x, y))
                    {
                        mDragMode = DragMode::RotateComp;
                        mDragRotHoverDeg = c->yawDeg;
                        gFocusMgr.setMouseCapture(this);
                        return true;
                    }
                }
            }
        }
        else if (mSel.kind == SelKind::Stair)
        {
            if (const StairItem* st = findStair(mSel.id))
            {
                const StairGeom2D sg = stairBodyBoxesAndSamples(st->kind, st->x, st->y, st->widthM, st->lengthM, st->yawDeg, 0.f);
                if (hitOBBRotateHandle(lay.view2D, st->x, st->y, sg.selHX, sg.selHY, st->yawDeg, true, x, y))
                {
                    mDragMode = DragMode::RotateStair;
                    mDragRotHoverDeg = st->yawDeg;
                    gFocusMgr.setMouseCapture(this);
                    return true;
                }
            }
        }

        if (mSel.kind == SelKind::Divider)
        {
            if (const DividerWall* dv = findDivider(mSel.id))
            {
                const S32 ep = hitDividerEndpoint(lay.view2D, *dv, x, y);
                if (ep >= 0)
                {
                    mDragMode = DragMode::MoveDividerEnd;
                    mDragHandle = ep;
                    gFocusMgr.setMouseCapture(this);
                    return true;
                }
            }
        }

        const Selection hit = hitTest2D(lay.view2D, x, y);

        // Resize handles on selected RoomBlock must NOT block doors, windows, stairs, or components near walls
        if (mSel.kind == SelKind::RoomBlock &&
            hit.kind != SelKind::Opening && hit.kind != SelKind::Component && hit.kind != SelKind::Stair)
        {
            if (const RoomBlock* rb = findRoomBlock(mSel.id))
            {
                const S32 h = hitResizeHandle(lay.view2D, *rb, x, y);
                if (h >= 0)
                {
                    mDragMode = DragMode::ResizeBlock;
                    mDragHandle = h;
                    mDragBeforeBlock = *rb;
                    mDragOrigX0 = rb->x0; mDragOrigY0 = rb->y0; mDragOrigX1 = rb->x1; mDragOrigY1 = rb->y1;
                    gFocusMgr.setMouseCapture(this);
                    return true;
                }
            }
        }
        // Rotated 8-handle OBB resize for selected resizable Component or Stair (never shadow wall Openings)
        if (mSel.kind == SelKind::Component && hit.kind != SelKind::Opening)
        {
            if (const CompItem* c = findComponent(mSel.id))
            {
                if (componentIsResizable(c->kind))
                {
                    F32 hx = 0.f, hy = 0.f, ch = 0.f;
                    componentInstanceHalfExtents(*c, hx, hy, ch);
                    const S32 h = hitOBBResizeHandle(lay.view2D, c->x, c->y, hx, hy, c->yawDeg, x, y);
                    if (h >= 0)
                    {
                        mDragMode = DragMode::ResizeComp;
                        mDragHandle = h;
                        mDragOrigX0 = c->x; mDragOrigY0 = c->y;
                        mDragOrigX1 = hx * 2.f; mDragOrigY1 = hy * 2.f;
                        gFocusMgr.setMouseCapture(this);
                        return true;
                    }
                }
            }
        }
        else if (mSel.kind == SelKind::Stair && hit.kind != SelKind::Opening)
        {
            if (const StairItem* st = findStair(mSel.id))
            {
                const StairGeom2D sg = stairBodyBoxesAndSamples(st->kind, st->x, st->y, st->widthM, st->lengthM, st->yawDeg, 0.f);
                const S32 h = hitOBBResizeHandle(lay.view2D, st->x, st->y, sg.selHX, sg.selHY, st->yawDeg, x, y);
                if (h >= 0)
                {
                    mDragMode = DragMode::ResizeStair;
                    mDragHandle = h;
                    mDragOrigX0 = st->x; mDragOrigY0 = st->y;
                    mDragOrigX1 = sg.selHX * 2.f; mDragOrigY1 = sg.selHY * 2.f;
                    gFocusMgr.setMouseCapture(this);
                    return true;
                }
            }
        }

        mSel = hit;
        if (hit.kind == SelKind::RoomBlock)
        {
            if (const RoomBlock* rb = findRoomBlock(hit.id))
            {
                mDragMode = DragMode::MoveBlock;
                mDragBeforeBlock = *rb;
                mDragOrigX0 = rb->x0; mDragOrigY0 = rb->y0; mDragOrigX1 = rb->x1; mDragOrigY1 = rb->y1;
                gFocusMgr.setMouseCapture(this);
            }
        }
        else if (hit.kind == SelKind::Opening)
        {
            mDragMode = DragMode::MoveOpening;
            gFocusMgr.setMouseCapture(this);
        }
        else if (hit.kind == SelKind::Stair)
        {
            if (const StairItem* st = findStair(hit.id)) { mDragOrigX0 = st->x; mDragOrigY0 = st->y; }
            mDragMode = DragMode::MoveStair;
            gFocusMgr.setMouseCapture(this);
        }
        else if (hit.kind == SelKind::Component)
        {
            if (const CompItem* c = findComponent(hit.id)) { mDragOrigX0 = c->x; mDragOrigY0 = c->y; }
            mDragMode = DragMode::MoveComp;
            gFocusMgr.setMouseCapture(this);
        }
        else if (hit.kind == SelKind::Divider)
        {
            if (const DividerWall* dv = findDivider(hit.id)) { mDragOrigX0 = dv->x0; mDragOrigY0 = dv->y0; mDragOrigX1 = dv->x1; mDragOrigY1 = dv->y1; }
            mDragMode = DragMode::MoveDivider;
            gFocusMgr.setMouseCapture(this);
        }
        else
        {
            if (mFloorIdx > 0)
            {
                std::vector<KeepClearZone> kzs;
                collectKeepClearZones(mFloorIdx, kzs);
                for (const auto& kz : kzs)
                {
                    if (!kz.isDoor && obbOverlap2D(w.mV[0], w.mV[1], 0.05f, 0.05f, 0.f, kz.cx, kz.cy, kz.hx, kz.hy, kz.yawDeg))
                    {
                        emitStatus(llformat("Stairwell from L%d — switch to L%d to move or rotate these stairs.", mFloorIdx - 1, mFloorIdx - 1));
                        break;
                    }
                }
            }
            mDragMode = DragMode::Pan2D;
            mDragPanX = mPanX; mDragPanY = mPanY;
            gFocusMgr.setMouseCapture(this);
        }
        notifyChanged(false);
        return true;
    }
    return LLView::handleMouseDown(x, y, mask);
}

bool WolfFloorPlanCanvas::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    (void)mask;
    const Layout lay = computeLayout();
    if (lay.view3D.getWidth() > 2 && lay.view3D.pointInRect(x, y))
    {
        mDragMode = DragMode::Orbit3D;
        mLastMouseX = x; mLastMouseY = y;
        mDragStartX = x; mDragStartY = y;
        mDragMoved = false;
        gFocusMgr.setMouseCapture(this);
        return true;
    }
    if (lay.view2D.getWidth() > 2 && lay.view2D.pointInRect(x, y))
    {
        mDragMode = DragMode::Pan2D;
        mDragStartX = x; mDragStartY = y;
        mDragPanX = mPanX; mDragPanY = mPanY;
        mDragMoved = false;
        gFocusMgr.setMouseCapture(this);
        return true;
    }
    return LLView::handleRightMouseDown(x, y, mask);
}

bool WolfFloorPlanCanvas::handleRightMouseUp(S32 x, S32 y, MASK mask)
{
    if (gFocusMgr.getMouseCapture() == this) return handleMouseUp(x, y, mask);
    return LLView::handleRightMouseUp(x, y, mask);
}

bool WolfFloorPlanCanvas::handleMiddleMouseDown(S32 x, S32 y, MASK mask)
{
    return handleRightMouseDown(x, y, mask);
}

bool WolfFloorPlanCanvas::handleMiddleMouseUp(S32 x, S32 y, MASK mask)
{
    if (gFocusMgr.getMouseCapture() == this) return handleMouseUp(x, y, mask);
    return LLView::handleMiddleMouseUp(x, y, mask);
}

bool WolfFloorPlanCanvas::handleDoubleClick(S32 x, S32 y, MASK mask)
{
    return handleMouseDown(x, y, mask);
}

bool WolfFloorPlanCanvas::handleHover(S32 x, S32 y, MASK mask)
{
    const Layout lay = computeLayout();
    const S32 dxPx = x - mLastMouseX, dyPx = y - mLastMouseY;
    mLastMouseX = x; mLastMouseY = y;

    if (lay.view2D.getWidth() > 2 && lay.view2D.pointInRect(x, y))
    {
        mHoverWorld = screenToWorld(lay.view2D, x, y);
        mHoverSel = hitTest2D(lay.view2D, x, y);
    }
    else if (lay.view3D.getWidth() > 2 && lay.view3D.pointInRect(x, y))
    {
        LLVector3 hp;
        mHoverSel = hitTest3D(lay.view3D, x, y, hp);
        LLVector2 hw3;
        if (screenToWorld3D(lay.view3D, x, y, hw3)) mHoverWorld = hw3;
    }
    else
    {
        mHoverSel = Selection();
    }
    mHoverCard = lay.toolbox.pointInRect(x, y) ? hitPaletteCard(lay.toolbox, x, y) : -1;

    if (mDragMode == DragMode::Idle) return true;
    if (std::abs(x - mDragStartX) > 3 || std::abs(y - mDragStartY) > 3) mDragMoved = true;

    if (mDragMode == DragMode::ToolboxScroll)
    {
        const F32 maxSc = maxToolboxScroll();
        const F32 trackH = llmax(16.f, (F32)(lay.toolbox.mTop - HEADER_H - 22 - lay.toolbox.mBottom - 8));
        if (maxSc > 0.f)
            mToolboxScroll = clampf(mDragScrollStart - (F32)(y - mDragStartY) * (maxSc / trackH), 0.f, maxSc);
        return true;
    }
    if (mDragMode == DragMode::Orbit3D)
    {
        mYaw3D += (F32)dxPx * 0.01f;
        mPitch3D = clampf(mPitch3D - (F32)dyPx * 0.008f, 0.16f, 1.38f);
        return true;
    }
    if (mDragMode == DragMode::Pan2D)
    {
        mPanX = mDragPanX - (F32)(x - mDragStartX) / llmax(mZoom, 1.f);
        mPanY = mDragPanY - (F32)(y - mDragStartY) / llmax(mZoom, 1.f);
        return true;
    }
    if (mDragMode == DragMode::ToolboxDrag)
    {
        mDragHasDropTarget = computeDragDropTarget(lay, mDragCardIdx, x, y, mDragDropWorld);
        return true;
    }

    StudioFloor* fl = currentFloor();
    if (!fl) return true;
    LLVector2 w;
    if (mDragIn3D)
    {
        if (lay.view3D.getWidth() <= 2) return true;
        if (mDragMode == DragMode::MoveOpening)
        {
            if (!raycastWall3D(lay.view3D, x, y, w) && !screenToPlane3D(lay.view3D, x, y, mDragPlaneZ, w)) return true;
        }
        else if (!screenToPlane3D(lay.view3D, x, y, mDragPlaneZ, w)) return true;
    }
    else
    {
        if (lay.view2D.getWidth() <= 2) return true;
        w = screenToWorld(lay.view2D, x, y);
    }
    const F32 dwx = w.mV[0] - mDragStartWorld.mV[0];
    const F32 dwy = w.mV[1] - mDragStartWorld.mV[1];

    if (!mDragUndoSaved && mDragMoved)
    {
        pushUndoSnapshot();
        mDragUndoSaved = true;
    }

    mGuides.clear();
    if (mDragMode == DragMode::MoveBlock)
    {
        if (RoomBlock* rb = findRoomBlock(mSel.id))
        {
            const RoomBlock prev = *rb;
            const F32 rw = mDragOrigX1 - mDragOrigX0, rd = mDragOrigY1 - mDragOrigY0;
            F32 nx0 = mDragOrigX0 + dwx, nx1 = nx0 + rw;
            F32 ny0 = mDragOrigY0 + dwy, ny1 = ny0 + rd;
            F32 sn = 0.f;
            if (snapEdge(*fl, rb->id, true, nx0, sn)) { const F32 d = sn - nx0; nx0 += d; nx1 += d; mGuides.push_back({ true, sn }); }
            else if (snapEdge(*fl, rb->id, true, nx1, sn)) { const F32 d = sn - nx1; nx0 += d; nx1 += d; mGuides.push_back({ true, sn }); }
            if (snapEdge(*fl, rb->id, false, ny0, sn)) { const F32 d = sn - ny0; ny0 += d; ny1 += d; mGuides.push_back({ false, sn }); }
            else if (snapEdge(*fl, rb->id, false, ny1, sn)) { const F32 d = sn - ny1; ny0 += d; ny1 += d; mGuides.push_back({ false, sn }); }
            rb->x0 = clampf(r2(nx0), -MAX_COORD_M, MAX_COORD_M - rw);
            rb->x1 = r2(rb->x0 + rw);
            rb->y0 = clampf(r2(ny0), -MAX_COORD_M, MAX_COORD_M - rd);
            rb->y1 = r2(rb->y0 + rd);
            moveHostedOpenings(*fl, prev, *rb);
            recomputeCompiled();
        }
    }
    else if (mDragMode == DragMode::ResizeBlock)
    {
        if (RoomBlock* rb = findRoomBlock(mSel.id))
        {
            F32 x0 = mDragOrigX0, y0 = mDragOrigY0, x1 = mDragOrigX1, y1 = mDragOrigY1;
            F32 sn = 0.f;
            const bool mvW = (mDragHandle == 0 || mDragHandle == 4 || mDragHandle == 6);
            const bool mvE = (mDragHandle == 1 || mDragHandle == 5 || mDragHandle == 7);
            const bool mvS = (mDragHandle == 2 || mDragHandle == 4 || mDragHandle == 5);
            const bool mvN = (mDragHandle == 3 || mDragHandle == 6 || mDragHandle == 7);
            if (mvW) { if (snapEdge(*fl, rb->id, true, w.mV[0], sn)) mGuides.push_back({ true, sn }); x0 = llmin(sn, x1 - MIN_ROOM_M); }
            if (mvE) { if (snapEdge(*fl, rb->id, true, w.mV[0], sn)) mGuides.push_back({ true, sn }); x1 = llmax(sn, x0 + MIN_ROOM_M); }
            if (mvS) { if (snapEdge(*fl, rb->id, false, w.mV[1], sn)) mGuides.push_back({ false, sn }); y0 = llmin(sn, y1 - MIN_ROOM_M); }
            if (mvN) { if (snapEdge(*fl, rb->id, false, w.mV[1], sn)) mGuides.push_back({ false, sn }); y1 = llmax(sn, y0 + MIN_ROOM_M); }
            const RoomBlock prev = *rb;
            rb->x0 = clampf(r2(x0), -MAX_COORD_M, MAX_COORD_M);
            rb->y0 = clampf(r2(y0), -MAX_COORD_M, MAX_COORD_M);
            rb->x1 = clampf(r2(x1), -MAX_COORD_M, MAX_COORD_M);
            rb->y1 = clampf(r2(y1), -MAX_COORD_M, MAX_COORD_M);
            moveHostedOpenings(*fl, prev, *rb);
            recomputeCompiled();
        }
    }
    else if (mDragMode == DragMode::MoveOpening)
    {
        if (WallOpening* op = findOpening(mSel.id))
        {
            op->x = r2(w.mV[0]); op->y = r2(w.mV[1]);
            clampOpeningToNearestWall(*op, *fl);
            recomputeCompiled();
        }
    }
    else if (mDragMode == DragMode::MoveStair)
    {
        if (StairItem* st = findStair(mSel.id))
        {
            F32 shx = 0.f, shy = 0.f, bhx = 0.f, bhy = 0.f;
            stairHalfExtents(st->kind, st->widthM, st->lengthM, 1, shx, shy);
            stairHalfExtents(st->kind, st->widthM, st->lengthM, 0, bhx, bhy);
            F32 nx = r2(q05(mDragOrigX0 + dwx)), ny = r2(q05(mDragOrigY0 + dwy));
            bool nudged = false;
            if (resolveClearPose(mFloorIdx, nx, ny, shx, shy, bhx, bhy, st->yawDeg, false, true, st->id, nx, ny, nudged, st->kind, st->widthM, st->lengthM))
            {
                st->x = nx; st->y = ny;
                mDirty3D = true;
            }
        }
    }
    else if (mDragMode == DragMode::MoveComp)
    {
        if (CompItem* c = findComponent(mSel.id))
        {
            F32 nx = r2(q05(mDragOrigX0 + dwx)), ny = r2(q05(mDragOrigY0 + dwy));
            snapTurretToCorner(fl, c->kind, nx, ny);
            if (c->kind == "ceiling_light")
            {
                c->x = nx; c->y = ny;
                mDirty3D = true;
            }
            else if (c->kind == "floor_teleporter")
            {
                F32 sx = nx, sy = ny, syaw = c->yawDeg;
                if (snapTeleporterToWall(mFloorIdx, mDragOrigX0 + dwx, mDragOrigY0 + dwy, sx, sy, syaw))
                {
                    c->x = sx; c->y = sy; c->yawDeg = syaw;
                    mDirty3D = true;
                }
            }
            else
            {
                F32 hx = 0.f, hy = 0.f, ch = 1.4f;
                componentInstanceHalfExtents(*c, hx, hy, ch);
                const bool isLantern = isExteriorOkComp(c->kind);
                bool nudged = false;
                if (resolveClearPose(mFloorIdx, nx, ny, hx, hy, hx, hy, c->yawDeg, isLantern, !isLantern, std::string(), nx, ny, nudged))
                {
                    c->x = nx; c->y = ny;
                    mDirty3D = true;
                }
            }
        }
    }
    else if (mDragMode == DragMode::ResizeComp)
    {
        if (CompItem* c = findComponent(mSel.id))
        {
            const CompSpec cs = componentSpec(c->kind);
            if (cs.resizable)
            {
                const F32 rad = -c->yawDeg * DEG_TO_RAD;
                const F32 ca = std::cos(rad), sa = std::sin(rad);
                const F32 dx = w.mV[0] - mDragOrigX0, dy = w.mV[1] - mDragOrigY0;
                const F32 lx = dx * ca - dy * sa, ly = dx * sa + dy * ca;
                const bool mvW = (mDragHandle == 0 || mDragHandle == 4 || mDragHandle == 6);
                const bool mvE = (mDragHandle == 1 || mDragHandle == 5 || mDragHandle == 7);
                const bool mvS = (mDragHandle == 2 || mDragHandle == 4 || mDragHandle == 5);
                const bool mvN = (mDragHandle == 3 || mDragHandle == 6 || mDragHandle == 7);
                F32 l0 = -mDragOrigX1 * 0.5f, l1 = mDragOrigX1 * 0.5f;
                F32 b0 = -mDragOrigY1 * 0.5f, b1 = mDragOrigY1 * 0.5f;
                if (mvW) l0 = llmin(std::round(lx * 4.f) * 0.25f, l1 - cs.minW);
                if (mvE) l1 = llmax(std::round(lx * 4.f) * 0.25f, l0 + cs.minW);
                if (mvS) b0 = llmin(std::round(ly * 4.f) * 0.25f, b1 - cs.minD);
                if (mvN) b1 = llmax(std::round(ly * 4.f) * 0.25f, b0 + cs.minD);
                const F32 nw = clampf(r2(l1 - l0), cs.minW, cs.maxW);
                const F32 nd = clampf(r2(b1 - b0), cs.minD, cs.maxD);
                const F32 clx = mvW ? (l1 - nw * 0.5f) : (mvE ? (l0 + nw * 0.5f) : 0.f);
                const F32 cly = mvS ? (b1 - nd * 0.5f) : (mvN ? (b0 + nd * 0.5f) : 0.f);
                const F32 wr = c->yawDeg * DEG_TO_RAD;
                const F32 ncx = r2(mDragOrigX0 + clx * std::cos(wr) - cly * std::sin(wr));
                const F32 ncy = r2(mDragOrigY0 + clx * std::sin(wr) + cly * std::cos(wr));
                const bool isLantern = isExteriorOkComp(c->kind);
                if (c->kind == "ceiling_light" || !isPoseBlockedByPassages(mFloorIdx, ncx, ncy, nw * 0.5f, nd * 0.5f, c->yawDeg, isLantern))
                {
                    c->x = ncx; c->y = ncy;
                    c->widthM = nw; c->depthM = nd;
                    mDirty3D = true;
                }
            }
        }
    }
    else if (mDragMode == DragMode::ResizeStair)
    {
        if (StairItem* st = findStair(mSel.id))
        {
            const F32 rad = -st->yawDeg * DEG_TO_RAD;
            const F32 ca = std::cos(rad), sa = std::sin(rad);
            const F32 dx = w.mV[0] - mDragOrigX0, dy = w.mV[1] - mDragOrigY0;
            const F32 lx = dx * ca - dy * sa, ly = dx * sa + dy * ca;
            const bool mvW = (mDragHandle == 0 || mDragHandle == 4 || mDragHandle == 6);
            const bool mvE = (mDragHandle == 1 || mDragHandle == 5 || mDragHandle == 7);
            const bool mvS = (mDragHandle == 2 || mDragHandle == 4 || mDragHandle == 5);
            const bool mvN = (mDragHandle == 3 || mDragHandle == 6 || mDragHandle == 7);
            F32 l0 = -mDragOrigX1 * 0.5f, l1 = mDragOrigX1 * 0.5f;
            F32 b0 = -mDragOrigY1 * 0.5f, b1 = mDragOrigY1 * 0.5f;
            if (mvW) l0 = llmin(std::round(lx * 4.f) * 0.25f, l1 - 1.8f);
            if (mvE) l1 = llmax(std::round(lx * 4.f) * 0.25f, l0 + 1.8f);
            if (mvS) b0 = llmin(std::round(ly * 4.f) * 0.25f, b1 - 0.9f);
            if (mvN) b1 = llmax(std::round(ly * 4.f) * 0.25f, b0 + 0.9f);
            const F32 nl = clampf(r2(l1 - l0), 1.8f, 9.0f);
            const F32 nw = clampf(r2(b1 - b0), 0.9f, 4.0f);
            const F32 clx = mvW ? (l1 - nl * 0.5f) : (mvE ? (l0 + nl * 0.5f) : 0.f);
            const F32 cly = mvS ? (b1 - nw * 0.5f) : (mvN ? (b0 + nw * 0.5f) : 0.f);
            const F32 wr = st->yawDeg * DEG_TO_RAD;
            const F32 ncx = r2(mDragOrigX0 + clx * std::cos(wr) - cly * std::sin(wr));
            const F32 ncy = r2(mDragOrigY0 + clx * std::sin(wr) + cly * std::cos(wr));
            const bool isSpiral = (st->kind == "spiral_stair");
            const F32 candW = isSpiral ? r2(clampf(llmax(nl, nw) * 0.5f, 1.30f, 3.2f) / 1.15f) : nw;
            const F32 candL = isSpiral ? r2(llmax(1.30f, candW * 1.15f) * 2.f) : nl;
            F32 shx = 0.f, shy = 0.f;
            stairHalfExtents(st->kind, candW, candL, 1, shx, shy);
            if (!isPoseBlockedByPassages(mFloorIdx, ncx, ncy, shx, shy, st->yawDeg, false, st->id, nullptr, st->kind, candW, candL))
            {
                st->x = ncx; st->y = ncy;
                st->lengthM = candL; st->widthM = candW;
                mDirty3D = true;
            }
        }
    }
    else if (mDragMode == DragMode::RotateComp)
    {
        if (CompItem* c = findComponent(mSel.id))
        {
            const F32 raw = std::atan2(w.mV[1] - c->y, w.mV[0] - c->x) * RAD_TO_DEG - 90.f;
            const F32 step = (mask & MASK_SHIFT) ? 1.f : 15.f;
            F32 snapped = std::fmod(std::round(raw / step) * step, 360.f);
            if (snapped < 0.f) snapped += 360.f;
            mDragRotHoverDeg = snapped;
            bool blocked = false;
            if (c->kind != "ceiling_light")
            {
                F32 hx = 0.f, hy = 0.f, ch = 1.4f;
                componentInstanceHalfExtents(*c, hx, hy, ch);
                const bool isLantern = isExteriorOkComp(c->kind);
                blocked = isPoseBlockedByPassages(mFloorIdx, c->x, c->y, hx, hy, snapped, isLantern);
            }
            if (!blocked)
            {
                c->yawDeg = snapped;
                mDirty3D = true;
                if (mOnChanged) mOnChanged();
            }
        }
    }
    else if (mDragMode == DragMode::RotateStair)
    {
        if (StairItem* st = findStair(mSel.id))
        {
            const F32 raw = std::atan2(w.mV[1] - st->y, w.mV[0] - st->x) * RAD_TO_DEG;
            const F32 step = (mask & MASK_SHIFT) ? 1.f : 15.f;
            F32 snapped = std::fmod(std::round(raw / step) * step, 360.f);
            if (snapped < 0.f) snapped += 360.f;
            mDragRotHoverDeg = snapped;
            F32 shx = 0.f, shy = 0.f;
            stairHalfExtents(st->kind, st->widthM, st->lengthM, 1, shx, shy);
            if (!isPoseBlockedByPassages(mFloorIdx, st->x, st->y, shx, shy, snapped, false, st->id, nullptr, st->kind, st->widthM, st->lengthM))
            {
                st->yawDeg = snapped;
                mDirty3D = true;
                if (mOnChanged) mOnChanged();
            }
        }
    }
    else if (mDragMode == DragMode::MoveDivider)
    {
        if (DividerWall* dv = findDivider(mSel.id))
        {
            dv->x0 = r2(q05(mDragOrigX0 + dwx)); dv->y0 = r2(q05(mDragOrigY0 + dwy));
            dv->x1 = r2(q05(mDragOrigX1 + dwx)); dv->y1 = r2(q05(mDragOrigY1 + dwy));
            recomputeCompiled();
        }
    }
    else if (mDragMode == DragMode::MoveDividerEnd)
    {
        if (DividerWall* dv = findDivider(mSel.id))
        {
            if (mDragHandle == 0) { dv->x0 = r2(q05(w.mV[0])); dv->y0 = r2(q05(w.mV[1])); }
            else { dv->x1 = r2(q05(w.mV[0])); dv->y1 = r2(q05(w.mV[1])); }
            recomputeCompiled();
        }
    }
    return true;
}

bool WolfFloorPlanCanvas::handleMouseUp(S32 x, S32 y, MASK mask)
{
    (void)mask;
    const DragMode was = mDragMode;
    const S32 cardIdx = mDragCardIdx;
    const S32 startX = mDragStartX;
    const S32 startY = mDragStartY;
    const bool wasMoved = mDragMoved;
    const bool wasIn3D = mDragIn3D;
    const bool hadDropTarget = mDragHasDropTarget;
    const LLVector2 lastDropWorld = mDragDropWorld;

    mDragMode = DragMode::Idle;
    mDragCardIdx = -1;
    mDragMoved = false;
    mDragUndoSaved = false;
    mDragHasDropTarget = false;
    mDragIn3D = false;
    mGuides.clear();
    if (gFocusMgr.getMouseCapture() == this) gFocusMgr.setMouseCapture(nullptr);

    if (was == DragMode::ToolboxDrag && cardIdx >= 0 && cardIdx < (S32)mCards.size())
    {
        const PaletteCard card = mCards[cardIdx];
        const Layout lay = computeLayout();
        const S32 distPx = llmax(std::abs(x - startX), std::abs(y - startY));
        const bool inToolbox = lay.toolbox.pointInRect(x, y);
        const bool inHeader = lay.header.pointInRect(x, y);
        LLVector2 dropW;
        if (!inToolbox && !inHeader && computeDragDropTarget(lay, cardIdx, x, y, dropW))
        {
            placeCardAt(card, dropW.mV[0], dropW.mV[1]);
        }
        else if (!inToolbox && !inHeader && hadDropTarget && getLocalRect().pointInRect(x, y))
        {
            placeCardAt(card, lastDropWorld.mV[0], lastDropWorld.mV[1]);
        }
        else if (inToolbox && distPx <= 12)
        {
            quickPlaceCard(card);
        }
        else
        {
            emitStatus("Drag onto the 2D plan or 3D view to place, or click a card to quick-add.");
        }
        return true;
    }

    if (was == DragMode::Orbit3D && !wasMoved)
    {
        mSel = Selection();
        notifyChanged(false);
        return true;
    }

    if (wasMoved && (was == DragMode::MoveBlock || was == DragMode::ResizeBlock || was == DragMode::MoveOpening ||
                     was == DragMode::MoveStair || was == DragMode::ResizeStair || was == DragMode::RotateStair ||
                     was == DragMode::MoveComp || was == DragMode::ResizeComp || was == DragMode::RotateComp ||
                     was == DragMode::MoveDivider || was == DragMode::MoveDividerEnd))
    {
        if (was == DragMode::MoveBlock || was == DragMode::ResizeBlock || was == DragMode::MoveOpening ||
            was == DragMode::MoveDivider || was == DragMode::MoveDividerEnd)
        {
            S32 moved = deconflictFloorObstacles(mFloorIdx);
            if (mFloorIdx > 0) moved += deconflictFloorObstacles(mFloorIdx - 1);
            if (moved > 0)
                emitStatus(llformat("Moved %d item(s) clear of walls / doorway / stairwell.", moved));
        }
        else if ((was == DragMode::MoveStair || was == DragMode::ResizeStair || was == DragMode::RotateStair) && mFloorIdx + 1 < (S32)mPlan.floors.size())
        {
            const S32 moved = deconflictFloorObstacles(mFloorIdx + 1);
            if (moved > 0)
                emitStatus(llformat("Moved %d item(s) on floor above clear of stairwell.", moved));
        }
        if (wasIn3D) mDirty3D = true;
        notifyChanged(true);
    }
    return true;
}

void WolfFloorPlanCanvas::onMouseCaptureLost()
{
    mDragMode = DragMode::Idle;
    mDragCardIdx = -1;
    mDragHasDropTarget = false;
    mDragIn3D = false;
    mGuides.clear();
}

bool WolfFloorPlanCanvas::handleScrollWheel(S32 x, S32 y, S32 clicks)
{
    const Layout lay = computeLayout();
    if (lay.toolbox.pointInRect(x, y))
    {
        mToolboxScroll = clampf(mToolboxScroll + (F32)clicks * 28.f, 0.f, maxToolboxScroll());
        return true;
    }
    if (lay.view3D.getWidth() > 2 && lay.view3D.pointInRect(x, y))
    {
        mZoom3D = clampf(mZoom3D * (clicks < 0 ? 1.12f : 0.89f), 0.45f, 3.0f);
        return true;
    }
    if (lay.view2D.getWidth() > 2 && lay.view2D.pointInRect(x, y))
    {
        const LLVector2 before = screenToWorld(lay.view2D, x, y);
        mZoom = clampf(mZoom * (clicks < 0 ? 1.14f : 0.88f), 8.f, 64.f);
        const LLVector2 after = screenToWorld(lay.view2D, x, y);
        mPanX += before.mV[0] - after.mV[0];
        mPanY += before.mV[1] - after.mV[1];
        return true;
    }
    return false;
}

bool WolfFloorPlanCanvas::handleKeyHere(KEY key, MASK mask)
{
    if ((mask & MASK_CONTROL) && (key == 'Z' || key == 'z'))
    {
        if (mask & MASK_SHIFT) redo(); else undo();
        return true;
    }
    if ((mask & MASK_CONTROL) && (key == 'Y' || key == 'y')) { redo(); return true; }
    if ((mask & MASK_CONTROL) && (key == 'D' || key == 'd')) { duplicateSelected(); return true; }
    if (key == KEY_DELETE || key == KEY_BACKSPACE) { deleteSelected(); return true; }
    if (key == 'R' || key == 'r') { flipOrRotateSelected(); return true; }
    return false;
}

// ─── Selection / Floor / Undo Operations ───

void WolfFloorPlanCanvas::selectFloor(S32 idx)
{
    if (idx < 0 || idx >= (S32)mPlan.floors.size()) return;
    mFloorIdx = idx;
    mSel = Selection();
    notifyChanged(false);
}

void WolfFloorPlanCanvas::addFloor(bool copyCurrent)
{
    if ((S32)mPlan.floors.size() >= MAX_FLOORS) { emitStatus("Maximum 10 floors allowed.", true); return; }
    F32 totalH = 0.f;
    for (const auto& f : mPlan.floors) totalH += f.heightM;
    const F32 remainingH = MAX_TOTAL_HEIGHT_M - totalH;
    if (remainingH < 2.4f) { emitStatus("Maximum building height (54 m) reached.", true); return; }
    pushUndoSnapshot();
    StudioFloor nf;
    if (copyCurrent && currentFloor())
    {
        // Copy rooms, interior dividers, windows, and ceiling lights — skip ground porches, exterior doors, stairs & furniture
        const StudioFloor& src = *currentFloor();
        const CompiledFloor cf = compileFloor(src);
        nf.level = (S32)mPlan.floors.size();
        nf.heightM = llmin(src.heightM, remainingH);
        nf.slabThicknessM = src.slabThicknessM;
        for (const auto& rb : src.rooms)
        {
            if (rb.kind == "room") nf.rooms.push_back(rb);
        }
        nf.dividers = src.dividers;
        for (const auto& op : src.openings)
        {
            if (!openingIsDoor(op.kind))
            {
                nf.openings.push_back(op);
            }
            else
            {
                // Keep interior partition doors only
                for (const auto& w : cf.walls)
                {
                    if (distToSeg(op.x, op.y, w.x0, w.y0, w.x1, w.y1).dist < 0.35f)
                    {
                        if (!w.exterior) nf.openings.push_back(op);
                        break;
                    }
                }
            }
        }
        for (const auto& c : src.components)
        {
            if (c.kind == "ceiling_light") nf.components.push_back(c);
        }
    }
    else
    {
        nf.level = (S32)mPlan.floors.size();
        nf.heightM = llmin(4.0f, remainingH);
        nf.slabThicknessM = 0.25f;
    }
    mPlan.floors.push_back(std::move(nf));
    mFloorIdx = (S32)mPlan.floors.size() - 1;
    mSel = Selection();
    if (mPlan.floors.size() >= 2 && mPlan.optTeleporters)
    {
        ensureFloorTeleporters();
    }
    recomputeCompiled();
    if (mFloorIdx > 0) deconflictFloorObstacles(mFloorIdx - 1);
    emitStatus(copyCurrent ? "Copied floor above." : "Added new floor above.");
    notifyChanged(true);
}

bool WolfFloorPlanCanvas::removeCurrentFloor()
{
    if (mPlan.floors.size() <= 1) { emitStatus("At least one floor is required.", true); return false; }
    pushUndoSnapshot();
    mPlan.floors.erase(mPlan.floors.begin() + mFloorIdx);
    mFloorIdx = llmin(mFloorIdx, (S32)mPlan.floors.size() - 1);
    mSel = Selection();
    emitStatus("Removed floor.");
    notifyChanged(true);
    return true;
}

void WolfFloorPlanCanvas::deleteSelected()
{
    StudioFloor* fl = currentFloor();
    if (!fl || mSel.kind == SelKind::Nothing) return;
    pushUndoSnapshot();
    auto eraseById = [&](auto& vec) {
        vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const auto& it) { return it.id == mSel.id; }), vec.end());
    };
    if (mSel.kind == SelKind::RoomBlock) eraseById(fl->rooms);
    else if (mSel.kind == SelKind::Opening) eraseById(fl->openings);
    else if (mSel.kind == SelKind::Stair) eraseById(fl->stairs);
    else if (mSel.kind == SelKind::Component) eraseById(fl->components);
    else if (mSel.kind == SelKind::Divider) eraseById(fl->dividers);
    const SelKind delKind = mSel.kind;
    mSel = Selection();
    recomputeCompiled();
    if (mFloorIdx > 0 && (delKind == SelKind::RoomBlock || delKind == SelKind::Divider || delKind == SelKind::Opening))
        deconflictFloorObstacles(mFloorIdx - 1);
    notifyChanged(true);
}

void WolfFloorPlanCanvas::duplicateSelected()
{
    StudioFloor* fl = currentFloor();
    if (!fl || mSel.kind != SelKind::RoomBlock) return;
    const RoomBlock* src = findRoomBlock(mSel.id);
    if (!src) return;
    pushUndoSnapshot();
    RoomBlock copy = *src;
    copy.id = nextId("b");
    const F32 dx = llmax(1.f, (src->x1 - src->x0) * 0.5f);
    copy.x0 = r2(src->x0 + dx); copy.x1 = r2(src->x1 + dx);
    fl->rooms.push_back(copy);
    mSel = { SelKind::RoomBlock, copy.id };
    notifyChanged(true);
}

void WolfFloorPlanCanvas::flipOrRotateSelected()
{
    if (mSel.kind == SelKind::Opening)
    {
        if (WallOpening* op = findOpening(mSel.id))
        {
            pushUndoSnapshot();
            size_t idx = 0;
            for (size_t i = 0; i < SWINGS.size(); ++i) if (op->swing == SWINGS[i]) idx = i;
            op->swing = SWINGS[(idx + 1) % SWINGS.size()];
            notifyChanged(true);
        }
    }
    else
    {
        rotateSelectedBy(90.f);
    }
}

void WolfFloorPlanCanvas::rotateSelectedBy(F32 deltaDeg)
{
    if (mSel.kind == SelKind::Stair)
    {
        if (const StairItem* st = findStair(mSel.id))
            setSelectedYaw(st->yawDeg + deltaDeg, true);
    }
    else if (mSel.kind == SelKind::Component)
    {
        if (const CompItem* c = findComponent(mSel.id))
            setSelectedYaw(c->yawDeg + deltaDeg, true);
    }
}

bool WolfFloorPlanCanvas::setSelectedYaw(F32 newYawDeg, bool recordUndo)
{
    F32 normYaw = std::fmod(newYawDeg, 360.f);
    if (normYaw < 0.f) normYaw += 360.f;
    if (mSel.kind == SelKind::Stair)
    {
        if (StairItem* st = findStair(mSel.id))
        {
            F32 shx = 0.f, shy = 0.f, bhx = 0.f, bhy = 0.f;
            stairHalfExtents(st->kind, st->widthM, st->lengthM, 1, shx, shy);
            stairHalfExtents(st->kind, st->widthM, st->lengthM, 0, bhx, bhy);
            F32 nx = st->x, ny = st->y;
            bool nudged = false;
            if (!resolveClearPose(mFloorIdx, st->x, st->y, shx, shy, bhx, bhy, normYaw, false, true, st->id, nx, ny, nudged, st->kind, st->widthM, st->lengthM))
            {
                emitStatus("Cannot rotate stairs here — it would block a doorway or stairwell.", true);
                return false;
            }
            if (recordUndo) pushUndoSnapshot();
            st->yawDeg = normYaw;
            st->x = nx; st->y = ny;
            if (mFloorIdx + 1 < (S32)mPlan.floors.size())
                deconflictFloorObstacles(mFloorIdx + 1);
            if (nudged) emitStatus("Rotated stairs and moved clear of doorway / stairwell.");
            notifyChanged(true);
            return true;
        }
    }
    else if (mSel.kind == SelKind::Component)
    {
        if (CompItem* c = findComponent(mSel.id))
        {
            F32 nx = c->x, ny = c->y;
            bool nudged = false;
            if (c->kind != "ceiling_light")
            {
                F32 hx = 0.f, hy = 0.f, ch = 1.4f;
                componentInstanceHalfExtents(*c, hx, hy, ch);
                const bool isLantern = isExteriorOkComp(c->kind);
                if (!resolveClearPose(mFloorIdx, c->x, c->y, hx, hy, hx, hy, normYaw, isLantern, !isLantern, std::string(), nx, ny, nudged))
                {
                    emitStatus("Cannot rotate item here — it would block a doorway or stairwell.", true);
                    return false;
                }
            }
            if (recordUndo) pushUndoSnapshot();
            c->yawDeg = normYaw;
            c->x = nx; c->y = ny;
            if (nudged) emitStatus("Rotated item and moved clear of doorway / stairwell.");
            notifyChanged(true);
            return true;
        }
    }
    return false;
}

bool WolfFloorPlanCanvas::setSelectedOpeningKind(const std::string& newKind)
{
    if (mSel.kind != SelKind::Opening) return false;
    WallOpening* o = findOpening(mSel.id);
    if (!o) return false;
    const OpeningSpec* sp = nullptr;
    for (const auto& s : mOpeningSpecs)
    {
        if (s.id == newKind) { sp = &s; break; }
    }
    if (!sp) return false;
    const StudioFloor* fl = currentFloor();
    const F32 maxH = fl ? llmax(0.8f, fl->heightM - 0.15f) : 3.85f;
    pushUndoSnapshot();
    o->kind = sp->id;
    o->widthM = sp->widthM;
    o->heightM = llmin(sp->heightM, maxH);
    o->sillM = (sp->category == "door") ? 0.f : sp->sillM;
    if (sp->category == "door")
        deconflictFloorObstacles(mFloorIdx);
    notifyChanged(true);
    return true;
}

void WolfFloorPlanCanvas::ensureFloorTeleporters()
{
    F32 ax = 0.f, ay = 0.f;
    bool foundTp = false;
    for (const auto& fl : mPlan.floors)
    {
        for (const auto& c : fl.components)
        {
            if (c.kind == "floor_teleporter") { ax = c.x; ay = c.y; foundTp = true; break; }
        }
        if (foundTp) break;
    }
    if (!foundTp && !mPlan.floors.empty())
    {
        for (const auto& r : mPlan.floors[0].rooms)
        {
            if (r.kind == "room") { ax = r2(llmin(r.x0, r.x1) + 1.5f); ay = r2(llmin(r.y0, r.y1) + 0.2f); break; }
        }
    }
    const CompSpec csTp = componentSpec("floor_teleporter");
    for (S32 fi = 0; fi < (S32)mPlan.floors.size(); ++fi)
    {
        auto& fl = mPlan.floors[fi];
        bool hasRoom = false;
        for (const auto& r : fl.rooms)
        {
            if (r.kind == "room") { hasRoom = true; break; }
        }
        if (!hasRoom) continue;
        bool hasTp = false;
        for (const auto& c : fl.components)
        {
            if (c.kind == "floor_teleporter") { hasTp = true; break; }
        }
        if (!hasTp)
        {
            F32 px = ax, py = ay, pyaw = 0.f;
            if (snapTeleporterToWall(fi, ax, ay, px, py, pyaw) && fi == 0 && !foundTp)
            {
                ax = px; ay = py;
            }
            fl.components.push_back({ nextId("c"), "floor_teleporter", px, py, pyaw, csTp.defW, csTp.defD, "metal_brushed", "#38bce0" });
        }
    }
}

void WolfFloorPlanCanvas::setTeleportersMode(bool enabled)
{
    pushUndoSnapshot();
    mPlan.optTeleporters = enabled;
    if (enabled)
    {
        if (mPlan.floors.size() >= 2)
        {
            for (auto& fl : mPlan.floors) fl.stairs.clear();
        }
        ensureFloorTeleporters();
        mSel = Selection();
        emitStatus(mPlan.floors.size() >= 2
            ? "Teleporter mode ON — replaced stairs with wall-mounted Teleporter Switches."
            : "Teleporter mode ON — add another floor to link teleporter wall switches.");
    }
    else
    {
        bool selRemoved = false;
        for (auto& fl : mPlan.floors)
        {
            auto it = std::remove_if(fl.components.begin(), fl.components.end(), [&](const CompItem& c) {
                if (c.kind == "floor_teleporter")
                {
                    if (mSel.kind == SelKind::Component && mSel.id == c.id) selRemoved = true;
                    return true;
                }
                return false;
            });
            fl.components.erase(it, fl.components.end());
        }
        if (selRemoved) mSel = Selection();
        emitStatus("Teleporter mode OFF — removed teleporter wall switches. Drag stairs from Items → Vertical Access to connect floors.");
    }
    notifyChanged(true);
}

bool WolfFloorPlanCanvas::hasBuildableFloorPlan() const
{
    if (mCompiled.empty() || mCompiled.size() > 6) return false;
    for (const auto& cf : mCompiled)
    {
        if (cf.walls.empty()) return false;
    }
    return true;
}

void WolfFloorPlanCanvas::toggleMergeSelected()
{
    StudioFloor* fl = currentFloor();
    if (!fl || mSel.kind != SelKind::RoomBlock) return;
    RoomBlock* rb = findRoomBlock(mSel.id);
    if (!rb || rb->kind != "room") return;
    pushUndoSnapshot();
    if (!rb->mergeGroup.empty())
    {
        rb->mergeGroup.clear();
        emitStatus("Separated room with interior walls.");
    }
    else
    {
        // Touching room partner
        std::string gId;
        for (auto& o : fl->rooms)
        {
            if (o.id == rb->id || o.kind != "room") continue;
            const bool touchX = (std::fabs(rb->x1 - o.x0) < 0.1f || std::fabs(o.x1 - rb->x0) < 0.1f) &&
                                (llmin(rb->y1, o.y1) - llmax(rb->y0, o.y0) > 0.3f);
            const bool touchY = (std::fabs(rb->y1 - o.y0) < 0.1f || std::fabs(o.y1 - rb->y0) < 0.1f) &&
                                (llmin(rb->x1, o.x1) - llmax(rb->x0, o.x0) > 0.3f);
            if (touchX || touchY)
            {
                if (o.mergeGroup.empty()) o.mergeGroup = nextId("g");
                gId = o.mergeGroup;
                break;
            }
        }
        if (gId.empty()) { emitStatus("Slide this room against another room to merge open-plan.", true); return; }
        rb->mergeGroup = gId;
        emitStatus("Merged open-plan (shared wall removed).");
    }
    notifyChanged(true);
}

void WolfFloorPlanCanvas::cycleDeckRailing()
{
    RoomBlock* rb = findRoomBlock(mSel.id);
    if (!rb || rb->kind != "deck" || mRailingStyles.empty()) return;
    pushUndoSnapshot();
    size_t idx = 0;
    for (size_t i = 0; i < mRailingStyles.size(); ++i) if (mRailingStyles[i] == rb->railing) idx = i;
    rb->railing = mRailingStyles[(idx + 1) % mRailingStyles.size()];
    emitStatus("Deck railing: " + rb->railing);
    notifyChanged(true);
}

// ─── Undo / Redo / JSON Serialization ───

void WolfFloorPlanCanvas::pushUndoSnapshot()
{
    mUndoStack.push_back(toJsonString());
    if (mUndoStack.size() > UNDO_LIMIT) mUndoStack.erase(mUndoStack.begin());
    mRedoStack.clear();
}

void WolfFloorPlanCanvas::undo()
{
    if (mUndoStack.empty()) return;
    mRedoStack.push_back(toJsonString());
    std::string raw = mUndoStack.back();
    mUndoStack.pop_back();
    std::string err;
    fromJsonString(raw, err);
    emitStatus("Undid last change.");
}

void WolfFloorPlanCanvas::redo()
{
    if (mRedoStack.empty()) return;
    mUndoStack.push_back(toJsonString());
    std::string raw = mRedoStack.back();
    mRedoStack.pop_back();
    std::string err;
    fromJsonString(raw, err);
    emitStatus("Redid change.");
}

LLSD WolfFloorPlanCanvas::studioToLLSD() const
{
    LLSD s = LLSD::emptyMap();
    s["version"] = 2;
    s["title"] = mPlan.title;
    s["extMat"] = mPlan.extMat;
    s["extColor"] = mPlan.extColor;
    LLSD rf = LLSD::emptyMap();
    rf["style"] = mPlan.roof.style;
    rf["pitch_deg"] = mPlan.roof.pitchDeg;
    rf["overhang_m"] = mPlan.roof.overhangM;
    rf["mat"] = mPlan.roof.mat;
    rf["color"] = mPlan.roof.color;
    rf["trim_mat"] = mPlan.roof.trimMat;
    rf["trim_color"] = mPlan.roof.trimColor;
    s["roof"] = rf;
    LLSD opts = LLSD::emptyMap();
    opts["interiors"] = mPlan.optInteriors;
    opts["night_lights"] = mPlan.optNightLights;
    opts["teleporters"] = mPlan.optTeleporters;
    s["options"] = opts;
    LLSD fls = LLSD::emptyArray();
    for (const auto& f : mPlan.floors)
    {
        LLSD fm = LLSD::emptyMap();
        fm["level"] = f.level;
        fm["heightM"] = f.heightM;
        fm["slabThicknessM"] = f.slabThicknessM;
        LLSD rms = LLSD::emptyArray();
        for (const auto& r : f.rooms)
        {
            LLSD rm = LLSD::emptyMap();
            rm["id"] = r.id; rm["kind"] = r.kind; rm["label"] = r.label;
            rm["x0"] = r.x0; rm["y0"] = r.y0; rm["x1"] = r.x1; rm["y1"] = r.y1;
            rm["mergeGroup"] = r.mergeGroup;
            rm["floorMat"] = r.floorMat; rm["floorColor"] = r.floorColor;
            rm["wallMat"] = r.wallMat; rm["wallColor"] = r.wallColor;
            rm["ceilingMat"] = r.ceilingMat; rm["ceilingColor"] = r.ceilingColor;
            rm["railing"] = r.railing;
            rms.append(rm);
        }
        fm["rooms"] = rms;
        LLSD ops = LLSD::emptyArray();
        for (const auto& o : f.openings)
        {
            LLSD om = LLSD::emptyMap();
            om["id"] = o.id; om["kind"] = o.kind; om["x"] = o.x; om["y"] = o.y;
            om["widthM"] = o.widthM; om["heightM"] = o.heightM; om["sillM"] = o.sillM;
            om["swing"] = o.swing; om["mat"] = o.mat; om["color"] = o.color;
            ops.append(om);
        }
        fm["openings"] = ops;
        LLSD sts = LLSD::emptyArray();
        for (const auto& st : f.stairs)
        {
            LLSD sm = LLSD::emptyMap();
            sm["id"] = st.id; sm["kind"] = st.kind; sm["x"] = st.x; sm["y"] = st.y;
            sm["yawDeg"] = st.yawDeg; sm["widthM"] = st.widthM; sm["lengthM"] = st.lengthM;
            sm["mat"] = st.mat; sm["color"] = st.color;
            sts.append(sm);
        }
        fm["stairs"] = sts;
        LLSD cs = LLSD::emptyArray();
        for (const auto& c : f.components)
        {
            F32 hx = 0.f, hy = 0.f, ch = 0.f;
            componentInstanceHalfExtents(c, hx, hy, ch);
            LLSD cm = LLSD::emptyMap();
            cm["id"] = c.id; cm["kind"] = c.kind; cm["x"] = c.x; cm["y"] = c.y;
            cm["yawDeg"] = c.yawDeg; cm["widthM"] = r2(hx * 2.f); cm["depthM"] = r2(hy * 2.f);
            cm["mat"] = c.mat; cm["color"] = c.color;
            cs.append(cm);
        }
        fm["components"] = cs;
        LLSD dvs = LLSD::emptyArray();
        for (const auto& d : f.dividers)
        {
            LLSD dm = LLSD::emptyMap();
            dm["id"] = d.id; dm["x0"] = d.x0; dm["y0"] = d.y0; dm["x1"] = d.x1; dm["y1"] = d.y1;
            dm["thicknessM"] = d.thicknessM; dm["mat"] = d.mat; dm["color"] = d.color;
            dvs.append(dm);
        }
        fm["dividers"] = dvs;
        fls.append(fm);
    }
    s["floors"] = fls;
    return s;
}

LLSD WolfFloorPlanCanvas::optionsLLSD() const
{
    LLSD o = LLSD::emptyMap();
    o["interiors"] = mPlan.optInteriors;
    o["night_lights"] = mPlan.optNightLights;
    o["teleporters"] = mPlan.optTeleporters;
    o["props"] = false;
    o["war_damage"] = false;
    return o;
}

LLSD WolfFloorPlanCanvas::toLLSD() const
{
    LLSD doc = LLSD::emptyMap();
    doc["schema"] = "wolf_floorplan_v1";
    doc["mode"] = "floorplan_v1";
    doc["title"] = mPlan.title.substr(0, 60);
    LLSD rf = LLSD::emptyMap();
    rf["style"] = mPlan.roof.style;
    rf["pitch_deg"] = mPlan.roof.pitchDeg;
    rf["overhang_m"] = mPlan.roof.overhangM;
    rf["mat"] = mPlan.roof.mat;
    rf["color"] = mPlan.roof.color;
    rf["trim_mat"] = mPlan.roof.trimMat;
    rf["trim_color"] = mPlan.roof.trimColor;
    doc["roof"] = rf;
    doc["options"] = optionsLLSD();

    LLSD fls = LLSD::emptyArray();
    for (size_t fi = 0; fi < mPlan.floors.size(); ++fi)
    {
        const StudioFloor& sf = mPlan.floors[fi];
        const CompiledFloor cf = compileFloor(sf);
        LLSD fm = LLSD::emptyMap();
        fm["level"] = (S32)fi;
        fm["height_m"] = cf.heightM;
        fm["slab_thickness_m"] = cf.slabThicknessM;

        LLSD vs = LLSD::emptyArray();
        for (size_t vi = 0; vi < cf.vertices.size(); ++vi)
        {
            LLSD vm = LLSD::emptyMap();
            vm["id"] = "v" + std::to_string(vi);
            vm["x"] = cf.vertices[vi].mV[0];
            vm["y"] = cf.vertices[vi].mV[1];
            vs.append(vm);
        }
        fm["vertices"] = vs;

        LLSD ws = LLSD::emptyArray();
        for (size_t wi = 0; wi < cf.walls.size(); ++wi)
        {
            const CompiledWall& w = cf.walls[wi];
            LLSD wm = LLSD::emptyMap();
            wm["id"] = w.id;
            wm["v0"] = "v" + std::to_string(cf.wallV0[wi]);
            wm["v1"] = "v" + std::to_string(cf.wallV1[wi]);
            wm["thickness_m"] = w.thicknessM;
            wm["exterior"] = w.exterior;
            wm["mat_a"] = w.matA; wm["color_a"] = w.colorA;
            wm["mat_b"] = w.matB; wm["color_b"] = w.colorB;
            ws.append(wm);
        }
        fm["walls"] = ws;

        LLSD ops = LLSD::emptyArray();
        for (const auto& op : cf.openings)
        {
            LLSD om = LLSD::emptyMap();
            om["id"] = op.id;
            om["wall_id"] = "w" + std::to_string(op.wallIdx);
            om["kind"] = op.kind; om["t"] = op.t;
            om["width_m"] = op.widthM; om["height_m"] = op.heightM; om["sill_m"] = op.sillM;
            om["swing"] = op.swing; om["mat"] = op.mat; om["color"] = op.color;
            ops.append(om);
        }
        fm["openings"] = ops;

        LLSD rms = LLSD::emptyArray();
        for (size_t ri = 0; ri < cf.pins.size(); ++ri)
        {
            LLSD rm = LLSD::emptyMap();
            rm["id"] = "r" + std::to_string(ri);
            rm["label"] = cf.pins[ri].label;
            rm["x"] = cf.pins[ri].x; rm["y"] = cf.pins[ri].y;
            rm["floor_mat"] = cf.pins[ri].floorMat; rm["floor_color"] = cf.pins[ri].floorColor;
            rm["ceiling_mat"] = cf.pins[ri].ceilingMat; rm["ceiling_color"] = cf.pins[ri].ceilingColor;
            rms.append(rm);
        }
        fm["rooms"] = rms;

        LLSD dks = LLSD::emptyArray();
        S32 di = 0;
        for (const auto& rb : sf.rooms)
        {
            if (rb.kind != "deck") continue;
            LLSD dm = LLSD::emptyMap();
            dm["id"] = "d" + std::to_string(di++);
            dm["kind"] = isBalconyBlock(rb, (S32)fi) ? "balcony" : "porch_deck";
            LLSD ol = LLSD::emptyArray();
            auto pt = [](F32 px, F32 py) { LLSD a = LLSD::emptyArray(); a.append(r2(px)); a.append(r2(py)); return a; };
            ol.append(pt(rb.x0, rb.y0)); ol.append(pt(rb.x1, rb.y0)); ol.append(pt(rb.x1, rb.y1)); ol.append(pt(rb.x0, rb.y1));
            dm["outline"] = ol;
            dm["railing"] = rb.railing;
            dm["mat"] = rb.floorMat; dm["color"] = rb.floorColor;
            dks.append(dm);
        }
        fm["decks"] = dks;

        LLSD sts = LLSD::emptyArray();
        for (size_t i = 0; i < sf.stairs.size(); ++i)
        {
            const auto& st = sf.stairs[i];
            LLSD sm = LLSD::emptyMap();
            sm["id"] = "s" + std::to_string(i); sm["kind"] = st.kind;
            sm["x"] = r2(st.x); sm["y"] = r2(st.y); sm["yaw_deg"] = r2(st.yawDeg);
            sm["width_m"] = r2(st.widthM); sm["length_m"] = r2(st.lengthM);
            sm["mat"] = st.mat; sm["color"] = st.color;
            sts.append(sm);
        }
        fm["stairs"] = sts;

        LLSD cs = LLSD::emptyArray();
        for (size_t i = 0; i < sf.components.size(); ++i)
        {
            const auto& c = sf.components[i];
            F32 hx = 0.f, hy = 0.f, ch = 0.f;
            componentInstanceHalfExtents(c, hx, hy, ch);
            LLSD cm = LLSD::emptyMap();
            cm["id"] = "c" + std::to_string(i); cm["kind"] = c.kind;
            cm["x"] = r2(c.x); cm["y"] = r2(c.y); cm["yaw_deg"] = r2(c.yawDeg);
            cm["width_m"] = r2(hx * 2.f); cm["depth_m"] = r2(hy * 2.f);
            cm["mat"] = c.mat; cm["color"] = c.color;
            cs.append(cm);
        }
        fm["components"] = cs;
        fls.append(fm);
    }
    doc["floors"] = fls;
    doc["studio_v2"] = studioToLLSD();
    return doc;
}

std::string WolfFloorPlanCanvas::toJsonString() const
{
    return boost::json::serialize(LlsdToJson(toLLSD()));
}

bool WolfFloorPlanCanvas::studioFromLLSD(const LLSD& s)
{
    if (!s.isMap() || !s["floors"].isArray() || s["floors"].size() == 0) return false;
    StudioPlan np;
    np.title = strOr(s["title"], "Imported House");
    np.extMat = strOr(s["extMat"], "render");
    np.extColor = strOr(s["extColor"], "#ebe5d8");
    const LLSD& rf = s["roof"];
    np.roof.style = strOr(rf["style"], "gable");
    np.roof.pitchDeg = realOr(rf["pitch_deg"], 30.f);
    np.roof.overhangM = realOr(rf["overhang_m"], 0.55f);
    np.roof.mat = strOr(rf["mat"], "slate");
    np.roof.color = strOr(rf["color"], "#5d6873");
    np.roof.trimMat = strOr(rf["trim_mat"], "paint");
    np.roof.trimColor = strOr(rf["trim_color"], "#ece9e2");
    np.optInteriors = s["options"]["interiors"].isDefined() ? s["options"]["interiors"].asBoolean() : true;
    np.optNightLights = s["options"]["night_lights"].isDefined() ? s["options"]["night_lights"].asBoolean() : true;
    np.optTeleporters = s["options"]["teleporters"].isDefined() ? s["options"]["teleporters"].asBoolean() : false;

    for (const LLSD& fm : llsd::inArray(s["floors"]))
    {
        if (!fm.isMap()) continue;
        StudioFloor f;
        f.level = (S32)np.floors.size();
        f.heightM = clampf(realOr(fm["heightM"], 4.0f), 2.2f, 12.0f);
        f.slabThicknessM = clampf(realOr(fm["slabThicknessM"], 0.28f), 0.1f, 0.6f);
        for (const LLSD& rm : llsd::inArray(fm["rooms"]))
        {
            if (!rm.isMap()) continue;
            f.rooms.push_back({
                strOr(rm["id"], nextId("b")), strOr(rm["kind"], "room"), strOr(rm["label"], "Room"),
                realOr(rm["x0"], -3.f), realOr(rm["y0"], -2.5f), realOr(rm["x1"], 3.f), realOr(rm["y1"], 2.5f),
                rm["mergeGroup"].asString(), strOr(rm["floorMat"], "floorboards"), strOr(rm["floorColor"], "#b88e60"),
                strOr(rm["wallMat"], "plaster_in"), strOr(rm["wallColor"], "#f2ece0"),
                strOr(rm["ceilingMat"], "plaster_in"), strOr(rm["ceilingColor"], "#f4f0e8"),
                strOr(rm["railing"], "wood")
            });
        }
        for (const LLSD& om : llsd::inArray(fm["openings"]))
        {
            if (!om.isMap()) continue;
            f.openings.push_back({
                strOr(om["id"], nextId("o")), strOr(om["kind"], "single_door"),
                realOr(om["x"], 0.f), realOr(om["y"], 0.f),
                realOr(om["widthM"], 1.1f), realOr(om["heightM"], 2.4f), realOr(om["sillM"], 0.f),
                strOr(om["swing"], "in_left"), strOr(om["mat"], "door_panelled"), strOr(om["color"], "#6e4e35")
            });
        }
        for (const LLSD& sm : llsd::inArray(fm["stairs"]))
        {
            if (!sm.isMap()) continue;
            f.stairs.push_back({
                strOr(sm["id"], nextId("s")), strOr(sm["kind"], "straight_stair"),
                realOr(sm["x"], 0.f), realOr(sm["y"], 0.f), realOr(sm["yawDeg"], 0.f),
                realOr(sm["widthM"], 1.25f), realOr(sm["lengthM"], 4.5f),
                strOr(sm["mat"], "wood_light"), strOr(sm["color"], "#c6a278")
            });
        }
        for (const LLSD& cm : llsd::inArray(fm["components"]))
        {
            if (!cm.isMap()) continue;
            const std::string ckind = strOr(cm["kind"], "column");
            const CompSpec cs = componentSpec(ckind);
            const F32 cw = cs.resizable ? clampf(realOr(cm["widthM"], cs.defW), cs.minW, cs.maxW) : cs.defW;
            const F32 cd = cs.resizable ? clampf(realOr(cm["depthM"], cs.defD), cs.minD, cs.maxD) : cs.defD;
            f.components.push_back({
                strOr(cm["id"], nextId("c")), ckind,
                realOr(cm["x"], 0.f), realOr(cm["y"], 0.f), realOr(cm["yawDeg"], 0.f),
                cw, cd,
                strOr(cm["mat"], "iron"), strOr(cm["color"], "#3d4045")
            });
        }
        for (const LLSD& dm : llsd::inArray(fm["dividers"]))
        {
            if (!dm.isMap()) continue;
            f.dividers.push_back({
                strOr(dm["id"], nextId("d")), realOr(dm["x0"], -1.5f), realOr(dm["y0"], 0.f),
                realOr(dm["x1"], 1.5f), realOr(dm["y1"], 0.f), realOr(dm["thicknessM"], 0.16f),
                strOr(dm["mat"], "plaster_in"), strOr(dm["color"], "#f2ece0")
            });
        }
        np.floors.push_back(std::move(f));
    }
    if (np.floors.empty()) return false;
    mPlan = std::move(np);
    mFloorIdx = llclamp(mFloorIdx, 0, (S32)mPlan.floors.size() - 1);
    mSel = Selection();
    recomputeCompiled();
    return true;
}

bool WolfFloorPlanCanvas::importLegacyV1(const LLSD& v1)
{
    if (!v1.isMap() || !v1["floors"].isArray() || v1["floors"].size() == 0) return false;
    StudioPlan np;
    np.title = strOr(v1["title"], "Imported Plan");
    np.roof.style = strOr(v1["roof"]["style"], "gable");
    np.roof.pitchDeg = realOr(v1["roof"]["pitch_deg"], 30.f);
    np.roof.mat = strOr(v1["roof"]["mat"], "slate");
    np.roof.color = strOr(v1["roof"]["color"], "#5d6873");
    np.roof.trimMat = strOr(v1["roof"]["trim_mat"], "paint");
    np.roof.trimColor = strOr(v1["roof"]["trim_color"], "#ece9e2");
    np.optTeleporters = v1["options"]["teleporters"].isDefined() ? v1["options"]["teleporters"].asBoolean() : false;
    for (const LLSD& f : llsd::inArray(v1["floors"]))
    {
        if (!f.isMap()) continue;
        StudioFloor sf;
        sf.level = (S32)np.floors.size();
        sf.heightM = clampf(realOr(f["height_m"], 4.0f), 2.2f, 12.0f);
        sf.slabThicknessM = clampf(realOr(f["slab_thickness_m"], 0.28f), 0.1f, 0.6f);
        std::map<std::string, LLVector2> verts;
        F32 x0 = F32_MAX, y0 = F32_MAX, x1 = -F32_MAX, y1 = -F32_MAX;
        for (const LLSD& v : llsd::inArray(f["vertices"]))
        {
            const F32 vx = realOr(v["x"], 0.f), vy = realOr(v["y"], 0.f);
            verts[v["id"].asString()] = LLVector2(vx, vy);
            x0 = llmin(x0, vx); x1 = llmax(x1, vx);
            y0 = llmin(y0, vy); y1 = llmax(y1, vy);
        }
        if (x1 > x0 + 1.f && y1 > y0 + 1.f)
        {
            sf.rooms.push_back({ "b0", "room", "Main Room", r2(x0), r2(y0), r2(x1), r2(y1), "",
                                 "floorboards", "#b88e60", "plaster_in", "#f2ece0", "plaster_in", "#f4f0e8", "wood" });
        }
        for (const LLSD& dk : llsd::inArray(f["decks"]))
        {
            F32 dx0 = F32_MAX, dy0 = F32_MAX, dx1 = -F32_MAX, dy1 = -F32_MAX;
            for (const LLSD& pt : llsd::inArray(dk["outline"]))
            {
                if (pt.isArray() && pt.size() >= 2)
                {
                    dx0 = llmin(dx0, (F32)pt[0].asReal()); dy0 = llmin(dy0, (F32)pt[1].asReal());
                    dx1 = llmax(dx1, (F32)pt[0].asReal()); dy1 = llmax(dy1, (F32)pt[1].asReal());
                }
            }
            if (dx1 > dx0 + 0.5f && dy1 > dy0 + 0.5f)
            {
                sf.rooms.push_back({ nextId("b"), "deck", (strOr(dk["kind"], "") == "balcony") ? "Balcony" : "Porch / Deck", r2(dx0), r2(dy0), r2(dx1), r2(dy1), "",
                                     strOr(dk["mat"], "wood_light"), strOr(dk["color"], "#c9a67a"),
                                     "plaster_in", "#f2ece0", "plaster_in", "#f4f0e8", strOr(dk["railing"], "wood") });
            }
        }
        for (const LLSD& sm : llsd::inArray(f["stairs"]))
        {
            if (!sm.isMap()) continue;
            sf.stairs.push_back({
                strOr(sm["id"], nextId("s")), strOr(sm["kind"], "straight_stair"),
                realOr(sm["x"], 0.f), realOr(sm["y"], 0.f), realOr(sm["yaw_deg"], 0.f),
                clampf(realOr(sm["width_m"], 1.25f), 0.9f, 4.0f),
                clampf(realOr(sm["length_m"], 4.5f), 1.8f, 9.0f),
                strOr(sm["mat"], "wood_light"), strOr(sm["color"], "#c6a278")
            });
        }
        for (const LLSD& cm : llsd::inArray(f["components"]))
        {
            if (!cm.isMap()) continue;
            const std::string ckind = strOr(cm["kind"], "column");
            const CompSpec cs = componentSpec(ckind);
            const F32 cw = cs.resizable ? clampf(realOr(cm["width_m"], cs.defW), cs.minW, cs.maxW) : cs.defW;
            const F32 cd = cs.resizable ? clampf(realOr(cm["depth_m"], cs.defD), cs.minD, cs.maxD) : cs.defD;
            sf.components.push_back({
                strOr(cm["id"], nextId("c")), ckind,
                realOr(cm["x"], 0.f), realOr(cm["y"], 0.f), realOr(cm["yaw_deg"], 0.f),
                cw, cd,
                strOr(cm["mat"], "iron"), strOr(cm["color"], "#3d4045")
            });
        }
        np.floors.push_back(std::move(sf));
    }
    if (np.floors.empty()) return false;
    mPlan = std::move(np);
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
    return true;
}

bool WolfFloorPlanCanvas::fromLLSD(const LLSD& doc, std::string& errorOut, bool recordUndo)
{
    if (!doc.isMap()) { errorOut = "Plan file is not a valid floor plan."; return false; }
    if (recordUndo) pushUndoSnapshot();
    const bool ok = doc.has("studio_v2") ? studioFromLLSD(doc["studio_v2"]) : importLegacyV1(doc);
    if (!ok)
    {
        if (recordUndo && !mUndoStack.empty()) mUndoStack.pop_back();
        errorOut = "Could not read floors from floor plan file.";
        return false;
    }
    fitView();
    notifyChanged(true);
    return true;
}

bool WolfFloorPlanCanvas::fromJsonString(const std::string& jsonText, std::string& errorOut, bool recordUndo)
{
    boost::system::error_code ec;
    boost::json::value jv = boost::json::parse(jsonText, ec);
    if (ec) { errorOut = "Could not read plan file: " + ec.message(); return false; }
    LLSD doc = LlsdFromJson(jv);
    return fromLLSD(doc, errorOut, recordUndo);
}

// ─── Accessors & Helpers ───

WolfFloorPlanCanvas::StudioFloor* WolfFloorPlanCanvas::currentFloor()
{
    return (mFloorIdx >= 0 && mFloorIdx < (S32)mPlan.floors.size()) ? &mPlan.floors[mFloorIdx] : nullptr;
}
const WolfFloorPlanCanvas::StudioFloor* WolfFloorPlanCanvas::currentFloor() const
{
    return (mFloorIdx >= 0 && mFloorIdx < (S32)mPlan.floors.size()) ? &mPlan.floors[mFloorIdx] : nullptr;
}

WolfFloorPlanCanvas::RoomBlock* WolfFloorPlanCanvas::findRoomBlock(const std::string& id)
{
    if (auto* f = currentFloor()) for (auto& r : f->rooms) if (r.id == id) return &r;
    return nullptr;
}
WolfFloorPlanCanvas::WallOpening* WolfFloorPlanCanvas::findOpening(const std::string& id)
{
    if (auto* f = currentFloor()) for (auto& o : f->openings) if (o.id == id) return &o;
    return nullptr;
}
WolfFloorPlanCanvas::StairItem* WolfFloorPlanCanvas::findStair(const std::string& id)
{
    if (auto* f = currentFloor()) for (auto& s : f->stairs) if (s.id == id) return &s;
    return nullptr;
}
WolfFloorPlanCanvas::CompItem* WolfFloorPlanCanvas::findComponent(const std::string& id)
{
    if (auto* f = currentFloor()) for (auto& c : f->components) if (c.id == id) return &c;
    return nullptr;
}
WolfFloorPlanCanvas::DividerWall* WolfFloorPlanCanvas::findDivider(const std::string& id)
{
    if (auto* f = currentFloor()) for (auto& d : f->dividers) if (d.id == id) return &d;
    return nullptr;
}

std::string WolfFloorPlanCanvas::selectedLabel() const
{
    if (mSel.kind == SelKind::RoomBlock) return "Room / Deck";
    if (mSel.kind == SelKind::Opening) return "Door / Window";
    if (mSel.kind == SelKind::Stair) return "Stairs";
    if (mSel.kind == SelKind::Component) return "Item";
    if (mSel.kind == SelKind::Divider) return "Divider Wall";
    return "Exterior / Plan";
}

std::string WolfFloorPlanCanvas::statsText() const
{
    const StudioFloor* fl = currentFloor();
    if (!fl) return "";
    S32 rooms = 0, decks = 0;
    F32 area = 0.f;
    for (const auto& r : fl->rooms)
    {
        if (r.kind == "room") { rooms++; area += std::fabs(r.x1 - r.x0) * std::fabs(r.y1 - r.y0); }
        else decks++;
    }
    const S32 wc = (mFloorIdx < (S32)mCompiled.size()) ? (S32)mCompiled[mFloorIdx].walls.size() : 0;
    return llformat("L%d: %d rooms (%.1f m2), %d decks, %d walls", mFloorIdx, rooms, area, decks, wc);
}

std::string WolfFloorPlanCanvas::nextId(const char* prefix) const
{
    S32 mx = -1;
    auto scan = [&](const std::string& id) {
        if (id.size() > 1 && id[0] == prefix[0])
        {
            char* end = nullptr;
            const long v = std::strtol(id.c_str() + 1, &end, 10);
            if (end && *end == '\0') mx = llmax(mx, (S32)v);
        }
    };
    for (const auto& f : mPlan.floors)
    {
        for (const auto& r : f.rooms) { scan(r.id); if (!r.mergeGroup.empty() && prefix[0] == 'g') scan(r.mergeGroup); }
        for (const auto& o : f.openings) scan(o.id);
        for (const auto& s : f.stairs) scan(s.id);
        for (const auto& c : f.components) scan(c.id);
        for (const auto& d : f.dividers) scan(d.id);
    }
    return std::string(prefix) + std::to_string(mx + 1);
}

LLColor4 WolfFloorPlanCanvas::hexToColor(const std::string& hex, const LLColor4& fallback)
{
    if (hex.size() != 7 || hex[0] != '#') return fallback;
    char* end = nullptr;
    const unsigned long v = std::strtoul(hex.c_str() + 1, &end, 16);
    if (!end || *end != '\0') return fallback;
    return LLColor4((F32)((v >> 16) & 0xff) / 255.f, (F32)((v >> 8) & 0xff) / 255.f, (F32)(v & 0xff) / 255.f, 1.f);
}

std::string WolfFloorPlanCanvas::colorToHex(const LLColor4& c)
{
    const S32 r = (S32)std::lround(clampf(c.mV[0], 0.f, 1.f) * 255.f);
    const S32 g = (S32)std::lround(clampf(c.mV[1], 0.f, 1.f) * 255.f);
    const S32 b = (S32)std::lround(clampf(c.mV[2], 0.f, 1.f) * 255.f);
    return llformat("#%02x%02x%02x", r, g, b);
}

void WolfFloorPlanCanvas::notifyPlanEdited(bool markDirty)
{
    recomputeCompiled();
    deconflictFloorObstacles(mFloorIdx);
    if (mFloorIdx > 0)
        deconflictFloorObstacles(mFloorIdx - 1);
    if (mFloorIdx + 1 < (S32)mPlan.floors.size())
        deconflictFloorObstacles(mFloorIdx + 1);
    notifyChanged(markDirty);
}

void WolfFloorPlanCanvas::notifyChanged(bool markDirty)
{
    recomputeCompiled();
    if (mOnChanged) mOnChanged();
    if (markDirty && mOnDirty) mOnDirty();
}

void WolfFloorPlanCanvas::emitStatus(const std::string& msg, bool err)
{
    if (mOnStatus) mOnStatus(msg, err);
}
