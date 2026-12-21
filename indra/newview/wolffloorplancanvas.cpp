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
#include "vk/wolfcoreloader.h"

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
    F32 q05(F32 v) { return std::round(v * 20.f) / 20.f; }

    // Studio WolfCore C-ABI bridge helpers
    std::map<std::string, std::string>& fpCompTitleCache()
    {
        static std::map<std::string, std::string> cache;
        return cache;
    }

    template <typename CallFn>
    bool fpQueryString(CallFn&& fn, std::string& out)
    {
        out.clear();
        std::string buf(4096, '\0');
        int32_t needed = fn(buf.data(), buf.size());
        if (needed < 0) return false;
        if (static_cast<size_t>(needed) >= buf.size())
        {
            buf.assign(static_cast<size_t>(needed) + 1, '\0');
            needed = fn(buf.data(), buf.size());
            if (needed < 0) return false;
        }
        buf.resize(static_cast<size_t>(needed));
        out = std::move(buf);
        return true;
    }

    LLSD fpJsonToLLSD(const std::string& text)
    {
        boost::system::error_code ec;
        boost::json::value jv = boost::json::parse(text, ec);
        if (ec) return LLSD();
        return LlsdFromJson(jv);
    }

    LLSD fpRoomToLLSD(const WolfFloorPlanCanvas::RoomBlock& r)
    {
        LLSD rm = LLSD::emptyMap();
        rm["id"] = r.id; rm["kind"] = r.kind; rm["label"] = r.label;
        rm["x0"] = r.x0; rm["y0"] = r.y0; rm["x1"] = r.x1; rm["y1"] = r.y1;
        rm["mergeGroup"] = r.mergeGroup;
        rm["floorMat"] = r.floorMat; rm["floorColor"] = r.floorColor;
        rm["wallMat"] = r.wallMat; rm["wallColor"] = r.wallColor;
        rm["ceilingMat"] = r.ceilingMat; rm["ceilingColor"] = r.ceilingColor;
        rm["railing"] = r.railing;
        return rm;
    }

    LLSD fpFloorToLLSD(const WolfFloorPlanCanvas::StudioFloor& f)
    {
        LLSD fm = LLSD::emptyMap();
        fm["level"] = f.level;
        fm["heightM"] = f.heightM;
        fm["slabThicknessM"] = f.slabThicknessM;
        LLSD rms = LLSD::emptyArray();
        for (const auto& r : f.rooms) rms.append(fpRoomToLLSD(r));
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
            WolfFloorPlanCanvas::componentInstanceHalfExtents(c, hx, hy, ch);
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
        return fm;
    }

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
    mWallMats.clear();
    mFloorMats.clear();
    mRoofMats.clear();
    mTrimMats.clear();
    mOpeningSpecs.clear();
    mStairSpecs.clear();
    mRoofStyles.clear();
    mComponentTypes.clear();
    mRailingStyles.clear();
    mThemes.clear();

    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->default_catalogue_json)
    {
        rebuildPaletteCards();
        return;
    }
    std::string catJson;
    if (!fpQueryString([&](char* buf, size_t cap) { return fp->default_catalogue_json(buf, cap); }, catJson))
    {
        rebuildPaletteCards();
        return;
    }
    const LLSD cat = fpJsonToLLSD(catJson);
    if (!cat.isMap())
    {
        rebuildPaletteCards();
        return;
    }
    auto readMats = [](const LLSD& arr, std::vector<MatItem>& dst) {
        if (!arr.isArray()) return;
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
    if (cat["opening_types"].isArray())
    {
        for (const LLSD& o : llsd::inArray(cat["opening_types"]))
        {
            if (!o.isMap() || o["id"].asString().empty()) continue;
            mOpeningSpecs.push_back({ o["id"].asString(), strOr(o["title"], o["id"].asString()),
                                      strOr(o["category"], "door"), realOr(o["width_m"], 1.1f),
                                      realOr(o["height_m"], 2.4f), realOr(o["sill_m"], 0.0f) });
        }
    }
    if (cat["stair_types"].isArray())
    {
        for (const LLSD& s : llsd::inArray(cat["stair_types"]))
        {
            if (!s.isMap() || s["id"].asString().empty()) continue;
            mStairSpecs.push_back({ s["id"].asString(), strOr(s["title"], s["id"].asString()),
                                    realOr(s["width_m"], 1.25f), realOr(s["length_m"], 4.5f) });
        }
    }
    if (cat["roof_styles"].isArray())
    {
        for (const LLSD& r : llsd::inArray(cat["roof_styles"]))
        {
            if (r.isMap() && !r["id"].asString().empty())
                mRoofStyles.emplace_back(r["id"].asString(), strOr(r["title"], r["id"].asString()));
        }
    }
    if (cat["component_types"].isArray())
    {
        auto& titles = fpCompTitleCache();
        for (const LLSD& c : llsd::inArray(cat["component_types"]))
        {
            if (c.isMap() && !c["id"].asString().empty())
            {
                const std::string id = c["id"].asString();
                const std::string title = strOr(c["title"], id);
                mComponentTypes.emplace_back(id, title);
                titles[id] = title;
            }
        }
    }
    if (cat["railing_styles"].isArray())
    {
        for (const LLSD& r : llsd::inArray(cat["railing_styles"]))
        {
            if (!r.asString().empty()) mRailingStyles.push_back(r.asString());
        }
    }
    if (cat["themes"].isArray())
    {
        for (const LLSD& t : llsd::inArray(cat["themes"]))
        {
            if (!t.isMap() || t["id"].asString().empty()) continue;
            mThemes.push_back({
                t["id"].asString(),
                strOr(t["title"], t["id"].asString()),
                strOr(t["ext_mat"], "render"),
                strOr(t["ext_color"], "#ebe5d8"),
                strOr(t["roof_style"], "gable"),
                strOr(t["roof_mat"], "slate"),
                strOr(t["roof_color"], "#5d6873"),
                strOr(t["trim_mat"], "paint"),
                strOr(t["trim_color"], "#ece9e2"),
                strOr(t["floor_mat"], "floorboards"),
                strOr(t["floor_color"], "#b88e60")
            });
        }
    }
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
    std::vector<std::string> titles;
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->template_count || !fp->template_title_at) return titles;
    const uint32_t cnt = fp->template_count();
    titles.reserve(cnt);
    for (uint32_t i = 0; i < cnt; ++i)
    {
        std::string t;
        if (fpQueryString([&](char* buf, size_t cap) { return fp->template_title_at(i, buf, cap); }, t))
        {
            titles.push_back(std::move(t));
        }
    }
    return titles;
}

