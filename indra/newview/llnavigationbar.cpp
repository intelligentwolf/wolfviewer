/**
 * @file llnavigationbar.cpp
 * @brief Navigation bar implementation
 *
 * $LicenseInfo:firstyear=2009&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "llnavigationbar.h"

#include "v2math.h"

#include "llregionhandle.h"

#include "llfloaterreg.h"
#include "llfocusmgr.h"
#include "lliconctrl.h"
#include "llmenugl.h"

#include "llagent.h"
#include "llviewerregion.h"
#include "lllandmarkactions.h"
#include "lllocationhistory.h"
#include "lllocationinputctrl.h"
// <FS:Zi> We don't use the mini location panel in Firestorm
// #include "llpaneltopinfobar.h"
#include "llteleporthistory.h"
#include "llresizebar.h"
#include "llsearchcombobox.h"
#include "llslurl.h"
#include "llurlregistry.h"
#include "llurldispatcher.h"
#include "llviewerinventory.h"
#include "llviewermenu.h"
#include "llviewernetwork.h" // <FS:AW hypergrid support >
#include "lfsimfeaturehandler.h" // <FS/> Access to hyperGridURL
#include "llviewerparcelmgr.h"
#include "llworldmapmessage.h"
#include "llappviewer.h"
#include "llviewercontrol.h"
#include "llcallbacklist.h"   // [WOLF VISITOR SEES 2026-10-18/] gIdleCallbacks: the WE button
#include "wolfgrid.h"   // [WolfViewer 2026-10-13] the WE button, Wolf Territories only
#include "wolfvkbridge.h"   // [V BUTTON 2026-11-08] the V button: Vulkan available, choose the renderer
#include "lltrans.h"
#include "lluicolortable.h"   // [WE BUTTON GREEN 2026-10-28/] the toolbar's face colour for the WE button
#include "llweb.h"
#include "llhints.h"

// <FS:PP> Show home location in the "teleport home" navbar button tooltip
#include "llworld.h"
#include "llworldmap.h"
// </FS:PP>

#include "llfloatersidepanelcontainer.h"
#include "llinventorymodel.h"
#include "lllandmarkactions.h"

#include "llfavoritesbar.h"
#include "llagentui.h"

#include <boost/regex.hpp>


#include "llstatusbar.h"
#include "llnotificationsutil.h"// <FS:AW hypergrid support >

#include "lluictrl.h"   // <FS:Zi> Make navigation bar part of the UI
#include "rlvhandler.h"

#ifdef OPENSIM
namespace
{
    std::string strip_hg_gatekeeper(std::string gk)
    {
        LLStringUtil::trim(gk);
        const size_t scheme_pos = gk.find("://");
        if (scheme_pos != std::string::npos)
        {
            gk.erase(0, scheme_pos + 3);
        }
        while (!gk.empty() && gk.back() == '/')
        {
            gk.pop_back();
        }
        return gk;
    }

    std::string qualify_hg_region(const std::string& gatekeeper, const std::string& region)
    {
        if (gatekeeper.empty())
        {
            return region;
        }
        if (region.empty())
        {
            return gatekeeper;
        }
        const std::string gk_lower = utf8str_tolower(gatekeeper);
        const std::string gk_stripped = utf8str_tolower(strip_hg_gatekeeper(gatekeeper));
        const std::string reg_lower = utf8str_tolower(region);
        if (reg_lower == gk_lower || reg_lower.rfind(gk_lower + ":", 0) == 0
            || (!gk_stripped.empty() && (reg_lower == gk_stripped || reg_lower.rfind(gk_stripped + ":", 0) == 0)))
        {
            return region;
        }
        return gatekeeper + ":" + region;
    }

    // Normalize pasted OpenSim Hypergrid addresses (http(s)://host:port[:Region][/x/y/z]
    // or bare host:port[:Region|/Region][/x/y/z]) directly into a gatekeeper:region target.
    // Leaves ordinary web URLs without an explicit numeric port untouched.
    bool parse_pasted_hypergrid_address(const std::string& raw, std::string& out_region, LLVector3& out_coords)
    {
        std::string s = raw;
        LLStringUtil::trim(s);
        if (s.empty())
        {
            return false;
        }

        const std::string lower = utf8str_tolower(s);
        if (lower.rfind("hop://", 0) == 0 || lower.rfind("secondlife://", 0) == 0 || lower.rfind("x-grid-location-info://", 0) == 0)
        {
            return false;
        }
        if (lower.rfind("http://", 0) == 0)
        {
            s.erase(0, 7);
        }
        else if (lower.rfind("https://", 0) == 0)
        {
            s.erase(0, 8);
        }
        else if (s.find("://") != std::string::npos)
        {
            return false;
        }

        // Split authority (host:port[:Region]) from slash path.
        const size_t slash_pos = s.find('/');
        std::string authority = (slash_pos == std::string::npos) ? s : s.substr(0, slash_pos);
        std::string rest = (slash_pos == std::string::npos) ? std::string() : s.substr(slash_pos + 1);

        const size_t colon1 = authority.find(':');
        if (colon1 == std::string::npos || colon1 == 0)
        {
            return false;
        }
        std::string host = authority.substr(0, colon1);
        if (host.find('.') == std::string::npos || host.find_first_of(" \t\r\n") != std::string::npos)
        {
            return false;
        }

        std::string after_host = authority.substr(colon1 + 1);
        const size_t colon2 = after_host.find(':');
        std::string port_str = (colon2 == std::string::npos) ? after_host : after_host.substr(0, colon2);
        std::string region = (colon2 == std::string::npos) ? std::string() : after_host.substr(colon2 + 1);
        if (port_str.empty() || port_str.size() > 5 || port_str.find_first_not_of("0123456789") != std::string::npos)
        {
            return false;
        }
        const S32 port = atoi(port_str.c_str());
        if (port < 1 || port > 65535)
        {
            return false;
        }

        // Tokenize optional path segments (region/x/y/z or Region/x/y/z).
        std::vector<std::string> segs;
        size_t start = 0;
        while (start < rest.size())
        {
            const size_t next = rest.find('/', start);
            std::string tok = (next == std::string::npos) ? rest.substr(start) : rest.substr(start, next - start);
            if (!tok.empty())
            {
                segs.push_back(LLURI::unescape(tok));
            }
            if (next == std::string::npos) break;
            start = next + 1;
        }

        size_t coord_idx = 0;
        if (!segs.empty() && utf8str_tolower(segs[0]) == "region")
        {
            segs.erase(segs.begin());
        }
        if (region.empty() && !segs.empty())
        {
            // Only consume first segment as region if it isn't purely a coordinate number.
            const bool is_num = (segs[0].find_first_not_of("0123456789.") == std::string::npos);
            if (!is_num)
            {
                region = segs[0];
                coord_idx = 1;
            }
        }
        else
        {
            region = LLURI::unescape(region);
        }

        out_coords.set(128.f, 128.f, 0.f);
        if (segs.size() >= coord_idx + 2)
        {
            char* endp = nullptr;
            const double cx = strtod(segs[coord_idx].c_str(), &endp);
            const bool x_ok = (endp != segs[coord_idx].c_str() && *endp == '\0');
            const double cy = strtod(segs[coord_idx + 1].c_str(), &endp);
            const bool y_ok = (endp != segs[coord_idx + 1].c_str() && *endp == '\0');
            if (x_ok && y_ok)
            {
                double cz = 0.0;
                if (segs.size() >= coord_idx + 3)
                {
                    const double parsed_z = strtod(segs[coord_idx + 2].c_str(), &endp);
                    if (endp != segs[coord_idx + 2].c_str() && *endp == '\0')
                    {
                        cz = parsed_z;
                    }
                }
                out_coords.set((F32)cx, (F32)cy, (F32)cz);
            }
        }

        const std::string gatekeeper = host + ":" + port_str;
        out_region = region.empty() ? gatekeeper : (gatekeeper + ":" + region);
        return true;
    }
}
#endif // OPENSIM

//-- LLTeleportHistoryMenuItem -----------------------------------------------

/**
 * Item look varies depending on the type (backward/current/forward).
 */
