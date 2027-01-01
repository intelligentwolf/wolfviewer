/**
 * @file wolffloatercoasters.cpp
 * @brief WolfViewer: Roller Coasters and Waterslides (ticket 1537). Design: wolffloatercoasters.h.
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

#include "wolffloatercoasters.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <vector>

#include "fscommon.h"
#include "fsnearbychathub.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llapp.h"
#include "llbutton.h"
#include "llchat.h"
#include "llcombobox.h"
#include "llcoros.h"
#include "lleventcoro.h"
#include "llfloaterreg.h"
#include "llfloatertools.h"
#include "llfocusmgr.h"
#include "llfontgl.h"
#include "llframetimer.h"
#include "llgl.h"
#include "llhudtext.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "llinventorymodelbackgroundfetch.h"
#include "llinventoryobserver.h"
#include "lllocalcliprect.h"
#include "llnotificationsutil.h"
#include "llprogressbar.h"
#include "llrender.h"
#include "llselectmgr.h"
#include "llsurface.h"
#include "lltextbox.h"
#include "lltooldraganddrop.h"
#include "lltoolmgr.h"
#include "lluicolortable.h"
#include "lluictrlfactory.h"
#include "llviewercamera.h"
#include "llviewerinventory.h"
#include "llviewerobjectlist.h"
#include "llviewerregion.h"
#include "llvolume.h"
#include "message.h"
#include "wolfadaptivedrawdistance.h"
#include "wolfcave.h"
#include "wolfgrid.h"
#include "wolfobjectprops.h"
#include "wolfridepreviewmesh.h"

namespace
{
    constexpr S32 VCH = -76911;
    const std::string PREFIX = "WolfRide1|";
    const std::string KIT_DESC = "wolfride-kit";
    const std::string KIT_V3_PREFIX = "wolfride-kit: v3";
    const LLUUID LEGACY_V1_BOX_ASSET("109a52b0-38e3-43ba-8e59-d49bf2ad1858"); // v1 untextured prim kit
    const LLUUID LEGACY_V2_BOX_ASSET("616504bb-0e0a-4f82-837f-c160d84acd8a"); // v2 mesh+PBR kit (no ride IDs / VCH clear)
    const LLUUID LEGACY_V3A_BOX_ASSET("a0eab864-b67e-496c-8efa-6e5763fb320c"); // v3 900m/10pt kit (pre-endless)
    const LLUUID LEGACY_V3B_BOX_ASSET("328fa83f-3f9d-429a-817f-57a094afd4f1"); // v3b/v4 pre-uturn/v5 kit
    const LLUUID LEGACY_V5_BOX_ASSET("87b5b42b-1c89-49bd-b323-5fd9b9e9e304"); // v5 pre-vertical-drop kit (59 deg limit)
    const std::string KIT_FOLDER = "Roller Coasters and Waterslides";
    const std::set<LLUUID> V2_ROOT_MESH_IDS = {
        LLUUID("f996e35f-28c7-5c9b-a73e-bb94057dd11a"), // Wolf Ride Station
        LLUUID("8274e058-de2f-5795-895d-ceb4f52e9a23"), // Wolf Wood Coaster Track
        LLUUID("afcada4d-31ca-535c-ae4c-1bda1d86c4e5"), // Wolf Steel Coaster Track
        LLUUID("051967c8-0b51-5ae6-b4ae-29626869df7f"), // Wolf Wood Coaster Car
        LLUUID("2e43e4a4-9991-5ac1-9b6b-c5a2b47ab48b"), // Wolf Steel Coaster Car
        LLUUID("b027a6e7-d73b-5c49-98bc-87a4141e37b2"), // Wolf Waterslide Flume
        LLUUID("faccf74e-fb9f-52b4-a044-bf3691d921ad"), // Wolf Waterslide Pool
        LLUUID("c76f371d-81f1-5b7b-99c5-9acbfe8cf7d7"), // Wolf Waterslide Lift
        LLUUID("bab42f08-c20d-574d-8044-214e857328f3"), // Wolf Waterslide Tube
    };
    const char* GIVE_URL = "https://wolfstorm.app/php/wolfrides.php";
    const char* GIVE_BODY = "{\"action\":\"give\"}";
    constexpr F32 GIVE_TIMEOUT_S = 30.f;
    constexpr S32 GIVE_WAIT_S = 30;
    constexpr size_t MAX_POINTS = 512;
    constexpr size_t MAX_LINE = 1023;
    constexpr F32 SAME_CLICK_M = 1.f;
    constexpr F32 INSERT_NEAR_M = 6.f;
    constexpr F64 PLAN_WAIT_S = 0.6;
    constexpr F64 BUILD_QUIET_S = 60.0;
    constexpr F64 BUILD_GIVE_UP_S = 240.0;
    constexpr F64 BOX_RETRY_FIRST_S = 30.0;
    constexpr F64 BOX_RETRY_MAX_S = 300.0;
    constexpr F32 TOP_VIEW_M = 110.f;
    constexpr F32 TOP_VIEW_TILT = 0.35f;

    LLColor4 COL_WOOD(0.96f, 0.69f, 0.25f, 1.f);
    LLColor4 COL_STEEL(1.00f, 0.35f, 0.37f, 1.f);
    LLColor4 COL_SLIDE(0.22f, 0.84f, 0.96f, 1.f);
    LLColor4 COL_SUPPORT(0.85f, 0.89f, 0.93f, 0.78f);
    LLColor4 COL_STATION(0.45f, 0.85f, 1.00f, 1.f);
    LLColor4 COL_CLOSE(1.00f, 0.82f, 0.40f, 0.72f);
    LLColor4 COL_SHADOW(1.00f, 1.00f, 1.00f, 0.25f);

    bool onWolf() { return WolfGrid::isOnWolfTerritories(); }

    void deRezToTrash(const std::vector<LLViewerObject*>& objs)
    {
        constexpr S32 MAX_OBJECTS_PER_PACKET = 254;
        const LLUUID trash = gInventory.findCategoryUUIDForType(LLFolderType::FT_TRASH);
        LLMessageSystem* msg = gMessageSystem;
        LLViewerRegion* open_region = nullptr;
        S32 in_packet = 0;
        auto start = [&](LLViewerRegion* r)
        {
            msg->newMessageFast(_PREHASH_DeRezObject);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
            msg->nextBlockFast(_PREHASH_AgentBlock);
            msg->addUUIDFast(_PREHASH_GroupID, gAgent.getGroupID());
            msg->addU8Fast(_PREHASH_Destination, (U8)DRD_TRASH);
            msg->addUUIDFast(_PREHASH_DestinationID, trash);
            LLUUID tid;
            tid.generate();
            msg->addUUIDFast(_PREHASH_TransactionID, tid);
            const U8 PACKET = 1;
            msg->addU8Fast(_PREHASH_PacketCount, PACKET);
            msg->addU8Fast(_PREHASH_PacketNumber, PACKET);
            open_region = r;
            in_packet = 0;
        };
        for (LLViewerObject* o : objs)
        {
            if (!o || o->isDead() || !o->getRegion()) continue;
            if (open_region && (o->getRegion() != open_region || msg->isSendFull(nullptr) || in_packet >= MAX_OBJECTS_PER_PACKET))
            {
                msg->sendReliable(open_region->getHost());
                open_region = nullptr;
            }
            if (!open_region) start(o->getRegion());
            msg->nextBlockFast(_PREHASH_ObjectData);
            msg->addU32Fast(_PREHASH_ObjectLocalID, o->getLocalID());
            ++in_packet;
        }
        if (open_region) msg->sendReliable(open_region->getHost());
    }

    bool isWolfRideName(const std::string& name)
    {
        return name.compare(0, 18, "Wolf Wood Coaster ") == 0
            || name.compare(0, 19, "Wolf Wooden coaster") == 0
            || name.compare(0, 19, "Wolf Steel Coaster ") == 0
            || name.compare(0, 18, "Wolf Steel coaster") == 0
            || name.compare(0, 13, "Wolf Coaster ") == 0
            || name.compare(0, 15, "Wolf Waterslide") == 0
            || name == "Wolf Ride Station"
            || name == "Wolf Rides - set up box";
    }

    bool isWolfRideText(const std::string& text)
    {
        return text.find("Waterslide - Launch Tower") != std::string::npos
            || text.find("Splashdown Pool") != std::string::npos
            || text.find("Climb to Top Launch") != std::string::npos
            || text.find("Waterslide Tube") != std::string::npos
            || text.find("Coaster Car") != std::string::npos
            || text.find("Wooden coaster") != std::string::npos
            || text.find("Steel coaster") != std::string::npos
            || text.find("A part of a Wolf ride.") != std::string::npos
            || text.find("A Wolf ride vehicle.") != std::string::npos;
    }

    std::string extractBracketRideId(const std::string& s)
    {
        for (const char* pfx : { "[RC-", "[WS-" })
        {
            const size_t at = s.find(pfx);
            if (at == std::string::npos) continue;
            const size_t end = s.find(']', at + 4);
            if (end != std::string::npos && end > at + 4 && end - (at + 1) <= 10)
            {
                return s.substr(at + 1, end - (at + 1));
            }
        }
        return std::string();
    }

    std::string friendlyKind(const std::string& k)
    {
        if (k == "steel") return "Steel Coaster";
        if (k == "slide") return "Waterslide";
        if (k == "wood") return "Wooden Coaster";
        return "Ride";
    }

    std::vector<std::string> splitChar(const std::string& s, char sep)
    {
        std::vector<std::string> out;
        size_t at = 0;
        while (true)
        {
            const size_t p = s.find(sep, at);
            out.push_back(s.substr(at, p == std::string::npos ? std::string::npos : p - at));
            if (p == std::string::npos) break;
            at = p + 1;
        }
        return out;
    }

    class RideKitItems : public LLInventoryCollectFunctor
    {
    public:
        bool operator()(LLInventoryCategory*, LLInventoryItem* item) override
        {
            if (!item || item->getIsLinkType() || item->getType() != LLAssetType::AT_OBJECT
                || item->getInventoryType() != LLInventoryType::IT_OBJECT) return false;
            const LLUUID aid = item->getAssetUUID();
            if (aid == LEGACY_V1_BOX_ASSET || aid == LEGACY_V2_BOX_ASSET || aid == LEGACY_V3A_BOX_ASSET || aid == LEGACY_V3B_BOX_ASSET || aid == LEGACY_V5_BOX_ASSET) return false;
            std::string d = item->getDescription();
            LLStringUtil::trimHead(d);
            LLStringUtil::toLower(d);
            if (d.compare(0, KIT_V3_PREFIX.size(), KIT_V3_PREFIX) != 0) return false;
            return d.size() == KIT_V3_PREFIX.size() || !isalnum((unsigned char)d[KIT_V3_PREFIX.size()]);
        }
    };

    LLViewerInventoryItem* findKitIn(const LLUUID& folder, uuid_vec_t* unfinished)
    {
        LLInventoryModel::cat_array_t cats;
        LLInventoryModel::item_array_t items;
        RideKitItems match;
        gInventory.collectDescendentsIf(folder, cats, items, LLInventoryModel::EXCLUDE_TRASH, match);
        LLViewerInventoryItem* found = nullptr;
        for (const LLPointer<LLViewerInventoryItem>& p : items)
        {
            if (p.isNull()) continue;
            if (p->isFinished())
            {
                if (!found) found = p.get();
            }
            else if (unfinished)
            {
                unfinished->push_back(p->getUUID());
            }
        }
        return found;
    }

    LLViewerInventoryItem* findKit(uuid_vec_t* unfinished = nullptr)
    {
        return findKitIn(gInventory.getRootFolderID(), unfinished);
    }

    bool backgroundFetchIdle()
    {
        const LLInventoryModelBackgroundFetch& f = LLInventoryModelBackgroundFetch::instance();
        return f.inventoryFetchStarted() && !f.folderFetchActive() && f.isBulkFetchProcessingComplete();
    }

    LLUUID objectsFolder() { return gInventory.findUserDefinedCategoryUUIDForType(LLFolderType::FT_OBJECT); }

    std::vector<LLUUID> kitFolders()
    {
        std::vector<LLUUID> out;
        const LLUUID objects = objectsFolder();
        if (objects.isNull()) return out;
        LLInventoryModel::cat_array_t* cats = nullptr;
        LLInventoryModel::item_array_t* items = nullptr;
        gInventory.getDirectDescendentsOf(objects, cats, items);
        if (!cats) return out;
        for (const LLPointer<LLViewerInventoryCategory>& c : *cats)
        {
            if (c.notNull() && c->getName() == KIT_FOLDER) out.push_back(c->getUUID());
        }
        return out;
    }

    bool refetchFolder(const LLUUID& id, std::vector<LLUUID>& asked, const char*)
    {
        if (id.isNull()) return false;
        if (std::find(asked.begin(), asked.end(), id) != asked.end()) return true;
        LLViewerInventoryCategory* cat = gInventory.getCategory(id);
        if (!cat) return false;
        asked.push_back(id);
        cat->setVersion(LLViewerInventoryCategory::VERSION_UNKNOWN);
        cat->fetch();
        return true;
    }

    class RideKitSearch
    {
    public:
        RideKitSearch() : mState(std::make_shared<State>()), mObserver(new Observer(mState)) { gInventory.addObserver(mObserver); }
        ~RideKitSearch()
        {
            if (mState->mAlive)
            {
                gInventory.removeObserver(mObserver);
                delete mObserver;
            }
        }
        RideKitSearch(const RideKitSearch&) = delete;
        RideKitSearch& operator=(const RideKitSearch&) = delete;

        LLViewerInventoryItem* find() { return look(false); }
        LLViewerInventoryItem* findWhole() { return look(true); }
        void again() { mTurn += mAsked.size(); mAsked.clear(); }

    private:
        struct State { bool mDirty = true; bool mAlive = true; };
        class Observer : public LLInventoryObserver
        {
        public:
            explicit Observer(const std::shared_ptr<State>& s) : mState(s) {}
            ~Observer() override { mState->mAlive = false; }
            void changed(U32) override { mState->mDirty = true; }
        private:
            std::shared_ptr<State> mState;
        };

        bool usable(LLViewerInventoryItem* item) const
        {
            if (!item || !item->isFinished()) return false;
            RideKitItems match;
            if (!match(nullptr, item)) return false;
            const LLUUID trash = gInventory.findCategoryUUIDForType(LLFolderType::FT_TRASH);
            return trash.isNull() || !gInventory.isObjectDescendentOf(item->getUUID(), trash);
        }

        LLViewerInventoryItem* look(bool whole_now)
        {
            uuid_vec_t wanted;
            for (const LLUUID& f : kitFolders())
            {
                if (LLViewerInventoryItem* got = findKitIn(f, &wanted)) return got;
            }
            for (const LLUUID& id : mElsewhere)
            {
                LLViewerInventoryItem* got = gInventory.getItem(id);
                if (usable(got)) return got;
            }
            const S32 count = gInventory.getItemCount();
            const bool all = LLInventoryModelBackgroundFetch::instance().isEverythingFetched();
            const bool changed = !mState->mAlive || mState->mDirty || count != mCount || all != mAll;
            const F64 t = LLFrameTimer::getTotalSeconds();
            if (whole_now || (changed && (mWholeAt < 0.0 || t - mWholeAt >= 5.0)))
            {
                mWholeAt = t;
                mState->mDirty = false;
                mCount = count;
                mAll = all;
                mElsewhere.clear();
                if (LLViewerInventoryItem* got = findKit(&mElsewhere)) return got;
            }
            for (const LLUUID& id : mElsewhere)
            {
                if (std::find(wanted.begin(), wanted.end(), id) == wanted.end()) wanted.push_back(id);
            }
            for (size_t n = 0; n < wanted.size() && mAsked.size() < 4; ++n)
            {
                const LLUUID& id = wanted[(mTurn + n) % wanted.size()];
                if (std::find(mAsked.begin(), mAsked.end(), id) != mAsked.end()) continue;
                mAsked.push_back(id);
                LLInventoryModelBackgroundFetch::instance().start(id, false);
            }
            return nullptr;
        }

        std::shared_ptr<State> mState;
        Observer* mObserver;
        uuid_vec_t mAsked;
        uuid_vec_t mElsewhere;
        size_t mTurn = 0;
        S32 mCount = -1;
        bool mAll = false;
        F64 mWholeAt = -1.0;
    };

    void rezAt(LLViewerInventoryItem* item, const LLVector3& at)
    {
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn || !item) return;
        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_RezObject);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->addUUIDFast(_PREHASH_GroupID, FSCommon::getGroupForRezzing());
        msg->nextBlock("RezData");
        msg->addUUIDFast(_PREHASH_FromTaskID, LLUUID::null);
        msg->addU8Fast(_PREHASH_BypassRaycast, (U8)1);
        msg->addVector3Fast(_PREHASH_RayStart, at);
        msg->addVector3Fast(_PREHASH_RayEnd, at);
        msg->addUUIDFast(_PREHASH_RayTargetID, LLUUID::null);
        msg->addBOOLFast(_PREHASH_RayEndIsIntersection, true);
        msg->addBOOLFast(_PREHASH_RezSelected, false);
        msg->addBOOLFast(_PREHASH_RemoveItem, false);
        pack_permissions_slam(msg, item->getFlags(), item->getPermissions());
        msg->nextBlockFast(_PREHASH_InventoryData);
        item->packMessage(msg);
        msg->sendReliable(rgn->getHost());
        FSCommon::sObjectAddMsg = 0;
    }

    bool parseFloats(const std::string& s, F32 out[], size_t n)
    {
        std::vector<std::string> parts;
        LLStringUtil::getTokens(s, parts, ",");
        if (parts.size() != n) return false;
        for (size_t i = 0; i < n; ++i)
        {
            char* end = nullptr;
            const double v = strtod(parts[i].c_str(), &end);
            if (!end || *end != '\0' || !std::isfinite(v)) return false;
            out[i] = (F32)v;
        }
        return true;
    }

    std::vector<std::string> splitBars(const std::string& s)
    {
        std::vector<std::string> out;
        size_t at = 0;
        while (true)
        {
            const size_t bar = s.find('|', at);
            out.push_back(s.substr(at, bar == std::string::npos ? std::string::npos : bar - at));
            if (bar == std::string::npos) break;
            at = bar + 1;
        }
        return out;
    }
}

bool WolfCoasters::onObjectChat(const LLUUID& source, const LLUUID& owner, U8 chat_type, const std::string& text)
{
    if (text.compare(0, PREFIX.size(), PREFIX) != 0) return false;
    if (!onWolf() || chat_type != CHAT_TYPE_DIRECT) return false;
    if (source.isNull() || owner != gAgent.getID()) return false;
    if (text.size() > MAX_LINE) return true;
    if (WolfFloaterCoasters* f = LLFloaterReg::findTypedInstance<WolfFloaterCoasters>("wolf_coasters")) f->onBoxLine(source, text);
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════════════
// WolfRidePreview — interactive 3D turntable of the actual sculpted v2 ride vehicles
// ═══════════════════════════════════════════════════════════════════════════════════

WolfRidePreview::WolfRidePreview(const Params& p)
    : LLView(p)
{
    setKind(0);
    mTurn.reset();
}

void WolfRidePreview::setKind(S32 kind)
{
    mKind = llclamp(kind, 0, 2);
    if (mKind == 1) mMesh = &WolfRidePreviewData::STEEL_CAR;
    else if (mKind == 2) mMesh = &WolfRidePreviewData::SLIDE_TUBE;
    else mMesh = &WolfRidePreviewData::WOOD_CAR;
}

bool WolfRidePreview::handleMouseDown(S32 x, S32 y, MASK mask)
{
    mDragging = true;
    mLastX = x;
    gFocusMgr.setMouseCapture(this);
    return true;
}

bool WolfRidePreview::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (mDragging)
    {
        mDragging = false;
        gFocusMgr.setMouseCapture(nullptr);
        mTurn.reset();
    }
    return true;
}

void WolfRidePreview::onMouseCaptureLost()
{
    mDragging = false;
    mTurn.reset();
}

bool WolfRidePreview::handleHover(S32 x, S32 y, MASK mask)
{
    if (mDragging)
    {
        mYaw += (F32)(x - mLastX) * 0.014f;
        mLastX = x;
    }
    return LLView::handleHover(x, y, mask);
}

void WolfRidePreview::draw()
{
    const LLRect r = getLocalRect();
    LLLocalClipRect clip(r);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);

    // Dark Wolf studio backdrop gradient
    static const LLColor4 BG_TOP(0.085f, 0.105f, 0.145f, 1.f);
    static const LLColor4 BG_BOT(0.145f, 0.175f, 0.225f, 1.f);
    static const LLColor4 RIM(0.32f, 0.37f, 0.45f, 0.70f);
    static const LLColor4 CAPTION_COL(0.76f, 0.80f, 0.87f, 0.90f);

    gGL.begin(LLRender::TRIANGLES);
    gGL.color4fv(BG_TOP.mV); gGL.vertex2i(r.mLeft, r.mTop);
    gGL.color4fv(BG_BOT.mV); gGL.vertex2i(r.mLeft, r.mBottom);
    gGL.color4fv(BG_BOT.mV); gGL.vertex2i(r.mRight, r.mBottom);
    gGL.color4fv(BG_TOP.mV); gGL.vertex2i(r.mLeft, r.mTop);
    gGL.color4fv(BG_BOT.mV); gGL.vertex2i(r.mRight, r.mBottom);
    gGL.color4fv(BG_TOP.mV); gGL.vertex2i(r.mRight, r.mTop);
    gGL.end();

    if (mMesh && mMesh->nv > 0 && mMesh->nt > 0)
    {
        if (!mDragging)
        {
            mPhase += (F_TWO_PI / 18.f) * llmin(mTurn.getElapsedTimeF32(), 0.1f);
            mTurn.reset();
            if (mPhase > F_TWO_PI) mPhase -= F_TWO_PI;
        }
        const F32 yaw = mYaw + (mKind == 2 ? mPhase : 0.48f * sinf(mPhase));
        const F32 elev = (mKind == 2 ? 28.f : 18.f) * DEG_TO_RAD;
        const F32 ca = cosf(yaw), sa = sinf(yaw), ce = cosf(elev), se = sinf(elev);

        // Compute tight radius so vehicle fills turntable gracefully
        const F32 half_ext = (mKind == 2) ? 0.88f : 1.56f;
        const F32 px_per_m = 0.43f * (F32)llmin(r.getWidth(), r.getHeight()) / half_ext * (mKind == 2 ? 1.0f : 1.16f);
        const F32 cx = (F32)r.getCenterX();
        const F32 cy = (F32)r.getCenterY() + 6.f;

        mProj.resize(mMesh->nv);
        for (S32 i = 0; i < mMesh->nv; ++i)
        {
            const F32 vx = (F32)mMesh->v[i * 3] * 0.01f;
            const F32 vy = (F32)mMesh->v[i * 3 + 1] * 0.01f;
            const F32 vz = (F32)mMesh->v[i * 3 + 2] * 0.01f;
            const F32 x1 = vx * ca - vy * sa;
            const F32 y1 = vx * sa + vy * ca;
            const F32 y2 = y1 * ce - vz * se;
            const F32 z2 = y1 * se + vz * ce;
            mProj[i].set(cx + x1 * px_per_m, cy + z2 * px_per_m, y2);
        }

        mOrder.clear();
        mOrder.reserve(mMesh->nt);
        for (S32 i = 0; i < mMesh->nt; ++i)
        {
            const U16 a = mMesh->t[i * 4], b = mMesh->t[i * 4 + 1], c = mMesh->t[i * 4 + 2];
            const LLVector3 &pa = mProj[a], &pb = mProj[b], &pc = mProj[c];
            const F32 cross = (pb.mV[0] - pa.mV[0]) * (pc.mV[1] - pa.mV[1]) - (pc.mV[0] - pa.mV[0]) * (pb.mV[1] - pa.mV[1]);
            if (cross < 0.f) continue;
            mOrder.emplace_back(pa.mV[2] + pb.mV[2] + pc.mV[2], (U32)i);
        }
        std::sort(mOrder.begin(), mOrder.end(), [](const std::pair<F32, U32>& l, const std::pair<F32, U32>& rr) { return l.first > rr.first; });

        LLVector3 key(-0.45f, -0.55f, 0.72f); key.normalize();
        LLVector3 rim(0.60f, 0.40f, 0.35f); rim.normalize();
        gGL.begin(LLRender::TRIANGLES);
        for (const auto& o : mOrder)
        {
            const U32 i = o.second;
            const U16 a = mMesh->t[i * 4], b = mMesh->t[i * 4 + 1], c = mMesh->t[i * 4 + 2], g = mMesh->t[i * 4 + 3];
            const WolfRidePreviewData::RGB& rgb = mMesh->g[llmin<S32>(g, mMesh->ng - 1)];
            const LLVector3 &pa = mProj[a], &pb = mProj[b], &pc = mProj[c];
            LLVector3 n = (pb - pa) % (pc - pa);
            n.normalize();
            const F32 shade = llmin(1.18f, 0.38f + 0.62f * llmax(0.f, fabsf(n * key)) + 0.22f * llmax(0.f, n * rim));
            gGL.color4f(rgb.r * shade, rgb.g * shade, rgb.b * shade, 1.f);
            gGL.vertex2f(pa.mV[0], pa.mV[1]);
            gGL.vertex2f(pb.mV[0], pb.mV[1]);
            gGL.vertex2f(pc.mV[0], pc.mV[1]);
        }
        gGL.end();
    }

    // Subtle crisp frame outline
    gGL.begin(LLRender::LINES);
    gGL.color4fv(RIM.mV);
    gGL.vertex2i(r.mLeft, r.mBottom);   gGL.vertex2i(r.mRight, r.mBottom);
    gGL.vertex2i(r.mRight, r.mBottom);  gGL.vertex2i(r.mRight, r.mTop);
    gGL.vertex2i(r.mRight, r.mTop);     gGL.vertex2i(r.mLeft, r.mTop);
    gGL.vertex2i(r.mLeft, r.mTop);      gGL.vertex2i(r.mLeft, r.mBottom);
    gGL.end();

    const std::string caption = (mKind == 2) ? "Waterslide Tube • Drag to rotate"
                              : (mKind == 1) ? "Steel Aero Car • Drag to rotate"
                                             : "Wood Classic Car • Drag to rotate";
    LLFontGL::getFontSansSerifSmall()->renderUTF8(caption, 0, r.getCenterX(), r.mBottom + 10, CAPTION_COL, LLFontGL::HCENTER, LLFontGL::VCENTER);
    LLView::draw();
}

WolfFloaterCoasters::WolfFloaterCoasters(const LLSD& key) : LLFloater(key) {}

WolfFloaterCoasters::~WolfFloaterCoasters()
{
    if (mPreview && gFocusMgr.getMouseCapture() == mPreview) gFocusMgr.setMouseCapture(nullptr);
    if (WolfToolTunnel::instanceExists() && WolfToolTunnel::getInstance()->hostIs(this)) WolfToolTunnel::getInstance()->detach();
}

size_t WolfFloaterCoasters::minPoints() const { return isCoaster() ? 3u : 2u; }
bool WolfFloaterCoasters::isCoaster() const { return mKindIdx != 2; }

std::string WolfFloaterCoasters::kindWord() const
{
    if (mKindIdx == 1) return "steel";
    if (mKindIdx == 2) return "slide";
    return "wood";
}

std::string WolfFloaterCoasters::kindName() const
{
    if (mKindIdx == 1) return "steel roller coaster";
    if (mKindIdx == 2) return "waterslide";
    return "wooden roller coaster";
}

std::string WolfFloaterCoasters::heightWord() const
{
    if (mHeightIdx == 0) return "low";
    if (mHeightIdx == 2) return "high";
    return "med";
}

void WolfFloaterCoasters::selectKind(S32 idx)
{
    if (mBuilding) return;
    mKindIdx = llclamp(idx, 0, 2);
    if (mPreview) mPreview->setKind(mKindIdx);
    cancelClearConfirm();
    changed();
}

void WolfFloaterCoasters::selectHeight(S32 idx)
{
    if (mBuilding) return;
    mHeightIdx = llclamp(idx, 0, 2);
    cancelClearConfirm();
    changed();
}

std::string WolfFloaterCoasters::nextRideId() const
{
    const std::string prefix = isCoaster() ? "RC-" : "WS-";
    std::set<std::string> used;
    for (const RegionRide& r : mRegionRides)
    {
        if (!r.mRideId.empty())
        {
            std::string u = r.mRideId;
            LLStringUtil::toUpper(u);
            used.insert(u);
        }
    }
    for (S32 n = 1; n < 1000; ++n)
    {
        const std::string cand = prefix + llformat("%d", n);
        if (!used.count(cand)) return cand;
    }
    return prefix + "999";
}

void WolfFloaterCoasters::setConfirm(EConfirm c)
{
    mConfirm = c;
    if (mStartOverBtn) mStartOverBtn->setLabel(c == CONFIRM_START_OVER ? "Confirm Clear" : "Start Over");
    if (mClearOneBtn) mClearOneBtn->setLabel(c == CONFIRM_CLEAR_ONE ? "Confirm Remove" : "Remove Ride");
    if (mClearAllBtn) mClearAllBtn->setLabel(c == CONFIRM_CLEAR_ALL ? "Confirm All" : "Clear Coasters");
    if (mKeepBtn) mKeepBtn->setVisible(c != CONFIRM_NONE);
}

void WolfFloaterCoasters::cancelClearConfirm()
{
    if (mConfirm == CONFIRM_NONE) return;
    setConfirm(CONFIRM_NONE);
}

void WolfFloaterCoasters::scanRegionRides()
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return;
    WolfObjectProps* propsSvc = WolfObjectProps::getInstance();

    struct Bucket
    {
        std::string mRideId;
        S32 mLine = 0;
        std::string mKind;
        std::vector<LLUUID> mRoots;
    };
    std::map<std::string, Bucket> groups;

    for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
    {
        LLViewerObject* o = gObjectList.getObject(i);
        if (!o || o->isDead() || !o->isRoot() || o->getRegion() != rgn || !o->permYouOwner()) continue;
        const LLUUID oid = o->getID();
        if (oid == mBoxId || oid == mWaitFor) continue;

        propsSvc->want(o);
        const WolfObjectProps::Props* pr = propsSvc->get(oid);
        const std::string name = pr ? pr->mName : std::string();
        const std::string desc = pr ? pr->mDescription : std::string();
        const std::string hudText = o->mText.notNull() ? o->mText->getObjectText() : o->mHudText;

        bool matched = false;
        std::string key, rideId, kind;
        S32 line = 0;

        if (desc.compare(0, 9, "wolfride:") == 0)
        {
            const std::vector<std::string> dp = splitChar(desc, ':');
            if (dp.size() >= 5)
            {
                rideId = dp[1];
                line = atoi(dp[2].c_str());
                kind = dp[3];
                key = "id:" + rideId;
                matched = true;
            }
            else if (dp.size() >= 3)
            {
                line = atoi(dp[1].c_str());
                key = "line:" + dp[1];
                matched = true;
            }
        }
        if (!matched)
        {
            const std::string brId = extractBracketRideId(name);
            const std::string brTxt = brId.empty() ? extractBracketRideId(hudText) : brId;
            if (!brTxt.empty())
            {
                rideId = brTxt;
                key = "id:" + rideId;
                matched = true;
            }
            else
            {
                const LLUUID meshId = o->getVolume() ? o->getVolume()->getParams().getSculptID() : LLUUID::null;
                if (isWolfRideName(name) || isWolfRideText(hudText) || (meshId.notNull() && V2_ROOT_MESH_IDS.count(meshId)))
                {
                    key = "legacy:misc";
                    matched = true;
                }
            }
        }
        if (!matched) continue;
        if (kind.empty())
        {
            if (name.find("Steel") != std::string::npos || hudText.find("Steel") != std::string::npos) kind = "steel";
            else if (name.find("Waterslide") != std::string::npos || hudText.find("Waterslide") != std::string::npos || hudText.find("Splashdown") != std::string::npos) kind = "slide";
            else if (name.find("Wood") != std::string::npos || hudText.find("Wood") != std::string::npos) kind = "wood";
        }
        Bucket& b = groups[key];
        if (b.mRideId.empty() && !rideId.empty()) b.mRideId = rideId;
        if (b.mLine == 0 && line < 0) b.mLine = line;
        if (b.mKind.empty() && !kind.empty()) b.mKind = kind;
        b.mRoots.push_back(oid);
    }

    mRegionRides.clear();
    S32 legacyIdx = 0;
    for (auto& kv : groups)
    {
        RegionRide r;
        r.mKey = kv.first;
        r.mRideId = kv.second.mRideId;
        r.mLine = kv.second.mLine;
        r.mRoots = std::move(kv.second.mRoots);
        const std::string kindStr = friendlyKind(kv.second.mKind);
        if (!r.mRideId.empty())
        {
            r.mLabel = llformat("[%s] %s (%u)", r.mRideId.c_str(), kindStr.c_str(), (U32)r.mRoots.size());
        }
        else if (r.mKey == "legacy:misc")
        {
            r.mLabel = llformat("Legacy parts (%u)", (U32)r.mRoots.size());
        }
        else
        {
            ++legacyIdx;
            r.mLabel = llformat("Legacy #%d %s (%u)", legacyIdx, kindStr.c_str(), (U32)r.mRoots.size());
        }
        mRegionRides.push_back(std::move(r));
    }

    if (mRidesCombo)
    {
        mRidesCombo->removeall();
        bool foundSel = false;
        if (mRegionRides.empty())
        {
            mRidesCombo->add("No rides found here", "");
            mRidesCombo->setValue("");
            mSelectedRideKey.clear();
        }
        else
        {
            for (const RegionRide& r : mRegionRides)
            {
                mRidesCombo->add(r.mLabel, r.mKey);
                if (r.mKey == mSelectedRideKey) foundSel = true;
            }
            if (!foundSel) mSelectedRideKey = mRegionRides.front().mKey;
            mRidesCombo->setValue(mSelectedRideKey);
        }
    }
    if (mRidesCount)
    {
        const std::string cnt = mRegionRides.empty()
            ? "0 found"
            : llformat("%u ride%s", (U32)mRegionRides.size(), mRegionRides.size() == 1 ? "" : "s");
        setTextIfChanged(mRidesCount, cnt);
    }
}

const WolfFloaterCoasters::RegionRide* WolfFloaterCoasters::selectedRegionRide() const
{
    for (const RegionRide& r : mRegionRides)
    {
        if (r.mKey == mSelectedRideKey) return &r;
    }
    return mRegionRides.empty() ? nullptr : &mRegionRides.front();
}

void WolfFloaterCoasters::clearDerezCoro(std::vector<LLUUID> targets, LLUUID region_id)
{
    llcoro::suspendUntilTimeout(0.45f);
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || rgn->getRegionID() != region_id) return;
    std::vector<LLViewerObject*> remaining;
    for (const LLUUID& id : targets)
    {
        LLViewerObject* o = gObjectList.findObject(id);
        if (o && !o->isDead() && o->isRoot() && o->getRegion() == rgn && o->permYouOwner())
        {
            remaining.push_back(o);
        }
    }
    if (!remaining.empty()) deRezToTrash(remaining);
}

void WolfFloaterCoasters::executeClearRide(const RegionRide& r)
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return;
    const LLUUID rgnId = rgn->getRegionID();
    if (!r.mRideId.empty()) say("WRIDE_CLEAR|" + r.mRideId);
    if (r.mLine < 0) FSNearbyChat::sendChatFromViewerFinal("remove", "remove", CHAT_TYPE_NORMAL, false, r.mLine);
    std::vector<LLUUID> targets = r.mRoots;
    LLCoros::instance().launch("WolfCoastersClear", [targets, rgnId]() { clearDerezCoro(targets, rgnId); });
    setConfirm(CONFIRM_NONE);
    mLastRideScan = 0.0;
    setStatus("Removed " + r.mLabel + ".", false);
    updateControls();
}

void WolfFloaterCoasters::executeClearAllRides()
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return;
    const LLUUID rgnId = rgn->getRegionID();
    const size_t nGroups = mRegionRides.size();
    say("WRIDE_CLEAR|*");
    std::set<S32> lines;
    std::vector<LLUUID> targets;
    for (const RegionRide& r : mRegionRides)
    {
        if (r.mLine < 0) lines.insert(r.mLine);
        for (const LLUUID& id : r.mRoots) targets.push_back(id);
    }
    for (S32 ln : lines) FSNearbyChat::sendChatFromViewerFinal("remove", "remove", CHAT_TYPE_NORMAL, false, ln);
    LLCoros::instance().launch("WolfCoastersClear", [targets, rgnId]() { clearDerezCoro(targets, rgnId); });
    setConfirm(CONFIRM_NONE);
    mLastRideScan = 0.0;
    setStatus(nGroups ? llformat("Clearing %u ride group(s) on this region...", (U32)nGroups) : std::string("Sent clear signal to all coasters on this region."), false);
    updateControls();
}

void WolfFloaterCoasters::onClearOne()
{
    if (mBuilding) return;
    const RegionRide* r = selectedRegionRide();
    if (!r) return;
    if (mConfirm != CONFIRM_CLEAR_ONE)
    {
        setConfirm(CONFIRM_CLEAR_ONE);
        setStatus("Press Confirm Remove to delete " + r->mLabel + ", or Keep to cancel.", true);
        updateControls();
        return;
    }
    executeClearRide(*r);
}

void WolfFloaterCoasters::onClearAll()
{
    if (mBuilding) return;
    if (mConfirm != CONFIRM_CLEAR_ALL)
    {
        setConfirm(CONFIRM_CLEAR_ALL);
        setStatus("Press Confirm All to delete ALL of your coasters and waterslides on this region, or Keep to cancel.", true);
        updateControls();
        return;
    }
    executeClearAllRides();
}

bool WolfFloaterCoasters::postBuild()
{
    mPtsPill = getChild<LLTextBox>("coasters_pts_pill");
    mHint = getChild<LLTextBox>("coasters_hint");
    mKindBtn[0] = getChild<LLButton>("kind_wood");
    mKindBtn[1] = getChild<LLButton>("kind_steel");
    mKindBtn[2] = getChild<LLButton>("kind_slide");
    mHeightBtn[0] = getChild<LLButton>("height_low");
    mHeightBtn[1] = getChild<LLButton>("height_med");
    mHeightBtn[2] = getChild<LLButton>("height_high");
    mStatLen = getChild<LLTextBox>("stat_length");
    mStatDrop = getChild<LLTextBox>("stat_drop");
    mStatSup = getChild<LLTextBox>("stat_supports");
    mStatSpeed = getChild<LLTextBox>("stat_speed");
    mUndoBtn = getChild<LLButton>("coasters_undo");
    mExtendBtn = getChild<LLButton>("coasters_extend");
    mStartOverBtn = getChild<LLButton>("coasters_start_over");
    mKeepBtn = getChild<LLButton>("coasters_keep");
    mTopViewBtn = getChild<LLButton>("coasters_top_view");
    mPlanInfo = getChild<LLTextBox>("coasters_plan");
    mRidesCount = getChild<LLTextBox>("region_rides_count");
    mRidesCombo = getChild<LLComboBox>("region_rides_combo");
    mClearOneBtn = getChild<LLButton>("clear_one_btn");
    mClearAllBtn = getChild<LLButton>("clear_all_btn");
    mBuildBtn = getChild<LLButton>("coasters_build");
    mProgress = getChild<LLProgressBar>("coasters_progress");
    mStatus = getChild<LLTextBox>("coasters_status");

    if (LLPanel* holder = findChild<LLPanel>("preview_panel"))
    {
        WolfRidePreview::Params p;
        p.name = "ride_turntable_preview";
        p.rect = holder->getLocalRect();
        p.follows.flags = FOLLOWS_ALL;
        mPreview = LLUICtrlFactory::create<WolfRidePreview>(p);
        holder->addChild(mPreview);
    }

    for (S32 i = 0; i < 3; ++i)
    {
        mKindBtn[i]->setClickedCallback([this, i](LLUICtrl*, const LLSD&) { selectKind(i); });
        mHeightBtn[i]->setClickedCallback([this, i](LLUICtrl*, const LLSD&) { selectHeight(i); });
    }
    mUndoBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { cancelClearConfirm(); undoPoint(); });
    if (mExtendBtn) mExtendBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { cancelClearConfirm(); extendLoop(); });
    mStartOverBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { startOver(); });
    mKeepBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { cancelClearConfirm(); setStatus("Cancelled — nothing was removed.", false); updateControls(); });
    mTopViewBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { lookFromAbove(); });
    mBuildBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { cancelClearConfirm(); onBuild(); });
    if (mRidesCombo) mRidesCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) {
        mSelectedRideKey = mRidesCombo->getValue().asString();
        cancelClearConfirm();
        updateControls();
    });
    if (mClearOneBtn) mClearOneBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onClearOne(); });
    if (mClearAllBtn) mClearAllBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onClearAll(); });
    mProgress->setVisible(false);
    selectKind(0);
    selectHeight(1);
    return true;
}

void WolfFloaterCoasters::onOpen(const LLSD&)
{
    if (!onWolf())
    {
        LLNotificationsUtil::add("GenericAlertOK", LLSD().with("MESSAGE",
            std::string("Roller Coasters and Waterslides is for Wolf Territories regions.")));
        closeFloater();
        return;
    }
    for (const char* other : { "wolf_lifts", "wolf_tunnels", "wolf_terraform", "wolf_track" })
    {
        if (LLFloaterReg::instanceVisible(other))
        {
            LLFloaterReg::hideInstance(other);
            setStatus("The other ground-drawing window was closed so your clicks lay out the ride.", false);
        }
    }
    mStartPending = true;
    if (mBuilding) endBuilding(std::string(), false);
    mBoxRetryAt = 0.0;
    mBoxBackoff = 0.0;
    mBoxAlerted = false;
    if (!mOpenNote.empty())
    {
        setStatus(mOpenNote, false);
        mOpenNote.clear();
    }
    if (mClicks.size() >= minPoints()) changed();
    mLastRideScan = 0.0;
    scanRegionRides();
    updateControls();
}

void WolfFloaterCoasters::onClose(bool app_quitting)
{
    if (WolfToolTunnel::instanceExists() && WolfToolTunnel::getInstance()->hostIs(this)) WolfToolTunnel::getInstance()->detach();
    mPenWanted = false;
    if (app_quitting) return;
    if (mBox == BOX_READY && !mBuilding) say("WRIDE|" + mBox8 + "|bye");
    else if (mBox == BOX_FINDING && mWaitFor.notNull()) say("WRIDE|" + mWaitFor.asString().substr(0, 8) + "|bye");
    if (mBuilding)
    {
        endBuilding(std::string(), false);
        mClicks.clear();
        mPlanText.clear();
        mStatLenStr = mStatDropStr = mStatSupStr = mStatSpeedStr = "--";
        mOpenNote = "The window was closed while your ride was being built. The ride kit carries on by itself and tidies itself away when finished.";
    }
    cancelClearConfirm();
    stopBox();
    mPlan.clear();
    mPlanPending.clear();
    mPlanPendingReq = 0;
    mPlanOk = false;
    giveCameraBack();
}

bool WolfFloaterCoasters::routeEditing() const
{
    return getVisible() && !isMinimized() && onWolf() && !mBuilding;
}

void WolfFloaterCoasters::clickAt(F32 x, F32 y)
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || mBuilding) return;
    if (mRegionAt != rgn->getRegionID()) { mClicks.clear(); mRegionAt = rgn->getRegionID(); }
    const LLVector2 p(x, y);
    if (!mClicks.empty() && dist_vec(mClicks.back(), p) < SAME_CLICK_M) return;
    if (mClicks.size() >= MAX_POINTS)
    {
        setStatus("That is the most points one ride can have - drag a point to move it, or press Undo last point.", true);
        return;
    }
    mClicks.push_back(p);
    cancelClearConfirm();
    setStatus(std::string(), false);
    changed();
}

void WolfFloaterCoasters::moveClick(S32 k, F32 x, F32 y, bool)
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || mBuilding || k < 0 || (size_t)k >= mClicks.size()) return;
    const F32 w = rgn->getWidth();
    mClicks[k].set(llclamp(x, 0.f, w - 1.f), llclamp(y, 0.f, w - 1.f));
    cancelClearConfirm();
    changed();
}

void WolfFloaterCoasters::undoPoint()
{
    if (mClicks.empty() || mBuilding) return;
    mClicks.pop_back();
    setStatus(mClicks.empty() ? std::string("No points left - click on the ground to start.") : std::string("The last point was taken back."), false);
    changed();
}

void WolfFloaterCoasters::removeClick(S32 k)
{
    if (mBuilding || k < 0 || (size_t)k >= mClicks.size()) return;
    if (mClicks.size() <= minPoints())
    {
        setStatus(llformat("This ride needs at least %u points - drag them instead.", (U32)minPoints()), true);
        return;
    }
    mClicks.erase(mClicks.begin() + k);
    cancelClearConfirm();
    setStatus(llformat("Point %d was taken out.", k + 1), false);
    changed();
}

void WolfFloaterCoasters::extendLoop()
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || mBuilding || !isCoaster() || mClicks.size() < 3 || mClicks.size() + 3 > MAX_POINTS) return;
    const size_t ring_n = mClicks.size() <= 8 ? mClicks.size() : 6u;
    const size_t start = mClicks.size() - ring_n;
    F32 cx = 0.f, cy = 0.f;
    for (size_t i = start; i < mClicks.size(); ++i)
    {
        cx += mClicks[i].mV[0];
        cy += mClicks[i].mV[1];
    }
    cx /= (F32)ring_n;
    cy /= (F32)ring_n;
    const F32 min_m = 6.f;
    const F32 max_x = rgn->getWidth() - min_m;
    const F32 max_y = rgn->getWidth() - min_m;
    const F32 ang = 0.42f;
    const F32 ca = cosf(ang), sa = sinf(ang);
    const size_t round_idx = mClicks.size() / ring_n;
    F32 scale = (round_idx % 2 == 1) ? 1.18f : 0.84f;
    auto fits = [&](F32 sc) -> bool
    {
        for (size_t i = start; i < mClicks.size(); ++i)
        {
            const F32 dx = mClicks[i].mV[0] - cx;
            const F32 dy = mClicks[i].mV[1] - cy;
            const F32 nx = cx + (dx * ca - dy * sa) * sc;
            const F32 ny = cy + (dx * sa + dy * ca) * sc;
            if (nx < min_m || nx > max_x || ny < min_m || ny > max_y) return false;
        }
        return true;
    };
    if (!fits(scale)) scale = scale > 1.f ? 0.84f : 1.f;
    const F32 water_z = rgn->getWaterHeight();
    size_t added = 0;
    for (size_t i = 0; i < ring_n && mClicks.size() < MAX_POINTS; ++i)
    {
        const LLVector2& src = mClicks[start + i];
        const F32 dx = src.mV[0] - cx;
        const F32 dy = src.mV[1] - cy;
        F32 nx = llclamp(cx + (dx * ca - dy * sa) * scale, min_m, max_x);
        F32 ny = llclamp(cy + (dx * sa + dy * ca) * scale, min_m, max_y);
        if (water_z > rgn->getLand().resolveHeightRegion(nx, ny) + 0.2f)
        {
            // Nudge slightly toward the centroid if an extended loop point lands over water
            nx = llclamp(cx + (nx - cx) * 0.80f, min_m, max_x);
            ny = llclamp(cy + (ny - cy) * 0.80f, min_m, max_y);
        }
        const LLVector2 p(nx, ny);
        if (dist_vec(mClicks.back(), p) < 9.f) continue;
        mClicks.push_back(p);
        ++added;
    }
    if (added == 0)
    {
        setStatus("Could not add another circuit inside the region border - click a wider point instead.", true);
        return;
    }
    lookFromAbove();
    setStatus(llformat("Added another coaster circuit (%u points) — keep clicking or press + Extend Loop again.", (U32)mClicks.size()), false);
    changed();
}

void WolfFloaterCoasters::insertClickNear(F32 x, F32 y)
{
    if (mBuilding) return;
    if (mClicks.size() < 2) { clickAt(x, y); return; }
    if (mClicks.size() >= MAX_POINTS) { setStatus("That is the most points one ride can have.", true); return; }
    const size_t segs = (isCoaster() && mClicks.size() >= 3) ? mClicks.size() : mClicks.size() - 1;
    size_t best_idx = 1;
    F32 best_d = 1e9f;
    if (mPlanOk && !mPlanDirty && mPlan.size() >= 2)
    {
        size_t best_pi = 0;
        for (size_t i = 0; i + 1 < mPlan.size(); ++i)
        {
            const LLVector3& a = mPlan[i].mPos;
            const LLVector3& b = mPlan[i + 1].mPos;
            const F32 vx = b.mV[0] - a.mV[0], vy = b.mV[1] - a.mV[1];
            const F32 l2 = vx * vx + vy * vy;
            const F32 u = l2 > 1e-6f ? llclamp(((x - a.mV[0]) * vx + (y - a.mV[1]) * vy) / l2, 0.f, 1.f) : 0.f;
            const F32 dx = a.mV[0] + vx * u - x, dy = a.mV[1] + vy * u - y;
            const F32 d = sqrtf(dx * dx + dy * dy);
            if (d < best_d) { best_d = d; best_pi = i; }
        }
        if (best_d > 10.f) { setStatus("Ctrl+click on the track curve to insert a bend.", true); return; }
        std::vector<F32> cum;
        cum.reserve(segs + 1);
        cum.push_back(0.f);
        F32 tot = 0.f;
        for (size_t s = 0; s < segs; ++s)
        {
            tot += dist_vec(mClicks[s], mClicks[(s + 1) % mClicks.size()]);
            cum.push_back(tot);
        }
        const F32 target = ((F32)best_pi / (F32)(mPlan.size() - 1)) * tot;
        size_t span = 0;
        while (span + 1 < segs && cum[span + 1] < target) ++span;
        best_idx = (span + 1 == mClicks.size()) ? mClicks.size() : span + 1;
    }
    else
    {
        for (size_t s = 0; s < segs; ++s)
        {
            const LLVector2& a = mClicks[s];
            const LLVector2& b = mClicks[(s + 1) % mClicks.size()];
            const F32 vx = b.mV[0] - a.mV[0], vy = b.mV[1] - a.mV[1];
            const F32 l2 = vx * vx + vy * vy;
            const F32 u = l2 > 1e-6f ? llclamp(((x - a.mV[0]) * vx + (y - a.mV[1]) * vy) / l2, 0.f, 1.f) : 0.f;
            const F32 dx = a.mV[0] + vx * u - x, dy = a.mV[1] + vy * u - y;
            const F32 d = sqrtf(dx * dx + dy * dy);
            if (d < best_d)
            {
                best_d = d;
                best_idx = (s + 1 == mClicks.size()) ? mClicks.size() : s + 1;
            }
        }
        if (best_d > INSERT_NEAR_M) { setStatus("Ctrl+click on the route line to insert a bend.", true); return; }
    }
    mClicks.insert(mClicks.begin() + (ptrdiff_t)best_idx, LLVector2(x, y));
    cancelClearConfirm();
    setStatus("A bend was added - drag it where you want it.", false);
    changed();
}

void WolfFloaterCoasters::setStatus(const std::string& text, bool error)
{
    if (!mStatus) return;
    mStatus->setText(text);
    mStatus->setColor(LLUIColorTable::instance().getColor(error ? "AlertCautionTextColor" : "WolfHudKitText"));
}

void WolfFloaterCoasters::penStopped() { updateControls(); }

F32 WolfFloaterCoasters::planeHeight() const
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) return 0.f;
    if (!mClicks.empty()) return rgn->getLand().resolveHeightRegion(mClicks.back().mV[0], mClicks.back().mV[1]);
    return rgn->getPosRegionFromAgent(gAgent.getPositionAgent()).mV[VZ] - 1.f;
}

std::string WolfFloaterCoasters::noGroundText(bool underground) const
{
    return underground ? "Point at the ground inside this region."
                       : "Click on the ground of the region you are in - a ride stays inside one region.";
}

std::string WolfFloaterCoasters::escapeText() const
{
    return "You are laying out a ride. Backspace takes the last point back; closing the window stops.";
}

std::string WolfFloaterCoasters::markerLabel(size_t k) const
{
    if (!isCoaster())
    {
        if (k == 0) return "Top launch";
        if (mClicks.size() >= 2 && k + 1 == mClicks.size()) return "Splash pool";
        return llformat("Curve %u", (U32)k);
    }
    if (k == 0) return "Station";
    return llformat("Point %u", (U32)(k + 1));
}

std::string WolfFloaterCoasters::routeHint() const
{
    if (mBuilding) return "Building your " + kindName() + " - the parts are being put in place.";
    if (mClicks.empty())
        return isCoaster() ? "Click on the ground where the BOARDING STATION goes."
                           : "Click on the ground where the TOP LAUNCH tower goes.";
    if (mClicks.size() < minPoints())
        return isCoaster() ? llformat("Click %u more point(s) on the ground to close your coaster loop.", (U32)(minPoints() - mClicks.size()))
                           : "Now click where the bottom SPLASH POOL goes (or add curves first).";
    if (mBox == BOX_NONE && mBoxBackoff > 0.0)
        return LLFrameTimer::getElapsedSeconds() < mBoxRetryAt
            ? "Your ride kit is not ready yet. Wait a little, then move a point to try again."
            : "Move a point to try getting your ride kit ready again.";
    if (mBox != BOX_READY) return "Getting your ride kit ready...";
    if (mPlanDirty) return "Calculating banked 3D track and supports...";
    if (!mPlanOk) return "This route cannot be built yet - see below. Drag a point to adjust.";
    return "Press Build below. Drag a point to reshape; Ctrl+click on the line adds a bend.";
}

bool WolfFloaterCoasters::joinClicks() const
{
    return !(mPlanOk && !mPlanDirty && mPlan.size() >= 2);
}

void WolfFloaterCoasters::renderRouteExtras(LLViewerRegion* rgn)
{
    if (!rgn || !getVisible() || isMinimized() || rgn->getRegionID() != mRegionAt) return;
    auto A = [&](const LLVector3& p) { return rgn->getPosAgentFromRegion(p); };
    LLGLDepthTest depth(GL_FALSE);

    const bool hasSpline = mPlanOk && !mPlanDirty && mPlan.size() >= 2;
    if (!hasSpline)
    {
        if (isCoaster() && mClicks.size() >= 3)
        {
            const LLVector2& a = mClicks.back();
            const LLVector2& b = mClicks.front();
            const F32 za = rgn->getLand().resolveHeightRegion(a.mV[0], a.mV[1]) + 0.3f;
            const F32 zb = rgn->getLand().resolveHeightRegion(b.mV[0], b.mV[1]) + 0.3f;
            gGL.setLineWidth(2.f);
            gGL.begin(LLRender::LINES);
            gGL.color4fv(COL_CLOSE.mV);
            gGL.vertex3fv(A(LLVector3(a.mV[0], a.mV[1], za)).mV);
            gGL.vertex3fv(A(LLVector3(b.mV[0], b.mV[1], zb)).mV);
            gGL.end();
        }
        gGL.setLineWidth(1.f);
        return;
    }

    // Subtle ground-projection shadow directly underneath the smooth spline
    gGL.setLineWidth(1.5f);
    gGL.begin(LLRender::LINES);
    gGL.color4fv(COL_SHADOW.mV);
    for (size_t i = 1; i < mPlan.size(); ++i)
    {
        gGL.vertex3fv(A(LLVector3(mPlan[i - 1].mPos.mV[0], mPlan[i - 1].mPos.mV[1], mPlan[i - 1].mGround + 0.25f)).mV);
        gGL.vertex3fv(A(LLVector3(mPlan[i].mPos.mV[0], mPlan[i].mPos.mV[1], mPlan[i].mGround + 0.25f)).mV);
    }
    gGL.end();

    const LLColor4 trackCol = (kindWord() == "steel") ? COL_STEEL : (kindWord() == "slide" ? COL_SLIDE : COL_WOOD);
    gGL.setLineWidth(3.f);
    gGL.begin(LLRender::LINES);
    gGL.color4fv(trackCol.mV);
    for (size_t i = 1; i < mPlan.size(); ++i)
    {
        gGL.vertex3fv(A(mPlan[i - 1].mPos).mV);
        gGL.vertex3fv(A(mPlan[i].mPos).mV);
    }
    for (const Node& n : mPlan)
    {
        if (n.mKind == 0)
        {
            gGL.color4fv(COL_STATION.mV);
            gGL.vertex3fv(A(LLVector3(n.mPos.mV[0], n.mPos.mV[1], n.mGround)).mV);
            gGL.vertex3fv(A(n.mPos).mV);
            const F32 h = 3.2f;
            const LLVector3 c[4] = {
                LLVector3(n.mPos.mV[0] - h, n.mPos.mV[1] - h, n.mGround + 0.3f),
                LLVector3(n.mPos.mV[0] + h, n.mPos.mV[1] - h, n.mGround + 0.3f),
                LLVector3(n.mPos.mV[0] + h, n.mPos.mV[1] + h, n.mGround + 0.3f),
                LLVector3(n.mPos.mV[0] - h, n.mPos.mV[1] + h, n.mGround + 0.3f)
            };
            for (S32 e = 0; e < 4; ++e)
            {
                gGL.vertex3fv(A(c[e]).mV);
                gGL.vertex3fv(A(c[(e + 1) % 4]).mV);
            }
        }
        else if (n.mKind == 1)
        {
            gGL.color4fv(COL_SUPPORT.mV);
            gGL.vertex3fv(A(LLVector3(n.mPos.mV[0], n.mPos.mV[1], n.mGround)).mV);
            gGL.vertex3fv(A(n.mPos).mV);
        }
    }
    gGL.end();
    gGL.setLineWidth(1.f);
}

void WolfFloaterCoasters::changed()
{
    mPlanDirty = true;
    mPlanOk = false;
    mChangedAt = LLFrameTimer::getElapsedSeconds();
    if (mClicks.size() >= minPoints() && mBox == BOX_NONE) needBox();
    updateControls();
}

std::string WolfFloaterCoasters::pointsText() const
{
    std::string s;
    for (const LLVector2& p : mClicks)
    {
        if (!s.empty()) s += ";";
        s += llformat("%.1f,%.1f", p.mV[0], p.mV[1]);
    }
    return s;
}

void WolfFloaterCoasters::say(const std::string& text)
{
    if (text.size() > 254) { LL_WARNS("WolfCoasters") << "line too long for the box: " << text.size() << LL_ENDL; return; }
    FSNearbyChat::sendChatFromViewerFinal(text, text, CHAT_TYPE_NORMAL, false, VCH);
}

bool WolfFloaterCoasters::sendWithPoints(const std::string& head, const std::string& tail, const std::string& token)
{
    const std::string inline_msg = head + pointsText() + tail;
    if (inline_msg.size() <= 246)
    {
        say(inline_msg);
        return true;
    }
    std::vector<std::string> chunks;
    std::string cur;
    for (const LLVector2& p : mClicks)
    {
        const std::string item = llformat("%.1f,%.1f", p.mV[0], p.mV[1]);
        if (!cur.empty() && cur.size() + 1 + item.size() > 190)
        {
            chunks.push_back(std::move(cur));
            cur = item;
        }
        else
        {
            if (!cur.empty()) cur += ";";
            cur += item;
        }
    }
    if (!cur.empty()) chunks.push_back(std::move(cur));
    if (chunks.size() > 64)
    {
        LL_WARNS("WolfCoasters") << "too many waypoint chunks: " << chunks.size() << LL_ENDL;
        return false;
    }
    const U32 total = (U32)chunks.size();
    for (size_t i = 0; i < chunks.size(); ++i)
    {
        say("WRIDE|" + mBox8 + "|wpts|" + token + "|" + llformat("%u|%u|", (U32)i, total) + chunks[i]);
    }
    say(head + "@" + token + tail);
    return true;
}

void WolfFloaterCoasters::sendPlan()
{
    mPlanDirty = false;
    if (mClicks.size() < minPoints() || mBox != BOX_READY) return;
    ++mPlanReq;
    sendWithPoints("WRIDE|" + mBox8 + "|plan|" + llformat("%d", mPlanReq) + "|" + kindWord() + "|" + heightWord() + "|",
                   std::string(), llformat("%d", mPlanReq));
}

void WolfFloaterCoasters::onBuild()
{
    if (mBuilding || !mPlanOk || mPlanDirty || mBox != BOX_READY || mClicks.size() < minPoints()) return;
    const std::string rideId = nextRideId();
    if (!sendWithPoints("WRIDE|" + mBox8 + "|build|" + kindWord() + "|" + heightWord() + "|", "|" + rideId, "B"))
    {
        setStatus("This layout has too many waypoints to send in one batch - remove a few points and try again.", true);
        return;
    }
    mBuilding = true;
    mBuildNewsAt = LLFrameTimer::getElapsedSeconds();
    mQuietSaid = false;
    mProgress->setValue(0.f);
    mProgress->setVisible(true);
    setStatus("Building [" + rideId + "] " + kindName() + " - the parts are being put in place.", false);
    updateControls();
}

void WolfFloaterCoasters::startOver()
{
    if (mBuilding) return;
    if (mClicks.size() >= 2 && mConfirm != CONFIRM_START_OVER)
    {
        setConfirm(CONFIRM_START_OVER);
        setStatus("Press Confirm Clear to remove all waypoints, or Keep to continue editing.", true);
        updateControls();
        return;
    }
    cancelClearConfirm();
    mClicks.clear();
    mPlan.clear();
    mPlanPending.clear();
    mPlanPendingReq = 0;
    mPlanOk = false;
    mPlanText.clear();
    mStatLenStr = mStatDropStr = mStatSupStr = mStatSpeedStr = "--";
    setStatus(isCoaster() ? "Click where the boarding station goes." : "Click where the top launch tower goes.", false);
    changed();
}

void WolfFloaterCoasters::onBoxLine(const LLUUID& source, const std::string& text)
{
    const std::vector<std::string> f = splitBars(text);
    if (f.size() < 3) return;
    const std::string& what = f[1];
    if (what == "hi")
    {
        if (mBox == BOX_READY || f.size() < 4) return;
        LLUUID id;
        if (!LLUUID::validate(f[2]) || !id.set(f[2]) || id != source) return;
        if (mWaitFor.notNull() && id != mWaitFor) return;
        if (f.size() < 8 || f[4] != "v3" || f[5] != "v4" || f[6] != "v5" || f[7] != "v6")
        {
            say("WRIDE|" + f[2].substr(0, 8) + "|bye");
            return;
        }
        if (f[3] != "0")
        {
            if (mBox == BOX_FINDING) mBusyKitSeen = true;
            return;
        }
        mBox = BOX_READY;
        mBoxId = id;
        mBox8 = f[2].substr(0, 8);
        mBoxBackoff = 0.0;
        mBoxRetryAt = 0.0;
        mBoxAlerted = false;
        setStatus(std::string(), false);
        sendPlan();
        updateControls();
        return;
    }
    if (mBox != BOX_READY || source != mBoxId || f[2] != mBox8) return;
    if (what == "planpts" && f.size() >= 7)
    {
        const S32 req = atoi(f[3].c_str());
        if (req != mPlanReq || mPlanDirty) return;
        const S32 chunkIdx = atoi(f[4].c_str());
        if (mPlanPendingReq != req || chunkIdx == 0)
        {
            mPlanPendingReq = req;
            mPlanPending.clear();
        }
        std::vector<std::string> nodes;
        LLStringUtil::getTokens(f[6], nodes, ";");
        for (const std::string& s : nodes)
        {
            F32 v[5];
            if (!parseFloats(s, v, 5)) continue;
            Node nd;
            nd.mPos.set(v[0], v[1], v[2]);
            nd.mGround = v[3];
            nd.mKind = ll_round(v[4]);
            mPlanPending.push_back(nd);
        }
        return;
    }
    if (what == "plan" && f.size() >= 6)
    {
        const S32 req = atoi(f[3].c_str());
        if (req != mPlanReq || mPlanDirty) return;
        mPlan.clear();
        if (f[4] == "ok" && f.size() >= 9)
        {
            if (mPlanPendingReq == req && mPlanPending.size() >= 2)
            {
                mPlan.swap(mPlanPending);
                mPlanPending.clear();
                mPlanPendingReq = 0;
            }
            else
            {
                std::vector<std::string> nodes;
                LLStringUtil::getTokens(f[8], nodes, ";");
                for (const std::string& s : nodes)
                {
                    F32 v[5];
                    if (!parseFloats(s, v, 5)) { mPlan.clear(); break; }
                    Node nd;
                    nd.mPos.set(v[0], v[1], v[2]);
                    nd.mGround = v[3];
                    nd.mKind = ll_round(v[4]);
                    mPlan.push_back(nd);
                }
            }
            mPlanOk = mPlan.size() >= 2;
            const S32 sups = atoi(f[6].c_str()), drop = atoi(f[7].c_str());
            mStatLenStr = f[5] + " m";
            mStatDropStr = llformat("%d m", drop);
            mStatSupStr = llformat("%d", sups);
            const F32 v_cap = (mKindIdx == 1) ? 23.0f : (mKindIdx == 2 ? 13.5f : 18.0f);
            const F32 v_est = llmin(v_cap, sqrtf(2.f * 9.81f * llmax(1.f, (F32)drop)) * 0.85f);
            mStatSpeedStr = llformat("%.0f km/h", v_est * 3.6f);
            mPlanText = (f.size() >= 10 && !f[9].empty()) ? f[9] : std::string("Ready to build! Drag any waypoint to refine the curve.");
            mPlanInfo->setColor(LLUIColorTable::instance().getColor("WolfHudKitTextDim"));
        }
        else
        {
            mPlanOk = false;
            mStatLenStr = mStatDropStr = mStatSupStr = mStatSpeedStr = "--";
            mPlanText = f[5].empty() ? std::string("This route cannot be built.") : f[5];
            mPlanInfo->setColor(LLUIColorTable::instance().getColor("AlertCautionTextColor"));
        }
        updateControls();
        return;
    }
    if (what == "step" && f.size() >= 5)
    {
        const F32 placed = (F32)atoi(f[3].c_str()), total = (F32)llmax(1, atoi(f[4].c_str()));
        mProgress->setValue(100.f * placed / total);
        mBuildNewsAt = LLFrameTimer::getElapsedSeconds();
        mQuietSaid = false;
        setStatus(llformat("Building: %d of %d parts in place.", (S32)placed, (S32)total), false);
        return;
    }
    if (what == "built" || what == "fail")
    {
        const std::string said = f.size() >= 4 ? f[3] : std::string();
        mBuilding = false;
        mProgress->setVisible(false);
        if (what == "built")
        {
            mBox = BOX_NONE;
            mBoxId.setNull();
            mWaitFor.setNull();
            mClicks.clear();
            mPlan.clear();
            mPlanOk = false;
            mPlanText.clear();
            mStatLenStr = mStatDropStr = mStatSupStr = mStatSpeedStr = "--";
            setStatus("Built! " + said, false);
        }
        else
        {
            setStatus("The ride was not built: " + said, true);
            LLNotificationsUtil::add("GenericAlertOK", LLSD().with("MESSAGE", "The ride was not built.\n\n" + said));
            changed();
        }
        updateControls();
    }
}

void WolfFloaterCoasters::needBox()
{
    if (mBoxCoroRunning || mBox != BOX_NONE) return;
    if (LLFrameTimer::getElapsedSeconds() < mBoxRetryAt) return;
    mBox = BOX_FINDING;
    mBoxCoroRunning = true;
    mBusyKitSeen = false;
    mWaitFor.setNull();
    LLHandle<LLFloater> h = getHandle();
    const U32 gen = mBoxGen;
    LLCoros::instance().launch("WolfCoastersBox", [h, gen]() { boxCoro(h, gen); });
}

void WolfFloaterCoasters::stopBox()
{
    ++mBoxGen;
    mBoxCoroRunning = false;
    mBox = BOX_NONE;
    mBoxId.setNull();
    mWaitFor.setNull();
}

void WolfFloaterCoasters::boxFailed(const std::string& why)
{
    mBox = BOX_NONE;
    setStatus(why, true);
    mBoxBackoff = mBoxBackoff <= 0.0 ? BOX_RETRY_FIRST_S : llmin(mBoxBackoff * 2.0, BOX_RETRY_MAX_S);
    mBoxRetryAt = LLFrameTimer::getElapsedSeconds() + mBoxBackoff;
    if (!mBoxAlerted)
    {
        mBoxAlerted = true;
        LLNotificationsUtil::add("GenericAlertOK", LLSD().with("MESSAGE", why));
    }
    updateControls();
}

void WolfFloaterCoasters::endBuilding(const std::string& why, bool error)
{
    mBuilding = false;
    if (mProgress) mProgress->setVisible(false);
    stopBox();
    mPlan.clear();
    mPlanOk = false;
    if (!why.empty()) setStatus(why, error);
    updateControls();
}

void WolfFloaterCoasters::boxCoro(LLHandle<LLFloater> h, U32 gen)
{
    auto self = [&h, gen]() -> WolfFloaterCoasters*
    {
        WolfFloaterCoasters* f = dynamic_cast<WolfFloaterCoasters*>(h.get());
        return f && f->mBoxGen == gen ? f : nullptr;
    };
    auto done = [&self]() { if (WolfFloaterCoasters* f = self()) f->mBoxCoroRunning = false; };
    if (WolfFloaterCoasters* f = self()) f->say("WRIDE|*|hello");
    llcoro::suspendUntilTimeout(2.5f);
    WolfFloaterCoasters* f = self();
    if (!f) return;
    if (f->mBox == BOX_READY || !f->getVisible()) { done(); return; }
    if (f->mBusyKitSeen)
    {
        f->mBoxCoroRunning = false;
        f->boxFailed("Your ride kit is still building your last ride. Wait until it finishes.");
        return;
    }
    RideKitSearch search;
    LLViewerInventoryItem* kit = search.find();
    if (!kit)
    {
        std::vector<LLUUID> asked;
        f->setStatus("Looking for your ride kit in your inventory...", false);
        for (const LLUUID& k : kitFolders()) refetchFolder(k, asked, "kit");
        for (S32 i = 0; i < 66 && !kit; ++i)
        {
            const bool loaded = LLInventoryModelBackgroundFetch::instance().isEverythingFetched();
            if ((loaded || backgroundFetchIdle()) && i >= 6) break;
            llcoro::suspendUntilTimeout(1.f);
            if (!self()) return;
            for (const LLUUID& k : kitFolders()) refetchFolder(k, asked, "kit");
            if (i % 5 == 4) search.again();
            kit = search.find();
        }
        if (!kit) kit = search.findWhole();
        f = self();
        if (!f) return;
        if (!kit)
        {
            if (!onWolf())
            {
                f->mBoxCoroRunning = false;
                f->boxFailed("Roller Coasters and Waterslides works on Wolf Territories regions only.");
                return;
            }
            f->setStatus("Getting your free ride kit (Objects > Roller Coasters and Waterslides)...", false);
            const std::string body(GIVE_BODY);
            LLSD result = WolfCaves::serviceRequest(GIVE_URL, &body, GIVE_TIMEOUT_S);
            LLSD reply;
            std::string transport;
            const S32 status = WolfCaves::serviceReply(result, reply, transport);
            f = self();
            if (!f) return;
            if (status != 200 || !reply.isMap() || !reply["success"].asBoolean())
            {
                std::string why = reply.isMap() && reply.has("error") ? reply["error"].asString()
                    : (transport.empty() ? llformat("the grid answered HTTP %d", status) : transport);
                f->mBoxCoroRunning = false;
                f->boxFailed("The ride kit could not be fetched: " + why);
                return;
            }
            const bool have = reply["have"].asBoolean();
            const LLUUID folder = reply["folderId"].asUUID();
            const LLUUID item_id = reply["given"].isMap() ? reply["given"]["item"].asUUID() : LLUUID::null;
            bool objects_asked = false;
            for (S32 i = 0; i < GIVE_WAIT_S && !kit; ++i)
            {
                if (i % 5 == 4) { asked.clear(); search.again(); }
                if (!objects_asked && (have || folder.isNull() || !gInventory.getCategory(folder)))
                    objects_asked = refetchFolder(objectsFolder(), asked, "Objects");
                if (folder.notNull()) refetchFolder(folder, asked, "kit");
                for (const LLUUID& k : kitFolders()) refetchFolder(k, asked, "kit");
                llcoro::suspendUntilTimeout(1.f);
                if (!self()) return;
                kit = item_id.notNull() ? gInventory.getItem(item_id) : nullptr;
                if (kit && !kit->isFinished()) kit = nullptr;
                if (!kit) kit = search.find();
            }
            f = self();
            if (!f) return;
            if (!kit) kit = search.findWhole();
            if (!kit)
            {
                f->mBoxCoroRunning = false;
                f->boxFailed("Your ride kit is in Objects > Roller Coasters and Waterslides, but this viewer could not see it yet. Drag it onto the ground beside you, or reopen this window.");
                return;
            }
        }
    }
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn) { f->mBoxCoroRunning = false; f->boxFailed("You are not in a region just now."); return; }
    const LLUUID region = rgn->getRegionID();
    LLVector3 at = rgn->getPosRegionFromAgent(gAgent.getPositionAgent()) + LLVector3(gAgent.getAtAxis().mV[VX], gAgent.getAtAxis().mV[VY], 0.f) * 1.5f;
    at.mV[VZ] = rgn->getLand().resolveHeightRegion(at.mV[VX], at.mV[VY]) + 0.3f;
    std::set<LLUUID> before;
    for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
    {
        LLViewerObject* o = gObjectList.getObject(i);
        if (o && !o->isDead() && o->isRoot()) before.insert(o->getID());
    }
    f->setStatus("Putting your ride kit down beside you...", false);
    rezAt(kit, at);
    for (S32 t = 0; t < 40; ++t)
    {
        llcoro::suspendUntilTimeout(0.5f);
        f = self();
        if (!f) return;
        if (!gAgent.getRegion() || gAgent.getRegion()->getRegionID() != region)
        {
            f->mBoxCoroRunning = false;
            f->boxFailed("You left the region while the ride kit was being put down.");
            return;
        }
        if (f->mWaitFor.isNull())
        {
            for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
            {
                LLViewerObject* o = gObjectList.getObject(i);
                if (!o || o->isDead() || !o->isRoot() || before.count(o->getID()) || o->getRegion() != gAgent.getRegion()) continue;
                if (dist_vec(o->getPositionRegion(), at) > 3.f) continue;
                f->mWaitFor = o->getID();
                break;
            }
        }
        if (f->mWaitFor.notNull() && t % 4 == 0) f->say("WRIDE|*|hello");
        if (f->mBox == BOX_READY) { f->mBoxCoroRunning = false; return; }
    }
    f->mBoxCoroRunning = false;
    if (f->mBox != BOX_READY)
    {
        f->boxFailed(f->mWaitFor.isNull()
            ? "The region did not put your ride kit down. Check that you may build here (About Land > Options)."
            : "Your ride kit was put down but did not answer. Check that scripts may run here.");
    }
}

void WolfFloaterCoasters::lookFromAbove()
{
    LLViewerRegion* rgn = gAgent.getRegion();
    if (!rgn || LLApp::isExiting()) return;
    if (gAgentCamera.cameraMouselook()) gAgentCamera.changeCameraToDefault();
    if (!mCamSaved)
    {
        mCamSaved = true;
        mCamWasOnAvatar = gAgentCamera.getFocusOnAvatar();
        mCamPos = gAgentCamera.getCameraPositionGlobal();
        mCamFocus = gAgentCamera.getFocusTargetGlobal();
    }
    LLVector2 c;
    F32 span = 0.f;
    if (!mClicks.empty())
    {
        LLVector2 lo = mClicks[0], hi = mClicks[0];
        for (const LLVector2& p : mClicks)
        {
            lo.set(llmin(lo.mV[0], p.mV[0]), llmin(lo.mV[1], p.mV[1]));
            hi.set(llmax(hi.mV[0], p.mV[0]), llmax(hi.mV[1], p.mV[1]));
        }
        c = (lo + hi) * 0.5f;
        span = llmax(hi.mV[0] - lo.mV[0], hi.mV[1] - lo.mV[1]);
    }
    else
    {
        const LLVector3 me = rgn->getPosRegionFromAgent(gAgent.getPositionAgent());
        c.set(me.mV[VX], me.mV[VY]);
    }
    const F32 g = rgn->getLand().resolveHeightRegion(c.mV[0], c.mV[1]);
    const F32 half = llmax(0.05f, tanf(LLViewerCamera::getInstance()->getView() * 0.5f));
    const F32 reach = llmax(rgn->getWidth() * 1.15f, WolfAdaptiveDrawDistance::userDrawDistance() * 0.85f);
    const F32 h = llmin(reach, llmax(TOP_VIEW_M, 0.6f * span / half));
    const LLVector3d focus = rgn->getPosGlobalFromRegion(LLVector3(c.mV[0], c.mV[1], g));
    const LLVector3d cam = focus + LLVector3d(0.0, -(F64)(h * TOP_VIEW_TILT), (F64)h);
    gAgentCamera.setFocusOnAvatar(false, false);
    gAgentCamera.setCameraPosAndFocusGlobal(cam, focus, LLUUID::null);
    mCamFocusSet = focus;
}

void WolfFloaterCoasters::giveCameraBack()
{
    if (!mCamSaved) return;
    mCamSaved = false;
    const bool still_ours = !gAgentCamera.getFocusOnAvatar() && (gAgentCamera.getFocusTargetGlobal() - mCamFocusSet).magVecSquared() < 0.01;
    if (!still_ours) return;
    if (mCamWasOnAvatar) gAgentCamera.setFocusOnAvatar(true, true, false);
    else gAgentCamera.setCameraPosAndFocusGlobal(mCamPos, mCamFocus, LLUUID::null);
}

bool WolfFloaterCoasters::penAllowed() const
{
    if (!mPenWanted || mBuilding || !getVisible() || isMinimized() || !onWolf() || LLApp::isExiting()) return false;
    if (LLFloaterReg::instanceVisible("wolf_lifts") || LLFloaterReg::instanceVisible("wolf_tunnels")
        || LLFloaterReg::instanceVisible("wolf_terraform") || LLFloaterReg::instanceVisible("wolf_track")) return false;
    return gAgent.getRegion() != nullptr;
}

void WolfFloaterCoasters::keepPen()
{
    if (!WolfToolTunnel::instanceExists() && !mPenWanted) return;
    WolfToolTunnel* t = WolfToolTunnel::getInstance();
    if (!penAllowed())
    {
        if (t->pen() != WolfToolTunnel::PEN_NONE && t->hostIs(this)) t->cancel();
        return;
    }
    if (t->current()) return;
    if (gFloaterTools && gFloaterTools->getVisible()) return;
    if (LLToolMgr::getInstance()->usingTransientTool() || gFocusMgr.getMouseCapture() || gAgentCamera.cameraMouselook()) return;
    t->begin(getHandle(), WolfToolTunnel::PEN_ROUTE);
}

void WolfFloaterCoasters::draw()
{
    if (mStartPending && !LLApp::isExiting())
    {
        mStartPending = false;
        if (gFloaterTools && gFloaterTools->getVisible())
        {
            gFloaterTools->closeFloater();
            setStatus("The Build window was closed so that your clicks lay out the ride.", false);
        }
        lookFromAbove();
        mPenWanted = true;
    }
    LLViewerRegion* rgn = gAgent.getRegion();
    if (rgn && rgn->getRegionID() != mRegionAt)
    {
        const bool was_building = mBuilding;
        if (mBuilding) endBuilding(std::string(), false);
        if (was_building) setStatus("You left the region while your ride was being built. It carries on by itself.", true);
        else if (!mClicks.empty() && mRegionAt.notNull()) setStatus("You are on another region now: the drawing was put away.", true);
        mRegionAt = rgn->getRegionID();
        mClicks.clear();
        mPlan.clear();
        mPlanPending.clear();
        mPlanPendingReq = 0;
        mPlanOk = false;
        mLastRideScan = 0.0;
        stopBox();
        changed();
    }
    const F64 now = LLFrameTimer::getElapsedSeconds();
    if (now - mLastRideScan >= 1.0)
    {
        mLastRideScan = now;
        scanRegionRides();
    }
    if (mPlanDirty && mBox == BOX_READY && now - mChangedAt >= PLAN_WAIT_S) sendPlan();
    if (mBuilding && now - mBuildNewsAt > BUILD_GIVE_UP_S)
    {
        endBuilding("Nothing has been heard from your ride kit for 2 minutes, so this window stopped waiting.", true);
        changed();
    }
    else if (mBuilding && now - mBuildNewsAt > BUILD_QUIET_S && !mQuietSaid)
    {
        mQuietSaid = true;
        setStatus("The ride kit has not said anything for a minute. Come back near it if you left.", true);
    }
    updateControls();
    keepPen();
    LLFloater::draw();
}

void WolfFloaterCoasters::setTextIfChanged(LLTextBox* box, const std::string& text)
{
    if (box && box->getText() != text) box->setText(text);
}

void WolfFloaterCoasters::updateControls()
{
    if (!mHint) return;
    setTextIfChanged(mHint, onWolf() ? routeHint() : std::string("Roller Coasters and Waterslides works on Wolf Territories regions only."));
    if (mPtsPill)
    {
        const std::string rid = nextRideId();
        const std::string pill = mPlanOk && !mPlanDirty && mBox == BOX_READY
            ? llformat("Ready • %s", rid.c_str())
            : llformat("%u pts • %s", (U32)mClicks.size(), rid.c_str());
        setTextIfChanged(mPtsPill, pill);
    }
    for (S32 i = 0; i < 3; ++i)
    {
        if (mKindBtn[i])
        {
            mKindBtn[i]->setEnabled(!mBuilding);
            mKindBtn[i]->setToggleState(i == mKindIdx);
        }
        if (mHeightBtn[i])
        {
            mHeightBtn[i]->setEnabled(!mBuilding);
            mHeightBtn[i]->setToggleState(i == mHeightIdx);
        }
    }
    mUndoBtn->setEnabled(!mBuilding && !mClicks.empty());
    if (mExtendBtn) mExtendBtn->setEnabled(!mBuilding && isCoaster() && mClicks.size() >= 3 && mClicks.size() + 3 <= MAX_POINTS);
    mStartOverBtn->setEnabled(!mBuilding && !mClicks.empty());
    if (mRidesCombo) mRidesCombo->setEnabled(!mBuilding && !mRegionRides.empty());
    if (mClearOneBtn) mClearOneBtn->setEnabled(!mBuilding && !mRegionRides.empty());
    if (mClearAllBtn) mClearAllBtn->setEnabled(!mBuilding && onWolf());
    if (mKeepBtn) mKeepBtn->setVisible(mConfirm != CONFIRM_NONE && !mBuilding);
    mBuildBtn->setEnabled(!mBuilding && mPlanOk && !mPlanDirty && mBox == BOX_READY && mClicks.size() >= minPoints());
    const bool showStats = mClicks.size() >= minPoints() && !mPlanDirty && mBox == BOX_READY;
    setTextIfChanged(mStatLen, showStats ? mStatLenStr : std::string("--"));
    setTextIfChanged(mStatDrop, showStats ? mStatDropStr : std::string("--"));
    setTextIfChanged(mStatSup, showStats ? mStatSupStr : std::string("--"));
    setTextIfChanged(mStatSpeed, showStats ? mStatSpeedStr : std::string("--"));
    std::string info;
    if (showStats) info = mPlanText;
    setTextIfChanged(mPlanInfo, info);
}