void WolfFloorPlanCanvas::loadStarterCottage()   { loadTemplate(0); }
void WolfFloorPlanCanvas::loadStarterFamily()    { loadTemplate(1); }
void WolfFloorPlanCanvas::loadStarterVilla()     { loadTemplate(2); }
void WolfFloorPlanCanvas::loadStarterTownhouse() { loadTemplate(3); }
void WolfFloorPlanCanvas::loadStarterTheatre()   { loadTemplate(4); }
void WolfFloorPlanCanvas::loadStarterOffice()    { loadTemplate(5); }
void WolfFloorPlanCanvas::loadStarterFactory()   { loadTemplate(6); }
void WolfFloorPlanCanvas::loadStarterStation()   { loadTemplate(7); }
void WolfFloorPlanCanvas::loadStarterCastle()    { loadTemplate(8); }

void WolfFloorPlanCanvas::loadBlankPlan()
{
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (fp && fp->template_plan_json)
    {
        std::string js;
        if (fpQueryString([&](char* buf, size_t cap) { return fp->template_plan_json(-1, buf, cap); }, js) &&
            studioFromLLSD(fpJsonToLLSD(js)))
        {
            mFloorIdx = 0;
            mSel = Selection();
            recomputeCompiled();
            return;
        }
    }
    mPlan = StudioPlan();
    mPlan.title = "My Custom House";
    mPlan.floors.clear();
    StudioFloor f;
    f.level = 0;
    mPlan.floors.push_back(std::move(f));
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
}