class LLTeleportHistoryMenuItem : public LLMenuItemCallGL
{
public:
    typedef enum e_item_type
    {
        TYPE_BACKWARD,
        TYPE_CURRENT,
        TYPE_FORWARD,
    } EType;

    struct Params : public LLInitParam::Block<Params, LLMenuItemCallGL::Params>
    {
        Mandatory<EType>        item_type;
        Optional<const LLFontGL*> back_item_font,
                                current_item_font,
                                forward_item_font;
        Optional<std::string>   back_item_image,
                                forward_item_image;
        Optional<S32>           image_hpad,
                                image_vpad;
        Params()
        :   item_type(),
            back_item_font("back_item_font"),
            current_item_font("current_item_font"),
            forward_item_font("forward_item_font"),
            back_item_image("back_item_image"),
            forward_item_image("forward_item_image"),
            image_hpad("image_hpad"),
            image_vpad("image_vpad")
        {}
    };

    /*virtual*/ void    draw();
    /*virtual*/ void    onMouseEnter(S32 x, S32 y, MASK mask);
    /*virtual*/ void    onMouseLeave(S32 x, S32 y, MASK mask);

private:
    LLTeleportHistoryMenuItem(const Params&);
    friend class LLUICtrlFactory;

    static const S32            ICON_WIDTH          = 16;
    static const S32            ICON_HEIGHT         = 16;

    LLIconCtrl*     mArrowIcon;
};

static LLDefaultChildRegistry::Register<LLTeleportHistoryMenuItem> r("teleport_history_menu_item");


LLTeleportHistoryMenuItem::LLTeleportHistoryMenuItem(const Params& p)
:   LLMenuItemCallGL(p),
    mArrowIcon(NULL)
{
    // Set appearance depending on the item type.
    if (p.item_type == TYPE_BACKWARD)
    {
        setFont( p.back_item_font );
    }
    else if (p.item_type == TYPE_CURRENT)
    {
        setFont( p.current_item_font );
    }
    else
    {
        setFont( p.forward_item_font );
    }

    LLIconCtrl::Params icon_params;
    icon_params.name("icon");
    LLRect rect(0, ICON_HEIGHT, ICON_WIDTH, 0);
    rect.translate( p.image_hpad, p.image_vpad );
    icon_params.rect( rect );
    icon_params.mouse_opaque(false);
    icon_params.follows.flags(FOLLOWS_LEFT | FOLLOWS_TOP);
    icon_params.visible(false);

    mArrowIcon = LLUICtrlFactory::create<LLIconCtrl> (icon_params);

    // no image for the current item
    if (p.item_type == TYPE_BACKWARD)
        mArrowIcon->setValue( p.back_item_image() );
    else if (p.item_type == TYPE_FORWARD)
        mArrowIcon->setValue( p.forward_item_image() );

    addChild(mArrowIcon);
}

void LLTeleportHistoryMenuItem::draw()
{
    // Draw menu item itself.
    LLMenuItemCallGL::draw();

    // Draw children if any. *TODO: move this to LLMenuItemGL?
    LLUICtrl::draw();
}

void LLTeleportHistoryMenuItem::onMouseEnter(S32 x, S32 y, MASK mask)
{
    mArrowIcon->setVisible(true);
}

void LLTeleportHistoryMenuItem::onMouseLeave(S32 x, S32 y, MASK mask)
{
    mArrowIcon->setVisible(false);
}

static LLDefaultChildRegistry::Register<LLPullButton> menu_button("pull_button");

LLPullButton::LLPullButton(const LLPullButton::Params& params) :
    LLButton(params)
{
    setDirectionFromName(params.direction);
}
boost::signals2::connection LLPullButton::setClickDraggingCallback(const commit_signal_t::slot_type& cb)
{
    return mClickDraggingSignal.connect(cb);
}

/*virtual*/
void LLPullButton::onMouseLeave(S32 x, S32 y, MASK mask)
{
    LLButton::onMouseLeave(x, y, mask);

    if (mMouseDownTimer.getStarted()) //an user have done a mouse down, if the timer started. see LLButton::handleMouseDown for details
    {
        const LLVector2 cursor_direction = LLVector2(F32(x), F32(y)) - mLastMouseDown;
        /* For now cursor_direction points to the direction of mouse movement
         * Need to decide whether should we fire a signal.
         * We fire if angle between mDraggingDirection and cursor_direction is less that 45 degree
         * Note:
         * 0.5 * F_PI_BY_TWO equals to PI/4 radian that equals to angle of 45 degrees
         */
        if (angle_between(mDraggingDirection, cursor_direction) < 0.5 * F_PI_BY_TWO)//call if angle < pi/4
        {
            mClickDraggingSignal(this, LLSD());
        }
    }

}

/*virtual*/
bool LLPullButton::handleMouseDown(S32 x, S32 y, MASK mask)
{
    bool handled = LLButton::handleMouseDown(x, y, mask);
    if (handled)
    {
        //if mouse down was handled by button,
        //capture mouse position to calculate the direction of  mouse move  after mouseLeave event
        mLastMouseDown.set(F32(x), F32(y));
    }
    return handled;
}

/*virtual*/
bool LLPullButton::handleMouseUp(S32 x, S32 y, MASK mask)
{
    // reset data to get ready for next circle
    mLastMouseDown.clear();
    return LLButton::handleMouseUp(x, y, mask);
}
/**
 * this function is setting up dragging direction vector.
 * Last one is just unit vector. It points to direction of mouse drag that we need to handle
 */
