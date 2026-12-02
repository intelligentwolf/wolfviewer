/**
 * @file llfloaterworldmap.h
 * @brief LLFloaterWorldMap class definition
 *
 * $LicenseInfo:firstyear=2003&license=viewerlgpl$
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

/*
 * Map of the entire world, with multiple background images,
 * avatar tracking, teleportation by double-click, etc.
 */

#ifndef LL_LLFLOATERWORLDMAP_H
#define LL_LLFLOATERWORLDMAP_H

#include "llfloater.h"
#include "llmapimagetype.h"
#include "llremoteparcelrequest.h"
#include "llslurl.h"
#include "lltracker.h"
#include <map>   // [REGION CATEGORIES 2026-10-30/] mWolfCatCells

// <FS:Ansariel> Parcel details on map
#include "llremoteparcelrequest.h"

class LLCtrlListInterface;
class LLFriendObserver;
class LLInventoryModel;
class LLInventoryObserver;
class LLItemInfo;
class LLLineEditor;
class LLTabContainer;
class LLWorldMapView;
class LLButton;
class LLCheckBoxCtrl;
class LLSliderCtrl;
class LLSpinCtrl;
class LLSearchEditor;
class LLComboBox;
class LLScrollListCtrl;
class LLTextBox;     // [REGION CATEGORIES VISIBILITY 2026-10-31/]
class LLIconCtrl;    // [REGION CATEGORIES VISIBILITY 2026-10-31/]
class LLSimInfo;     // [REGION CATEGORIES PINS 2026-10-31/]

class LLWorldMapParcelInfoObserver : public LLRemoteParcelInfoObserver
{
public:
    LLWorldMapParcelInfoObserver(const LLVector3d& pos_global);
    ~LLWorldMapParcelInfoObserver();

    void processParcelInfo(const LLParcelData& parcel_data);
    void setParcelID(const LLUUID& parcel_id);
    void setErrorStatus(S32 status, const std::string& reason);

protected:
    LLVector3d  mPosGlobal;
    LLUUID      mParcelID;
};

class LLFloaterWorldMap : public LLFloater
{
public:
    LLFloaterWorldMap(const LLSD& key);
    virtual ~LLFloaterWorldMap();

    // Prefer this to gFloaterWorldMap
    static LLFloaterWorldMap* getInstance();

    static void *createWorldMapView(void* data);
    bool postBuild();

    /*virtual*/ void onOpen(const LLSD& key);
    /*virtual*/ void onClose(bool app_quitting);

    static void reloadIcons(void*);

    /*virtual*/ void reshape( S32 width, S32 height, bool called_from_parent = true );
    /*virtual*/ bool handleHover(S32 x, S32 y, MASK mask);
    /*virtual*/ bool handleScrollWheel(S32 x, S32 y, S32 clicks);
    /*virtual*/ void draw();

    /*virtual*/ void onFocusLost();

    // methods for dealing with inventory. The observe() method is
    // called during program startup. inventoryUpdated() will be
    // called by a helper object when an interesting change has
    // occurred.
    void observeInventory(LLInventoryModel* inventory);
    void inventoryChanged();

    // Calls for dealing with changes in friendship
    void observeFriends();
    void friendsChanged();

    // tracking methods
    void            trackAvatar( const LLUUID& avatar_id, const std::string& name );
    void            trackLandmark( const LLUUID& landmark_item_id );
    void            trackLocation(const LLVector3d& pos);
    void            trackEvent(const LLItemInfo &event_info);
    void            trackGenericItem(const LLItemInfo &item);
    void            trackURL(const std::string& region_name, S32 x_coord, S32 y_coord, S32 z_coord);

    static const LLUUID& getHomeID() { return sHomeID; }

    // A z_attenuation of 0.0f collapses the distance into the X-Y plane
    F32             getDistanceToDestination(const LLVector3d& pos_global, F32 z_attenuation = 0.5f) const;

    void            clearLocationSelection(bool clear_ui = false, bool dest_reached = false);
    void            clearAvatarSelection(bool clear_ui = false);
    void            clearLandmarkSelection(bool clear_ui = false);

    // Adjust the maximally zoomed out limit of the zoom slider so you can
    // see the whole world, plus a little.
    void            adjustZoomSliderBounds();

    // <WolfViewer 2026-10-02/> Zoom the map to this (LLWorldMapView zoom units). The zoom slider
    // drives the map's zoom every frame, so a zoom the map makes itself (the globe's double-click
    // fly-in) goes through the slider.
    void            wolfSetMapZoom(F32 zoom);
    // <WolfViewer 2026-10-06> Fit the map to a square `span_m` metres across about `centre`
    // (Flight / Sailing Mode's MAP button); applied in draw() once the map view has its size.
    void            wolfShowArea(const LLVector3d& centre, F64 span_m);
    // [REGION CATEGORIES PINS 2026-10-31] A category pin was clicked on the map: select its search_results row
    // (which tracks the region and zooms to it, as a click on the row does).
    void            wolfCatSelectPin(const std::string& name);