bool WolfFloorPlanCanvas::loadTemplate(S32 idx)
{
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->template_plan_json)
    {
        emitStatus("Building Studio requires the WolfCore runtime library (libwolfcore).", true);
        return false;
    }
    if (idx < -1 || (fp->template_count && idx >= static_cast<S32>(fp->template_count())))
    {
        return false;
    }
    std::string js;
    if (!fpQueryString([&](char* buf, size_t cap) { return fp->template_plan_json(idx, buf, cap); }, js))
    {
        emitStatus("Building Studio failed to load template from WolfCore.", true);
        return false;
    }
    const LLSD doc = fpJsonToLLSD(js);
    if (!doc.isMap()) return false;
    pushUndoSnapshot();
    if (!studioFromLLSD(doc)) return false;
    mFloorIdx = 0;
    mSel = Selection();
    recomputeCompiled();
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

    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->compile_floor_json) return out;

    const std::string fjson = boost::json::serialize(LlsdToJson(fpFloorToLLSD(sf)));
    std::string outJson;
    if (!fpQueryString([&](char* buf, size_t cap) {
            return fp->compile_floor_json(fjson.c_str(), mPlan.extMat.c_str(), mPlan.extColor.c_str(), buf, cap);
        }, outJson))
    {
        return out;
    }
    const LLSD d = fpJsonToLLSD(outJson);
    if (!d.isMap()) return out;

    out.level = d["level"].asInteger();
    out.heightM = realOr(d["heightM"], sf.heightM);
    out.slabThicknessM = realOr(d["slabThicknessM"], sf.slabThicknessM);
    if (d["vertices"].isArray())
    {
        for (const LLSD& v : llsd::inArray(d["vertices"]))
        {
            if (v.isArray() && v.size() >= 2)
                out.vertices.emplace_back((F32)v[0].asReal(), (F32)v[1].asReal());
        }
    }
    if (d["wallV0"].isArray())
        for (const LLSD& v : llsd::inArray(d["wallV0"])) out.wallV0.push_back(v.asInteger());
    if (d["wallV1"].isArray())
        for (const LLSD& v : llsd::inArray(d["wallV1"])) out.wallV1.push_back(v.asInteger());
    if (d["walls"].isArray())
    {
        for (const LLSD& w : llsd::inArray(d["walls"]))
        {
            out.walls.push_back({
                w["id"].asString(),
                realOr(w["x0"], 0.f), realOr(w["y0"], 0.f),
                realOr(w["x1"], 0.f), realOr(w["y1"], 0.f),
                realOr(w["thicknessM"], 0.28f),
                w["exterior"].asBoolean(),
                w["matA"].asString(), w["colorA"].asString(),
                w["matB"].asString(), w["colorB"].asString()
            });
        }
    }
    if (d["openings"].isArray())
    {
        for (const LLSD& o : llsd::inArray(d["openings"]))
        {
            out.openings.push_back({
                o["id"].asString(),
                o["wallIdx"].asInteger(),
                o["kind"].asString(),
                realOr(o["t"], 0.5f),
                realOr(o["widthM"], 1.1f),
                realOr(o["heightM"], 2.4f),
                realOr(o["sillM"], 0.f),
                strOr(o["swing"], "in_left"),
                o["mat"].asString(),
                o["color"].asString()
            });
        }
    }
    if (d["pins"].isArray())
    {
        for (const LLSD& p : llsd::inArray(d["pins"]))
        {
            out.pins.push_back({
                p["label"].asString(),
                realOr(p["x"], 0.f), realOr(p["y"], 0.f),
                p["floorMat"].asString(), p["floorColor"].asString(),
                p["ceilingMat"].asString(), p["ceilingColor"].asString()
            });
        }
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

    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->build_3d_mesh_json)
    {
        if (!mDragIn3D || mRadius3D <= 0.1f)
        {
            mCenter3D.set(0.f, 0.f, 1.5f);
            mRadius3D = 8.f;
        }
        return;
    }

    struct MeshSinkCtx
    {
        std::vector<Tri3D>* mesh = nullptr;
        WolfCoreFpBounds bounds{};
        bool has_bounds = false;
    } ctx{ &mMesh3D };

    auto sink = [](const WolfCoreFpVert* verts, uint32_t vert_count, const WolfCoreFpBounds* bounds, void* user)
    {
        auto* c = static_cast<MeshSinkCtx*>(user);
        if (bounds)
        {
            c->bounds = *bounds;
            c->has_bounds = true;
        }
        if (!verts || vert_count < 3u) return;
        const uint32_t ntri = vert_count / 3u;
        c->mesh->reserve(ntri);
        for (uint32_t i = 0; i < ntri; ++i)
        {
            const WolfCoreFpVert& v0 = verts[i * 3u + 0u];
            const WolfCoreFpVert& v1 = verts[i * 3u + 1u];
            const WolfCoreFpVert& v2 = verts[i * 3u + 2u];
            c->mesh->push_back({
                LLVector3(v0.px, v0.py, v0.pz),
                LLVector3(v1.px, v1.py, v1.pz),
                LLVector3(v2.px, v2.py, v2.pz),
                LLColor4(v0.r, v0.g, v0.b, 1.f),
                v0.a,
                false
            });
        }
    };

    const std::string pjson = boost::json::serialize(LlsdToJson(studioToLLSD()));
    fp->build_3d_mesh_json(pjson.c_str(), mDollhouse ? 1u : 0u, mFloorIdx, sink, &ctx);

    if (!mDragIn3D || mRadius3D <= 0.1f)
    {
        if (ctx.has_bounds)
        {
            mCenter3D.set(ctx.bounds.cx, ctx.bounds.cy, ctx.bounds.cz);
            mRadius3D = llmax(ctx.bounds.radius, 3.f);
        }
        else
        {
            mCenter3D.set(0.f, 0.f, 1.5f);
            mRadius3D = 8.f;
        }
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
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->component_spec)
    {
        return { kind, kind, 1.20f, 1.20f, 0.50f, 12.0f, 0.50f, 12.0f, 1.40f, true };
    }
    WolfCoreFpCompSpec sp{};
    fp->component_spec(kind.c_str(), &sp);
    const auto& titles = fpCompTitleCache();
    auto it = titles.find(kind);
    const std::string title = (it != titles.end()) ? it->second : kind;
    return { kind, title, sp.def_w, sp.def_d, sp.min_w, sp.max_w, sp.min_d, sp.max_d, sp.height_m, sp.resizable != 0u };
}

