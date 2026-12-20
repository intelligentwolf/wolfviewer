/**
 * @file wolffloorplancanvas.h
 * @brief WolfViewer: Room-Block Drag-and-Drop 2D + Live 3D House Studio (Studio v2).
 *        100% Native Vulkan-safe: renders exclusively via LLRender::TRIANGLES and LLFontGL
 *        through the compiled gUIProgram SPIR-V pipeline (zero LLRender::LINES, zero raw gl*).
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

#ifndef WOLF_FLOORPLANCANVAS_H
#define WOLF_FLOORPLANCANVAS_H

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "llsd.h"
#include "llview.h"
#include "v2math.h"
#include "v3math.h"
#include "v4color.h"

/**
 * Self-contained 3-region Native House Studio widget for WolfFloaterBuildingGen:
 *  - Left visual drag-and-drop toolbox (Rooms, Doors, Items, Themes) with drag ghost + 1-click placement.
 *  - Centre 2D room-block editor with magnetic 0.35 m edge snapping, gold alignment guides, 8 resize handles,
 *    auto-merging thick exterior / thin interior walls, floating quick-action pills, and onion-skin floor below.
 *  - Right split Live 3D Dollhouse / Full-Roof orbit viewport (flat-shaded painter's-algorithm LLRender::TRIANGLES).
 * Compiles cleanly via an exact integer-centimetre grid compiler into wolf_floorplan_v1 LLSD/JSON, embedding
 * studio_v2 for lossless save/load round-trips.
 */
class WolfFloorPlanCanvas : public LLView
{
public:
    struct Params : public LLInitParam::Block<Params, LLView::Params>
    {
        Params() {}
    };

    enum class ToolboxTab
    {
        Rooms = 0,
        Doors,
        Windows,
        Items,
        Themes
    };

    enum class ViewMode
    {
        Split = 0,
        Only2D,
        Only3D
    };

    enum class SelKind
    {
        Nothing = 0,
        RoomBlock,
        Opening,
        Stair,
        Component,
        Divider
    };

    struct MatItem
    {
        std::string id;
        std::string title;
        std::string defaultColor = "#ebe5d8";
    };

    struct OpeningSpec
    {
        std::string id;
        std::string title;
        std::string category; // "door" or "window"
        F32 widthM = 1.1f;
        F32 heightM = 2.4f;
        F32 sillM = 0.0f;
    };

    struct StairSpec
    {
        std::string id;
        std::string title;
        F32 widthM = 1.25f;
        F32 lengthM = 4.5f;
    };

    struct CompSpec
    {
        std::string id;
        std::string title;
        F32 defW = 1.2f;
        F32 defD = 1.2f;
        F32 minW = 0.5f;
        F32 maxW = 12.0f;
        F32 minD = 0.5f;
        F32 maxD = 12.0f;
        F32 heightM = 1.4f;
        bool resizable = true;
    };

    struct HouseTheme
    {
        std::string id;
        std::string title;
        std::string extMat;
        std::string extColor;
        std::string roofStyle;
        std::string roofMat;
        std::string roofColor;
        std::string trimMat;
        std::string trimColor;
        std::string floorMat;
        std::string floorColor;
    };

    struct RoomBlock
    {
        std::string id;
        std::string kind = "room"; // "room" or "deck"
        std::string label = "Room";
        F32 x0 = -3.0f;
        F32 y0 = -2.5f;
        F32 x1 = 3.0f;
        F32 y1 = 2.5f;
        std::string mergeGroup;
        std::string floorMat = "floorboards";
        std::string floorColor = "#b88e60";
        std::string wallMat = "plaster_in";
        std::string wallColor = "#f2ece0";
        std::string ceilingMat = "plaster_in";
        std::string ceilingColor = "#f4f0e8";
        std::string railing = "wood";
    };