    // Catch changes in the sim list
    void            updateSims(bool found_null_sim);

    // teleport to the tracked item, if there is one
    void            teleport();
    void            onChangeMaturity();

    void            onClearBtn();

    //Slapp instigated avatar tracking
    void            avatarTrackFromSlapp( const LLUUID& id );

    void            processParcelInfo(const LLParcelData& parcel_data, const LLVector3d& pos_global) const;

protected:
    void            onGoHome();

    void            onLandmarkComboPrearrange();
    void            onLandmarkComboCommit();

    void            onAvatarComboPrearrange();
    void            onAvatarComboCommit();

    void            onComboTextEntry( );
    void            onSearchTextEntry( );

    void            onClickTeleportBtn();
    void            onShowTargetBtn();
    void            onShowAgentBtn();
    void            onCopySLURL();
    // <FS:Ansariel> Alchemy region tracker
    void            onTrackRegion();

    // <FS:Ansariel> Use own expand/collapse function
    //void            onExpandCollapseBtn();

    void            centerOnTarget(bool animate);
    void            updateLocation();

    // fly to the tracked item, if there is one
    void            fly();

    void            buildLandmarkIDLists();
    void            flyToLandmark();
    void            teleportToLandmark();

    void            buildAvatarIDList();
    void            flyToAvatar();
    void            teleportToAvatar();

    void            updateSearchEnabled();
    void            onLocationFocusChanged( LLFocusableElement* ctrl );
    void            onLocationCommit();
    void            onCoordinatesCommit();
    void            onCommitSearchResult(bool from_search);

    void            onTeleportFinished();

    // [REGION CATEGORIES 2026-10-30] "Regions by Category" on the map search (Wolf Territories only): the
    // categories region owners choose on wolf-grid.com, each filling search_results with its online regions.
    void            wolfCatUpdateVisibility();
    void            wolfCatFetchList();
    void            wolfCatOnCommit();
    void            wolfCatShowBusy();
    void            wolfCatFill(const LLSD& reply, const std::string& cat_name, bool preserve_order = false);
    void            wolfCatShowComment(const std::string& text);
    void            wolfCatForget();
    void            wolfCatResolvePending();
    void            wolfCatApplyBandColours();   // [REGION CATEGORIES VISIBILITY 2026-10-31/]
    void            wolfCatShowPrompt();         // [REGION CATEGORIES VISIBILITY 2026-10-31/]
    void            wolfCatClearPins();          // [REGION CATEGORIES PINS 2026-10-31/]
    void            wolfCatZoomToRegion(const LLSimInfo* info);   // [REGION CATEGORIES PINS 2026-10-31/]

private:
    LLWorldMapView* mMapView; // Panel displaying the map
    S32 mWolfBuyLandFor = -1;  // [WOLF GRID GATE 2026-10-17/] the grid answer Buy Land was last decided on (draw)
    // [REGION CATEGORIES 2026-10-30]
    LLComboBox*     mWolfCatCombo = nullptr;
    // [REGION CATEGORIES VISIBILITY 2026-10-31] the accent band holding the combo, its heading and pin (all optional:
    // a skin without the band has just the combo, as before)
    LLPanel*        mWolfCatBand = nullptr;
    LLTextBox*      mWolfCatHeading = nullptr;
    LLIconCtrl*     mWolfCatIcon = nullptr;
    LLButton*       mWolfBusyBtn = nullptr;          // [BUSY REGIONS 2026-12-02] ticket #1147
    LLButton*       mWolfExperiencesBtn = nullptr;   // [MAP EXPERIENCES 2026-10-31/] top of the map, Wolf only
    LLCheckBoxCtrl* mWolfChartArtCheck = nullptr;   // [CHART ART 2026-10-31/] "Chart illustrations", Wolf only
    bool            mWolfCatShown = true;       // as laid out in floater_world_map.xml
    S32             mWolfCatResultsShift = 0;   // how far search_results moves up when the combo is hidden
    U32             mWolfCatSeq = 0;            // the newest category request; older answers are dropped
    F64             mWolfCatListAt = -1.0;      // when the category list was last read (seconds, frame timer)
    bool            mWolfCatListFetching = false;
    F64             mWolfCatListTriedAt = -1.0;  // [WOLF ONLY 2026-10-31] last list request (a failure retries after 10 s)
    bool            mWolfCatListShowing = false; // [WOLF ONLY 2026-10-31] search_results holds a category list or its message
    std::map<std::string, std::pair<U16, U16> > mWolfCatCells;   // lower-case region name -> map cell, while a category list shows
    std::string     mWolfCatPending;            // lower-case name chosen before the map knew it (MapBlockRequest sent)
    bool            mWolfCatPendingFromSearch = false;
    bool            mWolfCatPendingTeleport = false;
    F64             mWolfCatPendingAt = 0.0;    // when the MapBlockRequest for mWolfCatPending was sent   // Teleport (or a double-click) came while it was pending
    std::map<S32, std::string> mWolfCatNames;   // category id -> name, from the last list