// static
bool WolfFloorPlanCanvas::componentIsResizable(const std::string& kind)
{
    return componentSpec(kind).resizable;
}

// static
void WolfFloorPlanCanvas::componentHalfExtents(const std::string& kind, F32& outHX, F32& outHY, F32& outH)
{
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (fp && fp->component_half_extents)
    {
        fp->component_half_extents(kind.c_str(), &outHX, &outHY, &outH);
        return;
    }
    outHX = 0.60f; outHY = 0.60f; outH = 1.40f;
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
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (fp && fp->stair_half_extents)
    {
        fp->stair_half_extents(kind.c_str(), widthM, lengthM, zone, &outHX, &outHY);
        return;
    }
    outHX = lengthM * 0.5f;
    outHY = widthM * 0.5f;
}

// static
bool WolfFloorPlanCanvas::obbOverlap2D(F32 cx0, F32 cy0, F32 hx0, F32 hy0, F32 deg0,
                                       F32 cx1, F32 cy1, F32 hx1, F32 hy1, F32 deg1)
{
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (fp && fp->obb_overlap_2d)
    {
        return fp->obb_overlap_2d(cx0, cy0, hx0, hy0, deg0, cx1, cy1, hx1, hy1, deg1) != 0u;
    }
    return false;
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
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->check_pose_blocked_json) return false;
    LLSD req = LLSD::emptyMap();
    req["plan"] = studioToLLSD();
    req["floor_idx"] = floorIdx;
    req["cx"] = cx; req["cy"] = cy;
    req["hx"] = hx; req["hy"] = hy;
    req["yaw_deg"] = yawDeg;
    req["mouth_only"] = mouthOnly;
    if (!excludeStairId.empty()) req["exclude_stair_id"] = excludeStairId;
    if (!stairKind.empty()) req["stair_kind"] = stairKind;
    if (stairWidthM > 0.f) req["stair_width_m"] = stairWidthM;
    if (stairLengthM > 0.f) req["stair_length_m"] = stairLengthM;
    req["ignore_floor_stairs"] = ignoreFloorStairs;
    req["tight_doors"] = tightDoors;
    if (reqUpRoom) req["req_up_room"] = fpRoomToLLSD(*reqUpRoom);
    const std::string rjson = boost::json::serialize(LlsdToJson(req));
    char reason[256] = {};
    const int32_t rc = fp->check_pose_blocked_json(rjson.c_str(), reason, sizeof(reason));
    if (rc == 1 && outReason) *outReason = reason;
    return rc == 1;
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
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->resolve_clear_pose_json) return false;
    LLSD req = LLSD::emptyMap();
    req["plan"] = studioToLLSD();
    req["floor_idx"] = floorIdx;
    req["req_x"] = reqX; req["req_y"] = reqY;
    req["hx"] = hx; req["hy"] = hy;
    req["body_hx"] = bodyHX; req["body_hy"] = bodyHY;
    req["yaw_deg"] = yawDeg;
    req["mouth_only"] = mouthOnly;
    req["clamp_inside"] = clampInside;
    if (!excludeStairId.empty()) req["exclude_stair_id"] = excludeStairId;
    if (!stairKind.empty()) req["stair_kind"] = stairKind;
    if (stairWidthM > 0.f) req["stair_width_m"] = stairWidthM;
    if (stairLengthM > 0.f) req["stair_length_m"] = stairLengthM;
    const std::string rjson = boost::json::serialize(LlsdToJson(req));
    std::string resJson;
    if (!fpQueryString([&](char* buf, size_t cap) { return fp->resolve_clear_pose_json(rjson.c_str(), buf, cap); }, resJson))
    {
        return false;
    }
    const LLSD res = fpJsonToLLSD(resJson);
    if (!res.isMap()) return false;
    outX = realOr(res["x"], reqX);
    outY = realOr(res["y"], reqY);
    outNudged = res["nudged"].asBoolean();
    if (outYawDeg) *outYawDeg = realOr(res["yaw_deg"], yawDeg);
    return res["ok"].asBoolean();
}

