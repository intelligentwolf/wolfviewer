/**
 * @file wolffloaterbuildinggen.cpp
 * @brief WolfViewer: the Building Generator. See wolffloaterbuildinggen.h and
 *        region-terrain-work/building-generator-2026-11-01/README.md ("Viewer contract").
 *        Its transport, credits handling, error words and polling are the Plane Builder's (wolffloaterplanebuilder.cpp).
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

#include "wolffloaterbuildinggen.h"

#include <algorithm>
#include <cmath>
#include <sstream>

#include <boost/json.hpp>

#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llcolorswatch.h"
#include "llcombobox.h"
#include "llcoros.h"
#include "llfilepicker.h"
#include "llfocusmgr.h"
#include "lllineeditor.h"
#include "lllocalcliprect.h"
#include "llrender.h"
#include "llrender2dutils.h"
#include "llscrollcontainer.h"   // [TICKET 529 PATTERN 2026-11-05/]
#include "llsdjson.h"
#include "llspinctrl.h"
#include "lltabcontainer.h"
#include "lltextbox.h"
#include "lltexteditor.h"
#include "lltexturectrl.h"
#include "lluicolortable.h"
#include "lluictrlfactory.h"
#include "llviewermenufile.h"   // LLFilePickerReplyThread
#include "llviewertexture.h"    // [PICTURE 2026-11-22] WolfPicture::Picture holds an LLPointer<LLViewerTexture> (complete type for its ref/unref)
#include "llweb.h"
#include "wolfai.h"
#include "wolfcave.h"
#include "wolffloaterfit.h"     // [TICKET 529 PATTERN 2026-11-05/]
#include "wolffloorplancanvas.h"
#include "wolfgrid.h"
#include "wolfpicture.h"      // [PICTURE 2026-11-22/]

namespace
{
    // Source: building-generator-2026-11-01/README.md "Endpoint https://wolfstorm.app/php/building_gen.php".
    const char* YARD_URL = "https://wolfstorm.app/php/building_gen.php";
    // Source: building-generator-2026-11-01/README.md "retries 0, timeout 60 s" (the Plane Builder's transport).
    constexpr F32 TIMEOUT_S = 60.f;
    // Source: building-generator-2026-11-01/README.md "Polling: the window polls status every 5 s, only while it is open and
    // the job is queued or running".
    constexpr F32 POLL_S = 5.f;
    // The quote is asked for once the request and style have been still this long (the brief: "debounced ~1 s").
    constexpr F32 QUOTE_SETTLE_S = 1.f;
    // Source: wolfstorm/php/buildinggen_lib.php BG_REQUEST_MAX = 2500 (ticket 985, 2026-11-22: a resident's 2,400-character
    // description was cut to 600 and the builder lost every detail after it).
    constexpr S32 REQUEST_MAX_CHARS = 2500;
    // Source: building-generator-2026-11-01/README.md preview "At most 30,000 triangles".
    constexpr S32 PREVIEW_MAX_TRIS = 30000;
    // A mesh of 30,000 triangles needs at most 90,000 corners; more than that is not a preview of the contract.
    constexpr S32 PREVIEW_MAX_VERTS = PREVIEW_MAX_TRIS * 3;
    // Source: building-generator-2026-11-01/README.md "The styles list ... first entry "Let the generator decide" = auto".
    const char* STYLE_AUTO = "auto";
    // Source: building-generator-2026-11-01/README.md OPTIONS (four keys); the window has a box for each.
    constexpr size_t OPTION_BOXES = 4;

    constexpr F32 TURN_RAD_PER_S = F_TWO_PI / 30.f;     // a little slower than the plane's 24 s: a building is studied
    constexpr F32 ELEVATION_RAD = 24.f * DEG_TO_RAD;    // higher than the plane's 18: the roofs and the layout show

    LLColor4 rgb(S32 r, S32 g, S32 b) { return LLColor4((F32)r / 255.f, (F32)g / 255.f, (F32)b / 255.f, 1.f); }
    // As WolfPlanePreview's sky and ink (wolffloaterplanebuilder.cpp).
    const LLColor4 SKY_TOP = rgb(150, 182, 210), SKY_BOTTOM = rgb(214, 226, 236), INK = rgb(40, 48, 60);

    // As wolffloaterplanebuilder.cpp yardError: the yard's own words when it gave them.
    std::string yardError(S32 status, const LLSD& reply, const std::string& transport)
    {
        if (reply.isMap() && reply.has("error") && !reply["error"].asString().empty()) return reply["error"].asString();
        switch (status)
        {
            case 200: return "The yard refused it without saying why.";
            case 400: return "The yard could not read the request - update WolfViewer and try again.";
            case 401: return "The grid could not confirm you are signed in - log out and back in, then try again.";
            case 403: return "The grid did not accept your session - log out and back in, then try again.";
            case 404: return "The Building Generator yard is not open on this grid yet.";
            case 413: return "The request was too large for the yard.";
            case 429: return "Too many requests - wait a moment and try again.";
            case 500: return "The yard hit an error - try again in a moment.";
            case 503: return "The yard is not answering - try again in a moment.";
            default:
                return transport.empty() ? llformat("The yard answered HTTP %d.", status)
                                         : "Could not reach the yard: " + transport;
        }
    }

    S32 intOr(const LLSD& v, S32 fallback) { return v.isUndefined() ? fallback : v.asInteger(); }

    // A web address the sources list may show as a link: http(s) only, no spaces or control characters (so it can never be a
    // secondlife:/// command or break the line).
    bool webAddress(const std::string& url)
    {
        if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return false;
        for (char ch : url)
        {
            if ((unsigned char)ch <= ' ' || ch == 0x7f) return false;
        }
        return true;
    }
}

// ═════════════════════════════════════════════════════════════════════════════════════════════════════════════════════
// WolfBuildingPreview (copied from WolfPlanePreview, wolffloaterplanebuilder.cpp)
// ═════════════════════════════════════════════════════════════════════════════════════════════════════════════════════

WolfBuildingPreview::WolfBuildingPreview(const Params& p)
    : LLView(p)
{
    mTurn.reset();
}

// static
std::shared_ptr<const WolfBuildingPreview::Mesh> WolfBuildingPreview::parse(const LLSD& pv)
{
    // Source: building-generator-2026-11-01/README.md preview: "v = x,y,z centimetres (ints; X east, Y north, Z up, origin =
    // the centre of the footprint on the ground); t = 4 ints per triangle a,b,c,colour where colour indexes palette
    // ([[r,g,b], ...], 0..255) ... At most 30,000 triangles." Checked as WolfPlanePreview::parse checks the plane's: lengths a
    // multiple of 3 / 4, every index in range; anything else and there is no picture rather than a wrong one.
    if (!pv.isMap() || !pv["v"].isArray() || !pv["t"].isArray() || !pv["palette"].isArray()) return nullptr;
    auto m = std::make_shared<Mesh>();

    const LLSD& pal = pv["palette"];
    const S32 np = (S32)pal.size();          // LLSD::size() is size_t (MSVC C4267 is an error)
    if (np <= 0 || np > 65535) return nullptr;
    m->palette.reserve(np);
    for (S32 i = 0; i < np; ++i)
    {
        const LLSD& c = pal[i];
        if (!c.isArray() || c.size() != 3) return nullptr;
        const S32 r = c[0].asInteger(), g = c[1].asInteger(), b = c[2].asInteger();
        if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) return nullptr;
        m->palette.push_back(rgb(r, g, b));
    }

    const LLSD& v = pv["v"];
    if (v.size() % 3) return nullptr;
    const S32 nv = (S32)(v.size() / 3);
    if (nv <= 0 || nv > PREVIEW_MAX_VERTS) return nullptr;
    m->verts.reserve(nv);
    LLVector3 lo(F32_MAX, F32_MAX, F32_MAX), hi(-F32_MAX, -F32_MAX, -F32_MAX);
    for (S32 i = 0; i < nv; ++i)
    {
        LLVector3 p((F32)v[i * 3].asInteger() / 100.f, (F32)v[i * 3 + 1].asInteger() / 100.f, (F32)v[i * 3 + 2].asInteger() / 100.f);
        lo.set(llmin(lo.mV[0], p.mV[0]), llmin(lo.mV[1], p.mV[1]), llmin(lo.mV[2], p.mV[2]));
        hi.set(llmax(hi.mV[0], p.mV[0]), llmax(hi.mV[1], p.mV[1]), llmax(hi.mV[2], p.mV[2]));
        m->verts.push_back(p);
    }

    const LLSD& t = pv["t"];
    if (t.size() % 4) return nullptr;
    const S32 nt = (S32)(t.size() / 4);
    if (nt <= 0 || nt > PREVIEW_MAX_TRIS) return nullptr;
    m->tris.reserve(nt);
    for (S32 i = 0; i < nt; ++i)
    {
        const S32 a = t[i * 4].asInteger(), b = t[i * 4 + 1].asInteger(), c = t[i * 4 + 2].asInteger();
        const S32 k = t[i * 4 + 3].asInteger();
        if (a < 0 || b < 0 || c < 0 || a >= nv || b >= nv || c >= nv) return nullptr;
        if (k < 0 || k >= np) return nullptr;
        m->tris.push_back(Tri{ (U32)a, (U32)b, (U32)c, (U16)k });
    }
    m->centre = (lo + hi) * 0.5f;
    const LLVector3 ext = hi - lo;
    // It turns about Z, so the footprint's diagonal is what has to fit across the picture.
    m->radius = llmax(0.5f * sqrtf(ext.mV[0] * ext.mV[0] + ext.mV[1] * ext.mV[1]), 0.5f * ext.mV[2], 1.f);
    return m;
}

bool WolfBuildingPreview::handleMouseDown(S32 x, S32 y, MASK mask)
{
    mDragging = true;
    mLastX = x;
    gFocusMgr.setMouseCapture(this);
    return true;
}

bool WolfBuildingPreview::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (mDragging)
    {
        mDragging = false;
        gFocusMgr.setMouseCapture(nullptr);
        mTurn.reset();
    }
    return true;
}

void WolfBuildingPreview::onMouseCaptureLost()
{
    mDragging = false;
    mTurn.reset();
}

bool WolfBuildingPreview::handleHover(S32 x, S32 y, MASK mask)
{
    if (mDragging)
    {
        mYaw += (F32)(x - mLastX) * 0.01f;
        mLastX = x;
    }
    return LLView::handleHover(x, y, mask);
}

void WolfBuildingPreview::draw()
{
    const LLRect r = getLocalRect();
    LLLocalClipRect clip(r);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gGL.begin(LLRender::TRIANGLES);
    gGL.color4fv(SKY_TOP.mV);    gGL.vertex2i(r.mLeft, r.mTop);
    gGL.color4fv(SKY_BOTTOM.mV); gGL.vertex2i(r.mLeft, r.mBottom);
    gGL.color4fv(SKY_BOTTOM.mV); gGL.vertex2i(r.mRight, r.mBottom);
    gGL.color4fv(SKY_TOP.mV);    gGL.vertex2i(r.mLeft, r.mTop);
    gGL.color4fv(SKY_BOTTOM.mV); gGL.vertex2i(r.mRight, r.mBottom);
    gGL.color4fv(SKY_TOP.mV);    gGL.vertex2i(r.mRight, r.mTop);
    gGL.end();

    if (!mMesh)
    {
        if (!mMessage.empty())
        {
            LLFontGL::getFontSansSerif()->renderUTF8(mMessage, 0, r.getCenterX(), r.getCenterY(), INK, LLFontGL::HCENTER, LLFontGL::VCENTER);
        }
        LLView::draw();
        return;
    }
    if (!mDragging)
    {
        mYaw += TURN_RAD_PER_S * llmin(mTurn.getElapsedTimeF32(), 0.1f);
        mTurn.reset();
        if (mYaw > F_TWO_PI) mYaw -= F_TWO_PI;
    }
    if (mYaw < 0.f) mYaw += F_TWO_PI;
    const Mesh& m = *mMesh;
    const F32 ce = cosf(ELEVATION_RAD), se = sinf(ELEVATION_RAD);
    // the turned mesh reaches radius * (cos e + sin e) up the picture at most; keep it inside with a margin
    const F32 px_per_m = 0.47f * (F32)llmin(r.getWidth(), r.getHeight()) / (m.radius * (ce + se));
    const F32 cx = (F32)r.getCenterX(), cy = (F32)r.getCenterY();
    const F32 ca = cosf(mYaw), sa = sinf(mYaw);
    mProj.resize(m.verts.size());
    for (size_t i = 0; i < m.verts.size(); ++i)
    {
        const LLVector3 p = m.verts[i] - m.centre;
        const F32 x1 = p.mV[0] * ca - p.mV[1] * sa;
        const F32 y1 = p.mV[0] * sa + p.mV[1] * ca;
        const F32 y2 = y1 * ce - p.mV[2] * se;
        const F32 z2 = y1 * se + p.mV[2] * ce;
        mProj[i].set(cx + x1 * px_per_m, cy + z2 * px_per_m, y2);
    }
    // Every face is drawn, back to front. Unlike the plane's, no face is culled by its winding: the contract does not say which
    // way the generator winds its triangles, and the painter's order covers the far sides anyway.
    mOrder.clear();
    mOrder.reserve(m.tris.size());
    for (U32 i = 0; i < (U32)m.tris.size(); ++i)
    {
        const Tri& t = m.tris[i];
        mOrder.emplace_back(mProj[t.a].mV[2] + mProj[t.b].mV[2] + mProj[t.c].mV[2], i);
    }
    std::sort(mOrder.begin(), mOrder.end(), [](const std::pair<F32, U32>& l, const std::pair<F32, U32>& rr) { return l.first > rr.first; });
    LLVector3 light(-0.4f, -0.6f, 0.7f);
    light.normalize();
    gGL.begin(LLRender::TRIANGLES);
    for (const auto& o : mOrder)
    {
        const Tri& t = m.tris[o.second];
        const LLColor4& col = m.palette[t.colour];
        const LLVector3 &a = mProj[t.a], &b = mProj[t.b], &c = mProj[t.c];
        LLVector3 n = (b - a) % (c - a);
        n.normalize();
        const F32 shade = 0.55f + 0.45f * fabsf(n * light);
        gGL.color4f(col.mV[VRED] * shade, col.mV[VGREEN] * shade, col.mV[VBLUE] * shade, 1.f);
        gGL.vertex2f(a.mV[0], a.mV[1]);
        gGL.vertex2f(b.mV[0], b.mV[1]);
        gGL.vertex2f(c.mV[0], c.mV[1]);
    }
    gGL.end();
    LLView::draw();
}

// ═════════════════════════════════════════════════════════════════════════════════════════════════════════════════════
// WolfFloaterBuildingGen
// ═════════════════════════════════════════════════════════════════════════════════════════════════════════════════════

WolfFloaterBuildingGen::WolfFloaterBuildingGen(const LLSD& key)
    : LLFloater(key)
{
}

WolfFloaterBuildingGen::~WolfFloaterBuildingGen()
{
    if (LLFloater* tp = mFpTexPicker.get()) tp->closeFloater();
    if (mPreview && gFocusMgr.getMouseCapture() == mPreview) gFocusMgr.setMouseCapture(nullptr);
    if (mFloorCanvas && gFocusMgr.getMouseCapture() == mFloorCanvas) gFocusMgr.setMouseCapture(nullptr);
}

bool WolfFloaterBuildingGen::postBuild()
{
    mRequest = getChild<LLTextEditor>("request_text");
    mCounter = getChild<LLTextBox>("request_counter");
    mStyle = getChild<LLComboBox>("style");
    mStyleInfo = getChild<LLTextEditor>("style_info");
    for (size_t i = 0; i < OPTION_BOXES; ++i)
    {
        mOptionBoxes.push_back(getChild<LLCheckBoxCtrl>(llformat("option_%d", (S32)i + 1)));
    }
    mOptionIds.assign(OPTION_BOXES, std::string());
    mQuote = getChild<LLTextEditor>("quote_text");
    mAccess = getChild<LLTextBox>("access_text");
    mPlanTitle = getChild<LLTextBox>("plan_title");
    mPlanText = getChild<LLTextEditor>("plan_text");
    mBudget = getChild<LLTextBox>("budget_text");
    mSourcesLabel = getChild<LLTextBox>("sources_label");
    mSources = getChild<LLTextEditor>("sources_text");
    mPrice = getChild<LLTextEditor>("price_text");
    mBalance = getChild<LLTextBox>("balance_text");
    mStatus = getChild<LLTextBox>("status_text");
    mPlanBtn = getChild<LLButton>("plan_btn");
    mBuildBtn = getChild<LLButton>("build_btn");
    mBuyBtn = getChild<LLButton>("buy_btn");
    mCancelBtn = getChild<LLButton>("cancel_btn");
    // [TICKET 529 PATTERN 2026-11-05] Paul "fix 2": 720 x 706 ran past a 1360 x 768 screen at UI scale 1.35. The body scrolls
    // (floater_wolf_building_gen.xml body_scroll) and draw() keeps the window inside the snap rect (wolffloaterfit.h). The
    // XML's height is read here: llfloater.cpp:3845-3852 runs postBuild before the saved rect is applied.
    mScroll = getChild<LLScrollContainer>("body_scroll");
    mNaturalHeight = getRect().getHeight();
    mUserWidth = llmax(getMinWidth(), getRect().getWidth());
    mUserHeight = llmax(getMinHeight(), getRect().getHeight());

    LLPanel* holder = getChild<LLPanel>("preview_panel");
    WolfBuildingPreview::Params pp;
    pp.name = "building_preview";
    pp.rect = holder->getLocalRect();
    pp.follows.flags = FOLLOWS_ALL;
    pp.mouse_opaque = true;
    mPreview = LLUICtrlFactory::create<WolfBuildingPreview>(pp);
    holder->addChild(mPreview);
    mPreview->setMessage(getString("no_plan_yet"));

    // [PICTURE 2026-11-22] the picture row: a thumbnail (WolfPictureView in picture_panel), Add a picture..., Remove picture
    mPictureAddBtn = getChild<LLButton>("picture_add_btn");
    mPictureRemoveBtn = getChild<LLButton>("picture_remove_btn");
    mPictureState = getChild<LLTextBox>("picture_state");
    LLPanel* picHolder = getChild<LLPanel>("picture_panel");
    WolfPictureView::Params vp;
    vp.name = "picture_view";
    vp.rect = picHolder->getLocalRect();
    vp.follows.flags = FOLLOWS_ALL;
    vp.mouse_opaque = false;
    mPictureView = LLUICtrlFactory::create<WolfPictureView>(vp);
    picHolder->addChild(mPictureView);
    mPictureAddBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onAddPicture(); });
    mPictureRemoveBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRemovePicture(); });
    showPictureState();

    mStyle->add(getString("style_auto"), LLSD(STYLE_AUTO));
    mStyle->selectFirstItem();

    initFloorPlanUi();

    // Each lambda captures only `this`; the floater owns the controls, so they never call it after it is gone.
    mRequest->setKeystrokeCallback([this](LLTextEditor*) { onRequestEdited(); });
    mStyle->setCommitCallback([this](LLUICtrl*, const LLSD&) { onStyleChanged(); });
    mPlanBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPlan(); });
    mBuildBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuild(); });
    mBuyBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBuyCredits(); });
    mCancelBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onCancelJob(); });

    clearPlan();
    onRequestEdited();
    setStatus(std::string(), false);
    updateControls();
    return true;
}

void WolfFloaterBuildingGen::onOpen(const LLSD& key)
{
    // [WOLF GRID GATE] as the Plane Builder: a Wolf-only window opened off Wolf says so and closes.
    if (!WolfGrid::isOnWolfTerritories())
    {
        WolfGrid::noteWolfOnly(getString("feature_name"));
        closeFloater();
        return;
    }
    mOpenFailed = false;
    if (isMinimized())
    {
        setMinimized(false);
    }
    if (getRect().getWidth() < getMinWidth() || getRect().getHeight() < getMinHeight())
    {
        reshape(llmax(1120, getMinWidth()), llmax(750, getMinHeight()), false);
        if (gFloaterView && getParent() == gFloaterView)
        {
            centerWithin(gFloaterView->getSnapRect());
        }
    }
    else if (gFloaterView && getParent() == gFloaterView)
    {
        gFloaterView->adjustToFitScreen(this, false);
    }
    mUserWidth = llmax(getMinWidth(), getRect().getWidth());
    mUserHeight = llmax(getMinHeight(), getRect().getHeight());
    if (mReady)
    {
        // the balance is read again every time the window opens (Paul: never cache it)
        request("credits", LLSD::emptyMap());
        if (!mJob.empty()) request("status", LLSD().with("job", mJob));
    }
    updateControls();
}

void WolfFloaterBuildingGen::setStatus(const std::string& text, bool error)
{
    if (!mStatus) return;
    mStatus->setText(text);
    mStatus->setColor(LLUIColorTable::instance().getColor(error ? "AlertCautionTextColor" : "LabelTextColor"));
}

void WolfFloaterBuildingGen::draw()
{
    // draw() runs only while the window is open, so nothing below asks the yard once it is closed.
    if (!mReady && !mBusy && !mOpenFailed && mRefused.empty() && WolfGrid::isOnWolfTerritoriesConfirmed())
    {
        mBusy = true;
        setStatus(getString("opening"), false);
        request("open", LLSD::emptyMap());
    }
    if (mReady && mAccessPlan && mQuoteDue && !mQuoting && mQuoteTimer.getElapsedTimeF32() > QUOTE_SETTLE_S)
    {
        mQuoteDue = false;
        if (hasInput() && mPictureChecking.empty() && WolfGrid::isOnWolfTerritoriesConfirmed())
        {
            mQuoting = true;
            request("quote", LLSD().with("request", requestText()).with("style", styleId()).with("picture", mPictureId));
        }
    }
    if (!mJob.empty() && !mPolling && mPoll.getElapsedTimeF32() > POLL_S && (mJobState == "queued" || mJobState == "running"))
    {
        mPolling = true;
        request("status", LLSD().with("job", mJob));
    }
    if (mFloorCanvas && mFpCoords)
    {
        const LLVector2 hw = mFloorCanvas->hoverWorld();
        mFpCoords->setText(llformat("%.2f, %.2f m", hw.mV[0], hw.mV[1]));
    }
    const bool isDrawTab = (mModeTabs && mModeTabs->getCurrentPanel() && mModeTabs->getCurrentPanel()->getName() == "draw_tab");
    if (!isMinimized() && gFloaterView && getParent() == gFloaterView)
    {
        const LLRect snap = gFloaterView->getSnapRect();
        if (snap.getWidth() >= 400 && snap.getHeight() >= 400)
        {
            if (isDrawTab)
            {
                // Keep user-chosen size (no one-way ratchet during OS minimize/tile), clamped only inside a valid snap rect.
                const S32 wantW = llclamp(mUserWidth, getMinWidth(), llmax(getMinWidth(), snap.getWidth()));
                const S32 wantH = llclamp(mUserHeight, getMinHeight(), llmax(getMinHeight(), snap.getHeight()));
                const LLRect r = getRect();
                if (r.getWidth() != wantW || r.getHeight() != wantH)
                {
                    reshape(wantW, wantH, false);
                }
                const LLRect r2 = getRect();
                S32 left = r2.mLeft;
                S32 bottom = r2.mBottom;
                if (left + r2.getWidth() > snap.mRight) left = snap.mRight - r2.getWidth();
                if (left < snap.mLeft) left = snap.mLeft;
                if (bottom + r2.getHeight() > snap.mTop) bottom = snap.mTop - r2.getHeight();
                if (bottom < snap.mBottom) bottom = snap.mBottom;
                if (left != r2.mLeft || bottom != r2.mBottom)
                {
                    setOrigin(left, bottom);
                }
            }
            else
            {
                WolfFloaterFit::fit(this, mNaturalHeight);   // [TICKET 529 PATTERN 2026-11-05/]
            }
        }
    }
    LLFloater::draw();
}

void WolfFloaterBuildingGen::handleReshape(const LLRect& new_rect, bool by_user)
{
    LLFloater::handleReshape(new_rect, by_user);
    if (by_user && !isMinimized())
    {
        mUserWidth = llmax(getMinWidth(), new_rect.getWidth());
        mUserHeight = llmax(getMinHeight(), new_rect.getHeight());
    }
}

void WolfFloaterBuildingGen::setMinimized(bool minimize)
{
    if (minimize == isMinimized()) return;
    if (minimize)
    {
        mUserWidth = llmax(getMinWidth(), getRect().getWidth());
        mUserHeight = llmax(getMinHeight(), getRect().getHeight());
        // Hide content BEFORE minimizing so stale hit rects cannot answer clicks on the collapsed bar.
        if (mModeTabs) mModeTabs->setVisible(false);
        if (mAccess) mAccess->setVisible(false);
        if (mStatus) mStatus->setVisible(false);
        if (mCancelBtn) mCancelBtn->setVisible(false);
        if (mPlanBtn) mPlanBtn->setVisible(false);
        if (mBuyBtn) mBuyBtn->setVisible(false);
        if (mBuildBtn) mBuildBtn->setVisible(false);
        LLFloater::setMinimized(true);
        if (gFloaterView && getParent() == gFloaterView)
        {
            const LLRect snap = gFloaterView->getSnapRect();
            if (snap.getWidth() >= 400 && snap.getHeight() >= 400)
            {
                const LLRect r = getRect();
                const S32 minL = snap.mLeft + 12;
                const S32 maxL = llmax(minL, snap.mRight - r.getWidth() - 12);
                const S32 minB = snap.mBottom + 56;
                const S32 maxB = llmax(minB, snap.mTop - 84);
                setOrigin(llclamp(r.mLeft, minL, maxL), llclamp(r.mBottom, minB, maxB));
            }
        }
    }
    else
    {
        LLFloater::setMinimized(false);
        if (mModeTabs) mModeTabs->setVisible(true);
        if (mStatus) mStatus->setVisible(true);
        if (mBuildBtn) mBuildBtn->setVisible(true);
        updateControls();
        const S32 wantW = llmax(getMinWidth(), mUserWidth);
        const S32 wantH = llmax(getMinHeight(), mUserHeight);
        if (getRect().getWidth() < getMinWidth() || getRect().getHeight() < getMinHeight())
        {
            reshape(wantW, wantH, false);
        }
        if (gFloaterView && getParent() == gFloaterView)
        {
            gFloaterView->adjustToFitScreen(this, false);
        }
    }
}

std::string WolfFloaterBuildingGen::requestText() const
{
    std::string text = mRequest->getText();
    LLStringUtil::trim(text);
    return text;
}

std::string WolfFloaterBuildingGen::styleId() const
{
    return std::string(STYLE_AUTO);
}

std::string WolfFloaterBuildingGen::quoteKey() const
{
    // [PICTURE] the picture is part of what is quoted and planned (a picture plan is priced with the picture's tokens)
    return styleId() + "\n" + mPictureId + "\n" + requestText();
}

LLSD WolfFloaterBuildingGen::options() const
{
    // Source: building-generator-2026-11-01/README.md OPTIONS {"war_damage": bool, "interiors": bool, "props": bool,
    // "night_lights": bool}: one key per catalogue option, from its box.
    LLSD o = LLSD::emptyMap();
    for (size_t i = 0; i < OPTION_BOXES; ++i)
    {
        if (!mOptionIds[i].empty()) o[mOptionIds[i]] = mOptionBoxes[i]->get();
    }
    return o;
}

void WolfFloaterBuildingGen::readCredits(const LLSD& reply)
{
    // Source: building-generator-2026-11-01/README.md open / credits / credits_short: balance, available, buyurl (read live)
    if (reply.has("balance")) mBalanceNow = intOr(reply["balance"], -1);
    if (reply.has("available")) mAvailable = intOr(reply["available"], -1);
    if (reply.has("buyurl") && !reply["buyurl"].asString().empty()) mBuyUrl = reply["buyurl"].asString();
}

void WolfFloaterBuildingGen::onOpenReply(const LLSD& reply)
{
    // Source: building-generator-2026-11-01/README.md "open": catalogue, price_rules, balance, available, buyurl, access,
    // active, last_plan
    mCatalogue = reply["catalogue"];
    readCredits(reply);
    // Source: wolfstorm/php/buildinggen_lib.php bg_open "price_rules" => {ai, minimum, build, note => BG_PRICE_NOTE}
    const std::string note = reply["price_rules"]["note"].asString();
    if (!note.empty()) mPriceNote = note;
    const LLSD& access = reply["access"];
    mAccessPlan = access["plan"].asBoolean();
    mAccessBuild = access["build"].asBoolean();
    mAccessReason = access["reason"].asString();

    // the styles: "Let the generator decide" first, then the catalogue's, each with its period and place as its tooltip
    mStyle->removeall();
    mStyle->add(getString("style_auto"), LLSD(STYLE_AUTO));
    for (const LLSD& s : llsd::inArray(mCatalogue["styles"]))
    {
        const std::string id = s["id"].asString();
        if (id.empty() || id == STYLE_AUTO) continue;
        std::string tip = s["period"].asString();
        if (!s["place"].asString().empty()) tip += (tip.empty() ? "" : ", ") + s["place"].asString();
        LLSD row;
        row["value"] = id;
        row["columns"][0]["value"] = s["title"].asString().empty() ? id : s["title"].asString();
        if (!tip.empty()) row["columns"][0]["tool_tip"] = tip;
        mStyle->addElement(row);
    }
    mStyle->selectFirstItem();

    // the four options, labelled and set as the catalogue says
    mOptionIds.assign(OPTION_BOXES, std::string());
    size_t n = 0;
    for (const LLSD& o : llsd::inArray(mCatalogue["options"]))
    {
        if (n >= OPTION_BOXES) break;
        const std::string id = o["id"].asString();
        if (id.empty()) continue;
        mOptionIds[n] = id;
        mOptionBoxes[n]->setLabel(o["title"].asString().empty() ? id : o["title"].asString());
        mOptionBoxes[n]->set(o["default"].asBoolean());
        ++n;
    }
    for (size_t i = 0; i < OPTION_BOXES; ++i)
    {
        mOptionBoxes[i]->setVisible(!mOptionIds[i].empty());
    }

    mReady = true;
    setStatus(std::string(), false);
    onStyleChanged();
    request("floorplan_catalogue", LLSD::emptyMap());

    const LLSD& active = reply["active"];
    const LLSD& last = reply["last_plan"];
    if (last.isMap() && last["plan"].isMap())
    {
        showPlan(last, true);
    }
    if (active.isMap())
    {
        showJob(active);
    }
    else if (mPlanId.empty())
    {
        setStatus(getString(mAccessPlan ? "start_hint" : "plan_not_allowed"), !mAccessPlan);
    }
    updateCredits();
    updateControls();
}

void WolfFloaterBuildingGen::onRequestEdited()
{
    // REQUEST_MAX_CHARS at most (the contract's): typing or pasting past it is cut back, and the counter turns amber
    LLWString w = mRequest->getWText();
    if ((S32)w.size() > REQUEST_MAX_CHARS)
    {
        w.resize(REQUEST_MAX_CHARS);
        mRequest->setText(wstring_to_utf8str(w));
        mRequest->endOfDoc();
    }
    LLStringUtil::format_map_t a;
    a["[N]"] = llformat("%d", (S32)w.size());
    a["[MAX]"] = llformat("%d", REQUEST_MAX_CHARS);
    mCounter->setText(getString("counter", a));
    mCounter->setColor(LLUIColorTable::instance().getColor((S32)w.size() >= REQUEST_MAX_CHARS ? "AlertCautionTextColor" : "LabelTextColor"));
    // the quote waits until the words have been still for a second
    // (a Plan it press still waiting for its quote stays pending: the reply sees the change and says so)
    mQuoteDue = true;
    mQuoteTimer.reset();
    showQuote();
    updateCredits();
    updateControls();
}

void WolfFloaterBuildingGen::onStyleChanged()
{
    const std::string id = styleId();
    std::string info = getString("style_auto_info");
    std::string tip;
    for (const LLSD& s : llsd::inArray(mCatalogue["styles"]))
    {
        if (s["id"].asString() != id) continue;
        tip = s["period"].asString();
        if (!s["place"].asString().empty()) tip += (tip.empty() ? "" : ", ") + s["place"].asString();
        info = s["summary"].asString().empty() ? tip : s["summary"].asString();
        break;
    }
    mStyleInfo->setText(info);
    mStyle->setToolTip(tip.empty() ? getString("style_tip") : tip);
    // (a Plan it press still waiting for its quote stays pending: the reply sees the change and says so)
    mQuoteDue = true;
    mQuoteTimer.reset();
    showQuote();
    updateCredits();
    updateControls();
}

void WolfFloaterBuildingGen::showQuote()
{
    // Source: building-generator-2026-11-01/README.md "Price": the quote is what designing it costs (the AI cost + 10%, never
    // more than at_most); research true: "This includes researching this style; you are charged what it really costs,
    // usually much less"
    if (mReady && !mAccessPlan)
    {
        mQuote->setText(std::string());     // no quote is asked for: access.reason says why (access_text)
        return;
    }
    if (!mPictureChecking.empty())
    {
        mQuote->setText(getString("quote_wait_picture"));
        return;
    }
    if (!hasInput())
    {
        mQuote->setText(getString("quote_empty"));
        return;
    }
    if (mQuoteFor != quoteKey() || mQuoteAtMost < 0)
    {
        mQuote->setText(getString("quote_working"));
        return;
    }
    LLStringUtil::format_map_t a;
    a["[N]"] = credits(mQuoteTypical);
    a["[M]"] = credits(mQuoteAtMost);
    std::string text = getString("quote_line", a);
    if (mQuoteResearch) text += " " + getString("quote_research");
    mQuote->setText(text);
}

std::string WolfFloaterBuildingGen::credits(S32 n) const
{
    LLStringUtil::format_map_t a;
    a["[N]"] = llformat("%d", n);
    return getString(n == 1 ? "credit_one" : "credit_many", a);
}

void WolfFloaterBuildingGen::showPriceIdle()
{
    // no plan on show: the yard's price sentence, or what will show here
    mPrice->setText(mPriceNote.empty() ? getString("price_empty") : mPriceNote);
}

void WolfFloaterBuildingGen::clearPlan()
{
    mPlanId.clear();
    mPlanPrice = -1;
    mPlanIsFloorPlan = false;
    mBuildAfterFpPreview = false;
    mFpBudgetText.clear();
    mPreview->setMesh(nullptr);
    mPreview->setMessage(getString("no_plan_yet"));
    mPlanTitle->setText(std::string());
    mPlanText->setText(getString("no_plan_text"));
    mBudget->setText(std::string());
    mSourcesLabel->setVisible(false);
    mSources->setVisible(false);
    mSources->setText(std::string());
    showPriceIdle();
}

void WolfFloaterBuildingGen::markPlanEarlier()
{
    // [t1006 2026-11-23] the plan on show is not what the last request asked for (that one failed): said in its title and,
    // in bold first, in its words (the words already there follow as plain text)
    const std::string title = mPlanTitle->getText();
    if (title.rfind(getString("plan_earlier_prefix"), 0) == 0) return;      // already marked (a second failure)
    LLStringUtil::format_map_t a;
    a["[TITLE]"] = title;
    mPlanTitle->setText(getString("plan_earlier_title", a));
    const std::string was = mPlanText->getText();
    LLStyle::Params noteStyle;
    noteStyle.font = LLFontGL::getFontSansSerifBold();
    mPlanText->setText(std::string());
    mPlanText->appendText(getString("plan_earlier_note"), false, noteStyle);
    if (!was.empty()) mPlanText->appendText(was, true);
    if (mScroll) mScroll->goToTop();
}

void WolfFloaterBuildingGen::showPlan(const LLSD& o, bool fromLastTime)
{
    // Source: building-generator-2026-11-01/README.md PLAN JOB when done: plan {title, summary, style {id, title, researched,
    // sources [{title, url}]}, layout, size, buildings [{name, type, storeys, w_m, d_m, h_m}], options, warnings}, budget
    // {objects, prims, land_impact, triangles, textures, texture_mb, scripts, lights}, preview, price, lines [{label, credits}],
    // ai_charged. wolfstorm/php/buildinggen_lib.php bg_price: price 0, lines [{"Designing it (...)", credits 0, paid N},
    // {"Building and delivery (...)", credits 0}].
    const LLSD& plan = o["plan"];
    mPlanId = o["job"].asString();
    mPlanPrice = intOr(o["price"], -1);
    mPlanIsFloorPlan = (plan["mode"].asString() == "floorplan_v1" || plan["schema"].asString() == "wolf_floorplan_v1"
                        || plan["style"]["id"].asString() == "floorplan_v1" || o["floorplan"].isMap());

    // [TICKET 529 PATTERN 2026-11-05] a new plan: the body back to its top, where the turntable and the plan's words are
    // (Plan it and Build it are in the footer, always on show)
    if (mScroll) mScroll->goToTop();
    std::shared_ptr<const WolfBuildingPreview::Mesh> mesh = WolfBuildingPreview::parse(o["preview"]);
    mPreview->setMesh(mesh);
    if (!mesh) mPreview->setMessage(getString("preview_bad"));

    mPlanTitle->setText(plan["title"].asString());
    // The yard's advice (e.g. the request does not quite fit the chosen style) comes first, in bold, so it is read before the
    // rest; it is advice about the plan, not a failure, so it keeps the box's own colour.
    mPlanText->setText(std::string());
    bool any = false;
    LLStyle::Params noteStyle;
    noteStyle.font = LLFontGL::getFontSansSerifBold();
    for (const LLSD& w : llsd::inArray(plan["warnings"]))
    {
        if (w.asString().empty()) continue;
        mPlanText->appendText(getString("warning_prefix") + " " + w.asString(), any, noteStyle);
        any = true;
    }
    std::string text = plan["summary"].asString();
    // Source: wolfstorm/php/buildinggen_lib.php bg_job_out "picture" (the plan was made from the words and the picture)
    if (o["picture"].asBoolean()) text += (text.empty() ? "" : "\n") + getString("plan_with_picture");
    const LLSD& style = plan["style"];
    if (!style["title"].asString().empty())
    {
        LLStringUtil::format_map_t a;
        a["[STYLE]"] = style["title"].asString();
        text += (text.empty() ? "" : "\n") + getString(style["researched"].asBoolean() ? "plan_style_researched" : "plan_style", a);
    }
    for (const LLSD& b : llsd::inArray(plan["buildings"]))
    {
        LLStringUtil::format_map_t a;
        a["[NAME]"] = b["name"].asString();
        a["[TYPE]"] = b["type"].asString();
        a["[STOREYS]"] = llformat("%d", b["storeys"].asInteger());
        a["[SIZE]"] = llformat("%.0f x %.0f x %.0f m", b["w_m"].asReal(), b["d_m"].asReal(), b["h_m"].asReal());
        text += "\n" + getString(b["storeys"].asInteger() == 1 ? "building_line_one" : "building_line", a);
    }
    mPlanText->appendText(text, any);

    const LLSD& budget = o["budget"];
    if (budget.isMap())
    {
        // Source: README "the budget ("Land impact 312 - 14 objects - 41 textures, about 52 MB")"
        LLStringUtil::format_map_t a;
        a["[LI]"] = llformat("%d", budget["land_impact"].asInteger());
        a["[OBJECTS]"] = llformat("%d", budget["objects"].asInteger());
        a["[TEXTURES]"] = llformat("%d", budget["textures"].asInteger());
        a["[MB]"] = llformat("%ld", std::lround(budget["texture_mb"].asReal()));
        const std::string line = getString("budget_line", a);
        mBudget->setText(line);
        mFpBudgetText = llformat("LI %d | %d obj | %d tex (%.0f MB)",
                                 budget["land_impact"].asInteger(),
                                 budget["objects"].asInteger(),
                                 budget["textures"].asInteger(),
                                 budget["texture_mb"].asReal());
        if (mFpStats) mFpStats->setText(mFpBudgetText);
    }
    else
    {
        mBudget->setText(std::string());
        mFpBudgetText.clear();
    }

    // the researched style's sources: links when they are plain web addresses, otherwise their titles only
    std::string sources;
    for (const LLSD& s : llsd::inArray(style["sources"]))
    {
        const std::string title = s["title"].asString();
        const std::string url = s["url"].asString();
        std::string line = title;
        if (webAddress(url)) line += (line.empty() ? "" : " - ") + url;
        if (!line.empty()) sources += (sources.empty() ? "" : "\n") + line;
    }
    mSourcesLabel->setVisible(!sources.empty());
    mSources->setVisible(!sources.empty());
    mSources->setText(sources);

    // the build price, line by line (a line already paid when it was planned says so; a free one says "no charge"), the
    // total, then the yard's price sentence
    std::string price;
    for (const LLSD& l : llsd::inArray(o["lines"]))
    {
        LLStringUtil::format_map_t a;
        a["[LABEL]"] = l["label"].asString();
        const S32 cr = l["credits"].asInteger();
        const S32 paid = l["paid"].asInteger();
        a["[N]"] = credits(cr > 0 ? cr : paid);
        price += getString(cr > 0 ? "price_line" : (paid > 0 ? "price_line_paid" : "price_line_free"), a) + "\n";
    }
    if (mPlanPrice >= 0)
    {
        LLStringUtil::format_map_t a;
        a["[N]"] = credits(mPlanPrice);
        price += getString(mPlanPrice > 0 ? "price_total" : "price_total_free", a);
    }
    if (!mPriceNote.empty()) price += (price.empty() ? "" : "\n\n") + mPriceNote;
    mPrice->setText(price);

    LLStringUtil::format_map_t a;
    a["[TITLE]"] = plan["title"].asString();
    a["[AI]"] = credits(o["ai_charged"].asInteger());
    a["[PRICE]"] = credits(llmax(mPlanPrice, 0));
    const std::string key = fromLastTime ? "plan_last_time" : "plan_ready";
    setStatus(getString(mPlanPrice > 0 ? key : key + "_free", a), false);
    mShortOf = false;
    updateCredits();
    updateControls();
}

void WolfFloaterBuildingGen::updateCredits()
{
    if (mAvailable < 0)
    {
        mBalance->setText(getString("balance_unknown"));
        mBalance->setColor(LLUIColorTable::instance().getColor("LabelTextColor"));
        return;
    }
    // what the next press would cost: the build price once a plan is on show, otherwise the planning step's most
    const S32 need = !mPlanId.empty() ? mPlanPrice : (mQuoteFor == quoteKey() ? mQuoteAtMost : -1);
    const bool shortOf = mShortOf || (need >= 0 && mAvailable < need);
    LLStringUtil::format_map_t a;
    a["[N]"] = llformat("%d", mAvailable);
    a["[B]"] = llformat("%d", mBalanceNow < 0 ? mAvailable : mBalanceNow);
    mBalance->setText(getString(shortOf ? "balance_short" : "balance_ok", a));
    mBalance->setColor(LLUIColorTable::instance().getColor(shortOf ? "AlertCautionTextColor" : "LabelTextColor"));
}

void WolfFloaterBuildingGen::updateControls()
{
    const bool wolf = WolfGrid::isOnWolfTerritories();
    const bool open = wolf && mReady && mRefused.empty();
    const bool working = !mJob.empty();
    const bool canPlan = open && mAccessPlan && !working;
    mRequest->setEnabled(canPlan);
    mStyle->setEnabled(canPlan);
    for (LLCheckBoxCtrl* c : mOptionBoxes)
    {
        c->setEnabled(canPlan);
    }
    const bool quoted = mQuoteFor == quoteKey() && mQuoteAtMost >= 0;
    mPlanBtn->setEnabled(canPlan && !mBusy && !mQuoting && quoted && hasInput() && mPictureChecking.empty() && mAvailable >= 0
                         && mAvailable >= mQuoteAtMost);
    // [PICTURE] greyed, never hidden, while planning is not open; while a picture is checked only Remove picture works
    mPictureAddBtn->setEnabled(canPlan && mPictureChecking.empty());
    mPictureRemoveBtn->setVisible(mPictureShown);
    mPictureRemoveBtn->setEnabled(canPlan || !mPictureChecking.empty());
    const bool isDrawTab = (mModeTabs && mModeTabs->getCurrentPanel() && mModeTabs->getCurrentPanel()->getName() == "draw_tab");
    const bool hasFp = mFloorCanvas && mFloorCanvas->hasBuildableFloorPlan();
    const bool drawPlanReady = !mPlanId.empty() && mPlanIsFloorPlan && mPlanPrice >= 0
                               && (mPlanPrice == 0 || (mAvailable >= 0 && mAvailable >= mPlanPrice));
    const bool aiPlanReady = !mPlanId.empty() && !mPlanIsFloorPlan && mPlanPrice >= 0
                             && mAvailable >= 0 && mAvailable >= mPlanPrice;
    const bool canAutoBuildFp = mAccessPlan && hasFp;
    mBuildBtn->setEnabled(open && mAccessBuild && !working && !mBusy
                          && (isDrawTab ? (drawPlanReady || canAutoBuildFp) : aiPlanReady));
    mBuildBtn->setLabel(isDrawTab && (!drawPlanReady || mPlanPrice <= 0) ? "Build it (Free)" : "Build it");
    const S32 need = (!mPlanId.empty() && (!isDrawTab || mPlanIsFloorPlan)) ? mPlanPrice : (quoted ? mQuoteAtMost : -1);
    mBuyBtn->setVisible(open && !isDrawTab && mAvailable >= 0 && (mShortOf || (need >= 0 && mAvailable < need)));
    mCancelBtn->setVisible(working && mJobState == "queued");
    mCancelBtn->setEnabled(!mBusy);

    // access.reason stays on show while planning or building is not allowed (the controls are greyed, never hidden)
    const bool limited = open && (!mAccessPlan || !mAccessBuild) && !mAccessReason.empty();
    mAccess->setText(limited ? mAccessReason : std::string());
    mAccess->setVisible(limited);
    if (mPlanBtn) mPlanBtn->setVisible(!isDrawTab);
    if (mFpPreview) mFpPreview->setEnabled(open && mAccessPlan && !working && !mBusy && hasFp);
}

void WolfFloaterBuildingGen::onPlan()
{
    if (mBusy || mQuoting || !mJob.empty() || !mAccessPlan) return;
    if (!WolfGrid::isOnWolfTerritoriesConfirmed())
    {
        setStatus(getString("not_confirmed"), true);
        return;
    }
    if (!mPictureChecking.empty())
    {
        setStatus(getString("picture_wait"), true);
        return;
    }
    if (!hasInput())
    {
        setStatus(getString("request_needed"), true);
        return;
    }
    // the quote is asked again on the press; the plan goes only if it still says what the member was shown
    mPlanAfterQuote = true;
    mQuoting = true;
    mQuoteDue = false;
    setStatus(getString("checking_cost"), false);
    updateControls();
    request("quote", LLSD().with("request", requestText()).with("style", styleId()).with("picture", mPictureId));
}

void WolfFloaterBuildingGen::onBuild()
{
    if (mBusy || !mJob.empty() || !mAccessBuild) return;
    const bool isDrawTab = (mModeTabs && mModeTabs->getCurrentPanel() && mModeTabs->getCurrentPanel()->getName() == "draw_tab");
    if (isDrawTab && (mPlanId.empty() || !mPlanIsFloorPlan))
    {
        if (!mFloorCanvas || !mFloorCanvas->hasBuildableFloorPlan())
        {
            setStatus("Add at least one room to your floor plan first (max 6 floors).", true);
            return;
        }
        mBuildAfterFpPreview = true;
        onPreviewFloorPlan();
        return;
    }
    if (mPlanId.empty()) return;
    if (!WolfGrid::isOnWolfTerritoriesConfirmed())
    {
        setStatus(getString("not_confirmed"), true);
        return;
    }
    // Source: building-generator-2026-11-01/README.md "build {"plan": uuid}: a BUILD JOB (queued); the build price is held now
    // and charged on delivery" - 0 today (README "Price": Build it costs nothing). The price is on show beside the button, and
    // this runs only on the member's own press.
    mBusy = true;
    LLStringUtil::format_map_t a;
    a["[PRICE]"] = credits(llmax(mPlanPrice, 0));
    setStatus(getString(mPlanPrice > 0 ? "ordering" : "ordering_free", a), false);
    updateControls();
    request("build", LLSD().with("plan", mPlanId));
}

void WolfFloaterBuildingGen::onCancelJob()
{
    if (mJob.empty() || mBusy || mJobState != "queued") return;
    mBuildAfterFpPreview = false;
    mBusy = true;
    setStatus(getString("cancelling"), false);
    updateControls();
    request("cancel", LLSD().with("job", mJob));
}

void WolfFloaterBuildingGen::onBuyCredits()
{
    // The yard's buyurl when it is a Wolf Territories page (the same check as WolfAI::openBuyPage, wolfai.cpp), else the AI
    // credits shop WolfAI knows.
    const bool wolf_page = !mBuyUrl.empty() && mBuyUrl.find_first_of("\\\r\n\t ") == std::string::npos
        && (mBuyUrl.rfind("https://www.wolf-grid.com/", 0) == 0 || mBuyUrl.rfind("https://wolf-grid.com/", 0) == 0);
    if (wolf_page) LLWeb::loadURLExternal(mBuyUrl);
    else WolfAI::instance().openBuyPage();
}

void WolfFloaterBuildingGen::showJob(const LLSD& o)
{
    // Source: building-generator-2026-11-01/README.md JOB: job, kind (plan | build), state (queued, running, done, failed,
    // cancelled), progress, error, position, request; BUILD JOB done: folder_name, charged, cost {credits}
    const std::string state = o["state"].asString();
    const std::string kind = o["kind"].asString();
    LLStringUtil::format_map_t a;
    a["[AHEAD]"] = llformat("%d", o["position"].asInteger());
    a["[PROGRESS]"] = o["progress"].asString().empty() ? getString("progress_none") : o["progress"].asString();
    const S32 jobPrice = o["price"].asInteger();
    a["[PRICE]"] = credits(jobPrice);
    a["[FOLDER]"] = o["folder_name"].asString();
    mPoll.reset();
    if (state == "queued" || state == "running")
    {
        mJob = o["job"].asString();
        mJobKind = kind;
        mJobState = state;
        if (kind == "build" && mPlanId.empty()) mPlanId = o["plan"].asString();
        const std::string prefix = kind == "build" ? "build_" : "plan_";
        const std::string which = state == "queued" ? (o["position"].asInteger() > 0 ? "waiting" : "next") : "running";
        // a build with nothing to charge (README "Price": building and delivery cost nothing) says nothing about holding credits
        const std::string noCharge = (kind == "build" && jobPrice <= 0) ? "_free" : "";
        setStatus(getString(prefix + which + noCharge, a), false);
    }
    else
    {
        mJob.clear();
        mJobKind.clear();
        mJobState.clear();
        if (state == "done" && kind == "plan")
        {
            showPlan(o, false);
            WolfAI::instance().creditsUsed();
            request("credits", LLSD::emptyMap());
            if (mBuildAfterFpPreview)
            {
                mBuildAfterFpPreview = false;
                if (!mPlanId.empty() && mPlanPrice <= 0 && mAccessBuild)
                {
                    onBuild();
                    return;
                }
            }
        }
        else if (state == "done")
        {
            // charged: true once the credits are taken (or the figure itself); cost {credits}: what it came to
            const LLSD& charged = o["charged"];
            S32 figure = intOr(o["cost"]["credits"], o["price"].asInteger());
            bool billed = true;
            if (charged.type() == LLSD::TypeBoolean) billed = charged.asBoolean();
            else if (charged.type() == LLSD::TypeInteger || charged.type() == LLSD::TypeReal) figure = charged.asInteger();
            a["[CHARGED]"] = credits(figure);
            setStatus(getString(figure <= 0 ? "build_done_free" : (billed ? "build_done" : "build_done_unbilled"), a), false);
            // a building is built once: its plan is no longer on offer
            mPlanId.clear();
            mPlanPrice = -1;
            mPlanIsFloorPlan = false;
            mBuildAfterFpPreview = false;
            showPriceIdle();
            WolfAI::instance().creditsUsed();
            request("credits", LLSD::emptyMap());
        }
        else if (state == "cancelled")
        {
            mBuildAfterFpPreview = false;
            setStatus(getString(kind == "build" ? "build_cancelled" : "plan_cancelled"), false);
        }
        else
        {
            mBuildAfterFpPreview = false;
            // Source: buildinggen_lib.php bg_worker_plan: a plan whose kept picture had gone fails with code picture_gone
            if (o["code"].asString() == "picture_gone") forgetPicture();
            // [t1006 2026-11-23] a failed plan marks the design still on show as the EARLIER one: Xenon Darrow's second
            // request (the same house "with two towers") failed, the window went on showing the first house unmarked with
            // Build it still on, and she took it for the generator giving her the same building again. The earlier plan
            // stays buildable (it is still a good plan); its title and words now say it is the earlier design.
            if (kind == "plan" && !mPlanId.empty()) markPlanEarlier();
            const std::string err = o["error"].asString();
            setStatus(err.empty() ? getString(kind == "build" ? "build_failed" : "plan_failed") : err, true);
        }
    }
    updateCredits();
    updateControls();
}

// ─── [PICTURE 2026-11-22] the resident's own picture ─────────────────────────────────────────────────────────────────

void WolfFloaterBuildingGen::onAddPicture()
{
    if (!mPictureChecking.empty() || !mJob.empty() || !mAccessPlan || !mReady) return;
    // The image picker as File > Upload > Image uses it (llviewermenufile.cpp startPicker(..., FFLOAD_IMAGE, false); as
    // wolffloatertrainbuilder.cpp onChooseLogo). The callback comes back on the main thread; the floater may have closed.
    const LLHandle<LLFloater> handle = getHandle();
    LLFilePickerReplyThread::startPicker(
        [handle](const std::vector<std::string>& filenames, LLFilePicker::ELoadFilter, LLFilePicker::ESaveFilter)
        {
            if (WolfFloaterBuildingGen* self = dynamic_cast<WolfFloaterBuildingGen*>(handle.get()))
            {
                self->onPictureFilePicked(filenames);
            }
        },
        LLFilePicker::FFLOAD_IMAGE, false);
}

void WolfFloaterBuildingGen::onPictureFilePicked(const std::vector<std::string>& filenames)
{
    if (filenames.empty() || filenames[0].empty() || !mPictureChecking.empty()) return;   // the picker was cancelled
    WolfPicture::Picture pic;
    std::string problem;
    if (!WolfPicture::load(filenames[0], pic, problem))
    {
        LLStringUtil::format_map_t a;
        a["[NAME]"] = pic.name;
        setStatus(getString("picture_" + problem, a), true);
        return;
    }
    // a new picture replaces the one on show (the old kept one is deleted by the yard)
    if (!mPictureId.empty()) request("picture_remove", LLSD().with("picture", mPictureId));
    mPictureId.clear();
    mPictureChecking = pic.jpegBase64;
    mPictureShown = true;
    mPictureView->setTexture(pic.thumb);
    mPictureView->setDim(true);
    setStatus(std::string(), false);
    showPictureState();
    showQuote();
    updateControls();
    // Source: buildinggen_lib.php bg_api_picture {image: base64 PNG/JPEG/WebP}: checked and kept a day
    request("picture", LLSD().with("image", pic.jpegBase64));
}

void WolfFloaterBuildingGen::onRemovePicture()
{
    if (!mPictureShown) return;
    if (!mPictureId.empty()) request("picture_remove", LLSD().with("picture", mPictureId));
    forgetPicture();
    setStatus(getString("picture_removed"), false);
}

void WolfFloaterBuildingGen::forgetPicture()
{
    mPictureId.clear();
    mPictureChecking.clear();   // a check still running is dropped when it answers
    mPictureShown = false;
    mPictureView->setTexture(nullptr);
    mPictureView->setDim(false);
    mQuoteDue = true;
    mQuoteTimer.reset();
    showPictureState();
    showQuote();
    updateCredits();
    updateControls();
}

void WolfFloaterBuildingGen::showPictureState()
{
    mPictureState->setText(getString(!mPictureChecking.empty() ? "picture_checking" : (!mPictureId.empty() ? "picture_ready" : "picture_none")));
    mPictureState->setColor(LLUIColorTable::instance().getColor("LabelTextColor"));
}

void WolfFloaterBuildingGen::request(const std::string& what, const LLSD& body)
{
    LLHandle<LLFloater> h = getHandle();
    LLCoros::instance().launch("WolfBuildingGen", [h, what, body]() { requestCoro(h, what, body); });
}

// static
void WolfFloaterBuildingGen::requestCoro(LLHandle<LLFloater> h, std::string what, LLSD body)
{
    // Source: wolffloaterplanebuilder.cpp requestCoro - WolfCaves::serviceRequest (POST JSON, X-Wolf-Agent / X-Wolf-Session,
    // retries 0), building-generator-2026-11-01/README.md "Transport exactly as the Plane Builder". The floater is looked up
    // again through its handle when the reply comes: closed and destroyed in the meantime, the reply is dropped.
    body["action"] = what;
    const std::string text = boost::json::serialize(LlsdToJson(body));
    LLSD result = WolfCaves::serviceRequest(YARD_URL, &text, TIMEOUT_S);
    LLSD reply;
    std::string transport;
    const S32 status = WolfCaves::serviceReply(result, reply, transport);
    const bool ok = status == 200 && reply.isMap() && reply["success"].asBoolean();
    const std::string error = ok ? std::string() : yardError(status, reply, transport);
    if (WolfFloaterBuildingGen* f = dynamic_cast<WolfFloaterBuildingGen*>(h.get()))
    {
        f->onReply(what, body, ok, reply, error);
    }
}

void WolfFloaterBuildingGen::onReply(const std::string& what, const LLSD& body, bool ok, const LLSD& reply, const std::string& error)
{
    const std::string code = reply.isMap() ? reply["code"].asString() : std::string();
    if (what == "open")
    {
        mBusy = false;
        if (ok)
        {
            onOpenReply(reply);
        }
        else
        {
            if (code == "not_member") mRefused = error;
            else mOpenFailed = true;
            mPreview->setMessage(getString("closed"));
            setStatus(error + (mOpenFailed ? " " + getString("reopen") : std::string()), true);
        }
    }
    else if (what == "credits")
    {
        if (ok)
        {
            readCredits(reply);
            mShortOf = false;    // a fresh balance replaces the yard's last "not enough"
        }
        else
        {
            setStatus(error, true);
        }
        updateCredits();
    }
    else if (what == "quote")
    {
        mQuoting = false;
        const bool planNow = mPlanAfterQuote;
        mPlanAfterQuote = false;
        const std::string key = body["style"].asString() + "\n" + body["picture"].asString() + "\n" + body["request"].asString();
        if (key != quoteKey())
        {
            // the words or the style changed while it was asked: a new quote is due, this one is not shown
            mQuoteDue = true;
            mQuoteTimer.reset();
            if (planNow) setStatus(getString("changed_while_checking"), true);
        }
        else if (!ok)
        {
            mQuoteFor.clear();
            mQuoteAtMost = -1;
            setStatus(error, true);
            showQuote();
        }
        else
        {
            // Source: README quote {typical, at_most, research}
            const LLSD& q = reply["quote"];
            const S32 shown = (mQuoteFor == key) ? mQuoteAtMost : -1;
            mQuoteFor = key;
            mQuoteTypical = intOr(q["typical"], -1);
            mQuoteAtMost = intOr(q["at_most"], -1);
            mQuoteResearch = q["research"].asBoolean();
            // Source: wolfstorm/php/buildinggen_lib.php bg_quote reply: quote + {note => BG_PRICE_NOTE}
            if (!q["note"].asString().empty())
            {
                mPriceNote = q["note"].asString();
                if (mPlanId.empty()) showPriceIdle();
            }
            showQuote();
            if (planNow)
            {
                if (mQuoteAtMost < 0)
                {
                    setStatus(getString("quote_missing"), true);
                }
                else if (shown != mQuoteAtMost)
                {
                    // never plan at a figure the member has not seen: show it and wait for another press
                    LLStringUtil::format_map_t a;
                    a["[M]"] = llformat("%d", mQuoteAtMost);
                    setStatus(getString("quote_moved", a), true);
                }
                else if (mAvailable >= 0 && mAvailable < mQuoteAtMost)
                {
                    setStatus(getString("plan_short"), true);
                }
                else
                {
                    // Source: README plan {"request", "style", "options", "at_most"}: at_most = the quote the member saw
                    mBusy = true;
                    setStatus(getString("planning_send"), false);
                    LLSD p;
                    p["request"] = body["request"];
                    p["style"] = body["style"];
                    p["options"] = options();
                    p["at_most"] = mQuoteAtMost;
                    if (!body["picture"].asString().empty()) p["picture"] = body["picture"];   // [PICTURE]
                    request("plan", p);
                }
            }
        }
        updateCredits();
    }
    else if (what == "plan" || what == "build" || what == "floorplan_preview")
    {
        mBusy = false;
        if (ok)
        {
            if (what == "floorplan_preview") mPlanIsFloorPlan = true;
            else if (what == "plan") mPlanIsFloorPlan = false;
            showJob(reply);
        }
        else
        {
            mBuildAfterFpPreview = false;
            readCredits(reply);   // credits_short carries balance, available and buyurl
            if (code == "credits_short") mShortOf = true;
            if (code == "quote_changed")
            {
                // the yard's figure moved: ask again so the new one is on show before another press
                mQuoteFor.clear();
                mQuoteAtMost = -1;
                mQuoteDue = true;
                mQuoteTimer.reset();
                showQuote();
            }
            if (code == "plan_expired") clearPlan();
            if (code == "picture_gone") forgetPicture();   // [PICTURE] kept a day only: the member adds it again
            setStatus(error, true);
            updateCredits();
        }
    }
    else if (what == "floorplan_catalogue")
    {
        if (ok && reply.isMap() && reply["floorplan_catalogue"].isMap() && mFloorCanvas)
        {
            mFloorCanvas->setCatalogue(reply["floorplan_catalogue"]);
            refreshFloorPlanCatalogUi();
            refreshFloorPlanInspector();
        }
    }
    else if (what == "picture")
    {
        // [PICTURE] a reply about a picture that is no longer the one on show (removed or replaced) is dropped
        if (body["image"].asString() == mPictureChecking && !mPictureChecking.empty())
        {
            mPictureChecking.clear();
            if (ok && !reply["picture"].asString().empty())
            {
                // Source: buildinggen_lib.php bg_api_picture -> {picture: id, thumb, w, h}
                mPictureId = reply["picture"].asString();
                mPictureView->setDim(false);
                mQuoteDue = true;
                mQuoteTimer.reset();
                setStatus(std::string(), false);
                request("credits", LLSD::emptyMap());   // the check is a small AI cost on the member's account
            }
            else
            {
                forgetPicture();
                setStatus(error, true);    // the yard's own words: why the picture cannot be used
            }
            showPictureState();
            showQuote();
            updateCredits();
        }
        else if (ok && !reply["picture"].asString().empty())
        {
            // removed or replaced while it was checked: the picture the yard kept anyway is deleted at once (review 2026-11-22)
            request("picture_remove", LLSD().with("picture", reply["picture"].asString()));
        }
    }
    else if (what == "picture_remove")
    {
        // nothing to show: the picture is already gone from the window, and the yard deletes a kept one after a day anyway
    }
    else if (what == "status" || what == "cancel")
    {
        if (what == "status") mPolling = false;
        else mBusy = false;
        mPoll.reset();
        // a reply about a job that is no longer the one followed (one finished and another started) is ignored
        if (body["job"].asString() == mJob && !mJob.empty())
        {
            if (ok) showJob(reply);
            else setStatus(error, true);
        }
    }
    updateControls();
}

// ═════════════════════════════════════════════════════════════════════════════════════════════════════════════════════
// [STUDIO V2 2026-12-19] Room-Block Drag-and-Drop 2D + Live 3D House Studio wiring
// ═════════════════════════════════════════════════════════════════════════════════════════════════════════════════════

void WolfFloaterBuildingGen::initFloorPlanUi()
{
    mModeTabs = getChild<LLTabContainer>("mode_tabs");
    LLPanel* fpHolder = getChild<LLPanel>("floorplan_canvas_panel");
    WolfFloorPlanCanvas::Params cp;
    cp.name = "wolf_floorplan_canvas";
    cp.rect = fpHolder->getLocalRect();
    cp.follows.flags = FOLLOWS_ALL;
    cp.mouse_opaque = true;
    mFloorCanvas = LLUICtrlFactory::create<WolfFloorPlanCanvas>(cp);
    fpHolder->addChild(mFloorCanvas);

    mFpTemplate = getChild<LLComboBox>("fp_template_combo");
    mFpFloor = getChild<LLComboBox>("fp_floor_combo");
    mFpMatA = getChild<LLComboBox>("fp_mat_a_combo");
    mFpKindCombo = getChild<LLComboBox>("fp_kind_combo");
    mFpRoofStyle = getChild<LLComboBox>("fp_roof_style_combo");
    mFpRoofMat = getChild<LLComboBox>("fp_roof_mat_combo");
    mFpTrimMat = getChild<LLComboBox>("fp_trim_mat_combo");

    mFpUndo = getChild<LLButton>("fp_undo_btn");
    mFpRedo = getChild<LLButton>("fp_redo_btn");
    mFpSave = getChild<LLButton>("fp_save_btn");
    mFpLoad = getChild<LLButton>("fp_load_btn");
    mFpClear = getChild<LLButton>("fp_clear_btn");
    mFpPreview = getChild<LLButton>("fp_preview_btn");
    mFpAddFloor = getChild<LLButton>("fp_add_floor_btn");
    mFpCopyFloor = getChild<LLButton>("fp_copy_floor_btn");
    mFpDelFloor = getChild<LLButton>("fp_del_floor_btn");
    mFpTexABtn = getChild<LLButton>("fp_tex_a_btn");
    mFpWallTexBtn = getChild<LLButton>("fp_wall_tex_btn");
    mFpRoofTexBtn = getChild<LLButton>("fp_roof_tex_btn");
    mFpTrimTexBtn = getChild<LLButton>("fp_trim_tex_btn");

    mFpInteriors = getChild<LLCheckBoxCtrl>("fp_interiors_chk");
    mFpLights = getChild<LLCheckBoxCtrl>("fp_lights_chk");
    mFpTeleporters = getChild<LLCheckBoxCtrl>("fp_teleporters_chk");
    mFpCoords = getChild<LLTextBox>("fp_coords_text");
    mFpSelLabel = getChild<LLTextBox>("fp_sel_label");
    mFpStats = getChild<LLTextBox>("fp_stats_text");
    mFpRoomName = getChild<LLLineEditor>("fp_room_name");
    mFpTitle = getChild<LLLineEditor>("fp_title_edit");
    mFpNum1 = getChild<LLSpinCtrl>("fp_num1_spin");
    mFpNum2 = getChild<LLSpinCtrl>("fp_num2_spin");
    mFpYaw = getChild<LLSpinCtrl>("fp_yaw_spin");
    mFpFloorH = getChild<LLSpinCtrl>("fp_floor_h_spin");
    mFpRoofPitch = getChild<LLSpinCtrl>("fp_roof_pitch_spin");
    mFpColA = getChild<LLColorSwatchCtrl>("fp_col_a_swatch");
    mFpRoofCol = getChild<LLColorSwatchCtrl>("fp_roof_col_swatch");
    mFpTrimCol = getChild<LLColorSwatchCtrl>("fp_trim_col_swatch");

    mFpUndo->setCommitCallback([this](LLUICtrl*, const LLSD&) { mFloorCanvas->undo(); });
    mFpRedo->setCommitCallback([this](LLUICtrl*, const LLSD&) { mFloorCanvas->redo(); });
    mFpSave->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSaveFloorPlanJson(); });
    mFpLoad->setCommitCallback([this](LLUICtrl*, const LLSD&) { onLoadFloorPlanJson(); });
    mFpClear->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClearFloorPlan(); });
    mFpPreview->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPreviewFloorPlan(); });

    mFpTemplate->setCommitCallback([this](LLUICtrl*, const LLSD& val) {
        const S32 idx = val.asInteger();
        if (idx >= -1)
        {
            mFloorCanvas->loadTemplate(idx);
            mFpTemplate->selectFirstItem();
        }
    });
    mFpFloor->setCommitCallback([this](LLUICtrl*, const LLSD& val) {
        if (!mFpUpdatingUi) mFloorCanvas->selectFloor(val.asInteger());
    });
    mFpAddFloor->setCommitCallback([this](LLUICtrl*, const LLSD&) { mFloorCanvas->addFloor(false); });
    mFpCopyFloor->setCommitCallback([this](LLUICtrl*, const LLSD&) { mFloorCanvas->addFloor(true); });
    mFpDelFloor->setCommitCallback([this](LLUICtrl*, const LLSD&) { mFloorCanvas->removeCurrentFloor(); });

    mFpRoomName->setCommitCallback([this](LLUICtrl*, const LLSD&) {
        if (mFpUpdatingUi) return;
        const auto sel = mFloorCanvas->getSelection();
        if (sel.kind == WolfFloorPlanCanvas::SelKind::RoomBlock)
        {
            if (auto* rb = mFloorCanvas->findRoomBlock(sel.id))
            {
                mFloorCanvas->pushUndoSnapshot();
                rb->label = mFpRoomName->getText();
                mFloorCanvas->notifyPlanEdited(true);
            }
        }
    });
    mFpNum1->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpNumChanged(); });
    mFpNum2->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpNumChanged(); });
    mFpYaw->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpYawChanged(); });
    mFpKindCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpKindChanged(); });
    mFpMatA->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpMatAChanged(); });
    mFpColA->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpColAChanged(); });
    mFpTexABtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { openFpTexturePicker(0); });
    mFpWallTexBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { openFpTexturePicker(1); });
    mFpRoofTexBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { openFpTexturePicker(2); });
    mFpTrimTexBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { openFpTexturePicker(3); });

    mFpTitle->setCommitCallback([this](LLUICtrl*, const LLSD&) {
        if (mFpUpdatingUi) return;
        mFloorCanvas->plan().title = mFpTitle->getText();
        onFpDirty();
    });
    mFpFloorH->setCommitCallback([this](LLUICtrl*, const LLSD&) {
        if (mFpUpdatingUi) return;
        if (auto* fl = mFloorCanvas->currentFloor())
        {
            F32 otherH = 0.f;
            for (const auto& f : mFloorCanvas->plan().floors)
            {
                if (&f != fl) otherH += f.heightM;
            }
            const F32 maxAllowed = llclamp(54.0f - otherH, 2.2f, 12.0f);
            const F32 reqH = (F32)mFpFloorH->getValue().asReal();
            fl->heightM = llclamp(reqH, 2.2f, maxAllowed);
            if (std::fabs(fl->heightM - reqH) > 0.01f)
            {
                mFpUpdatingUi = true;
                mFpFloorH->set(fl->heightM);
                mFpUpdatingUi = false;
            }
            mFloorCanvas->mark3DDirty();
            onFpDirty();
        }
    });
    mFpRoofStyle->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpRoofChanged(); });
    mFpRoofPitch->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpRoofChanged(); });
    mFpRoofMat->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpRoofChanged(); });
    mFpTrimMat->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpRoofChanged(); });
    mFpRoofCol->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpRoofChanged(); });
    mFpTrimCol->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpRoofChanged(); });
    mFpInteriors->setCommitCallback([this](LLUICtrl*, const LLSD&) {
        if (!mFpUpdatingUi) { mFloorCanvas->plan().optInteriors = mFpInteriors->get(); onFpDirty(); }
    });
    mFpLights->setCommitCallback([this](LLUICtrl*, const LLSD&) {
        if (!mFpUpdatingUi) { mFloorCanvas->plan().optNightLights = mFpLights->get(); onFpDirty(); }
    });
    mFpTeleporters->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFpTeleportersChanged(); });

    mModeTabs->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFloorPlanTabChanged(); });
    mFloorCanvas->setOnChanged([this]() { refreshFloorPlanInspector(); });
    mFloorCanvas->setOnDirty([this]() { onFpDirty(); });
    mFloorCanvas->setOnStatus([this](const std::string& msg, bool err) { setStatus(msg, err); });

    refreshFloorPlanCatalogUi();
    refreshFloorPlanInspector();
    mFloorCanvas->fitView();
}

void WolfFloaterBuildingGen::onFpDirty()
{
    mFpBudgetText.clear();
    mBuildAfterFpPreview = false;
    if (!mPlanId.empty() && mPlanIsFloorPlan && mJob.empty())
    {
        mPlanId.clear();
        mPlanPrice = -1;
        mPlanIsFloorPlan = false;
        updateCredits();
    }
    updateControls();
    if (mFpStats && mFloorCanvas) mFpStats->setText(mFloorCanvas->statsText());
}

void WolfFloaterBuildingGen::onFloorPlanTabChanged()
{
    mBuildAfterFpPreview = false;
    updateControls();
}

void WolfFloaterBuildingGen::refreshFloorPlanCatalogUi()
{
    if (!mFloorCanvas) return;
    mFpUpdatingUi = true;
    mFpTemplate->removeall();
    mFpTemplate->add(std::string("Starter Templates..."), LLSD(-2));
    mFpTemplate->add(std::string("Blank Plot"), LLSD(-1));
    const auto titles = mFloorCanvas->templateTitles();
    for (S32 i = 0; i < (S32)titles.size(); ++i) mFpTemplate->add(titles[i], LLSD(i));
    mFpTemplate->selectFirstItem();

    auto fillCombo = [](LLComboBox* cb, const std::vector<WolfFloorPlanCanvas::MatItem>& items) {
        cb->removeall();
        for (const auto& m : items) cb->add(m.title, LLSD(m.id));
    };
    fillCombo(mFpRoofMat, mFloorCanvas->roofMaterials());
    fillCombo(mFpTrimMat, mFloorCanvas->trimMaterials());
    mFpRoofStyle->removeall();
    for (const auto& rs : mFloorCanvas->roofStyles()) mFpRoofStyle->add(rs.second, LLSD(rs.first));
    mFpUpdatingUi = false;
}

void WolfFloaterBuildingGen::refreshFloorPlanInspector()
{
    if (!mFloorCanvas) return;
    mFpUpdatingUi = true;

    mFpUndo->setEnabled(mFloorCanvas->canUndo());
    mFpRedo->setEnabled(mFloorCanvas->canRedo());

    mFpFloor->removeall();
    for (S32 i = 0; i < mFloorCanvas->floorCount(); ++i)
    {
        mFpFloor->add(i == 0 ? std::string("Ground (L0)") : llformat("Floor %d (L%d)", i, i), LLSD(i));
    }
    mFpFloor->setSelectedByValue(LLSD(mFloorCanvas->currentFloorIdx()), true);
    mFpAddFloor->setEnabled(mFloorCanvas->floorCount() < 10);
    mFpCopyFloor->setEnabled(mFloorCanvas->floorCount() < 10);
    mFpDelFloor->setEnabled(mFloorCanvas->floorCount() > 1);

    auto fillMatCombo = [](LLComboBox* cb, const std::vector<WolfFloorPlanCanvas::MatItem>& items, const std::string& cur) {
        cb->removeall();
        if (cur.rfind("uuid:", 0) == 0 || cur.rfind("dooruuid:", 0) == 0)
        {
            const size_t colon = cur.find(':');
            const std::string uid = cur.substr(colon + 1);
            cb->add(std::string("Custom Texture (") + uid.substr(0, 8) + "...)", LLSD(cur));
        }
        for (const auto& m : items) cb->add(m.title, LLSD(m.id));
        cb->setSelectedByValue(LLSD(cur), true);
    };

    const auto sel = mFloorCanvas->getSelection();
    const LLColor4 fbCol(0.92f, 0.90f, 0.85f, 1.f);
    mFpSelLabel->setText(mFloorCanvas->selectedLabel());

    bool showName = false, showYaw = false, showKind = false, showNum1 = false, showNum2 = false, showWallTex = false;
    F32 yawVal = 0.f;
    if (sel.kind == WolfFloorPlanCanvas::SelKind::RoomBlock)
    {
        if (auto* rb = mFloorCanvas->findRoomBlock(sel.id))
        {
            showName = showNum1 = showNum2 = true;
            showWallTex = (rb->kind == "room");
            mFpRoomName->setText(rb->label);
            mFpNum1->setLabel(std::string("W")); mFpNum1->set(std::fabs(rb->x1 - rb->x0));
            mFpNum2->setLabel(std::string("D")); mFpNum2->set(std::fabs(rb->y1 - rb->y0));
            fillMatCombo(mFpMatA, mFloorCanvas->floorMaterials(), rb->floorMat);
            mFpColA->set(WolfFloorPlanCanvas::hexToColor(rb->floorColor, fbCol), true);
        }
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Opening)
    {
        if (auto* o = mFloorCanvas->findOpening(sel.id))
        {
            showKind = showNum1 = showNum2 = true;
            std::string curCat = "window";
            for (const auto& sp : mFloorCanvas->openingSpecs())
            {
                if (sp.id == o->kind) { curCat = sp.category; break; }
            }
            mFpKindCombo->removeall();
            for (const auto& sp : mFloorCanvas->openingSpecs())
            {
                if (sp.category == curCat) mFpKindCombo->add(sp.title, LLSD(sp.id));
            }
            mFpKindCombo->setSelectedByValue(LLSD(o->kind), true);
            mFpNum1->setLabel(std::string("W")); mFpNum1->set(o->widthM);
            mFpNum2->setLabel(std::string("H")); mFpNum2->set(o->heightM);
            fillMatCombo(mFpMatA, mFloorCanvas->trimMaterials(), o->mat);
            mFpColA->set(WolfFloorPlanCanvas::hexToColor(o->color, fbCol), true);
        }
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Stair)
    {
        if (auto* s = mFloorCanvas->findStair(sel.id))
        {
            showYaw = showNum1 = showNum2 = true;
            yawVal = s->yawDeg;
            mFpNum1->setLabel(std::string("W")); mFpNum1->set(s->widthM);
            mFpNum2->setLabel(std::string("L")); mFpNum2->set(s->lengthM);
            fillMatCombo(mFpMatA, mFloorCanvas->trimMaterials(), s->mat);
            mFpColA->set(WolfFloorPlanCanvas::hexToColor(s->color, fbCol), true);
        }
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Component)
    {
        if (auto* c = mFloorCanvas->findComponent(sel.id))
        {
            showYaw = (c->kind != "ceiling_light");
            yawVal = c->yawDeg;
            if (WolfFloorPlanCanvas::componentIsResizable(c->kind))
            {
                F32 hx = 0.f, hy = 0.f, ch = 0.f;
                WolfFloorPlanCanvas::componentInstanceHalfExtents(*c, hx, hy, ch);
                showNum1 = showNum2 = true;
                mFpNum1->setLabel(std::string("W")); mFpNum1->set(hx * 2.f);
                mFpNum2->setLabel(std::string("D")); mFpNum2->set(hy * 2.f);
            }
            fillMatCombo(mFpMatA, mFloorCanvas->trimMaterials(), c->mat);
            mFpColA->set(WolfFloorPlanCanvas::hexToColor(c->color, fbCol), true);
        }
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Divider)
    {
        if (auto* d = mFloorCanvas->findDivider(sel.id))
        {
            showNum1 = true;
            mFpNum1->setLabel(std::string("T")); mFpNum1->set(d->thicknessM);
            fillMatCombo(mFpMatA, mFloorCanvas->wallMaterials(), d->mat);
            mFpColA->set(WolfFloorPlanCanvas::hexToColor(d->color, fbCol), true);
        }
    }
    else
    {
        // Nothing selected -> edits exterior wall finish for whole house
        fillMatCombo(mFpMatA, mFloorCanvas->wallMaterials(), mFloorCanvas->plan().extMat);
        mFpColA->set(WolfFloorPlanCanvas::hexToColor(mFloorCanvas->plan().extColor, fbCol), true);
    }

    mFpRoomName->setVisible(!showYaw && !showKind);
    mFpRoomName->setEnabled(showName);
    if (!showName) mFpRoomName->setText(std::string());
    if (mFpYaw)
    {
        mFpYaw->setVisible(showYaw);
        mFpYaw->setEnabled(showYaw);
        if (showYaw) mFpYaw->set(yawVal);
    }
    if (mFpKindCombo)
    {
        mFpKindCombo->setVisible(showKind);
        mFpKindCombo->setEnabled(showKind);
    }
    if (mFpWallTexBtn)
    {
        mFpWallTexBtn->setVisible(showWallTex);
        mFpWallTexBtn->setEnabled(showWallTex);
    }
    mFpNum1->setEnabled(showNum1);
    mFpNum2->setEnabled(showNum2);

    const auto& pl = mFloorCanvas->plan();
    mFpTitle->setText(pl.title);
    if (const auto* fl = mFloorCanvas->currentFloor()) mFpFloorH->set(fl->heightM);
    mFpRoofStyle->setSelectedByValue(LLSD(pl.roof.style), true);
    mFpRoofPitch->set(pl.roof.pitchDeg);
    fillMatCombo(mFpRoofMat, mFloorCanvas->roofMaterials(), pl.roof.mat);
    mFpRoofCol->set(WolfFloorPlanCanvas::hexToColor(pl.roof.color, fbCol), true);
    fillMatCombo(mFpTrimMat, mFloorCanvas->trimMaterials(), pl.roof.trimMat);
    mFpTrimCol->set(WolfFloorPlanCanvas::hexToColor(pl.roof.trimColor, fbCol), true);
    mFpInteriors->set(pl.optInteriors);
    mFpLights->set(pl.optNightLights);
    if (mFpTeleporters) mFpTeleporters->set(pl.optTeleporters);

    mFpStats->setText(mFpBudgetText.empty() ? mFloorCanvas->statsText() : mFpBudgetText);
    mFpUpdatingUi = false;
}

void WolfFloaterBuildingGen::onFpNumChanged()
{
    if (mFpUpdatingUi || !mFloorCanvas) return;
    const auto sel = mFloorCanvas->getSelection();
    if (sel.kind == WolfFloorPlanCanvas::SelKind::RoomBlock)
    {
        if (auto* rb = mFloorCanvas->findRoomBlock(sel.id))
        {
            const F32 cx = 0.5f * (rb->x0 + rb->x1), cy = 0.5f * (rb->y0 + rb->y1);
            const F32 hw = llclamp((F32)mFpNum1->getValue().asReal(), 1.5f, 56.0f) * 0.5f;
            const F32 hd = llclamp((F32)mFpNum2->getValue().asReal(), 1.5f, 56.0f) * 0.5f;
            mFloorCanvas->pushUndoSnapshot();
            rb->x0 = cx - hw; rb->x1 = cx + hw;
            rb->y0 = cy - hd; rb->y1 = cy + hd;
            mFloorCanvas->notifyPlanEdited(true);
        }
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Opening)
    {
        if (auto* o = mFloorCanvas->findOpening(sel.id))
        {
            mFloorCanvas->pushUndoSnapshot();
            o->widthM = llclamp((F32)mFpNum1->getValue().asReal(), 0.5f, 12.0f);
            o->heightM = llclamp((F32)mFpNum2->getValue().asReal(), 0.4f, 11.5f);
            mFloorCanvas->notifyPlanEdited(true);
        }
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Stair)
    {
        if (auto* s = mFloorCanvas->findStair(sel.id))
        {
            const F32 reqW = llclamp((F32)mFpNum1->getValue().asReal(), 0.9f, 4.0f);
            const F32 reqL = llclamp((F32)mFpNum2->getValue().asReal(), 1.8f, 9.0f);
            F32 shx = 0.f, shy = 0.f, bhx = 0.f, bhy = 0.f;
            WolfFloorPlanCanvas::stairHalfExtents(s->kind, reqW, reqL, 1, shx, shy);
            WolfFloorPlanCanvas::stairHalfExtents(s->kind, reqW, reqL, 0, bhx, bhy);
            F32 nx = s->x, ny = s->y;
            bool nudged = false;
            if (!mFloorCanvas->resolveClearPose(mFloorCanvas->currentFloorIdx(), s->x, s->y, shx, shy, bhx, bhy, s->yawDeg, false, true, s->id, nx, ny, nudged))
            {
                mFpUpdatingUi = true;
                mFpNum1->set(s->widthM);
                mFpNum2->set(s->lengthM);
                mFpUpdatingUi = false;
                setStatus("Cannot resize stairs to that size — it would block a doorway or stairwell.", true);
                return;
            }
            mFloorCanvas->pushUndoSnapshot();
            s->widthM = reqW;
            s->lengthM = reqL;
            s->x = nx; s->y = ny;
            if (mFloorCanvas->currentFloorIdx() + 1 < mFloorCanvas->floorCount())
                mFloorCanvas->deconflictFloorObstacles(mFloorCanvas->currentFloorIdx() + 1);
            if (nudged) setStatus("Resized stairs and moved clear of doorway / stairwell.", false);
            mFloorCanvas->notifyPlanEdited(true);
        }
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Component)
    {
        if (auto* c = mFloorCanvas->findComponent(sel.id))
        {
            if (!WolfFloorPlanCanvas::componentIsResizable(c->kind)) return;
            const auto cs = WolfFloorPlanCanvas::componentSpec(c->kind);
            const F32 reqW = llclamp((F32)mFpNum1->getValue().asReal(), cs.minW, cs.maxW);
            const F32 reqD = llclamp((F32)mFpNum2->getValue().asReal(), cs.minD, cs.maxD);
            F32 nx = c->x, ny = c->y;
            bool nudged = false;
            if (c->kind != "ceiling_light")
            {
                const bool isLantern = (c->kind == "exterior_lantern");
                if (!mFloorCanvas->resolveClearPose(mFloorCanvas->currentFloorIdx(), c->x, c->y, reqW * 0.5f, reqD * 0.5f, reqW * 0.5f, reqD * 0.5f, c->yawDeg, isLantern, !isLantern, std::string(), nx, ny, nudged))
                {
                    F32 hx = 0.f, hy = 0.f, ch = 0.f;
                    WolfFloorPlanCanvas::componentInstanceHalfExtents(*c, hx, hy, ch);
                    mFpUpdatingUi = true;
                    mFpNum1->set(hx * 2.f);
                    mFpNum2->set(hy * 2.f);
                    mFpUpdatingUi = false;
                    setStatus("Cannot resize item to that size — it would block a doorway or stairwell.", true);
                    return;
                }
            }
            mFloorCanvas->pushUndoSnapshot();
            c->widthM = reqW;
            c->depthM = reqD;
            c->x = nx; c->y = ny;
            if (nudged) setStatus("Resized item and moved clear of doorway / stairwell.", false);
            mFloorCanvas->notifyPlanEdited(true);
        }
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Divider)
    {
        if (auto* d = mFloorCanvas->findDivider(sel.id))
        {
            mFloorCanvas->pushUndoSnapshot();
            d->thicknessM = llclamp((F32)mFpNum1->getValue().asReal(), 0.1f, 0.5f);
            mFloorCanvas->notifyPlanEdited(true);
        }
    }
}

void WolfFloaterBuildingGen::onFpYawChanged()
{
    if (mFpUpdatingUi || !mFloorCanvas || !mFpYaw) return;
    const F32 deg = (F32)mFpYaw->getValue().asReal();
    if (!mFloorCanvas->setSelectedYaw(deg, true))
    {
        refreshFloorPlanInspector();
    }
}

void WolfFloaterBuildingGen::onFpKindChanged()
{
    if (mFpUpdatingUi || !mFloorCanvas || !mFpKindCombo) return;
    mFloorCanvas->setSelectedOpeningKind(mFpKindCombo->getValue().asString());
}

void WolfFloaterBuildingGen::onFpTeleportersChanged()
{
    if (mFpUpdatingUi || !mFloorCanvas || !mFpTeleporters) return;
    mFloorCanvas->setTeleportersMode(mFpTeleporters->get());
}

void WolfFloaterBuildingGen::openFpTexturePicker(S32 target)
{
    if (!mFloorCanvas) return;
    if (LLFloater* old = mFpTexPicker.get()) old->closeFloater();

    auto extractCur = [](const std::string& mat) -> LLUUID {
        if (mat.rfind("uuid:", 0) == 0 || mat.rfind("dooruuid:", 0) == 0)
        {
            const size_t colon = mat.find(':');
            return LLUUID(mat.substr(colon + 1));
        }
        return LLUUID::null;
    };

    const auto sel = mFloorCanvas->getSelection();
    std::string curMat;
    if (target == 1 && sel.kind == WolfFloorPlanCanvas::SelKind::RoomBlock)
    {
        if (auto* r = mFloorCanvas->findRoomBlock(sel.id)) curMat = r->wallMat;
    }
    else if (target == 2) curMat = mFloorCanvas->plan().roof.mat;
    else if (target == 3) curMat = mFloorCanvas->plan().roof.trimMat;
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::RoomBlock)
    {
        if (auto* r = mFloorCanvas->findRoomBlock(sel.id)) curMat = r->floorMat;
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Opening)
    {
        if (auto* o = mFloorCanvas->findOpening(sel.id)) curMat = o->mat;
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Stair)
    {
        if (auto* s = mFloorCanvas->findStair(sel.id)) curMat = s->mat;
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Component)
    {
        if (auto* c = mFloorCanvas->findComponent(sel.id)) curMat = c->mat;
    }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Divider)
    {
        if (auto* d = mFloorCanvas->findDivider(sel.id)) curMat = d->mat;
    }
    else curMat = mFloorCanvas->plan().extMat;

    const LLUUID curId = extractCur(curMat);
    const char* dlgTitle = (target == 1) ? "CHOOSE WALL TEXTURE"
                         : (target == 2) ? "CHOOSE ROOF TEXTURE"
                         : (target == 3) ? "CHOOSE TRIM TEXTURE"
                         : "CHOOSE CUSTOM TEXTURE";
    LLFloaterTexturePicker* fp = new LLFloaterTexturePicker(
        this, curId, LLUUID::null, curId, false, true, dlgTitle,
        PERM_NONE, PERM_NONE, false, nullptr, PICK_TEXTURE);
    mFpTexPicker = fp->getHandle();
    const LLHandle<LLFloater> handle = getHandle();
    const auto selCopy = sel;
    fp->setOnFloaterCommitCallback([handle, target, selCopy](LLTextureCtrl::ETexturePickOp op, LLPickerSource, const LLUUID& asset_id, const LLUUID&, const LLUUID&)
    {
        if (op != LLTextureCtrl::TEXTURE_SELECT || asset_id.isNull()) return;
        WolfFloaterBuildingGen* self = dynamic_cast<WolfFloaterBuildingGen*>(handle.get());
        if (!self || !self->mFloorCanvas) return;
        const std::string uid = asset_id.asString();
        self->mFloorCanvas->pushUndoSnapshot();
        if (target == 1 && selCopy.kind == WolfFloorPlanCanvas::SelKind::RoomBlock)
        {
            if (auto* r = self->mFloorCanvas->findRoomBlock(selCopy.id)) r->wallMat = "uuid:" + uid;
        }
        else if (target == 2) self->mFloorCanvas->plan().roof.mat = "uuid:" + uid;
        else if (target == 3) self->mFloorCanvas->plan().roof.trimMat = "uuid:" + uid;
        else if (selCopy.kind == WolfFloorPlanCanvas::SelKind::RoomBlock)
        {
            if (auto* r = self->mFloorCanvas->findRoomBlock(selCopy.id)) r->floorMat = "uuid:" + uid;
        }
        else if (selCopy.kind == WolfFloorPlanCanvas::SelKind::Opening)
        {
            if (auto* o = self->mFloorCanvas->findOpening(selCopy.id))
            {
                bool isDoor = false;
                for (const auto& sp : self->mFloorCanvas->openingSpecs())
                {
                    if (sp.id == o->kind) { isDoor = (sp.category == "door"); break; }
                }
                o->mat = (isDoor ? "dooruuid:" : "uuid:") + uid;
                if (isDoor && (o->color == "#6e4e35" || o->color == "#7c5838" || o->color == "#5e2b2b" || o->color == "#543c2c"))
                    o->color = "#ffffff";
            }
        }
        else if (selCopy.kind == WolfFloorPlanCanvas::SelKind::Stair)
        {
            if (auto* s = self->mFloorCanvas->findStair(selCopy.id)) s->mat = "uuid:" + uid;
        }
        else if (selCopy.kind == WolfFloorPlanCanvas::SelKind::Component)
        {
            if (auto* c = self->mFloorCanvas->findComponent(selCopy.id)) c->mat = "uuid:" + uid;
        }
        else if (selCopy.kind == WolfFloorPlanCanvas::SelKind::Divider)
        {
            if (auto* d = self->mFloorCanvas->findDivider(selCopy.id)) d->mat = "uuid:" + uid;
        }
        else
        {
            self->mFloorCanvas->plan().extMat = "uuid:" + uid;
        }
        self->mFloorCanvas->notifyPlanEdited(true);
    });
    fp->setLocalTextureEnabled(false);
    fp->setBakeTextureEnabled(false);
    fp->setCanApply(false, true, false);
    addDependentFloater(mFpTexPicker);
    fp->openFloater();
    fp->setFocus(true);
}

void WolfFloaterBuildingGen::onFpMatAChanged()
{
    if (mFpUpdatingUi || !mFloorCanvas) return;
    const std::string mat = mFpMatA->getValue().asString();
    const auto sel = mFloorCanvas->getSelection();
    mFloorCanvas->pushUndoSnapshot();
    if (sel.kind == WolfFloorPlanCanvas::SelKind::RoomBlock) { if (auto* r = mFloorCanvas->findRoomBlock(sel.id)) r->floorMat = mat; }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Opening) { if (auto* o = mFloorCanvas->findOpening(sel.id)) o->mat = mat; }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Stair) { if (auto* s = mFloorCanvas->findStair(sel.id)) s->mat = mat; }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Component) { if (auto* c = mFloorCanvas->findComponent(sel.id)) c->mat = mat; }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Divider) { if (auto* d = mFloorCanvas->findDivider(sel.id)) d->mat = mat; }
    else { mFloorCanvas->plan().extMat = mat; }
    mFloorCanvas->notifyPlanEdited(true);
}

void WolfFloaterBuildingGen::onFpColAChanged()
{
    if (mFpUpdatingUi || !mFloorCanvas) return;
    const std::string hex = WolfFloorPlanCanvas::colorToHex(mFpColA->get());
    const auto sel = mFloorCanvas->getSelection();
    mFloorCanvas->pushUndoSnapshot();
    if (sel.kind == WolfFloorPlanCanvas::SelKind::RoomBlock) { if (auto* r = mFloorCanvas->findRoomBlock(sel.id)) r->floorColor = hex; }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Opening) { if (auto* o = mFloorCanvas->findOpening(sel.id)) o->color = hex; }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Stair) { if (auto* s = mFloorCanvas->findStair(sel.id)) s->color = hex; }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Component) { if (auto* c = mFloorCanvas->findComponent(sel.id)) c->color = hex; }
    else if (sel.kind == WolfFloorPlanCanvas::SelKind::Divider) { if (auto* d = mFloorCanvas->findDivider(sel.id)) d->color = hex; }
    else { mFloorCanvas->plan().extColor = hex; }
    mFloorCanvas->notifyPlanEdited(true);
}

void WolfFloaterBuildingGen::onFpRoofChanged()
{
    if (mFpUpdatingUi || !mFloorCanvas) return;
    auto& rf = mFloorCanvas->plan().roof;
    rf.style = mFpRoofStyle->getValue().asString();
    rf.pitchDeg = (F32)mFpRoofPitch->getValue().asReal();
    rf.mat = mFpRoofMat->getValue().asString();
    rf.color = WolfFloorPlanCanvas::colorToHex(mFpRoofCol->get());
    rf.trimMat = mFpTrimMat->getValue().asString();
    rf.trimColor = WolfFloorPlanCanvas::colorToHex(mFpTrimCol->get());
    mFloorCanvas->mark3DDirty();
    onFpDirty();
}

void WolfFloaterBuildingGen::onSaveFloorPlanJson()
{
    if (!mFloorCanvas) return;
    const std::string json = mFloorCanvas->toJsonString();
    const LLHandle<LLFloater> handle = getHandle();
    LLFilePickerReplyThread::startPicker(
        [handle, json](const std::vector<std::string>& filenames, LLFilePicker::ELoadFilter, LLFilePicker::ESaveFilter)
        {
            if (filenames.empty() || filenames[0].empty()) return;
            WolfFloaterBuildingGen* self = dynamic_cast<WolfFloaterBuildingGen*>(handle.get());
            if (!self) return;
            llofstream out(filenames[0].c_str(), std::ios::binary | std::ios::trunc);
            LLStringUtil::format_map_t a;
            a["[PATH]"] = filenames[0];
            if (!out.is_open())
            {
                self->setStatus(self->getString("fp_save_fail", a), true);
                return;
            }
            out.write(json.data(), json.size());
            out.close();
            self->setStatus(self->getString("fp_saved", a), false);
        },
        LLFilePicker::FFSAVE_ALL, "house.floorplan.json");
}

void WolfFloaterBuildingGen::onLoadFloorPlanJson()
{
    if (!mFloorCanvas) return;
    const LLHandle<LLFloater> handle = getHandle();
    LLFilePickerReplyThread::startPicker(
        [handle](const std::vector<std::string>& filenames, LLFilePicker::ELoadFilter, LLFilePicker::ESaveFilter)
        {
            if (filenames.empty() || filenames[0].empty()) return;
            WolfFloaterBuildingGen* self = dynamic_cast<WolfFloaterBuildingGen*>(handle.get());
            if (!self || !self->mFloorCanvas) return;
            llifstream in(filenames[0].c_str(), std::ios::binary);
            std::string err;
            if (!in.is_open())
            {
                LLStringUtil::format_map_t a;
                a["[ERR]"] = "Could not open file.";
                self->setStatus(self->getString("fp_load_fail", a), true);
                return;
            }
            std::ostringstream ss;
            ss << in.rdbuf();
            const std::string raw = ss.str();
            if (raw.size() > 512 * 1024)
            {
                LLStringUtil::format_map_t a;
                a["[ERR]"] = "File is too large (max 512 KB).";
                self->setStatus(self->getString("fp_load_fail", a), true);
                return;
            }
            if (!self->mFloorCanvas->fromJsonString(raw, err, true))
            {
                LLStringUtil::format_map_t a;
                a["[ERR]"] = err;
                self->setStatus(self->getString("fp_load_fail", a), true);
                return;
            }
            LLStringUtil::format_map_t a;
            a["[TITLE]"] = self->mFloorCanvas->plan().title;
            self->setStatus(self->getString("fp_loaded", a), false);
        },
        LLFilePicker::FFLOAD_ALL, false);
}

void WolfFloaterBuildingGen::onClearFloorPlan()
{
    if (!mFloorCanvas) return;
    mFloorCanvas->clearToBlank();
    if (mFpTemplate) mFpTemplate->selectFirstItem();
    setStatus(getString("fp_cleared"), false);
}

void WolfFloaterBuildingGen::onPreviewFloorPlan()
{
    if (!mFloorCanvas || mBusy || !mJob.empty()) return;
    if (!mAccessPlan)
    {
        mBuildAfterFpPreview = false;
        setStatus(mAccessReason.empty() ? getString("plan_not_allowed") : mAccessReason, true);
        return;
    }
    if (!WolfGrid::isOnWolfTerritoriesConfirmed())
    {
        mBuildAfterFpPreview = false;
        setStatus(getString("not_confirmed"), true);
        return;
    }
    mBusy = true;
    mPlanIsFloorPlan = true;
    setStatus(getString("fp_previewing"), false);
    updateControls();
    LLSD body = LLSD::emptyMap();
    body["floorplan"] = mFloorCanvas->toLLSD();
    body["options"] = mFloorCanvas->optionsLLSD();
    request("floorplan_preview", body);
}