    struct WallOpening
    {
        std::string id;
        std::string kind = "single_door";
        F32 x = 0.0f;
        F32 y = 0.0f;
        F32 widthM = 1.1f;
        F32 heightM = 2.4f;
        F32 sillM = 0.0f;
        std::string swing = "in_left";
        std::string mat = "door_panelled";
        std::string color = "#6e4e35";
    };

    struct StairItem
    {
        std::string id;
        std::string kind = "straight_stair";
        F32 x = 0.0f;
        F32 y = 0.0f;
        F32 yawDeg = 0.0f;
        F32 widthM = 1.25f;
        F32 lengthM = 4.5f;
        std::string mat = "wood_light";
        std::string color = "#c6a278";
    };

    struct CompItem
    {
        std::string id;
        std::string kind = "fireplace";
        F32 x = 0.0f;
        F32 y = 0.0f;
        F32 yawDeg = 0.0f;
        F32 widthM = 0.0f; // 0 = use componentSpec(kind).defW
        F32 depthM = 0.0f; // 0 = use componentSpec(kind).defD
        std::string mat = "stone_rubble";
        std::string color = "#9e9688";
    };

    struct DividerWall
    {
        std::string id;
        F32 x0 = -1.5f;
        F32 y0 = 0.0f;
        F32 x1 = 1.5f;
        F32 y1 = 0.0f;
        F32 thicknessM = 0.16f;
        std::string mat = "plaster_in";
        std::string color = "#f2ece0";
    };

    struct StudioFloor
    {
        S32 level = 0;
        F32 heightM = 4.0f;
        F32 slabThicknessM = 0.28f;
        std::vector<RoomBlock> rooms;
        std::vector<WallOpening> openings;
        std::vector<StairItem> stairs;
        std::vector<CompItem> components;
        std::vector<DividerWall> dividers;
    };

    struct Roof
    {
        std::string style = "gable";
        F32 pitchDeg = 32.0f;
        F32 overhangM = 0.55f;
        std::string mat = "clay_tile";
        std::string color = "#b86446";
        std::string trimMat = "oak_frame";
        std::string trimColor = "#7d5939";
    };

    struct StudioPlan
    {
        S32 version = 2;
        std::string title = "Cozy Cottage";
        std::string extMat = "stone_rubble";
        std::string extColor = "#cfc6b6";
        Roof roof;
        bool optInteriors = true;
        bool optNightLights = true;
        bool optTeleporters = true;
        std::vector<StudioFloor> floors;
    };

    // Compiled wall segment (used for 2D crisp wall rendering, 3D mesh, and wolf_floorplan_v1 export)
    struct CompiledWall
    {
        std::string id;
        F32 x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
        F32 thicknessM = 0.28f;
        bool exterior = true;
        std::string matA = "plaster_in";
        std::string colorA = "#f2ece0";
        std::string matB = "stone_rubble";
        std::string colorB = "#cfc6b6";
    };

    struct CompiledOpening
    {
        std::string id;
        S32 wallIdx = -1;
        std::string kind;
        F32 t = 0.5f;
        F32 widthM = 1.1f;
        F32 heightM = 2.4f;
        F32 sillM = 0.0f;
        std::string swing = "in_left";
        std::string mat;
        std::string color;
    };

    struct CompiledFloor
    {
        S32 level = 0;
        F32 heightM = 4.0f;
        F32 slabThicknessM = 0.28f;
        std::vector<LLVector2> vertices;
        std::vector<S32> wallV0;
        std::vector<S32> wallV1;
        std::vector<CompiledWall> walls;
        std::vector<CompiledOpening> openings;
        struct Pin
        {
            std::string label;
            F32 x = 0.f, y = 0.f;
            std::string floorMat, floorColor, ceilingMat, ceilingColor;
        };
        std::vector<Pin> pins;
    };

    struct Selection
    {
        SelKind kind = SelKind::Nothing;
        std::string id;
    };