void LLPullButton::setDirectionFromName(const std::string& name)
{
    if (name == "left")
    {
        mDraggingDirection.set(F32(-1), F32(0));
    }
    else if (name == "right")
    {
        mDraggingDirection.set(F32(0), F32(1));
    }
    else if (name == "down")
    {
        mDraggingDirection.set(F32(0), F32(-1));
    }
    else if (name == "up")
    {
        mDraggingDirection.set(F32(0), F32(1));
    }
}

//-- LNavigationBar ----------------------------------------------------------

/*
TODO:
- Load navbar height from saved settings (as it's done for status bar) or think of a better way.
*/

LLNavigationBar::LLNavigationBar()
:   mTeleportHistoryMenu(NULL),
    mBtnBack(NULL),
    mBtnForward(NULL),
    mBtnHome(NULL),
    mCmbLocation(NULL),
    mSaveToLocationHistory(false),
    mNavigationPanel(NULL),
    mFavoritePanel(NULL),
    mNavPanWidth(0),
    mSearchComboBox(NULL),
    mHomeTooltipRetryCount(0), // <FS:PP> Show home location in the "teleport home" navbar button tooltip
    mRlvBehaviorCallbackConnection() // <FS:Ansariel> FIRE-11847
{
    // buildFromFile( "panel_navigation_bar.xml");  // <FS:Zi> Make navigation bar part of the UI

    // set a listener function for LoginComplete event
    LLAppViewer::instance()->setOnLoginCompletedCallback(boost::bind(&LLNavigationBar::handleLoginComplete, this));
    setupPanel();   // <FS:Zi> Make navigation bar part of the UI
}

LLNavigationBar::~LLNavigationBar()
{
    mTeleportFinishConnection.disconnect();
    mTeleportFailedConnection.disconnect();

    // <FS:Ansariel> FIRE-11847
    if (mRlvBehaviorCallbackConnection.connected())
    {
        mRlvBehaviorCallbackConnection.disconnect();
    }
    // </FS:Ansariel>
}

// [WE BUTTON GREEN 2026-10-28] ticket 313 (Chad): "WE button does not turn Green when clicking like the EEP and Weather
// buttons do". Those are toolbar commands, whose faces take the skin's toolbar image_color
// (skins/wolfglass/xui/en/widgets/toolbar.xml: WolfGlassButton; other skins: the stock ButtonImageColor,
// skins/default/xui/en/widgets/button.xml). The WE and V buttons are navigation-bar buttons with the stock grey face,
// and LLButton has no selected-only image colour (llbutton.h image_color), so the face is tinted here while the button
// is on, and given back the stock colour while it is off. `tinted` remembers the last state applied (-1 = none yet).
static void tintWolfNavButton(LLButton* btn, bool on, int& tinted)
{
    const int now = on ? 1 : 0;
    if (now == tinted) return;
    tinted = now;
    const LLUIColorTable& colors = LLUIColorTable::instance();
    btn->setImageColor(on && colors.colorExists("WolfGlassButton")
                           ? colors.getColor("WolfGlassButton")
                           : colors.getColor("ButtonImageColor"));
}

