/**
 * @file wolffloaterrecorder.cpp
 * @brief WolfViewer: the Video Recorder window. See wolffloaterrecorder.h and floater_wolf_recorder.xml.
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
#include "wolffloaterrecorder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>

#include "fsyspath.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llcombobox.h"
#include "lldir.h"
#include "lldirpicker.h"
#include "llfloaterreg.h"
#include "llfontgl.h"
#include "llfocusmgr.h"
#include "llimage.h"
#include "llkeyboard.h"
#include "lllocalcliprect.h"
#include "llrender.h"
#include "llrender2dutils.h"
#include "llscrollcontainer.h"
#include "lltextbox.h"
#include "lltooltip.h"
#include "lluicolortable.h"
#include "lluictrlfactory.h"
#include "llviewercontrol.h"
#include "llviewernetwork.h"
#include "llviewertexture.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "wolfdjaudio.h"
#include "wolfhudkit.h"
#include "wolfrecorder.h"
#include "wolfrecordprivacy.h"
#include "wolfvrstream.h"

// [W111 RECORDER UI 2026-11-24] The transport buttons: a big round button with its word beside it, drawn here (like a
// camcorder's or OBS Studio's record control), still an LLButton for clicks, the keyboard (Space/Enter when focused),
// tooltips and LEAP (LLFloaterRegListener clickButton finds it as an LLButton).
class WolfRecorderTransportButton : public LLButton
{
public:
    struct Params : public LLInitParam::Block<Params, LLButton::Params>
    {
        Params() {}
    };
    enum Icon { ICON_RECORD, ICON_STOP, ICON_PAUSE, ICON_RESUME };
    void setIcon(Icon icon) { mIcon = icon; }
    void draw() override;

protected:
    WolfRecorderTransportButton(const Params& p) : LLButton(p) {}
    friend class LLUICtrlFactory;

private:
    Icon mIcon = ICON_RECORD;
};
static LLDefaultChildRegistry::Register<WolfRecorderTransportButton> r_wolf_recorder_transport_button("wolf_recorder_transport_button");

// [W124 AUDIO MIXER 2026-12-03] WolfDJ-style audio mixing desk for the Video Recorder: four channel strips (MUSIC,
// AMBIENT, VOICE, MY MIC) with ON/MUTE lamps, long-throw dB faders (-inf..+10 dB, 0 dB at 75%), 17-segment pre/post
// broadcast LED VU meters and LCD dB readouts, plus a stereo VIDEO MIX L/R output bridge with CLIP hold.
class WolfRecorderAudioDesk : public LLUICtrl
{
public:
    struct Params : public LLInitParam::Block<Params, LLUICtrl::Params>
    {
        Params() {}
    };

    WolfRecorderAudioDesk(const Params& p);
    ~WolfRecorderAudioDesk() override = default;

    void draw() override;
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleDoubleClick(S32 x, S32 y, MASK mask) override;
    bool handleScrollWheel(S32 x, S32 y, S32 clicks) override;
    bool handleKeyHere(KEY key, MASK mask) override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;
    void onMouseCaptureLost() override;

private:
    enum EKind { K_NONE = 0, K_MUTE, K_FADER };
    static constexpr int STRIP_COUNT = WolfRecorder::SOURCE_COUNT;   // 4 input channels
    static constexpr int METER_SLOTS = STRIP_COUNT + 2;              // 4 channels + Master L + Master R

    struct Hit
    {
        S32 mL, mB, mR, mT;
        EKind mKind;
        int mStrip;
        std::string mTip;
        S32 mTravelB = 0, mTravelT = 0;
    };
    std::vector<Hit> mHits;

    void addHit(S32 l, S32 b, S32 r, S32 t, EKind kind, int strip, const std::string& tip, S32 travel_b = 0, S32 travel_t = 0);
    const Hit* hitAt(S32 x, S32 y) const;

    static const char* enableSetting(int strip);
    static const char* levelSetting(int strip);
    bool channelOn(int strip) const;
    void setChannelOn(int strip, bool on);
    float faderPos(int strip) const;
    void setFaderPos(int strip, float pos);
    void nudgeDb(int strip, float step_db);

    void drawInputStrip(int strip, S32 L, S32 R, S32 H, float post_pk, float pre_pk);
    void drawMasterStrip(S32 L, S32 R, S32 H, float master_l, float master_r);
    void drawFader(S32 cx, S32 b, S32 t, float pos, const LLColor4& cap, bool flash);
    void drawLedMeter(S32 l, S32 b, S32 r, S32 t, float post_pk, float pre_pk, int slot, F32 dt, F64 t_now);
    void drawLampBtn(S32 l, S32 b, S32 r, S32 t, const std::string& label, bool lit, const LLColor4& lamp);

    int mDragStrip = -1;
    S32 mDragY = 0;
    float mDragStart = 0.f;
    S32 mDragB = 0, mDragT = 0;
    S32 mGrabOffset = 0;
    bool mDragFine = false;
    int mKeyStrip = 0;

    std::array<float, METER_SLOTS> mShownDb;
    std::array<float, METER_SLOTS> mShownPreDb;
    std::array<F64, METER_SLOTS>   mClipUntil;
    LLFrameTimer mBallisticsTimer;
};
static LLDefaultChildRegistry::Register<WolfRecorderAudioDesk> r_wolf_recorder_audio_desk("wolf_recorder_audio_desk");

namespace
{
    const LLColor4 kMonBg(0.063f, 0.075f, 0.090f, 1.f);      // #101317
    const LLColor4 kMonEdge(0.165f, 0.188f, 0.220f, 1.f);    // #2A3038
    const LLColor4 kMonText(0.95f, 0.95f, 0.95f, 1.f);
    const LLColor4 kMonGrey(0.722f, 0.753f, 0.784f, 1.f);    // #B8C0C8, ~9.7:1
    const LLColor4 kMonRed(1.f, 0.353f, 0.310f, 1.f);        // #FF5A4F, ~6:1 (the REC light and word)
    const LLColor4 kMonAmber(1.f, 0.761f, 0.200f, 1.f);      // #FFC233, ~11:1
    const LLColor4 kMonGreen(0.298f, 0.765f, 0.541f, 1.f);   // #4CC38A, ~8:1
    const LLColor4 kChipRed(0.776f, 0.157f, 0.157f, 1.f);    // #C62828 behind white text, ~5.6:1
    const LLColor4 kChipTeal(0.118f, 0.365f, 0.290f, 1.f);   // dark emerald behind white text, ~8.2:1
    const LLColor4 kRecordRed(0.878f, 0.204f, 0.169f, 1.f);  // the Record button's dot

    // WolfDJDesk palette (wolfdjdesk.cpp)
    const LLColor4 C_PANEL_TOP(0.17f, 0.18f, 0.20f, 1.f);
    const LLColor4 C_PANEL_BOT(0.10f, 0.10f, 0.12f, 1.f);
    const LLColor4 C_EDGE(0.30f, 0.31f, 0.34f, 1.f);
    const LLColor4 C_SHADOW(0.04f, 0.04f, 0.05f, 1.f);
    const LLColor4 C_LCD(0.05f, 0.09f, 0.10f, 1.f);
    const LLColor4 C_LCD_TEXT(0.55f, 0.95f, 0.90f, 1.f);
    const LLColor4 C_TEXT(0.86f, 0.87f, 0.89f, 1.f);
    const LLColor4 C_DIM(0.56f, 0.58f, 0.62f, 1.f);
    const LLColor4 C_SCALE(0.70f, 0.72f, 0.75f, 1.f);
    const LLColor4 C_GREEN(0.20f, 0.92f, 0.32f, 1.f);
    const LLColor4 C_AMBER(1.00f, 0.70f, 0.08f, 1.f);
    const LLColor4 C_RED(1.00f, 0.16f, 0.12f, 1.f);
    const LLColor4 C_WHITE(0.97f, 0.97f, 0.97f, 1.f);

    const LLColor4 C_CAP_MUSIC(0.80f, 0.81f, 0.84f, 1.f);
    const LLColor4 C_CAP_AMBIENT(0.42f, 0.78f, 0.58f, 1.f);
    const LLColor4 C_CAP_VOICE(0.35f, 0.75f, 0.88f, 1.f);
    const LLColor4 C_CAP_MIC(1.00f, 0.60f, 0.15f, 1.f);

    constexpr S32 CAP_W = 26, CAP_H = 14;
    constexpr float SIGNAL_THRESH = 0.00316f;   // -50 dBFS
    constexpr float FADER_DOWN_POS = 0.0625f;   // -60 dB

    const char* const PHOTO_MODE_LABELS[17] =
    {
        "Off", "Sepia", "Black & White", "Noir", "Vintage", "Warm", "Cool", "Faded", "Vivid",
        "Picasso", "Van Gogh", "Monet", "Seurat", "Cartoon", "Line Art", "Comic", "ASCII Art"
    };

    LLColor4 scaled(const LLColor4& c, F32 k)
    {
        return LLColor4(c.mV[VRED] * k, c.mV[VGREEN] * k, c.mV[VBLUE] * k, c.mV[VALPHA]);
    }

    bool blink(F32 period)
    {
        return std::fmod(LLFrameTimer::getTotalSeconds(), (F64)period) < period * 0.5;
    }

    void noTex() { gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE); }
    void vtx(F32 x, F32 y, const LLColor4& c) { gGL.color4fv(c.mV); gGL.vertex2f(x, y); }

    void rectF(F32 l, F32 b, F32 r, F32 t, const LLColor4& c)
    {
        noTex();
        gGL.begin(LLRender::TRIANGLES);
        vtx(l, b, c); vtx(r, b, c); vtx(r, t, c);
        vtx(l, b, c); vtx(r, t, c); vtx(l, t, c);
        gGL.end();
    }

    void rectG(F32 l, F32 b, F32 r, F32 t, const LLColor4& top, const LLColor4& bot)
    {
        noTex();
        gGL.begin(LLRender::TRIANGLES);
        vtx(l, b, bot); vtx(r, b, bot); vtx(r, t, top);
        vtx(l, b, bot); vtx(r, t, top); vtx(l, t, top);
        gGL.end();
    }

    void frameRect(F32 l, F32 b, F32 r, F32 t, const LLColor4& c)
    {
        rectF(l, b, r, b + 1.f, c);
        rectF(l, t - 1.f, r, t, c);
        rectF(l, b, l + 1.f, t, c);
        rectF(r - 1.f, b, r, t, c);
    }

    void insetRect(F32 l, F32 b, F32 r, F32 t, const LLColor4& fill)
    {
        rectF(l, b, r, t, fill);
        rectF(l, t - 1.f, r, t, C_SHADOW);
        rectF(l, b, l + 1.f, t, C_SHADOW);
        rectF(l, b, r, b + 1.f, C_EDGE);
        rectF(r - 1.f, b, r, t, C_EDGE);
    }

    void deskText(const LLFontGL* f, const std::string& s, F32 x, F32 y, const LLColor4& c,
                  LLFontGL::HAlign h = LLFontGL::HCENTER, LLFontGL::VAlign v = LLFontGL::VCENTER, S32 max_px = S32_MAX)
    {
        if (!f || s.empty()) return;
        f->renderUTF8(s, 0, x, y, c, h, v, LLFontGL::NORMAL, LLFontGL::NO_SHADOW, S32_MAX, max_px, nullptr, true);
    }

    std::string dbText(float db)
    {
        if (db <= -89.5f) return "-inf";
        return llformat("%+.1f", db);
    }

    std::string timecode(F64 secs)
    {
        const S32 s = (S32)std::max(0.0, secs);
        return llformat("%02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    }

    std::string sizeText(U64 bytes)
    {
        if (bytes >= 1024ull * 1024 * 1024) return llformat("%.1f GB", (F64)bytes / (1024.0 * 1024.0 * 1024.0));
        return llformat("%.0f MB", (F64)bytes / (1024.0 * 1024.0));
    }

    std::string durationWords(F64 secs)
    {
        const S64 m = (S64)(secs / 60.0);
        if (m < 1) return "less than a minute";
        if (m < 60) return std::to_string(m) + (m == 1 ? " minute" : " minutes");
        const S64 h = m / 60, mm = m % 60;
        std::string out = std::to_string(h) + (h == 1 ? " hour" : " hours");
        if (mm) out += " " + std::to_string(mm) + (mm == 1 ? " minute" : " minutes");
        return out;
    }

    void bindNumberCombo(LLComboBox* combo, const char* setting)
    {
        combo->setValue(LLSD(std::to_string(gSavedSettings.getS32(setting))));
        combo->setCommitCallback([setting](LLUICtrl* ctrl, const LLSD&) {
            gSavedSettings.setS32(setting, atoi(ctrl->getValue().asString().c_str()));
        });
    }

    const LLFontGL* namedFont(const char* name, const char* size, U8 style, const LLFontGL* fallback)
    {
        const LLFontGL* f = LLFontGL::getFont(LLFontDescriptor(name, size, style));
        return f ? f : fallback;
    }

    void circle(F32 x, F32 y, F32 r, const LLColor4& c)
    {
        gGL.color4fv(c.mV);
        gl_circle_2d(x, y, r, 48, true);
    }

    void drawTimecode(const LLFontGL* f, const std::string& text, S32 x, S32 y_top, const LLColor4& color)
    {
        S32 cell = 0;
        for (char d = '0'; d <= '9'; ++d) cell = std::max(cell, f->getWidth(std::string(1, d)));
        F32 pen = (F32)x;
        for (char ch : text)
        {
            const std::string one(1, ch);
            const bool digit = ch >= '0' && ch <= '9';
            const S32 w = digit ? cell : f->getWidth(one) + 2;
            f->renderUTF8(one, 0, pen + (F32)w / 2.f, (F32)y_top, color, LLFontGL::HCENTER, LLFontGL::TOP, LLFontGL::NORMAL,
                          LLFontGL::NO_SHADOW);
            pen += (F32)w;
        }
    }

    S32 chipWidth(const std::string& text)
    {
        return LLFontGL::getFontSansSerifSmallBold()->getWidth(text) + 10;
    }

    S32 drawChip(S32 x, S32 y_mid, const std::string& text, const LLColor4& bg, const LLColor4& fg)
    {
        const LLFontGL* f = LLFontGL::getFontSansSerifSmallBold();
        const S32 w = f->getWidth(text) + 10, h = (S32)f->getLineHeight() + 5;
        gl_rect_2d(x, y_mid + h / 2, x + w, y_mid - h / 2, bg, true);
        f->renderUTF8(text, 0, (F32)(x + 5), (F32)y_mid, fg, LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL,
                      LLFontGL::NO_SHADOW);
        return w;
    }
}

// =====================================================================================================================
// WolfRecorderAudioDesk
// =====================================================================================================================

WolfRecorderAudioDesk::WolfRecorderAudioDesk(const Params& p) : LLUICtrl(p)
{
    mShownDb.fill(-120.f);
    mShownPreDb.fill(-120.f);
    mClipUntil.fill(0.0);
}

const char* WolfRecorderAudioDesk::enableSetting(int strip)
{
    switch (strip)
    {
    case WolfRecorder::SOURCE_MUSIC: return "WolfRecorderSoundMusic";
    case WolfRecorder::SOURCE_WORLD: return "WolfRecorderSoundAmbient";
    case WolfRecorder::SOURCE_VOICE: return "WolfRecorderSoundVoice";
    default:                         return "WolfRecorderSoundMic";
    }
}

const char* WolfRecorderAudioDesk::levelSetting(int strip)
{
    switch (strip)
    {
    case WolfRecorder::SOURCE_MUSIC: return "WolfRecorderLevelMusic";
    case WolfRecorder::SOURCE_WORLD: return "WolfRecorderLevelWorld";
    case WolfRecorder::SOURCE_VOICE: return "WolfRecorderLevelVoice";
    default:                         return "WolfRecorderLevelMic";
    }
}

bool WolfRecorderAudioDesk::channelOn(int strip) const
{
    if (strip == WolfRecorder::SOURCE_VOICE && LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        return false;
    }
    return gSavedSettings.getBOOL(enableSetting(strip));
}

void WolfRecorderAudioDesk::setChannelOn(int strip, bool on)
{
    if (strip == WolfRecorder::SOURCE_VOICE && LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        return;
    }
    gSavedSettings.setBOOL(enableSetting(strip), on);
    onCommit();
}

float WolfRecorderAudioDesk::faderPos(int strip) const
{
    const F32 gain = gSavedSettings.getF32(levelSetting(strip));
    if (gain <= 1e-5f) return 0.f;
    return wolfdj_fader_pos(20.f * std::log10(gain));
}

void WolfRecorderAudioDesk::setFaderPos(int strip, float pos)
{
    pos = llclamp(pos, 0.f, 1.f);
    gSavedSettings.setF32(levelSetting(strip), wolfdj_fader_gain(pos));
}

void WolfRecorderAudioDesk::nudgeDb(int strip, float step_db)
{
    float db = wolfdj_fader_db(faderPos(strip));
    if (db <= -90.f) db = step_db > 0.f ? -60.f : -120.f;
    else db += step_db;
    setFaderPos(strip, db < -60.f ? 0.f : wolfdj_fader_pos(std::min(db, 10.f)));
    onCommit();
}

void WolfRecorderAudioDesk::addHit(S32 l, S32 b, S32 r, S32 t, EKind kind, int strip, const std::string& tip, S32 travel_b, S32 travel_t)
{
    Hit h;
    h.mL = std::min(l, r);
    h.mB = std::min(b, t);
    h.mR = std::max(l, r);
    h.mT = std::max(b, t);
    h.mKind = kind;
    h.mStrip = strip;
    h.mTip = tip;
    h.mTravelB = travel_b;
    h.mTravelT = travel_t;
    mHits.push_back(h);
}

const WolfRecorderAudioDesk::Hit* WolfRecorderAudioDesk::hitAt(S32 x, S32 y) const
{
    for (auto it = mHits.rbegin(); it != mHits.rend(); ++it)
    {
        if (x >= it->mL && x <= it->mR && y >= it->mB && y <= it->mT) return &*it;
    }
    return nullptr;
}

void WolfRecorderAudioDesk::drawLampBtn(S32 l, S32 b, S32 r, S32 t, const std::string& label, bool lit, const LLColor4& lamp)
{
    rectF((F32)l + 1.f, (F32)b - 2.f, (F32)r + 1.f, (F32)t - 2.f, LLColor4(0.f, 0.f, 0.f, 0.45f));
    if (lit)
    {
        rectG((F32)l, (F32)b, (F32)r, (F32)t, scaled(lamp, 1.05f), scaled(lamp, 0.7f));
    }
    else
    {
        rectG((F32)l, (F32)b, (F32)r, (F32)t, LLColor4(0.30f, 0.31f, 0.33f, 1.f), LLColor4(0.18f, 0.18f, 0.20f, 1.f));
        rectF((F32)l + 3.f, (F32)t - 3.f, (F32)r - 3.f, (F32)t - 2.f, scaled(lamp, 0.35f));
    }
    frameRect((F32)l, (F32)b, (F32)r, (F32)t, C_SHADOW);
    deskText(LLFontGL::getFontSansSerifSmallBold(), label, (l + r) * 0.5f, (b + t) * 0.5f,
             lit ? LLColor4(0.05f, 0.05f, 0.05f, 1.f) : C_TEXT);
}

void WolfRecorderAudioDesk::drawFader(S32 cx, S32 b, S32 t, float pos, const LLColor4& cap, bool flash)
{
    static const float MARKS[] = { 10.f, 5.f, 0.f, -5.f, -10.f, -20.f, -30.f, -40.f, -60.f };
    const LLFontGL* fs = LLFontGL::getFontSansSerifSmall();
    const F32 travel = (F32)(t - b);
    for (float db : MARKS)
    {
        const F32 y = b + travel * wolfdj_fader_pos(db);
        const bool unity = db == 0.f;
        const F32 x0 = cx - 15.f, x1 = cx - 6.f;
        rectF(x0, y - (unity ? 1.f : 0.5f), x1, y + (unity ? 1.f : 0.5f), unity ? C_WHITE : C_SCALE);
        const std::string label = db > 0.f ? llformat("+%.0f", db) : llformat("%.0f", db);
        deskText(fs, label, x0 - 2.f, y, unity ? C_WHITE : C_DIM, LLFontGL::RIGHT, LLFontGL::VCENTER);
    }
    rectF(cx - 15.f, (F32)b - 0.5f, cx - 6.f, (F32)b + 0.5f, C_SCALE);
    deskText(fs, "-inf", cx - 17.f, (F32)b, C_DIM, LLFontGL::RIGHT, LLFontGL::VCENTER);

    const bool lit = flash && blink(0.6f);
    insetRect(cx - 3.f, b - 7.f, cx + 3.f, t + 7.f, lit ? scaled(C_RED, 0.6f) : LLColor4(0.02f, 0.02f, 0.03f, 1.f));

    const F32 y = b + travel * llclamp(pos, 0.f, 1.f);
    const F32 l = cx - CAP_W * 0.5f, r = cx + CAP_W * 0.5f;
    rectF(l + 2.f, y - CAP_H * 0.5f - 3.f, r + 2.f, y + CAP_H * 0.5f - 3.f, LLColor4(0.f, 0.f, 0.f, 0.5f));
    const LLColor4 body = lit ? C_RED : cap;
    rectG(l, y - CAP_H * 0.5f, r, y + CAP_H * 0.5f, scaled(body, 1.1f), scaled(body, 0.55f));
    for (S32 i = -2; i <= 2; ++i)
    {
        if (i == 0) continue;
        rectF(l + 2.f, y + i * 2.5f - 0.5f, r - 2.f, y + i * 2.5f + 0.5f, scaled(body, 0.4f));
    }
    rectF(l, y - 1.f, r, y + 1.f, C_WHITE);
    frameRect(l, y - CAP_H * 0.5f, r, y + CAP_H * 0.5f, scaled(body, 0.3f));
}

void WolfRecorderAudioDesk::drawLedMeter(S32 l, S32 b, S32 r, S32 t, float post_pk, float pre_pk, int slot, F32 dt, F64 t_now)
{
    static const float SEG_DB[] = { -48.f, -42.f, -36.f, -30.f, -26.f, -22.f, -18.f, -15.f, -12.f, -9.f, -6.f, -4.f, -3.f, -2.f, -1.f, -0.5f };
    constexpr S32 levels = (S32)(sizeof(SEG_DB) / sizeof(SEG_DB[0]));
    constexpr S32 segs = levels + 1;

    mShownDb[slot] = std::max(wolfdj_lin_to_db(post_pk), mShownDb[slot] - 24.f * dt);
    mShownPreDb[slot] = std::max(wolfdj_lin_to_db(pre_pk), mShownPreDb[slot] - 24.f * dt);
    if (post_pk >= 0.99f) mClipUntil[slot] = t_now + 2.0;

    insetRect((F32)l - 2.f, (F32)b - 2.f, (F32)r + 2.f, (F32)t + 2.f, LLColor4(0.02f, 0.02f, 0.03f, 1.f));
    const F32 gap = 1.5f;
    const F32 seg_h = ((F32)(t - b) - gap * (segs - 1)) / segs;
    for (S32 i = 0; i < segs; ++i)
    {
        const F32 y0 = b + i * (seg_h + gap);
        LLColor4 on;
        F32 k;
        if (i == segs - 1)
        {
            on = C_RED;
            k = t_now < mClipUntil[slot] ? 1.f : 0.14f;
        }
        else
        {
            on = SEG_DB[i] < -12.f ? C_GREEN : (SEG_DB[i] < -3.f ? C_AMBER : C_RED);
            k = mShownDb[slot] >= SEG_DB[i] ? 1.f : (mShownPreDb[slot] >= SEG_DB[i] ? 0.38f : 0.14f);
        }
        rectF((F32)l, y0, (F32)r, y0 + seg_h, scaled(on, k));
    }
}

void WolfRecorderAudioDesk::drawInputStrip(int strip, S32 L, S32 R, S32 H, float post_pk, float pre_pk)
{
    static const char* const NAMES[STRIP_COUNT] = { "MUSIC", "AMBIENT", "VOICE", "MY MIC" };
    static const char* const SUBS[STRIP_COUNT]  = { "Stream/media", "Rain & world", "Other people", "Microphone" };
    static const char* const TIPS[STRIP_COUNT]  = {
        "Streaming parcel music & media.",
        "World & ambient sounds (rain, wind, effects). Starts muted so rain does not drown out your video.",
        "Other people's voices in voice chat.",
        "Your chosen microphone for talking over the video (independent of in-world Push-to-Talk)."
    };
    const LLColor4 caps[STRIP_COUNT] = { C_CAP_MUSIC, C_CAP_AMBIENT, C_CAP_VOICE, C_CAP_MIC };

    rectG((F32)L + 1.f, 3.f, (F32)R - 1.f, (F32)(H - 3), C_PANEL_TOP, C_PANEL_BOT);
    rectF((F32)R - 1.f, 3.f, (F32)R, (F32)(H - 3), C_SHADOW);
    rectF((F32)L, 3.f, (F32)L + 1.f, (F32)(H - 3), C_EDGE);
    if (hasFocus() && mKeyStrip == strip)
    {
        frameRect((F32)L + 1.f, 3.f, (F32)R - 1.f, (F32)(H - 3), LLUIColorTable::instance().getColor("FocusColor"));
    }

    // Nameplate & subtitle
    insetRect((F32)L + 4.f, (F32)(H - 22), (F32)R - 4.f, (F32)(H - 5), C_LCD);
    deskText(LLFontGL::getFontSansSerifBold(), NAMES[strip], (L + R) * 0.5f, H - 13.5f, C_LCD_TEXT);
    deskText(LLFontGL::getFontSansSerifSmall(), SUBS[strip], (L + R) * 0.5f, H - 30.f, C_DIM, LLFontGL::HCENTER, LLFontGL::VCENTER, R - L - 6);

    // ON / MUTE button (24 px tall tactile broadcast lamp key)
    const bool sl_voice_disabled = (strip == WolfRecorder::SOURCE_VOICE)
                                && LLGridManager::instanceExists()
                                && LLGridManager::getInstance()->isInSecondLife();
    const bool on = channelOn(strip);
    const S32 btn_b = H - 62, btn_t = H - 40;
    const std::string btn_label = sl_voice_disabled ? "OFF (SL)" : (on ? "ON" : "MUTE");
    const std::string tip_text = sl_voice_disabled
        ? std::string("Recording other residents' voice chat is disabled on Second Life.")
        : (std::string(TIPS[strip]) + (on ? " Currently ON in the video — click to MUTE." : " Currently MUTED — click to turn ON."));
    drawLampBtn(L + 6, btn_b, R - 6, btn_t, btn_label, true, on ? C_GREEN : C_RED);
    addHit(L + 4, btn_b - 2, R - 4, btn_t + 2, K_MUTE, strip, tip_text);

    // Long-throw WolfDJ fader + 17-segment LED meter
    const S32 trav_b = 30, trav_t = H - 74;
    const float pos = faderPos(strip);
    const bool flash = (strip == WolfRecorder::SOURCE_MUSIC || strip == WolfRecorder::SOURCE_MIC)
                    && on && mShownPreDb[strip] > -50.f && pos <= FADER_DOWN_POS;
    const S32 fx = L + 44;
    drawFader(fx, trav_b, trav_t, pos, caps[strip], flash);
    addHit(L + 8, trav_b - 9, fx + CAP_W / 2 + 3, trav_t + 9, K_FADER, strip,
           llformat("%s level: %s dB. Drag, Shift+drag for fine trim, scroll for 1 dB steps, or double-click for 0.0 dB.",
                    NAMES[strip], dbText(wolfdj_fader_db(pos)).c_str()),
           trav_b, trav_t);

    // Readout LCD at bottom
    insetRect((F32)L + 4.f, 5.f, (F32)R - 4.f, 21.f, C_LCD);
    std::string read = sl_voice_disabled ? std::string("OFF (SL)")
                                         : (on ? (dbText(wolfdj_fader_db(pos)) + " dB") : std::string("MUTED"));
    LLColor4 rc = on ? (flash ? (blink(0.6f) ? C_RED : C_WHITE) : C_LCD_TEXT) : C_RED;
    deskText(LLFontGL::getFontMonospace(), read, (L + R) * 0.5f, 13.f, rc);

    // Note: drawLedMeter is called in draw() with shared dt/t_now right beside the fader
    (void)post_pk;
    (void)pre_pk;
}

void WolfRecorderAudioDesk::drawMasterStrip(S32 L, S32 R, S32 H, float master_l, float master_r)
{
    rectG((F32)L + 1.f, 3.f, (F32)R - 1.f, (F32)(H - 3), LLColor4(0.20f, 0.20f, 0.23f, 1.f), C_PANEL_BOT);
    rectF((F32)L, 3.f, (F32)L + 2.f, (F32)(H - 3), C_EDGE);

    insetRect((F32)L + 4.f, (F32)(H - 22), (F32)R - 4.f, (F32)(H - 5), C_LCD);
    deskText(LLFontGL::getFontSansSerifBold(), "VIDEO MIX", (L + R) * 0.5f, H - 13.5f, C_LCD_TEXT);
    deskText(LLFontGL::getFontSansSerifSmall(), "L / R out", (L + R) * 0.5f, H - 30.f, C_DIM);

    const F64 t_now = LLFrameTimer::getTotalSeconds();
    const bool clipped = t_now < mClipUntil[STRIP_COUNT] || t_now < mClipUntil[STRIP_COUNT + 1];
    drawLampBtn(L + 8, H - 62, R - 8, H - 40, clipped ? "LOUD!" : "OK", clipped, C_RED);

    const LLFontGL* fs = LLFontGL::getFontSansSerifSmall();
    deskText(fs, "L", (F32)(L + 30), (F32)(H - 68), C_DIM);
    deskText(fs, "R", (F32)(R - 30), (F32)(H - 68), C_DIM);

    // Peak dB readout at bottom
    insetRect((F32)L + 4.f, 5.f, (F32)R - 4.f, 21.f, C_LCD);
    const float peak_db = std::max(mShownDb[STRIP_COUNT], mShownDb[STRIP_COUNT + 1]);
    std::string read = peak_db <= -60.f ? std::string("SILENT") : (llformat("%+.1f", std::min(0.f, peak_db)) + " dB");
    LLColor4 rc = clipped ? C_RED : (peak_db >= -12.f ? C_AMBER : C_LCD_TEXT);
    deskText(LLFontGL::getFontMonospace(), read, (L + R) * 0.5f, 13.f, rc);
    addHit(L + 2, 4, R - 2, H - 4, K_NONE, -1,
           "Combined stereo sound going into the video (left and right). Green is clean, amber is strong, red LOUD! means clipping — lower a channel fader.");
    (void)master_l;
    (void)master_r;
}

void WolfRecorderAudioDesk::draw()
{
    mHits.clear();
    const LLRect r = getLocalRect();
    const S32 W = r.getWidth(), H = r.getHeight();

    F32 post[WolfRecorder::SOURCE_COUNT] = {};
    F32 pre[WolfRecorder::SOURCE_COUNT] = {};
    F32 master_l = 0.f, master_r = 0.f;
    WolfRecorder::levels(post, pre, master_l, master_r);
    const F32 dt = llclamp(mBallisticsTimer.getElapsedTimeAndResetF32(), 0.f, 0.25f);
    const F64 t_now = LLFrameTimer::getTotalSeconds();

    rectG(0.f, 0.f, (F32)W, (F32)H, LLColor4(0.14f, 0.14f, 0.16f, 1.f), LLColor4(0.07f, 0.07f, 0.08f, 1.f));
    frameRect(0.f, 0.f, (F32)W, (F32)H, C_SHADOW);

    const S32 col_w = (W - 6) / 5;
    const S32 trav_b = 30, trav_t = H - 74;
    for (int s = 0; s < STRIP_COUNT; ++s)
    {
        const S32 L = 3 + s * col_w;
        const S32 R = L + col_w - 1;
        drawInputStrip(s, L, R, H, post[s], pre[s]);
        drawLedMeter(R - 18, trav_b - 4, R - 7, trav_t + 4, post[s], pre[s], s, dt, t_now);
    }
    const S32 ML = 3 + STRIP_COUNT * col_w;
    const S32 MR = W - 3;
    drawMasterStrip(ML, MR, H, master_l, master_r);
    drawLedMeter(ML + 22, trav_b - 4, ML + 38, trav_t + 4, master_l, master_l, STRIP_COUNT, dt, t_now);
    drawLedMeter(MR - 38, trav_b - 4, MR - 22, trav_t + 4, master_r, master_r, STRIP_COUNT + 1, dt, t_now);

    LLUICtrl::draw();
}

bool WolfRecorderAudioDesk::handleMouseDown(S32 x, S32 y, MASK mask)
{
    setFocus(true);
    const Hit* h = hitAt(x, y);
    if (!h) return LLUICtrl::handleMouseDown(x, y, mask);
    if (h->mStrip >= 0 && h->mStrip < STRIP_COUNT) mKeyStrip = h->mStrip;
    if (h->mKind == K_MUTE)
    {
        setChannelOn(h->mStrip, !channelOn(h->mStrip));
        return true;
    }
    if (h->mKind == K_FADER)
    {
        mDragStrip = h->mStrip;
        mDragY = y;
        mDragStart = faderPos(h->mStrip);
        mDragB = h->mTravelB;
        mDragT = h->mTravelT;
        mGrabOffset = 0;
        mDragFine = (mask & MASK_SHIFT) != 0;
        const S32 cap_y = mDragB + (S32)lltrunc((mDragT - mDragB) * mDragStart);
        if (std::abs(y - cap_y) <= CAP_H / 2 + 2)
        {
            mGrabOffset = y - cap_y;
        }
        else
        {
            const float to = llclamp((float)(y - mDragB) / (float)std::max(1, mDragT - mDragB), 0.f, 1.f);
            setFaderPos(h->mStrip, to);
            mDragStart = to;
        }
        gFocusMgr.setMouseCapture(this);
        return true;
    }
    return true;
}

bool WolfRecorderAudioDesk::handleHover(S32 x, S32 y, MASK mask)
{
    if (hasMouseCapture() && mDragStrip >= 0)
    {
        const bool fine = (mask & MASK_SHIFT) != 0;
        if (fine != mDragFine)
        {
            mDragFine = fine;
            mDragStart = faderPos(mDragStrip);
            mDragY = y;
            const S32 cap_y = mDragB + (S32)lltrunc((mDragT - mDragB) * mDragStart);
            mGrabOffset = y - cap_y;
        }
        const float span = (float)std::max(1, mDragT - mDragB);
        const float v = (mask & MASK_SHIFT)
            ? (mDragStart + (float)(y - mDragY) / span * 0.2f)
            : ((float)(y - mGrabOffset - mDragB) / span);
        setFaderPos(mDragStrip, v);
        getWindow()->setCursor(UI_CURSOR_HAND);
        return true;
    }
    const Hit* h = hitAt(x, y);
    getWindow()->setCursor((h && h->mKind != K_NONE) ? UI_CURSOR_HAND : UI_CURSOR_ARROW);
    return true;
}

bool WolfRecorderAudioDesk::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (hasMouseCapture())
    {
        gFocusMgr.setMouseCapture(nullptr);
        if (mDragStrip >= 0)
        {
            mDragStrip = -1;
            onCommit();
        }
        return true;
    }
    return LLUICtrl::handleMouseUp(x, y, mask);
}

bool WolfRecorderAudioDesk::handleDoubleClick(S32 x, S32 y, MASK mask)
{
    const Hit* h = hitAt(x, y);
    if (h && h->mKind == K_FADER)
    {
        setFaderPos(h->mStrip, wolfdj_fader_pos(0.f));   // 0.0 dB unity
        onCommit();
        return true;
    }
    return handleMouseDown(x, y, mask);
}

bool WolfRecorderAudioDesk::handleScrollWheel(S32 x, S32 y, S32 clicks)
{
    const Hit* h = hitAt(x, y);
    if (h && h->mKind == K_FADER)
    {
        nudgeDb(h->mStrip, (float)-clicks);
        return true;
    }
    return LLUICtrl::handleScrollWheel(x, y, clicks);
}

bool WolfRecorderAudioDesk::handleKeyHere(KEY key, MASK mask)
{
    if (mask & (MASK_CONTROL | MASK_ALT)) return false;
    switch (key)
    {
    case KEY_LEFT:
        mKeyStrip = (mKeyStrip + STRIP_COUNT - 1) % STRIP_COUNT;
        return true;
    case KEY_RIGHT:
        mKeyStrip = (mKeyStrip + 1) % STRIP_COUNT;
        return true;
    case KEY_UP:
        nudgeDb(mKeyStrip, 1.f);
        return true;
    case KEY_DOWN:
        nudgeDb(mKeyStrip, -1.f);
        return true;
    case ' ':
    case KEY_RETURN:
        setChannelOn(mKeyStrip, !channelOn(mKeyStrip));
        return true;
    case KEY_HOME:
    case '0':
        setFaderPos(mKeyStrip, wolfdj_fader_pos(0.f));
        onCommit();
        return true;
    default:
        return LLUICtrl::handleKeyHere(key, mask);
    }
}

bool WolfRecorderAudioDesk::handleToolTip(S32 x, S32 y, MASK mask)
{
    if (WolfRecorder::wantsWholeWindow()) return true;
    if (const Hit* h = hitAt(x, y))
    {
        if (!h->mTip.empty())
        {
            LLToolTipMgr::instance().show(h->mTip);
            return true;
        }
    }
    return LLUICtrl::handleToolTip(x, y, mask);
}

void WolfRecorderAudioDesk::onMouseCaptureLost()
{
    if (mDragStrip >= 0)
    {
        mDragStrip = -1;
        onCommit();
    }
    LLUICtrl::onMouseCaptureLost();
}

// =====================================================================================================================
// WolfRecorderTransportButton & WolfFloaterRecorder
// =====================================================================================================================

void WolfRecorderTransportButton::draw()
{
    const LLRect r = getLocalRect();
    const bool enabled = isInEnabledChain();
    bool pressed = false;
    if (hasMouseCapture())
    {
        S32 mx = 0, my = 0;
        LLUI::getInstance()->getMousePositionLocal(this, &mx, &my);
        pressed = pointInView(mx, my);
    }
    const bool lit = mIcon == ICON_STOP || mIcon == ICON_RESUME;
    const bool kit = WolfHudKit::key((F32)r.mLeft, (F32)r.mBottom, (F32)r.mRight, (F32)r.mTop,
                                     pressed ? WolfHudKit::CAP_DOWN : lit ? WolfHudKit::CAP_LIT : WolfHudKit::CAP_UP, 0.4f);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    if (enabled && (pressed || mNeedsHighlight))
    {
        gl_rect_2d(r, LLColor4(1.f, 1.f, 1.f, kit ? (pressed ? 0.06f : 0.05f) : (pressed ? 0.16f : 0.08f)), true);
    }
    if (hasFocus())
    {
        gl_rect_2d(r.mLeft + 1, r.mTop - 1, r.mRight - 1, r.mBottom + 1, LLUIColorTable::instance().getColor("FocusColor"), false);
    }

    const F32 inset = kit ? 12.f : 4.f;
    const F32 d = (F32)r.getHeight() - 2.f * inset;
    const F32 cx = (F32)r.mLeft + inset + d / 2.f, cy = (F32)r.getHeight() / 2.f;
    const F32 face_r = d / 2.f * 106.f / 128.f;
    const F32 a = enabled ? 1.f : 0.4f;
    if (kit)
    {
        WolfHudKit::gaugeFace(cx, cy - (pressed ? 1.f : 0.f), face_r, false);
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }
    else
    {
        circle(cx, cy, d / 2.f, LLColor4(0.90f, 0.91f, 0.92f, a));
        circle(cx, cy, d / 2.f - 3.f, pressed ? LLColor4(0.22f, 0.24f, 0.27f, a) : LLColor4(0.13f, 0.15f, 0.18f, a));
    }
    const LLColor4 red = enabled ? kRecordRed : LLColor4(0.55f, 0.55f, 0.55f, a);
    switch (mIcon)
    {
    case ICON_RECORD:
    case ICON_RESUME:
        circle(cx, cy, d * 0.27f, red);
        break;
    case ICON_STOP:
    {
        const S32 h = (S32)(d * 0.19f);
        gl_rect_2d((S32)cx - h, (S32)cy + h, (S32)cx + h, (S32)cy - h, red, true);
        break;
    }
    case ICON_PAUSE:
    {
        const S32 bh = (S32)(d * 0.21f), bw = std::max(3, (S32)(d * 0.07f)), gap = std::max(3, (S32)(d * 0.06f));
        const LLColor4 bar(0.95f, 0.95f, 0.95f, a);
        gl_rect_2d((S32)cx - gap - bw, (S32)cy + bh, (S32)cx - gap, (S32)cy - bh, bar, true);
        gl_rect_2d((S32)cx + gap, (S32)cy + bh, (S32)cx + gap + bw, (S32)cy - bh, bar, true);
        break;
    }
    }
    if (kit)
    {
        if (lit && enabled) WolfHudKit::glow(cx, cy, face_r * 1.1f, LLColor4(kRecordRed.mV[VRED], kRecordRed.mV[VGREEN], kRecordRed.mV[VBLUE], 0.35f));
        WolfHudKit::gaugeBezel(cx, cy - (pressed ? 1.f : 0.f), face_r, false);
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }

    const LLFontGL* font = getFont() ? getFont() : LLFontGL::getFontSansSerifBig();
    const LLColor4 text = LLUIColorTable::instance().getColor(!enabled ? "WolfHudKitTextDim" : lit ? "WolfHudKitAmber" : "WolfHudKitText");
    font->renderUTF8(getCurrentLabel().getString(), 0, cx + d / 2.f + 12.f, cy, text, LLFontGL::LEFT, LLFontGL::VCENTER,
                     LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
}

WolfFloaterRecorder::WolfFloaterRecorder(const LLSD& key) : LLFloater(key) {}

WolfFloaterRecorder::~WolfFloaterRecorder()
{
    WolfRecorder::setWindowOpen(false);
}

bool WolfFloaterRecorder::postBuild()
{
    mRecordBtn = getChild<LLButton>("record_btn");
    mPauseBtn = getChild<LLButton>("pause_btn");
    mCodecBtn = getChild<LLButton>("codec_btn");
    mPlayBtn = getChild<LLButton>("play_btn");
    mSavedFolderBtn = getChild<LLButton>("saved_folder_btn");
    mPhotoEffectsBtn = getChild<LLButton>("photo_effects_btn");
    mStatus = getChild<LLTextBox>("status");
    mMessage = getChild<LLTextBox>("message");
    mCodecNote = getChild<LLTextBox>("codec_note");
    mFolderText = getChild<LLTextBox>("folder_text");
    mPhotoEffectsNote = getChild<LLTextBox>("photo_effects_note");
    mSoundNote = getChild<LLTextBox>("sound_note");
    mSpaceNote = getChild<LLTextBox>("space_note");
    mPrivacyNote = getChild<LLTextBox>("privacy_note");
    mNoRecordingCheck = getChild<LLCheckBoxCtrl>("no_recording_check");
    mNoRecordingNote = getChild<LLTextBox>("no_recording_note");
    mNoRecordingDefault = mNoRecordingNote->getText();
    mSize = getChild<LLComboBox>("size_combo");
    mFps = getChild<LLComboBox>("fps_combo");
    mLimitCombo = getChild<LLComboBox>("limit_combo");
    mMicCombo = getChild<LLComboBox>("mic_device_combo");
    mAudioDesk = getChild<WolfRecorderAudioDesk>("audio_desk");
    mMonitor = getChild<LLView>("monitor");
    mScroll = getChild<LLScrollContainer>("settings_scroll");
    mSettingsPanel = getChild<LLView>("settings_panel");

    mRecordBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRecord(); });
    mNoRecordingCheck->setCommitCallback([](LLUICtrl* ctrl, const LLSD&) { WolfRecordPrivacy::setOwn(ctrl->getValue().asBoolean()); });
    mPauseBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPause(); });
    mPhotoEffectsBtn->setCommitCallback([](LLUICtrl*, const LLSD&) {
        LLFloaterReg::showInstance("wolf_photo_effects");
    });
    getChild<LLButton>("machinima_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) {
        LLFloaterReg::showInstance("wolf_machinima");
    });
    getChild<LLButton>("open_folder_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { WolfRecorder::openFolder(); });
    mSavedFolderBtn->setCommitCallback([](LLUICtrl*, const LLSD&) { WolfRecorder::openFolder(); });
    mPlayBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) {
        std::error_code ec;
        if (mSavedFile.empty() || !std::filesystem::exists(fsyspath(mSavedFile), ec))
        {
            mStartError = getString("play_missing");
            return;
        }
        if (gViewerWindow && gViewerWindow->getWindow()) gViewerWindow->getWindow()->openFile(mSavedFile);
    });
    getChild<LLButton>("change_folder_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) {
        (new LLDirPickerThread(&WolfFloaterRecorder::onFolderPicked, WolfRecorder::folder()))->getFile();
    });
    mCodecBtn->setCommitCallback([](LLUICtrl*, const LLSD&) { WolfVRStream::downloadCodec(); });
    bindNumberCombo(mSize, "WolfRecorderSize");
    bindNumberCombo(mFps, "WolfRecorderFps");
    bindNumberCombo(mLimitCombo, "WolfRecorderMaxMinutes");

    mMicCombo->setPrearrangeCallback([this](LLUICtrl*, const LLSD&) {
        mMicListSig.clear();
        refreshMicDevices();
    });
    mMicCombo->setCommitCallback([this](LLUICtrl* ctrl, const LLSD&) {
        gSavedSettings.setString("WolfRecorderMicDevice", ctrl->getValue().asString());
        mNextStatic = 0.0;
    });
    mAudioDesk->setCommitCallback([this](LLUICtrl*, const LLSD&) { mNextStatic = 0.0; });

    for (const char* name : { "show_ui_check", "size_combo", "fps_combo" })
    {
        getChild<LLUICtrl>(name)->setCommitCallback([this](LLUICtrl*, const LLSD&) { mNextStatic = mNextSpace = 0.0; });
    }
    return true;
}

void WolfFloaterRecorder::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    WolfRecorder::setWindowOpen(true);
    mMicListSig.clear();
    mNextStatic = mNextSpace = 0.0;
    refreshMicDevices();
    refresh();
}

void WolfFloaterRecorder::onClose(bool app_quitting)
{
    WolfRecorder::setWindowOpen(false);
    LLFloater::onClose(app_quitting);
}

bool WolfFloaterRecorder::handleToolTip(S32 x, S32 y, MASK mask)
{
    if (WolfRecorder::wantsWholeWindow()) return true;
    return LLFloater::handleToolTip(x, y, mask);
}

// static
void WolfFloaterRecorder::onFolderPicked(const std::vector<std::string>& dirs, std::string proposed)
{
    if (dirs.empty() || dirs[0].empty()) return;
    gSavedSettings.setString("WolfRecorderFolder", dirs[0]);
    if (WolfFloaterRecorder* f = LLFloaterReg::findTypedInstance<WolfFloaterRecorder>("wolf_recorder"))
    {
        f->mNextStatic = f->mNextSpace = 0.0;
    }
}

void WolfFloaterRecorder::onRecord()
{
    mStartError.clear();
    if (WolfRecorder::isRecording())
    {
        WolfRecorder::stop();
    }
    else
    {
        std::string error;
        if (!WolfRecorder::start(error)) mStartError = error;
        else if (WolfRecorder::wantsWholeWindow())
        {
            LLToolTipMgr::instance().hideToolTips();
            for (LLComboBox* combo : { mSize, mFps, mLimitCombo, mMicCombo }) combo->hideList();
        }
    }
    mNextSpace = 0.0;
    refresh();
}

void WolfFloaterRecorder::onPause()
{
    if (WolfRecorder::isPaused()) WolfRecorder::resume();
    else WolfRecorder::pause();
    refresh();
}

void WolfFloaterRecorder::draw()
{
    if (WolfRecorder::holdBackFromVideo(this)) return;
    WolfRecorder::setWindowOpen(!isMinimized());
    if (WolfRecorder::wantsWholeWindow())
    {
        LLToolTipMgr& tips = LLToolTipMgr::instance();
        S32 mx = 0, my = 0;
        LLUI::getInstance()->getMousePositionLocal(this, &mx, &my);
        if (tips.toolTipVisible() && (pointInView(mx, my) || tips.getMouseNearRect().overlaps(calcScreenRect())))
        {
            tips.hideToolTips();
        }
    }
    WolfRecordPrivacy::keepLookingUp();
    refresh();
    followKeyboardFocus();
    updatePreview();
    LLFloater::draw();
    if (isMinimized()) return;
    drawMonitor();
}

void WolfFloaterRecorder::followKeyboardFocus()
{
    LLFocusableElement* focus = gFocusMgr.getKeyboardFocus();
    if (focus == mLastFocus) return;
    mLastFocus = focus;
    LLView* v = dynamic_cast<LLView*>(focus);
    if (!v || !v->hasAncestor(mSettingsPanel)) return;
    LLRect r;
    if (v->localRectToOtherView(v->getLocalRect(), &r, mSettingsPanel))
    {
        mScroll->scrollToShowRect(r);
    }
}

void WolfFloaterRecorder::updatePreview()
{
    if (!WolfRecorder::previewPicture(mPreviewSerial, mPreviewRGB)) return;
    constexpr U32 W = WolfRecorder::PREVIEW_WIDTH, H = WolfRecorder::PREVIEW_HEIGHT;
    if (mPreviewRGB.size() != (size_t)W * H * 3) return;
    static_assert((W & (W - 1)) == 0 && H <= W, "the preview texture is W x W, a power of two");
    LLPointer<LLImageRaw> raw = new LLImageRaw((U16)W, (U16)W, 3);
    std::memset(raw->getData(), 0, (size_t)W * W * 3);
    std::memcpy(raw->getData(), mPreviewRGB.data(), mPreviewRGB.size());
    if (mPreviewTex.isNull() || !mPreviewTex->getGLTexture() || !mPreviewTex->getGLTexture()->getTexName())
    {
        mPreviewTex = LLViewerTextureManager::getLocalTexture(raw.get(), false);
    }
    else
    {
        mPreviewTex->getGLTexture()->setSubImage(raw, 0, 0, (S32)W, (S32)W);
    }
}

void WolfFloaterRecorder::drawMonitor()
{
    LLRect m;
    if (!mMonitor->localRectToOtherView(mMonitor->getLocalRect(), &m, this)) return;
    const bool kit = WolfHudKit::part(WolfHudKitMap::P_SCREEN, (F32)m.mLeft, (F32)m.mBottom, (F32)m.mRight, (F32)m.mTop,
                                      LLColor4::white, 0.4f);
    if (kit)
    {
        WolfHudKit::part(WolfHudKitMap::P_FRAME_CHROME, (F32)m.mLeft - 3.f, (F32)m.mBottom - 3.f, (F32)m.mRight + 3.f,
                         (F32)m.mTop + 3.f, LLColor4::white, 0.25f);
    }
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    if (!kit)
    {
        gl_rect_2d(m, kMonBg, true);
        gl_rect_2d(m, kMonEdge, false);
    }

    S32 ph = m.getHeight() - 16, pw = ph * 16 / 9;
    if (pw > m.getWidth() * 55 / 100)
    {
        pw = m.getWidth() * 55 / 100;
        ph = pw * 9 / 16;
    }
    const LLRect p(m.mLeft + 8, m.mTop - 8, m.mLeft + 8 + pw, m.mTop - 8 - ph);
    gl_rect_2d(p, LLColor4::black, true);
    if (mPreviewTex.notNull() && mPreviewTex->getGLTexture() && mPreviewTex->getGLTexture()->getTexName())
    {
        const F32 v_top = (F32)WolfRecorder::PREVIEW_HEIGHT / (F32)WolfRecorder::PREVIEW_WIDTH;
        gl_draw_scaled_image(p.mLeft, p.mBottom, pw, ph, mPreviewTex, LLColor4::white, LLRectf(0.f, v_top, 1.f, 0.f));
    }
    else
    {
        const LLFontGL* f = LLFontGL::getFontSansSerif();
        f->renderUTF8(getString("preview_empty_1"), 0, (F32)(p.mLeft + pw / 2), (F32)(p.mBottom + ph / 2 + 2), kMonGrey,
                      LLFontGL::HCENTER, LLFontGL::BOTTOM, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        f->renderUTF8(getString("preview_empty_2"), 0, (F32)(p.mLeft + pw / 2), (F32)(p.mBottom + ph / 2 - 2), kMonGrey,
                      LLFontGL::HCENTER, LLFontGL::TOP, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gl_rect_2d(p, kMonEdge, false);

    const S32 x = p.mRight + 16;
    S32 y = m.mTop - 12;
    const LLFontGL* state_font = namedFont("B612", "Avionics7", LLFontGL::BOLD, LLFontGL::getFontSansSerifBold());
    const LLFontGL* time_font = namedFont("B612", "Avionics11", LLFontGL::BOLD, LLFontGL::getFontSansSerifHuge());
    const S32 sh = (S32)state_font->getLineHeight();
    const F32 lcx = (F32)x + 7.f, lcy = (F32)(y - sh / 2);
    const auto state = (WolfRecorder::State)mState;
    std::string word;
    LLColor4 word_color = kMonGrey;
    if (state == WolfRecorder::State::RECORDING && mPaused)
    {
        const S32 bx = x + 1;
        gl_rect_2d(bx, (S32)lcy + 7, bx + 4, (S32)lcy - 7, kMonAmber, true);
        gl_rect_2d(bx + 8, (S32)lcy + 7, bx + 12, (S32)lcy - 7, kMonAmber, true);
        word = getString("state_paused");
        word_color = kMonAmber;
    }
    else if (state == WolfRecorder::State::RECORDING || state == WolfRecorder::State::STARTING)
    {
        const F32 t = (F32)std::fmod(mSeconds, 1.0);
        const F32 pulse = 0.55f + 0.45f * (0.5f + 0.5f * std::cos(t * F_TWO_PI));
        circle(lcx, lcy, 9.f, LLColor4(kMonRed.mV[VRED], kMonRed.mV[VGREEN], kMonRed.mV[VBLUE], 0.25f * pulse));
        circle(lcx, lcy, 6.5f, LLColor4(kMonRed.mV[VRED], kMonRed.mV[VGREEN], kMonRed.mV[VBLUE], pulse));
        word = getString(state == WolfRecorder::State::STARTING ? "state_starting" : "state_rec");
        word_color = kMonRed;
    }
    else if (state == WolfRecorder::State::FINISHING)
    {
        circle(lcx, lcy, 6.5f, kMonGrey);
        word = getString("state_saving");
    }
    else
    {
        circle(lcx, lcy, 6.5f, mSaved ? kMonGreen : kMonGrey);
        circle(lcx, lcy, 4.5f, mSaved ? kMonGreen : kMonBg);
        word = getString(mSaved ? "state_saved" : "state_ready");
        word_color = mSaved ? kMonGreen : kMonGrey;
    }
    state_font->renderUTF8(word, 0, (F32)(x + 22), lcy, word_color, LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL,
                           LLFontGL::NO_SHADOW);
    y -= sh + 6;

    const bool live = state == WolfRecorder::State::RECORDING || state == WolfRecorder::State::STARTING ||
                      state == WolfRecorder::State::FINISHING;
    drawTimecode(time_font, timecode(live ? mSeconds : (mSaved ? mSavedLength : 0.0)), x, y, kMonText);
    y -= (S32)time_font->getLineHeight() + 6;

    const LLFontGL* f = LLFontGL::getFontSansSerif();
    f->renderUTF8(mDetail, 0, (F32)x, (F32)y, kMonGrey, LLFontGL::LEFT, LLFontGL::TOP, LLFontGL::NORMAL,
                  LLFontGL::NO_SHADOW, S32_MAX, m.mRight - x - 8);
    y -= (S32)f->getLineHeight() + 4;

    if (mLimitSecs > 0.0 && (state == WolfRecorder::State::RECORDING || state == WolfRecorder::State::STARTING))
    {
        LLStringUtil::format_map_t args;
        args["[END]"] = timecode(mLimitSecs);
        const bool near_end = mLimitSecs - mSeconds <= 30.0;
        f->renderUTF8(getString("monitor_stops_at", args), 0, (F32)x, (F32)y, near_end ? kMonAmber : kMonGrey,
                      LLFontGL::LEFT, LLFontGL::TOP, LLFontGL::NORMAL, LLFontGL::NO_SHADOW, S32_MAX, m.mRight - x - 8);
    }

    if (state == WolfRecorder::State::RECORDING && !mPaused)
    {
        LLLocalClipRect mon_clip(LLRect(m.mLeft + 4, m.mTop - 4, m.mRight - 4, m.mBottom + 4));
        const S32 max_r = m.mRight - 8;
        const S32 row_step = (S32)LLFontGL::getFontSansSerifSmallBold()->getLineHeight() + 8;
        struct ChipSpec { bool on; const char* key; LLColor4 bg; LLColor4 fg; };
        const ChipSpec specs[] = {
            { mMicOn,     "chip_mic",     kChipRed,  LLColor4::white },
            { mMusicOn,   "chip_music",   kChipTeal, LLColor4::white },
            { mVoiceOn,   "chip_voice",   kMonEdge,  kMonText        },
            { mAmbientOn, "chip_ambient", kMonEdge,  kMonText        },
        };
        S32 cx = x;
        S32 cy = m.mBottom + 14;
        for (const ChipSpec& sp : specs)
        {
            if (!sp.on) continue;
            const std::string label = getString(sp.key);
            const S32 w = chipWidth(label);
            if (cx > x && cx + w > max_r)
            {
                cx = x;
                cy += row_step;
            }
            if (cx + w <= max_r && cy + row_step / 2 <= y)
            {
                cx += drawChip(cx, cy, label, sp.bg, sp.fg) + 5;
            }
        }
    }
    if (kit)
    {
        WolfHudKit::part(WolfHudKitMap::P_GLARE_RECT, (F32)m.mLeft, (F32)m.mBottom, (F32)m.mRight, (F32)m.mTop, LLColor4::white, 0.4f);
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }
}

void WolfFloaterRecorder::refreshMicDevices()
{
    if (!mMicCombo) return;
    std::vector<WolfRecorder::MicDevice> devs;
    WolfRecorder::listMicDevices(devs);
    const std::string saved = gSavedSettings.getString("WolfRecorderMicDevice");
    std::string sig = saved + "\n";
    for (const auto& d : devs) sig += d.id + "=" + d.label + "\n";
    if (sig == mMicListSig) return;
    mMicListSig = sig;

    mMicCombo->removeall();
    bool found_saved = saved.empty();
    for (const auto& d : devs)
    {
        mMicCombo->add(d.label, LLSD(d.id));
        if (d.id == saved) found_saved = true;
    }
    if (!found_saved && !saved.empty())
    {
        mMicCombo->add(saved + " (unplugged — using default)", LLSD(saved));
    }
    mMicCombo->setSelectedByValue(LLSD(saved), true);
}

void WolfFloaterRecorder::refreshPhotoNote()
{
    const S32 mode = llclamp(gSavedSettings.getS32("WolfViewerPhotoFilter"), 0, 16);
    const S32 pct = ll_round(llclamp(gSavedSettings.getF32("WolfViewerPhotoFilterStrength"), 0.f, 1.f) * 100.f);
    std::string note;
    if (mode == 0)
    {
        note = getString("photo_off");
    }
    else
    {
        LLStringUtil::format_map_t args;
        args["[NAME]"] = PHOTO_MODE_LABELS[mode];
        args["[PCT]"] = llformat("%d", pct);
        note = getString("photo_active", args);
    }
    if (note != mPhotoNoteShown)
    {
        mPhotoNoteShown = note;
        mPhotoEffectsNote->setText(note);
        mPhotoEffectsNote->setColor(LLUIColorTable::instance().getColor(mode > 0 ? "WolfHudKitAmber" : "WolfHudKitTextDim"));
    }
    mPhotoEffectsBtn->setToggleState(mode > 0);
}

void WolfFloaterRecorder::refreshStatic()
{
    refreshMicDevices();

    std::string sound_note;
    if (WolfRecorder::worldSoundNeedsRestart())
    {
        sound_note = getString("world_restart");
    }
    else if ((gSavedSettings.getBOOL("WolfRecorderSoundMusic") || gSavedSettings.getBOOL("WolfRecorderSoundAmbient"))
             && !WolfRecorder::worldSoundAvailable())
    {
#if LL_OPENAL
        sound_note = getString("world_unavailable");
#else
        sound_note = getString("world_fmod");
#endif
    }
    else
    {
        sound_note = getString("sound_default_note");
    }
    mSoundNote->setText(sound_note);

    const std::string folder = WolfRecorder::folder();
    mFolderText->setText(folder);
    mFolderText->setToolTip(folder);
    mNextStatic = LLFrameTimer::getElapsedSeconds() + 3.0;
}

void WolfFloaterRecorder::refreshSpace(const WolfRecorder::Report& st)
{
    std::error_code ec;
    fsyspath probe(WolfRecorder::folder());
    while (!probe.empty() && !std::filesystem::exists(probe, ec) && probe.has_parent_path() && probe.parent_path() != probe)
    {
        probe = fsyspath(probe.parent_path());
    }
    const std::filesystem::space_info si = std::filesystem::space(probe, ec);
    mNextSpace = LLFrameTimer::getElapsedSeconds() + 2.0;
    if (ec)
    {
        mSpaceNote->setText(LLStringUtil::null);
        return;
    }
    const bool recording = st.state == WolfRecorder::State::RECORDING;
    F64 bytes_per_sec = 0.0;
    if (recording && st.seconds >= 3.0 && st.bytes > 0)
    {
        bytes_per_sec = (F64)st.bytes / st.seconds;
    }
    else
    {
        const bool hd = gSavedSettings.getS32("WolfRecorderSize") >= 1080;
        const bool smooth = gSavedSettings.getS32("WolfRecorderFps") >= 60;
        bytes_per_sec = ((hd ? 10000.0 : 6000.0) * (smooth ? 1.5 : 1.0) + 160.0) * 1000.0 / 8.0;
    }
    const U64 avail = (U64)si.available;
    const U64 usable = avail > WolfRecorder::DISK_STOP_BYTES ? avail - WolfRecorder::DISK_STOP_BYTES : 0;
    LLStringUtil::format_map_t args;
    args["[FREE]"] = sizeText(avail);
    args["[TIME]"] = durationWords((F64)usable / std::max(1.0, bytes_per_sec));
    mSpaceNote->setText(getString(recording ? "space_recording" : "space_free", args));
}

void WolfFloaterRecorder::refresh()
{
    if (!mRecordBtn) return;
    const WolfRecorder::Report st = WolfRecorder::status();
    const bool busy = st.state != WolfRecorder::State::IDLE;
    const bool recording = st.state == WolfRecorder::State::STARTING || st.state == WolfRecorder::State::RECORDING;
    mState = (S32)st.state;
    mPaused = st.paused;
    mSeconds = st.seconds;
    mLimitSecs = st.limit_seconds;
    mMusicOn = st.music;
    mAmbientOn = st.world;
    mMicOn = st.mic;
    mVoiceOn = st.voice;
    mSaved = st.state == WolfRecorder::State::IDLE && st.saved && !st.file.empty();
    mSavedLength = mSaved ? st.length : 0.0;
    if (mSaved && st.file != mSavedFile)
    {
        mSavedFile = st.file;
        std::error_code ec;
        const std::uintmax_t size = std::filesystem::file_size(fsyspath(mSavedFile), ec);
        mSavedBytes = ec ? st.bytes : (U64)size;
    }

    WolfRecorderTransportButton* rec = dynamic_cast<WolfRecorderTransportButton*>(mRecordBtn);
    WolfRecorderTransportButton* pau = dynamic_cast<WolfRecorderTransportButton*>(mPauseBtn);
    if (rec) rec->setIcon(recording ? WolfRecorderTransportButton::ICON_STOP : WolfRecorderTransportButton::ICON_RECORD);
    mRecordBtn->setLabel(getString(recording ? "stop_label" : (busy ? "saving_label" : "record_label")));
    mRecordBtn->setToolTip(getString(recording ? "stop_tip" : "record_tip"));
    mRecordBtn->setEnabled(st.state != WolfRecorder::State::FINISHING);
    if (pau) pau->setIcon(st.paused ? WolfRecorderTransportButton::ICON_RESUME : WolfRecorderTransportButton::ICON_PAUSE);
    mPauseBtn->setLabel(getString(st.paused ? "resume_label" : "pause_label"));
    mPauseBtn->setToolTip(getString(st.paused ? "resume_tip" : "pause_tip"));
    mPauseBtn->setEnabled(st.state == WolfRecorder::State::RECORDING);

    if (st.state == WolfRecorder::State::RECORDING && st.paused)
    {
        mDetail = getString("detail_paused");
    }
    else if (st.state == WolfRecorder::State::RECORDING)
    {
        LLStringUtil::format_map_t args, dargs;
        args["[FPS]"] = llformat("%.0f", st.fps);
        dargs["[N]"] = llformat("%u", st.dropped);
        args["[DROPPED]"] = st.dropped ? getString("dropped", dargs) : std::string();
        mDetail = getString("detail_recording", args);
    }
    else if (st.state == WolfRecorder::State::IDLE)
    {
        const bool hd = gSavedSettings.getS32("WolfRecorderSize") >= 1080;
        LLStringUtil::format_map_t args;
        args["[SIZE]"] = hd ? "1920 x 1080" : "1280 x 720";
        args["[FPS]"] = gSavedSettings.getS32("WolfRecorderFps") >= 60 ? "60" : "30";
        mDetail = getString("detail_idle", args);
    }
    else
    {
        mDetail.clear();
    }

    std::string status;
    switch (st.state)
    {
    case WolfRecorder::State::IDLE:
        if (mSaved)
        {
            LLStringUtil::format_map_t args;
            args["[FILE]"] = gDirUtilp->getBaseFileName(st.file);
            args["[SIZE]"] = sizeText(mSavedBytes);
            args["[LENGTH]"] = timecode(st.length);
            status = getString("saved_as", args);
        }
        else status = getString("ready");
        break;
    case WolfRecorder::State::STARTING:
        status = getString("starting");
        break;
    case WolfRecorder::State::RECORDING:
        if (st.paused)
        {
            status = getString("paused");
        }
        else if (st.limit_seconds > 0.0 && st.limit_seconds - st.seconds <= 30.0)
        {
            LLStringUtil::format_map_t args;
            args["[END]"] = timecode(st.limit_seconds);
            status = getString("near_end", args);
        }
        else
        {
            status = getString("recording");
        }
        break;
    case WolfRecorder::State::FINISHING:
        status = getString("finishing");
        break;
    }
    mStatus->setText(status);

    const std::string error = !mStartError.empty() ? mStartError : st.error;
    if (!error.empty())
    {
        mMessage->setText("Problem: " + error);
        mMessage->setColor(LLUIColorTable::instance().getColor("AlertCautionTextColor"));
    }
    else
    {
        mMessage->setText(st.notice == "Saved." ? std::string() : st.notice);
        mMessage->setColor(LLUIColorTable::instance().getColor("LabelTextColor"));
    }

    const int codec = WolfVRStream::codecState();
    const bool offer_codec = (codec == 0 || codec == 2) && !error.empty() && error.find("video encoder") != std::string::npos;
    mCodecBtn->setVisible(offer_codec);
    mCodecBtn->setEnabled(codec == 0);
    mCodecNote->setVisible(offer_codec);
    if (offer_codec || codec == 2)
    {
        const std::string codec_msg = WolfVRStream::codecMessage();
        if (!codec_msg.empty()) mMessage->setText(mMessage->getText() + "\n" + codec_msg);
    }
    mPlayBtn->setVisible(mSaved && !offer_codec);
    mSavedFolderBtn->setVisible(mSaved && !offer_codec);

    // Picture format & save folder are fixed once a recording starts; Photo Effects, mic choice, channel ON/MUTE and
    // faders stay live during recording so the creator can adjust them on the fly.
    for (const char* name : { "size_combo", "fps_combo", "show_ui_check", "change_folder_btn", "limit_combo" })
    {
        getChild<LLUICtrl>(name)->setEnabled(!busy);
    }
    if (busy)
    {
        for (LLComboBox* combo : { mSize, mFps, mLimitCombo }) combo->hideList();
        if (WolfRecorder::wantsWholeWindow()) mMicCombo->hideList();
    }

    refreshPhotoNote();
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (now >= mNextStatic) refreshStatic();
    if (now >= mNextSpace) refreshSpace(st);
    refreshPrivacy();
}

void WolfFloaterRecorder::refreshPrivacy()
{
    std::string note;
    const S32 n = WolfRecordPrivacy::nearbyCount();
    if (n == 1)
    {
        note = getString("privacy_left_out_one");
    }
    else if (n > 1)
    {
        LLStringUtil::format_map_t args;
        args["[N]"] = llformat("%d", n);
        note = getString("privacy_left_out_many", args);
    }
    if (WolfRecordPrivacy::lookupTrouble())
    {
        note += (note.empty() ? "" : "\n") + getString("privacy_check_failing");
    }
    if (note != mPrivacyNoteShown)
    {
        mPrivacyNoteShown = note;
        mPrivacyNote->setText(note);
    }

    const WolfRecordPrivacy::Own own = WolfRecordPrivacy::ownState();
    const bool known = own == WolfRecordPrivacy::Own::KNOWN;
    mNoRecordingCheck->setEnabled(known);
    if (own != WolfRecordPrivacy::Own::SAVING) mNoRecordingCheck->set(WolfRecordPrivacy::ownOptedOut());
    std::string own_note;
    switch (own)
    {
    case WolfRecordPrivacy::Own::UNAVAILABLE: own_note = getString("privacy_not_wolf"); break;
    case WolfRecordPrivacy::Own::LOADING: own_note = getString("privacy_loading"); break;
    case WolfRecordPrivacy::Own::SAVING: own_note = getString("privacy_saving"); break;
    case WolfRecordPrivacy::Own::KNOWN: break;
    }
    const std::string err = WolfRecordPrivacy::ownError();
    if (!err.empty() && own != WolfRecordPrivacy::Own::UNAVAILABLE) own_note = "Problem: " + err;
    if (own_note.empty()) own_note = mNoRecordingDefault;
    if (own_note != mNoRecordingNoteShown)
    {
        mNoRecordingNoteShown = own_note;
        mNoRecordingNote->setText(own_note);
    }
}