    // update display of teleport destination coordinates - pos is in global coordinates
    void updateTeleportCoordsDisplay( const LLVector3d& pos );

    // enable/disable teleport destination coordinates
    void enableTeleportCoordsDisplay( bool enabled );

    void            requestParcelInfo(const LLVector3d& pos_global, const LLVector3d& region_origin);
    LLVector3d      mRequestedGlobalPos;
    bool            mShowParcelInfo;
    LLWorldMapParcelInfoObserver* mParcelInfoObserver;

    uuid_vec_t      mLandmarkAssetIDList;
    uuid_vec_t      mLandmarkItemIDList;

    static const LLUUID sHomeID;

    LLInventoryModel* mInventory;
    LLInventoryObserver* mInventoryObserver;
    LLFriendObserver* mFriendObserver;

    std::string             mCompletingRegionName;
    // Local position from trackURL() request, used to select final
    // position once region lookup complete.
    LLVector3               mCompletingRegionPos;

    std::string             mLastRegionName;
    bool                    mWaitingForTracker;

    bool                    mIsClosing;
    bool                    mSetToUserPosition;
    bool                    mProcessingSearchUpdate; // Don't update search string from what user set it to

    LLVector3d              mTrackedLocation;
    LLTracker::ETrackingStatus mTrackedStatus;
    std::string             mTrackedSimName;
    LLUUID                  mTrackedAvatarID;
    LLSLURL                 mSLURL;

    LLButton*               mTeleportButton = nullptr;
    LLButton*               mShowDestinationButton = nullptr;
    LLButton*               mCopySlurlButton = nullptr;
    LLButton*               mGoHomeButton = nullptr;
    LLButton*               mSearchButton = nullptr;

    LLCheckBoxCtrl*         mPeopleCheck = nullptr;
    LLCheckBoxCtrl*         mInfohubCheck = nullptr;
    LLCheckBoxCtrl*         mLandSaleCheck = nullptr;
    LLCheckBoxCtrl*         mEventsCheck = nullptr;
    LLCheckBoxCtrl*         mEventsMatureCheck = nullptr;
    LLCheckBoxCtrl*         mEventsAdultCheck = nullptr;

    LLUICtrl*               mAvatarIcon = nullptr;
    LLUICtrl*               mLandmarkIcon = nullptr;
    LLUICtrl*               mLocationIcon = nullptr;

    LLSearchEditor*         mLocationEditor = nullptr;
    // <FS> [FIRE-35333] OpenSim needs to be able to adjust the minValue
    /*
    LLUICtrl*               mTeleportCoordSpinX = nullptr;
    LLUICtrl*               mTeleportCoordSpinY = nullptr;
    LLUICtrl*               mTeleportCoordSpinZ = nullptr;
    */
    LLSpinCtrl*             mTeleportCoordSpinX = nullptr;
    LLSpinCtrl*             mTeleportCoordSpinY = nullptr;
    LLSpinCtrl*             mTeleportCoordSpinZ = nullptr;
    // </FS>

    LLSliderCtrl*           mZoomSlider = nullptr;

    // <WolfViewer 2026-10-02/> Globe (wolfmapglobe.h): open-as-globe waiting for the view's size,
    // and the size the zoom slider's globe limit was last worked out for.
    bool                    mWolfGlobeStartPending = false;
    bool                    mWolfAreaPending = false;     // <WolfViewer 2026-10-06/> wolfShowArea
    LLVector3d              mWolfAreaCentre;
    F64                     mWolfAreaSpan = 0.0;
    // [REGION CATEGORIES PINS 2026-10-31] Flat map (globe off): the zoom animates over several frames and LLWorldMapView
    // setScale rescales the pan as it goes, so the pan to the area's centre is set again each frame until the zoom
    // has arrived (or 2 s), from the scale actually in use. The zoom is the slider's (clamped) value.
    bool                    mWolfAreaFlatFollow = false;
    F32                     mWolfAreaFlatZoom = 0.f;
    F64                     mWolfAreaFlatStart = 0.0;
    S32                     mWolfViewWidth = 0;
    S32                     mWolfViewHeight = 0;
    U32                     mWolfExtentGen = 0;

    LLComboBox*             mLandmarkCombo = nullptr;
    LLComboBox*             mFriendCombo = nullptr;

    LLScrollListCtrl*       mSearchResults = nullptr;

    LLPanel*                mTrackCtrlsPanel = nullptr;

    boost::signals2::connection mTeleportFinishConnection;
};

extern LLFloaterWorldMap* gFloaterWorldMap;


class LLPanelHideBeacon : public LLPanel
{
public:
    static LLPanelHideBeacon* getInstance();

    LLPanelHideBeacon();
    /*virtual*/ bool postBuild();
    /*virtual*/ void setVisible(bool visible);
    /*virtual*/ void draw();

private:
    static LLPanelHideBeacon* getPanelHideBeacon();
    void onHideButtonClick();
    void updatePosition();

    LLButton* mHideButton;

};

#endif