// <FS:Zi> Make navigation bar part of the UI
// bool LLNavigationBar::postBuild()
void LLNavigationBar::setupPanel()
// </FS:Zi>
{
    // <FS:Zi> Make navigation bar part of the UI
    // mBtnBack = getChild<LLPullButton>("back_btn");
    // mBtnForward  = getChild<LLPullButton>("forward_btn");
    // mBtnHome = getChild<LLButton>("home_btn");
    // mBtnLandmarks = getChild<LLButton>("landmarks_btn");

    // mCmbLocation= getChild<LLLocationInputCtrl>("location_combo");

    mView = LLUI::getInstance()->getRootView()->getChild<LLView>("navigation_bar");

    mBtnBack    = mView->getChild<LLPullButton>("back_btn");
    mBtnForward = mView->getChild<LLPullButton>("forward_btn");
    mBtnHome    = mView->getChild<LLButton>("home_btn");
    //mBtnLandmarks = mView->getChild<LLButton>("landmarks_btn"); // <FS:Ansariel> We don't use that right now...

    mCmbLocation = mView->getChild<LLLocationInputCtrl>("location_combo");
    mSearchComboBox = mView->getChild<LLSearchComboBox>("search_combo_box");

    mView->getChild<LLUICtrl>("navigation_bar_context_menu_panel")->
        setRightMouseDownCallback(boost::bind(&LLNavigationBar::onRightMouseDown, this, _2, _3, _4));

    mView->getChild<LLButton>("PersonalLighting")->setCommitCallback(boost::bind(&LLNavigationBar::onClickedLightingBtn, this)); // <FS:CR> FIRE-11847
    // [WolfViewer 2026-10-13] the WE button (panel_navigation_bar.xml WolfEnvironmentBtn, bound to WolfEnvironmentNativeSky by
    // control_name): shown on Wolf Territories only, checked again on every region change (login included).
    // [WOLF VISITOR SEES 2026-10-18] the sky is drawn for a hypergrid visitor on a Wolf region too (WolfGrid::showsWolfRegion),
    // so its switch is theirs as well. Checked every frame, not on the region change: a visitor's new region says it is Wolf
    // only when its features arrive, after the region-changed callback has run.
    if (LLButton* we = mView->findChild<LLButton>("WolfEnvironmentBtn"))
    {
        static LLHandle<LLView> s_we;
        s_we = we->getHandle();
        we->setVisible(WolfGrid::showsBasicWolfSky());   // [BASIC WOLF SKY 2026-10-19/] every OpenSim grid, as the sky itself (tierNow)
        static bool s_idle_added = false;
        if (!s_idle_added)
        {
            s_idle_added = true;
            gIdleCallbacks.addFunction([](void*)
            {
                if (LLView* b = s_we.get())
                {
                    const bool wolf = WolfGrid::showsBasicWolfSky();   // [BASIC WOLF SKY 2026-10-19/]
                    if (b->getVisible() != wolf) b->setVisible(wolf);
                    // [WE BUTTON GREEN 2026-10-28] green while on (tintWolfNavButton above)
                    if (LLButton* btn = dynamic_cast<LLButton*>(b))
                    {
                        static int s_tinted = -1;
                        tintWolfNavButton(btn, btn->getToggleState(), s_tinted);
                    }
                }
            }, nullptr);
        }
    }
    // [V BUTTON 2026-11-08] Paul: "next to the WE button we add a V button with a 'Use Vulkan shaders' tooltip; when it's
    // on it goes green like the WE button next to it". WolfVulkanBtn (panel_navigation_bar.xml): lit while WolfRenderBackend
    // is "vulkan"; a click chooses the other renderer for the next start through WolfVkBridge::chooseBackend, the same path
    // as Wolf World > Vulkan Renderer, with its notice (the renderer cannot change while the viewer runs); greyed out with
    // its own tooltip where no Vulkan device was found at this start; shown on every grid (like Vulkan itself and Wolf World >
    // Vulkan Renderer). When WolfEnvironmentBtn (WE) is hidden (e.g. Second Life), V slides into WE's slot so there is no gap.
    // The face follows the setting every idle, so a choice made in the floater lights or dims the button too.
    if (LLButton* v = mView->findChild<LLButton>("WolfVulkanBtn"))
    {
        static LLHandle<LLView> s_v;
        static LLHandle<LLView> s_we_for_v;
        static S32 s_v_left_with_we = 0;
        static S32 s_v_left_no_we = 0;
        s_v = v->getHandle();
        LLView* we_btn = mView->findChild<LLView>("WolfEnvironmentBtn");
        s_we_for_v = we_btn ? we_btn->getHandle() : LLHandle<LLView>();
        s_v_left_with_we = v->getRect().mLeft;
        s_v_left_no_we = we_btn ? we_btn->getRect().mLeft : s_v_left_with_we;
        const bool available = WolfVkBridge::vulkanAvailable();
        v->setEnabled(available);
        if (!available)
        {
            v->setToolTip(LLTrans::getString("WolfVulkanButtonUnavailable"));
        }
        v->setToggleState(WolfVkBridge::shownBackend() == "vulkan");   // [round 6 2026-11-11] a second instance: what it runs
        v->setVisible(true);
        v->setCommitCallback([](LLUICtrl* ctrl, const LLSD&)
        {
            // is_toggle: LLButton flips its state before it commits (llbutton.cpp onMouseUp), so the face already shows the
            // choice; the setting follows it, and the idle below keeps the two in step from then on
            if (LLButton* btn = dynamic_cast<LLButton*>(ctrl))
            {
                WolfVkBridge::chooseBackend(btn->getToggleState() ? "vulkan" : "opengl");
            }
        });
        static bool s_v_idle_added = false;
        if (!s_v_idle_added)
        {
            s_v_idle_added = true;
            gIdleCallbacks.addFunction([](void*)
            {
                if (LLButton* btn = dynamic_cast<LLButton*>(s_v.get()))
                {
                    if (LLView* we_view = s_we_for_v.get())
                    {
                        const S32 want_left = we_view->getVisible() ? s_v_left_with_we : s_v_left_no_we;
                        const S32 cur_left = btn->getRect().mLeft;
                        if (cur_left != want_left)
                        {
                            btn->translate(want_left - cur_left, 0);
                        }
                    }
                    // [round 6 2026-11-11] WolfVkBridge::shownBackend: the saved choice, or a second instance's own renderer
                    const bool on = (WolfVkBridge::shownBackend() == "vulkan");
                    if (btn->getToggleState() != on) btn->setToggleState(on);
                    static int s_tinted = -1;
                    tintWolfNavButton(btn, on, s_tinted);
                }
            }, nullptr);
        }
    }
    // </FS:Zi>

    fillSearchComboBox();

    mBtnBack->setEnabled(false);
    // [FS:CR] FIRE-12333
    //mBtnBack->setClickedCallback(boost::bind(&LLNavigationBar::onBackButtonClicked, this));
    mBtnBack->setClickedCallback(boost::bind(&LLNavigationBar::onBackButtonClicked, this, _1));
    mBtnBack->setHeldDownCallback(boost::bind(&LLNavigationBar::onBackOrForwardButtonHeldDown, this,_1, _2));
    mBtnBack->setClickDraggingCallback(boost::bind(&LLNavigationBar::showTeleportHistoryMenu, this,_1));

    mBtnForward->setEnabled(false);
    // [FS:CR] FIRE-12333
    //mBtnForward->setClickedCallback(boost::bind(&LLNavigationBar::onForwardButtonClicked, this));
    mBtnForward->setClickedCallback(boost::bind(&LLNavigationBar::onForwardButtonClicked, this, _1));
    mBtnForward->setHeldDownCallback(boost::bind(&LLNavigationBar::onBackOrForwardButtonHeldDown, this, _1, _2));
    mBtnForward->setClickDraggingCallback(boost::bind(&LLNavigationBar::showTeleportHistoryMenu, this,_1));

    // [FS:CR] FIRE-12333
    //mBtnHome->setClickedCallback(boost::bind(&LLNavigationBar::onHomeButtonClicked, this));
    mBtnHome->setClickedCallback(boost::bind(&LLNavigationBar::onHomeButtonClicked, this, _1));

    //mBtnLandmarks->setClickedCallback(boost::bind(&LLNavigationBar::onLandmarksButtonClicked, this)); // <FS:Ansariel> We don't use that right now...

    mCmbLocation->setCommitCallback(boost::bind(&LLNavigationBar::onLocationSelection, this));

    mSearchComboBox->setCommitCallback(boost::bind(&LLNavigationBar::onSearchCommit, this));

    mTeleportFinishConnection = LLViewerParcelMgr::getInstance()->
        setTeleportFinishedCallback(boost::bind(&LLNavigationBar::onTeleportFinished, this, _1));

    mTeleportFailedConnection = LLViewerParcelMgr::getInstance()->
        setTeleportFailedCallback(boost::bind(&LLNavigationBar::onTeleportFailed, this));

    // <FS:Zi> No size calculations in code please. XUI handles it all now with visibility_control
    //mDefaultNbRect = getRect();
    //mDefaultFpRect = getChild<LLFavoritesBarCtrl>("favorite")->getRect();
    // </FS:Zi>

    // we'll be notified on teleport history changes
    LLTeleportHistory::getInstance()->setHistoryChangedCallback(
            boost::bind(&LLNavigationBar::onTeleportHistoryChanged, this));

    // <FS:Zi> Make navigation bar part of the UI
    // LLHints::getUInstance()->registerHintTarget("nav_bar", getHandle());

    //mNavigationPanel = getChild<LLLayoutPanel>("navigation_layout_panel");
    //mFavoritePanel = getChild<LLLayoutPanel>("favorites_layout_panel");
    //mNavigationPanel->getResizeBar()->setResizeListener(boost::bind(&LLNavigationBar::onNavbarResized, this));
    //mFavoritePanel->getResizeBar()->setResizeListener(boost::bind(&LLNavigationBar::onNavbarResized, this));

    // return true;
    LLHints::getInstance()->registerHintTarget("nav_bar",mView->getHandle());
    // </FS:Zi>

    // <FS:Ansariel> FIRE-11847
    mRlvBehaviorCallbackConnection = gRlvHandler.setBehaviourCallback(boost::bind(&LLNavigationBar::updateRlvRestrictions, this, _1, _2));
}

// <FS:Zi> No size calculations in code please. XUI handles it all now with visibility_control
// void LLNavigationBar::setVisible(bool visible)
// {
//  // change visibility of grandparent layout_panel to animate in and out
//  if (getParent())
//  {
//      //to avoid some mysterious bugs like EXT-3352, at least try to log an incorrect parent to ping  about a problem.
//      if(getParent()->getName() != "nav_bar_container")
//      {
//          LL_WARNS("LLNavigationBar")<<"NavigationBar has an unknown name of the parent: "<<getParent()->getName()<< LL_ENDL;
//      }
//      getParent()->setVisible(visible);
//  }
// }
// </FS:Zi>


