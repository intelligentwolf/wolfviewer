/**
 * @file wolffloatermachinima.cpp
 * @brief WolfViewer: Machinima Studio broadcast multi-cam switcher floater.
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
#include "wolffloatermachinima.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <system_error>
#include <vector>

#include "fsyspath.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llcombobox.h"
#include "lldir.h"
#include "llfloaterreg.h"
#include "llfontgl.h"
#include "llframetimer.h"
#include "llkeyboard.h"
#include "lllocalcliprect.h"
#include "llnotificationsutil.h"
#include "llrender.h"
#include "llrender2dutils.h"
#include "lltextbox.h"
#include "lltooltip.h"
#include "lluicolortable.h"
#include "lluictrlfactory.h"
#include "llviewercontrol.h"
#include "llviewertexture.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "wolfhudkit.h"
#include "wolfmachinima.h"
#include "wolfrecorder.h"

namespace
{
    const LLColor4 kDeskBg(0.063f, 0.075f, 0.090f, 1.f);      // #101317
    const LLColor4 kCellBg(0.085f, 0.100f, 0.120f, 1.f);
    const LLColor4 kEdgeDim(0.165f, 0.188f, 0.220f, 1.f);     // #2A3038
    const LLColor4 kEdgeSel(0.45f, 0.72f, 0.98f, 1.f);
    const LLColor4 kLiveRed(1.f, 0.24f, 0.20f, 1.f);
    const LLColor4 kNextAmber(1.f, 0.761f, 0.200f, 1.f);      // #FFC233
    const LLColor4 kSpeakGreen(0.24f, 0.84f, 0.56f, 1.f);
    const LLColor4 kTextHi(0.95f, 0.96f, 0.97f, 1.f);
    const LLColor4 kTextDim(0.722f, 0.753f, 0.784f, 1.f);
    const LLColor4 kChipRed(0.776f, 0.157f, 0.157f, 1.f);
    const LLColor4 kChipAmber(0.65f, 0.42f, 0.06f, 1.f);
    const LLColor4 kChipGreen(0.118f, 0.45f, 0.31f, 1.f);

    std::string timecodeStr(F64 secs)
    {
        const S32 s = (S32)std::max(0.0, secs);
        return llformat("%02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    }

    std::string fileSizeStr(U64 bytes)
    {
        if (bytes >= 1024ull * 1024 * 1024) return llformat("%.1f GB", (F64)bytes / (1024.0 * 1024.0 * 1024.0));
        return llformat("%.0f MB", (F64)bytes / (1024.0 * 1024.0));
    }

    void drawPill(S32 x, S32 y_top, const std::string& text, const LLColor4& bg, const LLColor4& fg, bool right_align = false)
    {
        const LLFontGL* f = LLFontGL::getFontSansSerifSmallBold();
        const S32 pad_x = 6;
        const S32 w = f->getWidth(text) + pad_x * 2;
        const S32 h = (S32)f->getLineHeight() + 4;
        const S32 l = right_align ? (x - w) : x;
        const S32 r = l + w;
        const S32 b = y_top - h;
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gl_rect_2d(l, y_top, r, b, bg, true);
        f->renderUTF8(text, 0, (F32)(l + pad_x), (F32)(b + h / 2), fg,
                      LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
    }

    void bindNumberCombo(LLComboBox* combo, const char* setting)
    {
        if (!combo) return;
        combo->setValue(LLSD(std::to_string(gSavedSettings.getS32(setting))));
        combo->setCommitCallback([setting](LLUICtrl* ctrl, const LLSD&) {
            gSavedSettings.setS32(setting, atoi(ctrl->getValue().asString().c_str()));
        });
    }
}

// =====================================================================================================================
// WolfMachinimaMonitorDesk — 3x2 broadcast multi-view switcher grid
// =====================================================================================================================

class WolfMachinimaMonitorDesk : public LLUICtrl
{
public:
    struct Params : public LLInitParam::Block<Params, LLUICtrl::Params>
    {
        Params() {}
    };

    WolfMachinimaMonitorDesk(const Params& p) : LLUICtrl(p) {}
    ~WolfMachinimaMonitorDesk() override = default;

    void setOwner(WolfFloaterMachinima* owner) { mOwner = owner; }

    void draw() override;
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleDoubleClick(S32 x, S32 y, MASK mask) override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;

private:
    std::array<LLRect, WolfMachinima::kCameraCount> mCellRects;
    WolfFloaterMachinima* mOwner = nullptr;

    S32 hitTest(S32 x, S32 y) const;
};
static LLDefaultChildRegistry::Register<WolfMachinimaMonitorDesk> r_wolf_machinima_desk("wolf_machinima_monitor_desk");

S32 WolfMachinimaMonitorDesk::hitTest(S32 x, S32 y) const
{
    for (S32 i = 0; i < WolfMachinima::kCameraCount; ++i)
    {
        if (mCellRects[(size_t)i].pointInRect(x, y)) return i;
    }
    return -1;
}

void WolfMachinimaMonitorDesk::draw()
{
    const LLRect r = getLocalRect();
    const S32 W = r.getWidth();
    const S32 H = r.getHeight();

    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gl_rect_2d(0, H, W, 0, kDeskBg, true);
    gl_rect_2d(0, H, W, 0, kEdgeDim, false);

    const S32 cols = 3, rows = 2;
    const S32 pad = 8;
    const S32 avail_w = std::max(60, W - pad * (cols + 1));
    const S32 avail_h = std::max(40, H - pad * (rows + 1));
    S32 cell_w = avail_w / cols;
    S32 cell_h = avail_h / rows;
    if (cell_w * 9 > cell_h * 16) cell_w = cell_h * 16 / 9;
    else cell_h = cell_w * 9 / 16;

    const S32 total_w = cols * cell_w + (cols - 1) * pad;
    const S32 total_h = rows * cell_h + (rows - 1) * pad;
    const S32 start_x = (W - total_w) / 2;
    const S32 top_y = H - (H - total_h) / 2;

    WolfMachinima& mach = WolfMachinima::instance();
    const S32 active_cam = mach.activeCamera();
    const S32 next_cam = mach.transitionTargetCamera();
    const F32 next_prog = mach.transitionProgress();
    const S32 sel_cam = mach.selectedCamera();
    const LLFontGL* f_bold = LLFontGL::getFontSansSerifBold();
    const LLFontGL* f_small = LLFontGL::getFontSansSerifSmall();

    for (S32 i = 0; i < WolfMachinima::kCameraCount; ++i)
    {
        const S32 col = i % cols;
        const S32 row = i / cols;
        const S32 cl = start_x + col * (cell_w + pad);
        const S32 ct = top_y - row * (cell_h + pad);
        const S32 cr = cl + cell_w;
        const S32 cb = ct - cell_h;
        mCellRects[(size_t)i] = LLRect(cl, ct, cr, cb);

        const WolfMachinima::CameraSlot& slot = mach.slot(i);
        const bool is_live = (i == active_cam);
        const bool is_next = (i == next_cam);
        const bool is_sel = (i == sel_cam);
        const bool is_speak = slot.configured && slot.subject_id.notNull() && mach.isSubjectSpeaking(slot.subject_id);

        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gl_rect_2d(cl, ct, cr, cb, kCellBg, true);

        if (slot.configured && slot.thumb_tex.notNull() &&
            slot.thumb_tex->getGLTexture() && slot.thumb_tex->getGLTexture()->getTexName())
        {
            const F32 v_top = (F32)WolfMachinima::kThumbHeight / (F32)WolfMachinima::kThumbWidth;
            gl_draw_scaled_image(cl + 1, cb + 1, cell_w - 2, cell_h - 2,
                                 slot.thumb_tex, LLColor4::white, LLRectf(0.f, v_top, 1.f, 0.f));
        }
        else if (slot.configured)
        {
            f_small->renderUTF8("Capturing preview...", 0, (F32)(cl + cell_w / 2), (F32)(cb + cell_h / 2),
                                kTextDim, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        }
        else
        {
            f_bold->renderUTF8(llformat("CAM %d (Empty)", i + 1), 0, (F32)(cl + cell_w / 2), (F32)(cb + cell_h / 2 + 7),
                               kTextDim, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
            f_small->renderUTF8("Click to capture current view", 0, (F32)(cl + cell_w / 2), (F32)(cb + cell_h / 2 - 9),
                                kTextDim, LLFontGL::HCENTER, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        }

        // Bottom caption strip inside tile
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gl_rect_2d(cl + 1, cb + 22, cr - 1, cb + 1, LLColor4(0.03f, 0.04f, 0.05f, 0.80f), true);

        LLLocalClipRect cell_clip(LLRect(cl + 2, ct - 2, cr - 2, cb + 2));
        const std::string title = slot.configured
            ? llformat("[%d] %s", i + 1, slot.label.c_str())
            : llformat("[%d] Unassigned", i + 1);
        f_bold->renderUTF8(title, 0, (F32)(cl + 6), (F32)(cb + 11),
                           kTextHi, LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW,
                           S32_MAX, cell_w - 64, nullptr, true);

        if (slot.configured)
        {
            const std::string meta = std::string(WolfMachinima::lensLabel(slot.lens)) + " " + WolfMachinima::rigLabel(slot.rig);
            f_small->renderUTF8(meta, 0, (F32)(cr - 6), (F32)(cb + 11),
                                kTextDim, LLFontGL::RIGHT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        }

        // Top badges
        if (is_live)
        {
            drawPill(cl + 5, ct - 5, "LIVE", kChipRed, LLColor4::white);
        }
        else if (is_next)
        {
            drawPill(cl + 5, ct - 5, "NEXT", kChipAmber, LLColor4::white);
        }
        if (is_speak)
        {
            drawPill(cr - 5, ct - 5, "SPEAKING", kChipGreen, LLColor4::white, true);
        }

        // Transition progress strip along top edge of NEXT cam
        if (is_next)
        {
            gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
            const S32 pw = llmax(4, (S32)((cell_w - 4) * llclamp(next_prog, 0.f, 1.f)));
            gl_rect_2d(cl + 2, ct - 2, cl + 2 + pw, ct - 5, kNextAmber, true);
        }

        // Tile border (2px tally for LIVE/NEXT, crisp highlight for selected slot)
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        const LLColor4 border_col = is_live ? kLiveRed : (is_next ? kNextAmber : (is_sel ? kEdgeSel : kEdgeDim));
        gl_rect_2d(cl, ct, cr, cb, border_col, false);
        if (is_live || is_next || is_sel)
        {
            gl_rect_2d(cl + 1, ct - 1, cr - 1, cb + 1, border_col, false);
        }
    }

    LLUICtrl::draw();
}

bool WolfMachinimaMonitorDesk::handleMouseDown(S32 x, S32 y, MASK mask)
{
    setFocus(true);
    const S32 idx = hitTest(x, y);
    if (idx >= 0 && mOwner)
    {
        mOwner->onTileActivated(idx, (mask & MASK_SHIFT) != 0);
        return true;
    }
    return LLUICtrl::handleMouseDown(x, y, mask);
}

bool WolfMachinimaMonitorDesk::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    setFocus(true);
    const S32 idx = hitTest(x, y);
    if (idx >= 0 && mOwner)
    {
        mOwner->onTileSelectedOnly(idx);
        return true;
    }
    return LLUICtrl::handleRightMouseDown(x, y, mask);
}

bool WolfMachinimaMonitorDesk::handleDoubleClick(S32 x, S32 y, MASK mask)
{
    const S32 idx = hitTest(x, y);
    if (idx >= 0 && mOwner)
    {
        mOwner->onTileActivated(idx, true);   // double-click = instant hard Cut
        return true;
    }
    return LLUICtrl::handleDoubleClick(x, y, mask);
}

bool WolfMachinimaMonitorDesk::handleHover(S32 x, S32 y, MASK mask)
{
    const S32 idx = hitTest(x, y);
    getWindow()->setCursor(idx >= 0 ? UI_CURSOR_HAND : UI_CURSOR_ARROW);
    return true;
}

bool WolfMachinimaMonitorDesk::handleToolTip(S32 x, S32 y, MASK mask)
{
    if (WolfRecorder::wantsWholeWindow()) return true;
    const S32 idx = hitTest(x, y);
    if (idx >= 0)
    {
        const WolfMachinima::CameraSlot& s = WolfMachinima::instance().slot(idx);
        const std::string tip = s.configured
            ? llformat("CAM %d (%s): Click to switch live · Double-click (or Shift+Click) for instant Cut · Right-click to select without moving view · Key %d",
                       idx + 1, s.label.c_str(), idx + 1)
            : llformat("CAM %d (Empty): Click to frame this camera from your current viewer camera", idx + 1);
        LLToolTipMgr::instance().show(tip);
        return true;
    }
    return LLUICtrl::handleToolTip(x, y, mask);
}

// =====================================================================================================================
// WolfFloaterMachinima
// =====================================================================================================================

WolfFloaterMachinima::WolfFloaterMachinima(const LLSD& key) : LLFloater(key) {}

WolfFloaterMachinima::~WolfFloaterMachinima()
{
    WolfRecorder::setWindowOpen(false, 1);
    if (WolfMachinima::instanceExists())
    {
        WolfMachinima::instance().setFloaterOpen(false);
        WolfMachinima::instance().releaseCamera();
    }
}

bool WolfFloaterMachinima::postBuild()
{
    mPresetConvBtn = getChild<LLButton>("preset_conv_btn");
    mPresetClubBtn = getChild<LLButton>("preset_club_btn");
    mPresetShowBtn = getChild<LLButton>("preset_show_btn");
    mPresetActionBtn = getChild<LLButton>("preset_action_btn");
    mRefreshThumbsBtn = getChild<LLButton>("refresh_thumbs_btn");
    mAutoDirectorBtn = getChild<LLButton>("auto_director_btn");
    mFreeCamBtn = getChild<LLButton>("free_cam_btn");

    mPaceCombo = getChild<LLComboBox>("pace_combo");
    mTransitionCombo = getChild<LLComboBox>("transition_combo");
    mLensCombo = getChild<LLComboBox>("lens_combo");
    mLetterboxCombo = getChild<LLComboBox>("letterbox_combo");

    mSelectedCamCombo = getChild<LLComboBox>("selected_cam_combo");
    mSetViewBtn = getChild<LLButton>("set_view_btn");
    mSetDollyBtn = getChild<LLButton>("set_dolly_btn");
    mLockSubjectBtn = getChild<LLButton>("lock_subject_btn");

    mStatusText = getChild<LLTextBox>("status_text");
    mRecordBtn = getChild<LLButton>("record_btn");
    mPauseBtn = getChild<LLButton>("pause_btn");
    mPlayBtn = getChild<LLButton>("play_btn");
    mOpenFolderBtn = getChild<LLButton>("open_folder_btn");
    mAudioSettingsBtn = getChild<LLButton>("audio_settings_btn");
    mRecDetailText = getChild<LLTextBox>("rec_detail_text");

    mMonitorDesk = getChild<WolfMachinimaMonitorDesk>("monitor_desk");
    mMonitorDesk->setOwner(this);
    mRecStatusBar = getChild<LLView>("rec_status_bar");

    mPresetConvBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPresetClicked(WolfMachinima::SCENE_CONVERSATION); });
    mPresetClubBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPresetClicked(WolfMachinima::SCENE_CLUB); });
    mPresetShowBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPresetClicked(WolfMachinima::SCENE_SHOWCASE); });
    mPresetActionBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPresetClicked(WolfMachinima::SCENE_ACTION); });
    mRefreshThumbsBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) {
        WolfMachinima::instance().refreshAllThumbnails();
        mActionFeedback = "Refreshing camera monitor previews...";
        mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 3.0;
    });

    mAutoDirectorBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onToggleAutoDirector(); });
    mFreeCamBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onFreeCam(); });
    mSetViewBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSetFromView(); });
    mSetDollyBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSetDollyEnd(); });
    mLockSubjectBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onLockSubject(); });

    mLensCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onLensChanged(); });
    mSelectedCamCombo->setCommitCallback([this](LLUICtrl* ctrl, const LLSD&) {
        WolfMachinima::instance().setSelectedCamera(atoi(ctrl->getValue().asString().c_str()));
        refresh();
    });
    bindNumberCombo(mPaceCombo, "WolfMachinimaPace");
    bindNumberCombo(mTransitionCombo, "WolfMachinimaTransition");
    bindNumberCombo(mLetterboxCombo, "WolfMachinimaLetterbox");

    getChild<LLButton>("photo_fx_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) {
        LLFloaterReg::showInstance("wolf_photo_effects");
    });

    mRecordBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRecord(); });
    mPauseBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPause(); });
    mPlayBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPlaySaved(); });
    mOpenFolderBtn->setCommitCallback([](LLUICtrl*, const LLSD&) { WolfRecorder::openFolder(); });
    mAudioSettingsBtn->setCommitCallback([](LLUICtrl*, const LLSD&) {
        LLFloaterReg::showInstance("wolf_recorder");
    });

    refresh();
    return true;
}

void WolfFloaterMachinima::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    WolfRecorder::setWindowOpen(true, 1);
    WolfMachinima::instance().setFloaterOpen(true);
    refresh();
}

void WolfFloaterMachinima::onClose(bool app_quitting)
{
    WolfRecorder::setWindowOpen(false, 1);
    if (WolfMachinima::instanceExists())
    {
        WolfMachinima::instance().setFloaterOpen(false);
        WolfMachinima::instance().releaseCamera();
    }
    LLFloater::onClose(app_quitting);
}

void WolfFloaterMachinima::onTileActivated(S32 index, bool force_cut)
{
    WolfMachinima& mach = WolfMachinima::instance();
    const bool was_empty = !mach.slot(index).configured;
    if (was_empty)
    {
        mach.setSlotFromCurrentView(index);
        mach.setSelectedCamera(index);
        mActionFeedback = llformat("Captured Cam %d from current view. Click again to go Live on Program.", index + 1);
        mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 4.0;
    }
    else
    {
        mach.switchToCamera(index, force_cut);
    }
    refresh();
}

void WolfFloaterMachinima::onTileSelectedOnly(S32 index)
{
    WolfMachinima::instance().setSelectedCamera(index);
    mActionFeedback = llformat("Selected Cam %d for editing (Right-click selects without switching view).", index + 1);
    mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 4.0;
    refresh();
}

void WolfFloaterMachinima::onPresetClicked(S32 preset)
{
    std::string msg;
    WolfMachinima::instance().setupScene((WolfMachinima::EScenePreset)preset, msg);
    mActionFeedback = msg;
    mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 6.0;
    refresh();
}

void WolfFloaterMachinima::onToggleAutoDirector()
{
    WolfMachinima& mach = WolfMachinima::instance();
    mach.setAutoDirector(!mach.autoDirector());
    mActionFeedback = mach.autoDirector()
        ? "Auto-Director LIVE: cutting automatically between studio cameras."
        : "Auto-Director paused (manual camera switching active).";
    mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 4.0;
    refresh();
}

void WolfFloaterMachinima::onSetFromView()
{
    WolfMachinima& mach = WolfMachinima::instance();
    const S32 idx = mach.selectedCamera();
    mach.setSlotFromCurrentView(idx);
    mActionFeedback = llformat("Cam %d set from current viewer camera.", idx + 1);
    mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 4.0;
    refresh();
}

void WolfFloaterMachinima::onSetDollyEnd()
{
    WolfMachinima& mach = WolfMachinima::instance();
    const S32 idx = mach.selectedCamera();
    if (mach.setSlotDollyEndFromCurrentView(idx))
    {
        mActionFeedback = llformat("Cam %d A->B Dolly end point saved.", idx + 1);
        mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 4.0;
    }
    refresh();
}

void WolfFloaterMachinima::onLockSubject()
{
    WolfMachinima& mach = WolfMachinima::instance();
    const S32 idx = mach.selectedCamera();
    std::string status;
    mach.lockSlotToSelectionOrNearest(idx, status);
    mActionFeedback = status;
    mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 5.0;
    refresh();
}

void WolfFloaterMachinima::onFreeCam()
{
    WolfMachinima::instance().releaseCamera();
    mActionFeedback = "Released to Free Viewer Camera.";
    mFeedbackUntil = LLFrameTimer::getElapsedSeconds() + 3.5;
    refresh();
}

void WolfFloaterMachinima::onLensChanged()
{
    WolfMachinima& mach = WolfMachinima::instance();
    const S32 lens_val = atoi(mLensCombo->getValue().asString().c_str());
    mach.setSlotLens(mach.selectedCamera(), (WolfMachinima::ELensPreset)llclamp(lens_val, 0, 3));
}

void WolfFloaterMachinima::onRecord()
{
    mStartError.clear();
    if (WolfRecorder::isRecording())
    {
        WolfRecorder::stop();
        refresh();
        return;
    }

    if (gSavedSettings.getBOOL("WolfRecorderShowInterface"))
    {
        refresh();
        LLHandle<LLView> self_h = getHandle();
        LLNotificationsUtil::add("WolfMachinimaConfirmInterface", LLSD(), LLSD(),
            [self_h](const LLSD& notif, const LLSD& resp) -> bool {
                const S32 opt = LLNotificationsUtil::getSelectedOption(notif, resp);
                if (opt == 0)
                {
                    gSavedSettings.setBOOL("WolfRecorderShowInterface", false);
                }
                if (opt == 0 || opt == 1)
                {
                    if (auto* self = dynamic_cast<WolfFloaterMachinima*>(self_h.get()))
                    {
                        self->startRecordingNow();
                    }
                }
                else
                {
                    if (auto* self = dynamic_cast<WolfFloaterMachinima*>(self_h.get()))
                    {
                        self->refresh();
                    }
                }
                return false;
            });
        return;
    }

    startRecordingNow();
}

void WolfFloaterMachinima::startRecordingNow()
{
    mStartError.clear();
    std::string error;
    if (!WolfRecorder::start(error))
    {
        mStartError = error;
    }
    else if (WolfRecorder::wantsWholeWindow())
    {
        LLToolTipMgr::instance().hideToolTips();
        for (LLComboBox* c : { mPaceCombo, mTransitionCombo, mLensCombo, mLetterboxCombo })
        {
            if (c) c->hideList();
        }
    }
    refresh();
}

void WolfFloaterMachinima::onPause()
{
    if (WolfRecorder::isPaused()) WolfRecorder::resume();
    else WolfRecorder::pause();
    refresh();
}

void WolfFloaterMachinima::onPlaySaved()
{
    std::error_code ec;
    if (mSavedFile.empty() || !std::filesystem::exists(fsyspath(mSavedFile), ec))
    {
        mStartError = "The saved video file is no longer in its folder.";
        return;
    }
    if (gViewerWindow && gViewerWindow->getWindow())
    {
        gViewerWindow->getWindow()->openFile(mSavedFile);
    }
}

bool WolfFloaterMachinima::handleKeyHere(KEY key, MASK mask)
{
    if ((mask & (MASK_CONTROL | MASK_ALT)) == 0)
    {
        if (key >= '1' && key <= '6')
        {
            onTileActivated((S32)(key - '1'), (mask & MASK_SHIFT) != 0);
            return true;
        }
        if (key == '0' || key == KEY_ESCAPE)
        {
            if (WolfMachinima::instance().isActive())
            {
                onFreeCam();
                return true;
            }
        }
    }
    return LLFloater::handleKeyHere(key, mask);
}

bool WolfFloaterMachinima::handleToolTip(S32 x, S32 y, MASK mask)
{
    if (WolfRecorder::wantsWholeWindow()) return true;
    return LLFloater::handleToolTip(x, y, mask);
}

void WolfFloaterMachinima::draw()
{
    if (WolfRecorder::holdBackFromVideo(this)) return;
    WolfRecorder::setWindowOpen(!isMinimized(), 1);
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

    refresh();
    LLFloater::draw();
    if (!isMinimized())
    {
        drawStatusStrip();
    }
}

void WolfFloaterMachinima::refresh()
{
    if (!mRecordBtn) return;

    WolfMachinima& mach = WolfMachinima::instance();
    const WolfMachinima::EScenePreset preset = mach.activePreset();
    mPresetConvBtn->setToggleState(preset == WolfMachinima::SCENE_CONVERSATION);
    mPresetClubBtn->setToggleState(preset == WolfMachinima::SCENE_CLUB);
    mPresetShowBtn->setToggleState(preset == WolfMachinima::SCENE_SHOWCASE);
    mPresetActionBtn->setToggleState(preset == WolfMachinima::SCENE_ACTION);
    mAutoDirectorBtn->setToggleState(mach.autoDirector());
    mAutoDirectorBtn->setLabel(mach.autoDirector() ? std::string("Auto-Director: ON") : std::string("Auto-Director"));
    mFreeCamBtn->setEnabled(mach.isActive());

    const S32 sel = mach.selectedCamera();
    mSelectedCamCombo->setValue(LLSD(std::to_string(sel)));
    mLensCombo->setValue(LLSD(std::to_string((S32)mach.slot(sel).lens)));

    const WolfRecorder::Report st = WolfRecorder::status();
    const bool busy = st.state != WolfRecorder::State::IDLE;
    const bool recording = st.state == WolfRecorder::State::STARTING || st.state == WolfRecorder::State::RECORDING;
    const bool saved = st.state == WolfRecorder::State::IDLE && st.saved && !st.file.empty();
    if (saved && st.file != mSavedFile)
    {
        mSavedFile = st.file;
        std::error_code ec;
        const std::uintmax_t sz = std::filesystem::file_size(fsyspath(mSavedFile), ec);
        mSavedBytes = ec ? st.bytes : (U64)sz;
    }

    mRecordBtn->setLabel(recording ? std::string("Stop") : (busy ? std::string("Saving...") : std::string("Record")));
    mRecordBtn->setToggleState(recording);
    mRecordBtn->setEnabled(st.state != WolfRecorder::State::FINISHING);

    mPauseBtn->setLabel(st.paused ? std::string("Resume") : std::string("Pause"));
    mPauseBtn->setEnabled(st.state == WolfRecorder::State::RECORDING);
    mPauseBtn->setToggleState(st.paused);

    mPlayBtn->setVisible(saved);

    if (recording)
    {
        mRecDetailText->setText(llformat("%.0f fps · %s", st.fps, st.paused ? "Paused" : "Live"));
    }
    else if (saved)
    {
        mRecDetailText->setText(llformat("Saved %s (%s)", gDirUtilp->getBaseFileName(st.file).c_str(), fileSizeStr(mSavedBytes).c_str()));
    }
    else
    {
        const bool hd = gSavedSettings.getS32("WolfRecorderSize") >= 1080;
        const S32 fps = gSavedSettings.getS32("WolfRecorderFps") >= 60 ? 60 : 30;
        const bool show_ui = gSavedSettings.getBOOL("WolfRecorderShowInterface");
        mRecDetailText->setText(llformat("%s · %d fps · %s", hd ? "1080p" : "720p", fps, show_ui ? "UI ON" : "World only"));
    }

    // Accessible high-contrast status line: recording errors never auto-dismiss
    const std::string err = !mStartError.empty() ? mStartError : st.error;
    if (!err.empty())
    {
        mStatusText->setText("Problem: " + err);
        mStatusText->setColor(LLUIColorTable::instance().getColor("WolfHudKitAmber"));
    }
    else if (!st.notice.empty() && st.notice != "Saved.")
    {
        mStatusText->setText(st.notice);
        mStatusText->setColor(LLUIColorTable::instance().getColor("WolfHudKitText"));
    }
    else if (!mActionFeedback.empty() && LLFrameTimer::getElapsedSeconds() < mFeedbackUntil)
    {
        mStatusText->setText(mActionFeedback);
        mStatusText->setColor(LLUIColorTable::instance().getColor("WolfHudKitText"));
    }
    else
    {
        mStatusText->setText(mach.statusSummary());
        mStatusText->setColor(LLUIColorTable::instance().getColor("WolfHudKitTextDim"));
    }
}

void WolfFloaterMachinima::drawStatusStrip()
{
    if (!mRecStatusBar) return;
    LLRect m;
    if (!mRecStatusBar->localRectToOtherView(mRecStatusBar->getLocalRect(), &m, this)) return;

    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    gl_rect_2d(m, kDeskBg, true);
    gl_rect_2d(m, kEdgeDim, false);

    const WolfRecorder::Report st = WolfRecorder::status();
    const WolfMachinima& mach = WolfMachinima::instance();
    const bool recording = st.state == WolfRecorder::State::STARTING || st.state == WolfRecorder::State::RECORDING;
    const bool saved = st.state == WolfRecorder::State::IDLE && st.saved && !st.file.empty();

    // Tally lamp + word
    const F32 cy = (F32)(m.mBottom + m.getHeight() * 0.65f);
    const F32 lcx = (F32)(m.mLeft + 14);
    std::string word = "READY";
    LLColor4 wcol = kTextDim;
    if (recording && st.paused)
    {
        word = "PAUSED";
        wcol = kNextAmber;
    }
    else if (recording)
    {
        word = (st.state == WolfRecorder::State::STARTING) ? "START" : "REC";
        wcol = kLiveRed;
    }
    else if (st.state == WolfRecorder::State::FINISHING)
    {
        word = "SAVING";
    }
    else if (saved)
    {
        word = "SAVED";
        wcol = kSpeakGreen;
    }

    gGL.color4fv(wcol.mV);
    gl_circle_2d(lcx, cy, 5.f, 20, true);
    const LLFontGL* fb = LLFontGL::getFontSansSerifBold();
    fb->renderUTF8(word, 0, (F32)(m.mLeft + 24), cy, wcol, LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);

    // Timecode
    const F64 show_secs = recording ? st.seconds : (saved ? st.length : 0.0);
    const LLFontGL* fm = LLFontGL::getFontMonospace();
    fm->renderUTF8(timecodeStr(show_secs), 0, (F32)(m.mLeft + 84), cy, kTextHi,
                   LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);

    // Program camera badge
    const std::string pgm = mach.isActive()
        ? llformat("PGM: CAM %d", mach.activeCamera() + 1)
        : std::string("FREE CAM");
    fb->renderUTF8(pgm, 0, (F32)(m.mRight - 10), cy, mach.isActive() ? kLiveRed : kTextDim,
                   LLFontGL::RIGHT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);

    // Stereo VU audio meters along bottom half of strip
    F32 post[WolfRecorder::SOURCE_COUNT] = {};
    F32 pre[WolfRecorder::SOURCE_COUNT] = {};
    F32 ml = 0.f, mr = 0.f;
    WolfRecorder::levels(post, pre, ml, mr);

    const F64 now = LLFrameTimer::getElapsedSeconds();
    const F32 dt = (mLastMeterSec > 0.0) ? llclamp((F32)(now - mLastMeterSec), 0.f, 0.25f) : 0.05f;
    mLastMeterSec = now;
    const F32 fall = dt * 2.2f;
    mMeterL = std::max(ml, std::max(0.f, mMeterL - fall));
    mMeterR = std::max(mr, std::max(0.f, mMeterR - fall));

    auto meterNorm = [](F32 peak) -> F32 {
        if (peak <= 0.001f) return 0.f;
        const F32 db = 20.f * std::log10(peak);
        return llclamp((db + 50.f) / 50.f, 0.f, 1.f);
    };

    const S32 bar_l = m.mLeft + 30;
    const S32 bar_r = m.mRight - 10;
    const S32 bar_w = std::max(20, bar_r - bar_l);
    const LLFontGL* fs = LLFontGL::getFontSansSerifSmall();
    fs->renderUTF8("AUDIO", 0, (F32)(m.mLeft + 6), (F32)(m.mBottom + 10), kTextDim,
                   LLFontGL::LEFT, LLFontGL::VCENTER, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);

    auto drawBar = [&](S32 b, S32 t, F32 norm) {
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gl_rect_2d(bar_l, t, bar_r, b, LLColor4(0.14f, 0.16f, 0.19f, 1.f), true);
        const S32 fill_w = (S32)(bar_w * norm);
        if (fill_w > 0)
        {
            const LLColor4 col = (norm > 0.88f) ? kLiveRed : (norm > 0.70f ? kNextAmber : kSpeakGreen);
            gl_rect_2d(bar_l, t, bar_l + fill_w, b, col, true);
        }
    };
    drawBar(m.mBottom + 11, m.mBottom + 15, meterNorm(mMeterL));
    drawBar(m.mBottom + 5, m.mBottom + 9, meterNorm(mMeterR));
}