    explicit WolfFloorPlanCanvas(const Params& p);
    ~WolfFloorPlanCanvas() override = default;

    // LLView overrides
    void draw() override;
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleMiddleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMiddleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleDoubleClick(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleScrollWheel(S32 x, S32 y, S32 clicks) override;
    bool handleKeyHere(KEY key, MASK mask) override;
    void onMouseCaptureLost() override;

    // Callbacks
    void setOnChanged(std::function<void()> cb) { mOnChanged = std::move(cb); }
    void setOnDirty(std::function<void()> cb) { mOnDirty = std::move(cb); }
    void setOnStatus(std::function<void(const std::string&, bool)> cb) { mOnStatus = std::move(cb); }

    // Catalogue & templates
    void setCatalogue(const LLSD& cat);
    const std::vector<MatItem>& wallMaterials() const { return mWallMats; }
    const std::vector<MatItem>& floorMaterials() const { return mFloorMats; }
    const std::vector<MatItem>& roofMaterials() const { return mRoofMats; }
    const std::vector<MatItem>& trimMaterials() const { return mTrimMats; }
    const std::vector<OpeningSpec>& openingSpecs() const { return mOpeningSpecs; }
    const std::vector<StairSpec>& stairSpecs() const { return mStairSpecs; }
    const std::vector<std::pair<std::string, std::string>>& roofStyles() const { return mRoofStyles; }
    const std::vector<std::pair<std::string, std::string>>& componentTypes() const { return mComponentTypes; }
    const std::vector<std::string>& railingStyles() const { return mRailingStyles; }
    const std::vector<HouseTheme>& themes() const { return mThemes; }
    std::vector<std::string> templateTitles() const;
    bool loadTemplate(S32 idx); // -1 = blank, 0..8 = built-in templates (Homes, Theatre, Office, Factory, Space Station, Castle)
    void clearToBlank();
    void applyTheme(S32 idx);

    // Export / Import / Undo / Redo
    LLSD toLLSD() const;
    LLSD optionsLLSD() const;
    std::string toJsonString() const;
    bool fromJsonString(const std::string& jsonText, std::string& errorOut, bool recordUndo = false);
    bool fromLLSD(const LLSD& doc, std::string& errorOut, bool recordUndo = true);
    bool canUndo() const { return !mUndoStack.empty(); }
    bool canRedo() const { return !mRedoStack.empty(); }
    void undo();
    void redo();

    // View controls
    void setShowGhost(bool on) { mShowGhost = on; }
    bool getShowGhost() const { return mShowGhost; }
    void setViewMode(ViewMode vm) { mViewMode = vm; }
    void setDollhouse(bool on) { mDollhouse = on; mDirty3D = true; }
    void fitView();

    // Floor controls
    S32 floorCount() const { return (S32)mPlan.floors.size(); }
    S32 currentFloorIdx() const { return mFloorIdx; }
    void selectFloor(S32 idx);
    void addFloor(bool copyCurrent);
    bool removeCurrentFloor();

    // Selection & actions
    Selection getSelection() const { return mSel; }
    std::string selectedLabel() const;
    void deleteSelected();
    void duplicateSelected();
    void flipOrRotateSelected();
    void rotateSelectedBy(F32 deltaDeg);
    bool setSelectedYaw(F32 newYawDeg, bool recordUndo = true);
    bool setSelectedOpeningKind(const std::string& newKind);
    bool snapTeleporterToWall(S32 floorIdx, F32 reqX, F32 reqY, F32& outX, F32& outY, F32& outYawDeg) const;
    void ensureFloorTeleporters();
    void setTeleportersMode(bool enabled);
    void toggleMergeSelected();
    void cycleDeckRailing();
    bool hasBuildableFloorPlan() const;

    StudioPlan& plan() { return mPlan; }
    const StudioPlan& plan() const { return mPlan; }
    StudioFloor* currentFloor();
    const StudioFloor* currentFloor() const;
    LLVector2 hoverWorld() const { return mHoverWorld; }
    std::string statsText() const;

    static LLColor4 hexToColor(const std::string& hex, const LLColor4& fallback);
    static std::string colorToHex(const LLColor4& c);
    void notifyPlanEdited(bool markDirty = true);
    void pushUndoSnapshot();
    void mark3DDirty() { mDirty3D = true; }

    RoomBlock* findRoomBlock(const std::string& id);
    WallOpening* findOpening(const std::string& id);
    StairItem* findStair(const std::string& id);
    CompItem* findComponent(const std::string& id);
    DividerWall* findDivider(const std::string& id);

    static CompSpec componentSpec(const std::string& kind);
    static bool componentIsResizable(const std::string& kind);
    static void componentHalfExtents(const std::string& kind, F32& outHX, F32& outHY, F32& outH);
    static void componentInstanceHalfExtents(const CompItem& c, F32& outHX, F32& outHY, F32& outH);
    static void stairHalfExtents(const std::string& kind, F32 widthM, F32 lengthM, S32 zone, F32& outHX, F32& outHY);
    static bool obbOverlap2D(F32 cx0, F32 cy0, F32 hx0, F32 hy0, F32 deg0,
                             F32 cx1, F32 cy1, F32 hx1, F32 hy1, F32 deg1);
    struct KeepClearZone
    {
        F32 cx = 0.f, cy = 0.f;
        F32 hx = 0.f, hy = 0.f;
        F32 mhx = 0.f, mhy = 0.f;
        F32 yawDeg = 0.f;
        bool isDoor = true;
        std::string stairKind;
        F32 stairW = 1.25f;
        F32 stairL = 3.6f;
    };
    void collectKeepClearZones(S32 floorIdx, std::vector<KeepClearZone>& out) const;
    bool isPoseBlockedByPassages(S32 floorIdx, F32 cx, F32 cy, F32 hx, F32 hy, F32 yawDeg,
                                 bool mouthOnly, const std::string& excludeStairId = std::string(),
                                 std::string* outReason = nullptr,
                                 const std::string& stairKind = std::string(),
                                 F32 stairWidthM = 0.f, F32 stairLengthM = 0.f,
                                 bool ignoreFloorStairs = false,
                                 bool tightDoors = false,
                                 const RoomBlock* reqUpRoom = nullptr) const;
    bool resolveClearPose(S32 floorIdx, F32 reqX, F32 reqY, F32 hx, F32 hy, F32 bodyHX, F32 bodyHY,
                          F32 yawDeg, bool mouthOnly, bool clampInside,
                          const std::string& excludeStairId,
                          F32& outX, F32& outY, bool& outNudged,
                          const std::string& stairKind = std::string(),
                          F32 stairWidthM = 0.f, F32 stairLengthM = 0.f,
                          F32* outYawDeg = nullptr) const;
    S32 deconflictFloorObstacles(S32 floorIdx);

private:
    struct Layout
    {
        LLRect toolbox;
        LLRect header;
        LLRect view2D;
        LLRect view3D;
    };

    struct PaletteCard
    {
        ToolboxTab tab = ToolboxTab::Rooms;
        std::string kind;    // "room", "lwing", "deck", "divider", "door", "window", "stair", "comp", "theme"
        std::string subId;   // opening/stair/comp/theme id
        std::string label;
        std::string detail;
        std::string swatch;
        F32 w = 4.0f;
        F32 d = 3.5f;
        std::string floorMat;
        std::string railing;
        S32 themeIdx = -1;
    };

    struct QuickBtn
    {
        LLRect rect;
        std::string label;
        std::string action;
        bool danger = false;
    };

    struct Tri3D
    {
        LLVector3 a, b, c;
        LLColor4 col;
        F32 alpha = 1.f;
        bool twoSided = false;
    };

    struct SnapGuide
    {
        bool vertical = true;
        F32 pos = 0.f;
    };

    void initDefaultCatalogue();
    void rebuildPaletteCards();
    void loadStarterCottage();
    void loadStarterFamily();
    void loadStarterVilla();
    void loadStarterTownhouse();
    void loadStarterTheatre();
    void loadStarterOffice();
    void loadStarterFactory();
    void loadStarterStation();
    void loadStarterCastle();
    void loadBlankPlan();

    Layout computeLayout() const;
    LLVector2 worldToScreen(const LLRect& vp, F32 wx, F32 wy) const;
    LLVector2 screenToWorld(const LLRect& vp, S32 sx, S32 sy) const;
    bool rayFromScreen3D(const LLRect& vp, S32 sx, S32 sy, LLVector3& outOrigin, LLVector3& outDir) const;
    bool screenToPlane3D(const LLRect& vp, S32 sx, S32 sy, F32 planeZ, LLVector2& outWorld) const;
    bool raycastWall3D(const LLRect& vp, S32 sx, S32 sy, LLVector2& outWallXY) const;
    Selection hitTest3D(const LLRect& vp, S32 sx, S32 sy, LLVector3& outHitPos) const;
    bool screenToWorld3D(const LLRect& vp, S32 sx, S32 sy, LLVector2& outWorld) const;
    F32 floorBaseZ(S32 floorIdx) const;
    F32 maxToolboxScroll() const;
    std::string nextId(const char* prefix) const;
    void recomputeCompiled();
    CompiledFloor compileFloor(const StudioFloor& sf) const;
    void rebuild3DMesh();

    // Serialization helpers
    LLSD studioToLLSD() const;
    bool studioFromLLSD(const LLSD& s);
    bool importLegacyV1(const LLSD& v1);

    // Drawing helpers (100% LLRender::TRIANGLES, zero LLRender::LINES, zero raw gl*)
    void drawToolbox(const Layout& lay);
    void drawHeaderBar(const Layout& lay);
    void draw2DStage(const LLRect& vp);
    void draw3DStage(const LLRect& vp);
    void drawQuickBar(const LLRect& vp);
    void drawDragGhost();
    void drawCardIcon(const PaletteCard& c, F32 cx, F32 cy, F32 s) const;
    void buildQuickButtons(const LLRect& vp, std::vector<QuickBtn>& out) const;

    // Hit testing & placement
    void placeCardAt(const PaletteCard& card, F32 wx, F32 wy);
    void quickPlaceCard(const PaletteCard& card);
    bool computeDragDropTarget(const Layout& lay, S32 cardIdx, S32 sx, S32 sy, LLVector2& outWorld) const;
    void computeCardPreviewPose(const PaletteCard& dc, F32 rawWX, F32 rawWY,
                                F32& outCX, F32& outCY, F32& outHX, F32& outHY,
                                F32& outZ0, F32& outZ1, F32& outYawRad, bool& outValid) const;
    S32 hitToolboxTab(const LLRect& tb, S32 x, S32 y) const;
    S32 hitPaletteCard(const LLRect& tb, S32 x, S32 y) const;
    S32 hitResizeHandle(const LLRect& vp, const RoomBlock& rb, S32 sx, S32 sy) const;
    S32 hitOBBResizeHandle(const LLRect& vp, F32 cx, F32 cy, F32 hx, F32 hy, F32 yawDeg, S32 sx, S32 sy) const;
    bool hitOBBRotateHandle(const LLRect& vp, F32 cx, F32 cy, F32 hx, F32 hy, F32 yawDeg, bool alongX, S32 sx, S32 sy) const;
    S32 hitDividerEndpoint(const LLRect& vp, const DividerWall& dv, S32 sx, S32 sy) const;
    Selection hitTest2D(const LLRect& vp, S32 sx, S32 sy) const;
    bool snapEdge(const StudioFloor& fl, const std::string& excludeId, bool vertical, F32 val, F32& outVal) const;
    void clampOpeningToNearestWall(WallOpening& op, const StudioFloor& fl) const;
    void moveHostedOpenings(const StudioFloor& fl, const RoomBlock& before, const RoomBlock& after);
    void emitStatus(const std::string& msg, bool err = false);
    void notifyChanged(bool markDirty = true);

    // Catalogue
    std::vector<MatItem> mWallMats, mFloorMats, mRoofMats, mTrimMats;
    std::vector<OpeningSpec> mOpeningSpecs;
    std::vector<StairSpec> mStairSpecs;
    std::vector<std::pair<std::string, std::string>> mRoofStyles;
    std::vector<std::pair<std::string, std::string>> mComponentTypes;
    std::vector<std::string> mRailingStyles;
    std::vector<HouseTheme> mThemes;
    std::vector<PaletteCard> mCards;

    // Document state
    StudioPlan mPlan;
    S32 mFloorIdx = 0;
    std::vector<CompiledFloor> mCompiled;
    std::vector<std::string> mUndoStack, mRedoStack;

    // View state
    ToolboxTab mTab = ToolboxTab::Rooms;
    F32 mToolboxScroll = 0.f;
    ViewMode mViewMode = ViewMode::Split;
    bool mDollhouse = true;
    bool mShowGhost = true;
    F32 mPanX = 0.f, mPanY = 0.f, mZoom = 22.f;

    // 3D viewport state & cached mesh
    bool mDirty3D = true;
    std::vector<Tri3D> mMesh3D;
    LLVector3 mCenter3D;
    F32 mRadius3D = 8.f;
    F32 mYaw3D = 0.62f;
    F32 mPitch3D = 0.56f;
    F32 mZoom3D = 1.0f;

    // Interaction state
    Selection mSel;
    Selection mHoverSel;
    S32 mHoverCard = -1;
    LLVector2 mHoverWorld;
    S32 mLastMouseX = 0, mLastMouseY = 0;
    std::vector<SnapGuide> mGuides;

    enum class DragMode
    {
        Idle = 0,
        Pan2D,
        Orbit3D,
        ToolboxDrag,
        ToolboxScroll,
        MoveBlock,
        ResizeBlock,
        MoveOpening,
        MoveStair,
        ResizeStair,
        RotateStair,
        MoveComp,
        ResizeComp,
        RotateComp,
        MoveDivider,
        MoveDividerEnd
    };
    DragMode mDragMode = DragMode::Idle;
    S32 mDragStartX = 0, mDragStartY = 0;
    F32 mDragPanX = 0.f, mDragPanY = 0.f;
    F32 mDragOrigX0 = 0.f, mDragOrigY0 = 0.f, mDragOrigX1 = 0.f, mDragOrigY1 = 0.f;
    LLVector2 mDragStartWorld;
    RoomBlock mDragBeforeBlock;
    S32 mDragHandle = -1; // 0=W,1=E,2=S,3=N,4=SW,5=SE,6=NW,7=NE (or 0/1 for divider endpoint)
    S32 mDragCardIdx = -1;
    bool mDragMoved = false;
    bool mDragUndoSaved = false;
    bool mDragHasDropTarget = false;
    LLVector2 mDragDropWorld;
    bool mDragIn3D = false;
    F32 mDragPlaneZ = 0.f;
    F32 mDragScrollStart = 0.f;
    F32 mDragRotHoverDeg = 0.f;

    // Header pill rects (computed during draw / hit-tested on click)
    mutable LLRect mBtnSplit, mBtn2D, mBtn3D, mBtnDollhouse, mBtnGhost, mBtnFit;

    std::function<void()> mOnChanged;
    std::function<void()> mOnDirty;
    std::function<void(const std::string&, bool)> mOnStatus;
};

#endif // WOLF_FLOORPLANCANVAS_H