void LLNavigationBar::fillSearchComboBox()
{
    if(!mSearchComboBox)
    {
        return;
    }

    LLSearchHistory::getInstance()->load();

    LLSearchHistory::search_history_list_t search_list =
        LLSearchHistory::getInstance()->getSearchHistoryList();
    LLSearchHistory::search_history_list_t::const_iterator it = search_list.begin();
    for( ; search_list.end() != it; ++it)
    {
        LLSearchHistory::LLSearchHistoryItem item = *it;
        mSearchComboBox->add(item.search_query);
    }
}

// <FS:Zi> Make navigation bar part of the UI
// void LLNavigationBar::draw()
// {
//  if (isBackgroundVisible())
//  {
//      static LLUIColor color_drop_shadow = LLUIColorTable::instance().getColor("ColorDropShadow");
//      gl_drop_shadow(0, getRect().getHeight(), getRect().getWidth(), 0,
//                            color_drop_shadow, DROP_SHADOW_FLOATER);
//  }
//
//  LLPanel::draw();
// }

// bool LLNavigationBar::handleRightMouseDown(S32 x, S32 y, MASK mask)
// {
//  bool handled = childrenHandleRightMouseDown( x, y, mask) != NULL;
//  if(!handled && !gMenuHolder->hasVisibleMenu())
//  {
//      show_navbar_context_menu(this,x,y);
//      handled = true;
//  }
//
//  return handled;
// }
// </FS:Zi>

// [FS:CR] FIRE-12333
//void LLNavigationBar::onBackButtonClicked()
void LLNavigationBar::onBackButtonClicked(LLUICtrl* ctrl)
{
    LLTeleportHistory::getInstance()->goBack();
    gFocusMgr.releaseFocusIfNeeded(ctrl);   // [FS:CR] FIRE-12333
}

void LLNavigationBar::onNavbarResized()
{
    S32 new_nav_pan_width = mNavigationPanel->getRect().getWidth();
    if(mNavPanWidth != new_nav_pan_width)
    {
        S32 new_stack_width = new_nav_pan_width + mFavoritePanel->getRect().getWidth();
        F32 ratio = (F32)new_nav_pan_width / (F32)new_stack_width;
        gSavedPerAccountSettings.setF32("NavigationBarRatio", ratio);
        mNavPanWidth = new_nav_pan_width;
    }
}

void LLNavigationBar::onBackOrForwardButtonHeldDown(LLUICtrl* ctrl, const LLSD& param)
{
    if (param["count"].asInteger() == 0)
        showTeleportHistoryMenu(ctrl);
}

// [FS:CR] FIRE-12333
//void LLNavigationBar::onForwardButtonClicked()
void LLNavigationBar::onForwardButtonClicked(LLUICtrl* ctrl)
{
    LLTeleportHistory::getInstance()->goForward();
    gFocusMgr.releaseFocusIfNeeded(ctrl);   // [FS:CR] FIRE-12333
}

// [FS:CR] FIRE-12333
//void LLNavigationBar::onHomeButtonClicked()
void LLNavigationBar::onHomeButtonClicked(LLUICtrl* ctrl)
{
    gAgent.teleportHome();
    gFocusMgr.releaseFocusIfNeeded(ctrl);   // [FS:CR] FIRE-12333
}

void LLNavigationBar::onLandmarksButtonClicked()
{
    LLFloaterReg::toggleInstanceOrBringToFront("places");
    LLFloaterSidePanelContainer::showPanel("places", LLSD().with("type", "open_landmark_tab"));
}

// <FS:PP> Show home location in the "teleport home" navbar button tooltip
void LLNavigationBar::setHomeBtnTooltip()
{
    std::string location_arg;
    LLVector3d home_global;
    if (gAgent.getHomePosGlobal(&home_global))
    {
        // 1. Try to get region info from the live 3D world
        U64 region_handle = to_region_handle(home_global);
        LLViewerRegion* region = LLWorld::getInstance()->getRegionFromPosGlobal(home_global);
        if (region)
        {
            mHomeTooltipRetryCount = 0;
            LLVector3 pos_region = region->getPosRegionFromGlobal(home_global);
            location_arg = llformat("\r\n%s (%.0f, %.0f, %.0f)", region->getName().c_str(), pos_region.mV[VX], pos_region.mV[VY], pos_region.mV[VZ]);
        }
        else
        {
            // 2. Not in 3D world, try the map cache
            LLSimInfo* sim_info = LLWorldMap::getInstance()->simInfoFromHandle(region_handle);
            if (sim_info)
            {
                mHomeTooltipRetryCount = 0;
                LLVector3 pos_region = (LLVector3)(home_global - from_region_handle(region_handle));
                location_arg = llformat("\r\n%s (%.0f, %.0f, %.0f)", sim_info->getName().c_str(), pos_region.mV[VX], pos_region.mV[VY], pos_region.mV[VZ]);
            }
            else
            {
                // 3. Not in cache, make a query
                constexpr S32 MAX_TOOLTIP_RETRIES = 10;
                if (mHomeTooltipRetryCount < MAX_TOOLTIP_RETRIES)
                {
                    ++mHomeTooltipRetryCount;
                    LL_INFOS("setHomeBtnTooltip") << "Sending a region query, attempt " << mHomeTooltipRetryCount << "/" << MAX_TOOLTIP_RETRIES << LL_ENDL;
                    LLWorldMapMessage::getInstance()->sendHandleRegionRequest(region_handle, [](U64 handle, const std::string& url, const LLUUID& snapshot_id, bool teleport)
                    {
                        if (LLNavigationBar::instanceExists())
                        {
                            LLNavigationBar::getInstance()->setHomeBtnTooltip();
                        }
                    }, std::string(), false);
                }
            }
        }
    }
    mBtnHome->setToolTipArg(LLStringExplicit("[LOCATION]"), location_arg);
}
// </FS:PP>

void LLNavigationBar::onSearchCommit()
{
    std::string search_query = mSearchComboBox->getSimple();
    if(!search_query.empty())
    {
        LLSearchHistory::getInstance()->addEntry(search_query);
    }
    invokeSearch(search_query);
}

void LLNavigationBar::onTeleportHistoryMenuItemClicked(const LLSD& userdata)
{
    int idx = userdata.asInteger();
    LLTeleportHistory::getInstance()->goToItem(idx);
}