bool WolfFloorPlanCanvas::snapTeleporterToWall(S32 floorIdx, F32 reqX, F32 reqY, F32& outX, F32& outY, F32& outYawDeg) const
{
    outX = r2(reqX); outY = r2(reqY); outYawDeg = 0.f;
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->snap_teleporter_json) return false;
    const std::string pjson = boost::json::serialize(LlsdToJson(studioToLLSD()));
    return fp->snap_teleporter_json(pjson.c_str(), floorIdx, reqX, reqY, &outX, &outY, &outYawDeg) != 0u;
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
        const std::string emptyMsg = WolfCoreLoader::floorPlanApi()
            ? std::string("Drop rooms here or on 2D plan")
            : std::string("Building Studio requires the WolfCore runtime library (libwolfcore).");
        LLFontGL::getFontSansSerif()->renderUTF8(
            emptyMsg, 0, (F32)vp.getCenterX(), (F32)vp.getCenterY(),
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
    const WolfCoreFloorPlanApi* fp = WolfCoreLoader::floorPlanApi();
    if (!fp || !fp->ensure_teleporters_json) return;
    const std::string pjson = boost::json::serialize(LlsdToJson(studioToLLSD()));
    std::string outJson;
    if (!fpQueryString([&](char* buf, size_t cap) { return fp->ensure_teleporters_json(pjson.c_str(), buf, cap); }, outJson))
    {
        return;
    }
    const LLSD doc = fpJsonToLLSD(outJson);
    if (doc.isMap())
    {
        const S32 keepFloor = mFloorIdx;
        studioFromLLSD(doc);
        mFloorIdx = llclamp(keepFloor, 0, llmax(0, (S32)mPlan.floors.size() - 1));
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