// This is called when user presses enter in the location input
// or selects a location from the typed locations dropdown.
void LLNavigationBar::onLocationSelection()
{
    std::string typed_location = mCmbLocation->getSimple();
    LLStringUtil::trim(typed_location);

    // Will not teleport to empty location.
    if (typed_location.empty())
        return;
    //get selected item from combobox item
    LLSD value = mCmbLocation->getSelectedValue();
    const bool text_dirty = mCmbLocation->getTextEntry()->isDirty();
    if(value.isUndefined() && !text_dirty)
    {
        // At this point we know that: there is no selected item in list and text field has NOT been changed
        // So there is no sense to try to change the location
        return;
    }
    /* since navbar list support autocompletion it contains several types of item: landmark, teleport hystory item,
     * typed by user slurl or region name. Let's find out which type of item the user has selected
     * to make decision about adding this location into typed history. see mSaveToLocationHistory
     * Note:
     * Only TYPED_REGION_SLURL item will be added into LLLocationHistory
     */
    const bool matches_selected = !text_dirty
        || (typed_location == mCmbLocation->getSelectedItemLabel())
        || (value.has("slurl") && typed_location == value["slurl"].asString());

    if(value.has("item_type") && matches_selected)
    {

        switch(value["item_type"].asInteger())
        {
        case LANDMARK:

            if(value.has("AssetUUID"))
            {
                gAgent.teleportViaLandmark( LLUUID(value["AssetUUID"].asString()));
                // user teleported by manually inputting inventory landmark's name
                mSaveToLocationHistory = false;
                return;
            }
            else
            {
                LLInventoryModel::item_array_t landmark_items =
                        LLLandmarkActions::fetchLandmarksByName(typed_location,
                                false);
                if (!landmark_items.empty())
                {
                    gAgent.teleportViaLandmark( landmark_items[0]->getAssetUUID());
                    mSaveToLocationHistory = true;
                    return;
                }
            }
            break;

        case TELEPORT_HISTORY:
            //in case of teleport item was selected, teleport by position too.
        case TYPED_REGION_SLURL:
            if(value.has("global_pos"))
            {
            // <FS:TJ> Fix Teleport and Location History for OpenSim
            #ifdef OPENSIM
                if (LLGridManager::getInstance()->isInOpenSim())
                {
                    LLSLURL slurl = LLSLURL();
                    if (value.has("slurl") && !value["slurl"].asString().empty())
                    {
                        slurl = LLSLURL(value["slurl"].asString());
                    }
                    else if (value.has("tooltip") && !value["tooltip"].asString().empty())
                    {
                        // Try get the slurl from the tooltip as a fallback if it exists
                        slurl = LLSLURL(value["tooltip"].asString());
                    }

                    std::string grid = slurl.getGrid();
                    std::string current_grid = LFSimFeatureHandler::instance().hyperGridURL();
                    std::string gatekeeper = LLGridManager::getInstance()->getGatekeeper(grid);
                    if (gatekeeper.empty() && slurl.getHypergrid()
                        && utf8str_tolower(strip_hg_gatekeeper(grid)) != utf8str_tolower(strip_hg_gatekeeper(current_grid)))
                    {
                        gatekeeper = LLGridManager::getInstance()->trimHypergrid(strip_hg_gatekeeper(grid));
                    }

                    // Requesting region information from the server is only required when changing grid
                    if (slurl.isValid() && grid != current_grid)
                    {
                        if (!gatekeeper.empty())
                        {
                            const std::string target_region = qualify_hg_region(gatekeeper, slurl.getRegion());
                            slurl = LLSLURL(target_region, slurl.getPosition(), true);
                        }

                        LLWorldMapMessage::getInstance()->sendNamedRegionRequest(
                            slurl.getRegion(),
                            boost::bind(&LLNavigationBar::onRegionNameResponse,
                            this, std::string(), slurl.getRegion(), slurl.getPosition(), _1, _2, _3, _4),
                            slurl.getSLURLString(),
                            true
                        );

                        return; // The teleport will occur in the callback with the correct global position
                    }
                }
            #endif
            // </FS:TJ>

                gAgent.teleportViaLocation(LLVector3d(value["global_pos"]));
                return;
            }
            break;

        default:
            break;
        }
    }
    //Let's parse slurl or region name

    std::string region_name;
    LLVector3 local_coords(128, 128, 0);
#ifdef OPENSIM
    if (LLGridManager::getInstance()->isInOpenSim()
        && parse_pasted_hypergrid_address(typed_location, region_name, local_coords))
    {
        LLWorldMapMessage::url_callback_t cb = boost::bind(
                &LLNavigationBar::onRegionNameResponse, this,
                typed_location, region_name, local_coords, _1, _2, _3, _4);
        mSaveToLocationHistory = true;
        LLWorldMapMessage::getInstance()->sendNamedRegionRequest(region_name, cb, std::string("unused"), false);
        return;
    }
#endif
    // Is the typed location a SLURL?
    LLSLURL slurl = LLSLURL(typed_location);
    if (slurl.getType() == LLSLURL::LOCATION)
    {
      LL_DEBUGS( "SLURL") << "LLSLURL::LOCATION" << LL_ENDL;// <FS:AW hypergrid support >
      region_name = slurl.getRegion();
      local_coords = slurl.getPosition();
    }
    else if(!slurl.isValid())
    {
        LL_DEBUGS( "SLURL") << "!slurl.isValid()" << LL_ENDL;// <FS:AW hypergrid support >
      // we have to do this check after previous, because LLUrlRegistry contains handlers for slurl too
      // but we need to know whether typed_location is a simple http url.
      if (LLUrlRegistry::instance().isUrl(typed_location))
        {
        LL_DEBUGS( "SLURL") << "isUrl" << LL_ENDL;// <FS:AW hypergrid support >
        // display http:// URLs in the media browser, or
        // anything else is sent to the search floater
        LLWeb::loadURL(typed_location);
        return;
      }
      else
      {
        LL_DEBUGS( "SLURL") << "assume user has typed region name" << LL_ENDL;// <FS:AW hypergrid support >
          // assume that an user has typed the {region name} or possible {region_name, parcel}
          region_name  = typed_location.substr(0,typed_location.find(','));
        }
    }
    else
    {
        LL_DEBUGS( "SLURL") << "was an app slurl, home, whatever.  Bail" << LL_ENDL;// <FS:AW hypergrid support >
      // was an app slurl, home, whatever.  Bail
      return;
    }

#ifdef OPENSIM // <FS:AW optional opensim support>
// <FS:AW hypergrid support >
    std::string grid = slurl.getGrid();
    std::string current_grid = LLGridManager::getInstance()->getGrid();
    std::string gatekeeper = LLGridManager::getInstance()->getGatekeeper(grid);
    if (gatekeeper.empty() && slurl.getHypergrid()
        && utf8str_tolower(strip_hg_gatekeeper(grid)) != utf8str_tolower(strip_hg_gatekeeper(current_grid)))
    {
        gatekeeper = LLGridManager::getInstance()->trimHypergrid(strip_hg_gatekeeper(grid));
    }

    std::string current = LLGridManager::getInstance()->getGrid();
    if((grid != current )
        && (!LLGridManager::getInstance()->isInOpenSim()
            || (!slurl.getHypergrid() && gatekeeper.empty() )
           )
      )
    {
        std::string dest = slurl.getSLURLString();
        if (!dest.empty())
        {
            LLSD args;
            args["SLURL"] = dest;
            args["GRID"] = slurl.getGrid();
            args["CURRENT_GRID"] = current_grid;
            LLNotificationsUtil::add("CantTeleportToGrid", args);
            return;
        }
    }
    else if(!gatekeeper.empty())
    {
        region_name = qualify_hg_region(gatekeeper, region_name);
    }
// </FS:AW hypergrid support >
#endif // OPENSIM // <FS:AW optional opensim support>

    // Resolve the region name to its global coordinates.
    // If resolution succeeds we'll teleport.
    LLWorldMapMessage::url_callback_t cb = boost::bind(
            &LLNavigationBar::onRegionNameResponse, this,
            typed_location, region_name, local_coords, _1, _2, _3, _4);
    mSaveToLocationHistory = true;
    LLWorldMapMessage::getInstance()->sendNamedRegionRequest(region_name, cb, std::string("unused"), false);
}

void LLNavigationBar::onTeleportFailed()
{
    mSaveToLocationHistory = false;
}

void LLNavigationBar::onTeleportFinished(const LLVector3d& global_agent_pos)
{
    if (!mSaveToLocationHistory)
        return;
    LLLocationHistory* lh = LLLocationHistory::getInstance();

    //TODO*: do we need convert slurl into readable format?
    std::string location;
    /*NOTE:
     * We can't use gAgent.getPositionAgent() in case of local teleport to build location.
     * At this moment gAgent.getPositionAgent() contains previous coordinates.
     * according to EXT-65 agent position is being reseted on each frame.
     */
        // <WolfViewer> buildLocationString takes a REGION position; the agent frame may be rebased
        LLAgentUI::buildLocationString(location, LLAgentUI::LOCATION_FORMAT_NO_MATURITY,
                    gAgent.getRegion() ? gAgent.getRegion()->getPosRegionFromGlobal(global_agent_pos)
                                       : gAgent.getPosAgentFromGlobal(global_agent_pos));
        // </WolfViewer>
    // <FS:Beq pp Oren> FIRE-30768: SLURL's don't work in VarRegions
    //std::string tooltip (LLSLURL(gAgent.getRegion()->getName(), global_agent_pos).getSLURLString());
    std::string grid = LLGridManager::getInstance()->getGrid();
    std::string current_grid = LFSimFeatureHandler::instance().hyperGridURL();
    LLSLURL slurl = LLSLURL(gAgent.getRegion()->getName(), gAgent.getRegion()->getOriginGlobal(), global_agent_pos);
#ifdef OPENSIM
    if (!LLGridManager::getInstance()->isInSecondLife() && grid != current_grid)
    {
        slurl = LLSLURL(current_grid, gAgent.getRegion()->getName(), gAgent.getRegion()->getOriginGlobal(), global_agent_pos, true);
    }
#endif
    std::string tooltip(slurl.getSLURLString());
    // </FS:Beq pp Oren>

    // <FS:TJ> Fix Teleport and Location History for OpenSim
    //LLLocationHistoryItem item (location,
    //        global_agent_pos, tooltip,TYPED_REGION_SLURL);// we can add into history only TYPED location
    LLLocationHistoryItem item;
    if (LLGridManager::getInstance()->isInSecondLife()) {
        item = LLLocationHistoryItem(location,
                global_agent_pos, tooltip,TYPED_REGION_SLURL);// we can add into history only TYPED location
    }
    else
    {
        item = LLLocationHistoryItem(location,
                global_agent_pos, tooltip, TYPED_REGION_SLURL, slurl);// we can add into history only TYPED location
    }
    // </FS:TJ>
    //Touch it, if it is at list already, add new location otherwise
    if ( !lh->touchItem(item) ) {
        lh->addItem(item);
    }

    lh->save();

    mSaveToLocationHistory = false;

}

void LLNavigationBar::onTeleportHistoryChanged()
{
    // Update navigation controls.
    LLTeleportHistory* h = LLTeleportHistory::getInstance();
    int cur_item = h->getCurrentItemIndex();
    mBtnBack->setEnabled(cur_item > 0);
    mBtnForward->setEnabled(cur_item < ((int)h->getItems().size() - 1));
}

void LLNavigationBar::rebuildTeleportHistoryMenu()
{
    // Has the pop-up menu been built?
    if (mTeleportHistoryMenu)
    {
        // Clear it.
        mTeleportHistoryMenu->empty();
    }
    else
    {
        // Create it.
        LLMenuGL::Params menu_p;
        menu_p.name("popup");
        menu_p.can_tear_off(false);
        menu_p.visible(false);
        menu_p.bg_visible(true);
        menu_p.scrollable(true);
        mTeleportHistoryMenu = LLUICtrlFactory::create<LLMenuGL>(menu_p);

        // <FS:Zi> Make navigation bar part of the UI
        // addChild(mTeleportHistoryMenu);
        mView->addChild(mTeleportHistoryMenu);
        // </FS:Zi>
    }

    // Populate the menu with teleport history items.
    LLTeleportHistory* hist = LLTeleportHistory::getInstance();
    const LLTeleportHistory::slurl_list_t& hist_items = hist->getItems();
    int cur_item = hist->getCurrentItemIndex();

    // Items will be shown in the reverse order, just like in Firefox.
    for (int i = (int)hist_items.size()-1; i >= 0; i--)
    {
        LLTeleportHistoryMenuItem::EType type;
        if (i < cur_item)
            type = LLTeleportHistoryMenuItem::TYPE_BACKWARD;
        else if (i > cur_item)
            type = LLTeleportHistoryMenuItem::TYPE_FORWARD;
        else
            type = LLTeleportHistoryMenuItem::TYPE_CURRENT;

        LLTeleportHistoryMenuItem::Params item_params;
        item_params.label = item_params.name = hist_items[i].mTitle;
        item_params.item_type = type;
        item_params.on_click.function(boost::bind(&LLNavigationBar::onTeleportHistoryMenuItemClicked, this, i));
        LLTeleportHistoryMenuItem* new_itemp = LLUICtrlFactory::create<LLTeleportHistoryMenuItem>(item_params);
        //new_itemp->setFont()
        mTeleportHistoryMenu->addChild(new_itemp);
    }
}

void LLNavigationBar::onRegionNameResponse(
        std::string typed_location,
        std::string region_name,
        LLVector3 local_coords,
        U64 region_handle, const std::string& url, const LLUUID& snapshot_id, bool teleport)
{
    // Invalid location?
    if (region_handle)
    {
        // Teleport to the location.
        LLVector3d region_pos = from_region_handle(region_handle);
        LLVector3d global_pos = region_pos + (LLVector3d) local_coords;

        // <FS:Beq pp Oren> FIRE-30768: SLURL's don't work in VarRegions
        //LL_INFOS() << "Teleporting to: " << LLSLURL(region_name,  global_pos).getSLURLString()  << LL_ENDL;
        LL_INFOS() << "Teleporting to: " << LLSLURL(region_name, region_pos, global_pos).getSLURLString()  << LL_ENDL;
        // </FS:Beq pp Oren>
        gAgent.teleportViaLocation(global_pos);
    }
    // <FS:TJ> Fix Teleport and Location History for OpenSim
    //else if (gSavedSettings.getBOOL("SearchFromAddressBar"))
    else if (!typed_location.empty() && gSavedSettings.getBOOL("SearchFromAddressBar"))
    // </FS:TJ>
    {
        invokeSearch(typed_location);
    }
}

void    LLNavigationBar::showTeleportHistoryMenu(LLUICtrl* btn_ctrl)
{
    // Don't show the popup if teleport history is empty.
    if (LLTeleportHistory::getInstance()->isEmpty())
    {
        LL_DEBUGS() << "Teleport history is empty, will not show the menu." << LL_ENDL;
        return;
    }

    rebuildTeleportHistoryMenu();

    if (mTeleportHistoryMenu == NULL)
        return;

    mTeleportHistoryMenu->updateParent(LLMenuGL::sMenuContainer);
    const S32 MENU_SPAWN_PAD = -1;
    LLMenuGL::showPopup(btn_ctrl, mTeleportHistoryMenu, 0, MENU_SPAWN_PAD);
    LLButton* nav_button = dynamic_cast<LLButton*>(btn_ctrl);
    if(nav_button)
    {
        if(mHistoryMenuConnection.connected())
        {
            LL_WARNS("Navgationbar")<<"mHistoryMenuConnection should be disconnected at this moment."<<LL_ENDL;
            mHistoryMenuConnection.disconnect();
        }
        mHistoryMenuConnection = gMenuHolder->setMouseUpCallback(boost::bind(&LLNavigationBar::onNavigationButtonHeldUp, this, nav_button));
        // pressed state will be update after mouseUp in  onBackOrForwardButtonHeldUp();
        nav_button->setForcePressedState(true);
    }
    // *HACK pass the mouse capturing to the drop-down menu
    // it need to let menu handle mouseup event
    gFocusMgr.setMouseCapture(gMenuHolder);
}
/**
 * Taking into account the HACK above,  this callback-function is responsible for correct handling of mouseUp event in case of holding-down the navigation buttons..
 * We need to process this case separately to update a pressed state of navigation button.
 */
void LLNavigationBar::onNavigationButtonHeldUp(LLButton* nav_button)
{
    if(nav_button)
    {
        nav_button->setForcePressedState(false);
    }
    if(gFocusMgr.getMouseCapture() == gMenuHolder)
    {
        // we had passed mouseCapture in  showTeleportHistoryMenu()
        // now we MUST release mouseCapture to continue a proper mouseevent workflow.
        gFocusMgr.setMouseCapture(NULL);
    }
    //gMenuHolder is using to display bunch of menus. Disconnect signal to avoid unnecessary calls.
    mHistoryMenuConnection.disconnect();
}

void LLNavigationBar::handleLoginComplete()
{
    LLTeleportHistory::getInstance()->handleLoginComplete();
    // <FS:Zi> We don't use the mini location panel in Firestorm
    // LLPanelTopInfoBar::instance().handleLoginComplete();
    gStatusBar->handleLoginComplete();
    mCmbLocation->handleLoginComplete();
    // <FS:Ansariel> Commented out because we don't have the LL viewer layout
    //resizeLayoutPanel();
}

// [RLVa:KB] - Checked: 2014-03-23 (RLVa-1.4.10)
void LLNavigationBar::refreshLocationCtrl()
{
    if (mCmbLocation)
        mCmbLocation->refresh();
}
// [/RLVa:KB]

void LLNavigationBar::resizeLayoutPanel()
{
    LLRect nav_bar_rect = mNavigationPanel->getRect();

    S32 nav_panel_width = (S32)((nav_bar_rect.getWidth() + mFavoritePanel->getRect().getWidth()) * gSavedPerAccountSettings.getF32("NavigationBarRatio"));

    nav_bar_rect.setLeftTopAndSize(nav_bar_rect.mLeft, nav_bar_rect.mTop, nav_panel_width, nav_bar_rect.getHeight());
    mNavigationPanel->handleReshape(nav_bar_rect,true);
}
void LLNavigationBar::invokeSearch(std::string search_text)
{
    LLSD key;
    key["category"] = "standard";
    key["query"] = search_text;
    LLSD collections = LLSD::emptyArray();
    collections.append("destinations");
    collections.append("places");
    key["collections"] = collections;
    // <FS:PP> FIRE-36483 Menu, navbar and toolbar button must open the same search window
    //LLFloaterReg::showInstance("search", key);
    LLFloaterReg::showInstance(gSavedSettings.getBOOL("FSUseFSLegacySearch") ? "search" : "legacy_search", key);
    // </FS:PP>
}

void LLNavigationBar::clearHistoryCache()
{
    mCmbLocation->removeall();
    LLLocationHistory* lh = LLLocationHistory::getInstance();
    lh->removeItems();
    lh->save();
    LLTeleportHistory::getInstance()->purgeItems();
}

// <FS:Zi> No size calculations in code please. XUI handles it all now with visibility_control
// int LLNavigationBar::getDefNavBarHeight()
// {
//  return mDefaultNbRect.getHeight();
// }
// int LLNavigationBar::getDefFavBarHeight()
// {
//  return mDefaultFpRect.getHeight();
// }
// </FS:Zi>

// <FS:Zi> Make navigation bar part of the UI
void LLNavigationBar::clearHistory()
{
    mSearchComboBox->clearHistory();
}

LLView* LLNavigationBar::getView()
{
    return mView;
}

bool LLNavigationBar::isRebakeNavMeshAvailable()
{
    return mCmbLocation->isNavMeshDirty();
}

void LLNavigationBar::onRightMouseDown(S32 x,S32 y,MASK mask)
{
    // call LLViewerMenu function
    show_navbar_context_menu(mView,x,y);
}
// </FS:Zi>

// <FS:CR> FIRE-11847
void LLNavigationBar::onClickedLightingBtn()
{
    LLFloaterReg::showInstance("env_adjust_snapshot");
}

void LLNavigationBar::updateRlvRestrictions(ERlvBehaviour behavior, ERlvParamType type)
{
    if (behavior == RLV_BHVR_SETENV)
    {
        mView->getChild<LLButton>("PersonalLighting")->setEnabled(type != RLV_TYPE_ADD);
    }
}
// </FS:CR> FIRE-11847
