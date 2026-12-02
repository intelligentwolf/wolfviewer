/**
 * @file wolfgamessetup.cpp
 * @brief WolfViewer: Rez / deliver Wolf Board Games Table and Wolf Retro Arcade Cabinet.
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

#include "wolfgamessetup.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <set>
#include <vector>

#include "fscommon.h"
#include "llagent.h"
#include "llbutton.h"
#include "llcombobox.h"
#include "llcoros.h"
#include "lleventcoro.h"
#include "llfloaterreg.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "llinventorymodelbackgroundfetch.h"
#include "llinventoryobserver.h"
#include "llsurface.h"
#include "lltextbox.h"
#include "lltexteditor.h"
#include "lltooldraganddrop.h"
#include "llviewerinventory.h"
#include "llviewerobjectlist.h"
#include "llviewerparcelmgr.h"
#include "llviewerregion.h"
#include "llvoavatarself.h"
#include "message.h"
#include "wolfcave.h"
#include "wolfgrid.h"
#include "wolfobjectprops.h"

namespace
{
    const char* GIVE_URLS[] = {
        "https://wolf-grid.com/wolfstorm/php/wolfgames_give.php",
        "https://wolfstorm.app/php/wolfgames_give.php"
    };
    constexpr F32 GIVE_TIMEOUT_S = 30.f;
    constexpr S32 GIVE_WAIT_S = 30;
    constexpr S32 APPEAR_TRIES = 40;
    constexpr S32 SETTLE_TRIES = 4;
    constexpr F32 FOUND_XY_M = 2.8f;
    constexpr F32 SAME_SPOT_M = 3.0f;
    constexpr F32 EDGE_M = 2.5f;
    constexpr U8 UPD_GROUP_POS_ROT = 0x0B;

    // Source: region-terrain-work/wolf-games-2026-12-02/out/delivery.json
    struct Piece
    {
        const char* key;
        const char* name;
        const char* asset;
        const char* prefix;
        F32 ahead;
        F32 rootZ;
        const char* what;
    };
    const Piece PIECES[] = {
        { "ludo_table",      "Wolf Ludo Table",             "40f6b4f7-24ae-4b0e-bec4-42cb0c91fa63", "wolf-games-ludo",      2.6f, 0.78f, "Ludo Table" },
        { "wordtiles_table", "Wolf Word Tiles Table",       "279722b6-6ceb-4cfd-9b1a-e757ab167fc1", "wolf-games-wordtiles", 2.6f, 0.78f, "Word Tiles Table" },
        { "solitaire_table", "Wolf Solitaire Table",        "862a132d-183f-4b65-9664-ae5e2de0c04a", "wolf-games-solitaire", 2.6f, 0.78f, "Solitaire Table" },
        { "marble_table",    "Wolf Marble Solitaire Table", "79ef8c9a-2c02-493b-974d-f107950c15e7", "wolf-games-marble",    2.6f, 0.78f, "Marble Solitaire Table" },
        { "pinball_machine", "Wolf Pinball Machine",        "0fa2ca73-9127-44c5-a229-0c0616f3e038", "wolf-games-pinball",   2.4f, 0.95f, "Pinball Machine" },
        { "hoops_machine",   "Wolf Arcade Hoops",           "621ca0d8-d0b4-41f4-b6d5-7e74a2823a35", "wolf-games-hoops",     2.5f, 0.95f, "Arcade Hoops" },
        { "blaster_cabinet", "Wolf Arcade Blaster Cabinet", "0593217b-0a1f-4595-8749-bd0b6d88f6fc", "wolf-games-blaster",   2.2f, 0.95f, "Arcade Blaster Cabinet" },
        { "dance_machine",   "Wolf Dance Machine",          "776bf96b-b8ce-4c66-a1ed-6d8f826462ad", "wolf-games-dance",     2.5f, 0.95f, "Dance Machine" },
        { "games_board",     "Wolf Games Leaderboard",      "230dfb3c-7620-4f3f-aee1-c819450f0a1d", "wolf-games-board",     2.2f, 1.45f, "Leaderboard" },
    };
    constexpr S32 NUM_PIECES = S32(sizeof(PIECES) / sizeof(PIECES[0]));

    S32 sPlacing = 0;
    struct PlacingGuard
    {
        PlacingGuard() { ++sPlacing; }
        ~PlacingGuard() { done(); }
        void done() { if (mOn) { --sPlacing; mOn = false; } }
        bool mOn = true;
        PlacingGuard(const PlacingGuard&) = delete;
        PlacingGuard& operator=(const PlacingGuard&) = delete;
    };

    const char* WAIT_FOR_OLD = "The previous Wolf Games piece is still being placed. Please wait a moment.";

    bool descIs(std::string d, const std::string& word)
    {
        LLStringUtil::trimHead(d);
        LLStringUtil::toLower(d);
        if (d.compare(0, word.size(), word) != 0) return false;
        if (d.size() == word.size()) return true;
        const char next = d[word.size()];
        return !(isalnum((unsigned char)next) || next == '_' || next == '-');
    }

    class PieceItems : public LLInventoryCollectFunctor
    {
    public:
        explicit PieceItems(const Piece& p) : mPiece(p), mAsset(p.asset) {}
        bool operator()(LLInventoryCategory*, LLInventoryItem* item) override
        {
            if (!item || item->getIsLinkType() || item->getType() != LLAssetType::AT_OBJECT
                || item->getInventoryType() != LLInventoryType::IT_OBJECT) return false;
            if (item->getAssetUUID() == mAsset) return true;
            std::string n = item->getName();
            LLStringUtil::trim(n);
            return LLStringUtil::compareInsensitive(n, std::string(mPiece.name)) == 0
                && descIs(item->getDescription(), mPiece.prefix);
        }
    private:
        const Piece& mPiece;
        const LLUUID mAsset;
    };

    LLViewerInventoryItem* findPieceIn(const LLUUID& folder, const Piece& p, uuid_vec_t* unfinished)
    {
        LLInventoryModel::cat_array_t cats;
        LLInventoryModel::item_array_t items;
        PieceItems match(p);
        gInventory.collectDescendentsIf(folder, cats, items, LLInventoryModel::EXCLUDE_TRASH, match);
        LLViewerInventoryItem* found = nullptr;
        for (const LLPointer<LLViewerInventoryItem>& it : items)
        {
            if (it.isNull()) continue;
            if (it->isFinished())
            {
                if (!found) found = it.get();
            }
            else if (unfinished)
            {
                unfinished->push_back(it->getUUID());
            }
        }
        return found;
    }

    bool backgroundFetchIdle()
    {
        const LLInventoryModelBackgroundFetch& f = LLInventoryModelBackgroundFetch::instance();
        return f.inventoryFetchStarted() && !f.folderFetchActive() && f.isBulkFetchProcessingComplete();
    }

    LLUUID objectsFolder() { return gInventory.findUserDefinedCategoryUUIDForType(LLFolderType::FT_OBJECT); }

    std::vector<LLUUID> gamesFolders()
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
            if (c.notNull() && LLStringUtil::compareInsensitive(c->getName(), "Wolf Games") == 0)
            {
                out.push_back(c->getUUID());
            }
        }
        return out;
    }

    bool refetchFolder(const LLUUID& id, std::vector<LLUUID>& asked)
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

    class PieceSearch
    {
    public:
        explicit PieceSearch(const Piece& p) : mPiece(p), mState(std::make_shared<State>()), mObserver(new Observer(mState))
        {
            gInventory.addObserver(mObserver);
        }
        ~PieceSearch()
        {
            if (mState->mAlive)
            {
                gInventory.removeObserver(mObserver);
                delete mObserver;
            }
        }
        PieceSearch(const PieceSearch&) = delete;
        PieceSearch& operator=(const PieceSearch&) = delete;

        LLViewerInventoryItem* find() { return look(false); }
        LLViewerInventoryItem* findWhole() { return look(true); }
        void again() { mAsked.clear(); }

    private:
        struct State
        {
            bool mAlive = true;
            bool mChanged = true;
        };
        class Observer : public LLInventoryObserver
        {
        public:
            explicit Observer(std::shared_ptr<State> s) : mState(std::move(s)) {}
            ~Observer() override { mState->mAlive = false; }
            void changed(U32) override { mState->mChanged = true; }
        private:
            std::shared_ptr<State> mState;
        };

        void ask(const uuid_vec_t& ids)
        {
            for (const LLUUID& id : ids)
            {
                if (mAsked.size() >= 25) return;
                if (std::find(mAsked.begin(), mAsked.end(), id) != mAsked.end()) continue;
                LLViewerInventoryItem* it = gInventory.getItem(id);
                if (!it || it->isFinished()) continue;
                mAsked.push_back(id);
                LLInventoryModelBackgroundFetch::instance().start(id, false);
            }
        }

        LLViewerInventoryItem* look(bool wholeNow)
        {
            uuid_vec_t unf;
            for (const LLUUID& g : gamesFolders())
            {
                if (LLViewerInventoryItem* it = findPieceIn(g, mPiece, &unf)) return it;
            }
            for (const LLUUID& id : mElsewhere)
            {
                if (LLViewerInventoryItem* it = gInventory.getItem(id))
                {
                    if (it->isFinished()) return it;
                }
            }
            ask(unf);
            const F64 now = LLFrameTimer::getTotalSeconds();
            const S32 count = gInventory.getItemCount();
            const bool fetched = LLInventoryModelBackgroundFetch::instance().isEverythingFetched();
            const bool due = wholeNow
                || (mWholeAt < 0.0 || ((mState->mChanged || count != mCount || (fetched && !mAll)) && now - mWholeAt >= 4.0));
            if (due)
            {
                mWholeAt = now;
                mState->mChanged = false;
                mCount = count;
                mAll = fetched;
                mElsewhere.clear();
                if (LLViewerInventoryItem* it = findPieceIn(gInventory.getRootFolderID(), mPiece, &mElsewhere))
                {
                    return it;
                }
                ask(mElsewhere);
            }
            return nullptr;
        }

        const Piece& mPiece;
        std::shared_ptr<State> mState;
        Observer* mObserver;
        uuid_vec_t mAsked;
        uuid_vec_t mElsewhere;
        S32 mCount = -1;
        bool mAll = false;
        F64 mWholeAt = -1.0;
    };

    void rezAt(LLViewerInventoryItem* item, const LLVector3& at, const LLUUID& group)
    {
        LLViewerRegion* rgn = gAgent.getRegion();
        if (!rgn || !item) return;
        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_RezObject);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->addUUIDFast(_PREHASH_GroupID, group);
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

    void placeAt(LLViewerObject* o, const LLVector3& pos, const LLQuaternion& rot)
    {
        if (!o || !o->getRegion()) return;
        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_MultipleObjectUpdate);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        msg->nextBlockFast(_PREHASH_ObjectData);
        msg->addU32Fast(_PREHASH_ObjectLocalID, o->getLocalID());
        msg->addU8Fast(_PREHASH_Type, UPD_GROUP_POS_ROT);
        U8 data[24];
        htolememcpy(data, pos.mV, MVT_LLVector3, 12);
        LLVector3 vec = rot.packToVector3();
        htolememcpy(data + 12, vec.mV, MVT_LLQuaternion, 12);
        msg->addBinaryDataFast(_PREHASH_Data, data, 24);
        msg->sendReliable(o->getRegion()->getHost());
    }

    F32 distXY(const LLVector3& a, const LLVector3& b)
    {
        return LLVector2(a.mV[VX] - b.mV[VX], a.mV[VY] - b.mV[VY]).length();
    }

    S32 requestGive(const std::string& pieceKey, LLSD& reply, std::string& transport)
    {
        const std::string body = std::string("{\"action\":\"give\",\"piece\":\"") + pieceKey + "\"}";
        S32 status = 0;
        for (const char* url : GIVE_URLS)
        {
            LLSD result = WolfCaves::serviceRequest(url, &body, GIVE_TIMEOUT_S);
            status = WolfCaves::serviceReply(result, reply, transport);
            if (status > 0 && reply.isMap()) return status;
        }
        return status;
    }
}

WolfFloaterGamesSetup::WolfFloaterGamesSetup(const LLSD& key)
:   LLFloater(key)
{
}

bool WolfFloaterGamesSetup::postBuild()
{
    mWhich = getChild<LLComboBox>("wgs_which");
    mMessage = getChild<LLTextEditor>("wgs_message");
    mWhich->setCurrentByIndex(0);
    getChild<LLButton>("wgs_put")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onPut(); });
    getChild<LLButton>("wgs_pack")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onDeliverPack(); });
    getChild<LLButton>("wgs_close")->setCommitCallback([this](LLUICtrl*, const LLSD&) { closeFloater(); });
    refreshControls();
    return true;
}

void WolfFloaterGamesSetup::onOpen(const LLSD& key)
{
    if (mBusy) return;
    ++mGen;
    if (key.isString() && mWhich)
    {
        const std::string want = key.asString();
        for (S32 i = 0; i < NUM_PIECES; ++i)
        {
            if (want == PIECES[i].key)
            {
                mWhich->setCurrentByIndex(i);
                break;
            }
        }
    }
    const bool wolf = WolfGrid::isOnWolfTerritories();
    setMessage(
        !wolf ? "Wolf Games furniture is placed here on Wolf Territories. On other grids, drag copies from Objects > Wolf Games."
              : (sPlacing > 0 ? WAIT_FOR_OLD : "Stand where you want the furniture to appear in front of you, facing toward you."),
        !wolf
    );
    refreshControls();
}

void WolfFloaterGamesSetup::onClose(bool)
{
    ++mGen;
    mBusy = false;
}

void WolfFloaterGamesSetup::setMessage(const std::string& text, bool error)
{
    if (!mMessage) return;
    mMessage->setVisible(!text.empty());
    mMessage->setReadOnlyColor(error ? LLColor4(1.f, 0.55f, 0.52f, 1.f) : LLColor4(0.88f, 0.94f, 1.f, 1.f));
    mMessage->setText(text);
}

void WolfFloaterGamesSetup::refreshControls()
{
    const bool wolf = WolfGrid::isOnWolfTerritories();
    if (mWhich) mWhich->setEnabled(!mBusy && wolf);
    if (LLButton* put = findChild<LLButton>("wgs_put")) put->setEnabled(!mBusy && wolf && sPlacing == 0);
    if (LLButton* pack = findChild<LLButton>("wgs_pack")) pack->setEnabled(!mBusy && wolf);
}

void WolfFloaterGamesSetup::onDeliverPack()
{
    if (mBusy) return;
    if (!WolfGrid::isOnWolfTerritories())
    {
        setMessage("Delivery to inventory is available while signed in to Wolf Territories.", true);
        return;
    }
    mBusy = true;
    refreshControls();
    setMessage("Sending all 8 playable games + Leaderboard into Objects > Wolf Games...", false);
    LLHandle<LLFloater> h = getHandle();
    const U32 gen = mGen;
    LLCoros::instance().launch("WolfGamesPack", [h, gen]() { packCoro(h, gen); });
}

// static
void WolfFloaterGamesSetup::packCoro(LLHandle<LLFloater> h, U32 gen)
{
    LLSD reply;
    std::string transport;
    const S32 status = requestGive("pack", reply, transport);
    WolfFloaterGamesSetup* f = dynamic_cast<WolfFloaterGamesSetup*>(h.get());
    if (!f || f->mGen != gen) return;
    f->mBusy = false;
    if (status == 200 && reply.isMap() && reply["success"].asBoolean())
    {
        f->setMessage("Done! All 9 Wolf Games objects are now in Objects > Wolf Games.", false);
    }
    else
    {
        const std::string err = reply.isMap() && reply.has("error") ? reply["error"].asString()
            : (transport.empty() ? llformat("HTTP %d", status) : transport);
        f->setMessage("Could not deliver the Wolf Games pack: " + err, true);
    }
    f->refreshControls();
}

void WolfFloaterGamesSetup::onPut()
{
    if (mBusy || sPlacing > 0) return;
    if (!WolfGrid::isOnWolfTerritories())
    {
        setMessage("Wolf Games furniture is placed here on Wolf Territories only.", true);
        return;
    }
    const S32 idx = llclamp(mWhich ? mWhich->getCurrentIndex() : 0, 0, NUM_PIECES - 1);
    mBusy = true;
    refreshControls();
    LLHandle<LLFloater> h = getHandle();
    const U32 gen = mGen;
    LLCoros::instance().launch("WolfGamesSetup", [h, gen, idx]() { putCoro(h, gen, idx); });
}

// static
void WolfFloaterGamesSetup::putCoro(LLHandle<LLFloater> h, U32 gen, S32 idx)
{
    auto self = [&h, gen]() -> WolfFloaterGamesSetup*
    {
        WolfFloaterGamesSetup* f = dynamic_cast<WolfFloaterGamesSetup*>(h.get());
        return f && f->mGen == gen ? f : nullptr;
    };
    auto any = [&h]() -> WolfFloaterGamesSetup* { return dynamic_cast<WolfFloaterGamesSetup*>(h.get()); };
    const Piece& p = PIECES[idx];
    const std::string name(p.name);
    const std::string what(p.what);

    auto fail = [&self](const std::string& why)
    {
        if (WolfFloaterGamesSetup* f = self())
        {
            f->mBusy = false;
            f->setMessage(why, true);
            f->refreshControls();
        }
    };

    LLVector3 at, fwd;
    auto where = [&](LLViewerRegion* rgn, WolfFloaterGamesSetup* f, std::string& why) -> bool
    {
        if (!rgn || !isAgentAvatarValid()) { why = "You are not in a region right now."; return false; }
        if (gAgentAvatarp->isSitting()) { why = "Please stand up first, then face where you want the " + what + "."; return false; }
        if (gAgent.getFlying()) { why = "Please land first (stop flying), then stand where you want the " + what + "."; return false; }
        const LLVector3 me = rgn->getPosRegionFromAgent(gAgent.getPositionAgent());
        fwd.set(gAgent.getAtAxis().mV[VX], gAgent.getAtAxis().mV[VY], 0.f);
        if (fwd.length() < 0.01f) fwd.set(1.f, 0.f, 0.f);
        fwd.normalize();
        at = me + fwd * p.ahead;
        const F32 width = rgn->getWidth();
        if (at.mV[VX] < EDGE_M || at.mV[VY] < EDGE_M || at.mV[VX] > width - EDGE_M || at.mV[VY] > width - EDGE_M)
        {
            why = "Walk a few steps inside the region border before placing the " + what + ".";
            return false;
        }
        const F32 ground = rgn->getLand().resolveHeightRegion(at.mV[VX], at.mV[VY]);
        at.mV[VZ] = llmax(ground, me.mV[VZ] - gAgentAvatarp->mBodySize.mV[VZ] * 0.5f);
        for (const auto& placed : f->mPlaced)
        {
            LLViewerObject* o = gObjectList.findObject(placed.first);
            if (o && !o->isDead() && o->getRegion() == rgn && distXY(o->getPositionRegion(), at) < SAME_SPOT_M)
            {
                why = "You already placed a " + placed.second + " right here. Step aside or turn around first.";
                return false;
            }
        }
        return true;
    };

    WolfFloaterGamesSetup* f = self();
    if (!f) return;
    LLViewerRegion* rgn = gAgent.getRegion();
    std::string why;
    if (!where(rgn, f, why)) { fail(why); return; }
    const LLUUID region = rgn->getRegionID();

    PieceSearch search(p);
    LLViewerInventoryItem* item = search.find();
    if (!item)
    {
        std::vector<LLUUID> asked;
        f->setMessage("Checking your inventory for " + name + "...", false);
        for (const LLUUID& g : gamesFolders()) refetchFolder(g, asked);
        for (S32 i = 0; i < 10 && !item; ++i)
        {
            if ((LLInventoryModelBackgroundFetch::instance().isEverythingFetched() || backgroundFetchIdle()) && i >= 2) break;
            llcoro::suspendUntilTimeout(0.8f);
            if (!self()) return;
            for (const LLUUID& g : gamesFolders()) refetchFolder(g, asked);
            item = search.find();
        }
        if (!item) item = search.findWhole();
        if (!(f = self())) return;
        if (!item)
        {
            if (!WolfGrid::isOnWolfTerritories())
            {
                fail("Wolf Games furniture is placed here on Wolf Territories only.");
                return;
            }
            f->setMessage("Getting your " + name + " into Objects > Wolf Games...", false);
            LLSD reply;
            std::string transport;
            const S32 status = requestGive(p.key, reply, transport);
            if (!(f = self())) return;
            if (status != 200 || !reply.isMap() || !reply["success"].asBoolean())
            {
                const std::string err = reply.isMap() && reply.has("error") ? reply["error"].asString()
                    : (transport.empty() ? llformat("HTTP %d", status) : transport);
                fail("Could not fetch " + name + ": " + err);
                return;
            }
            const LLUUID folder = reply["folderId"].asUUID();
            const LLUUID item_id = reply["given"].isMap() ? reply["given"]["item"].asUUID() : LLUUID::null;
            bool objects_asked = false;
            for (S32 i = 0; i < GIVE_WAIT_S && !item; ++i)
            {
                if (i % 5 == 4) { asked.clear(); search.again(); }
                if (!objects_asked && (folder.isNull() || !gInventory.getCategory(folder)))
                {
                    objects_asked = refetchFolder(objectsFolder(), asked);
                }
                if (folder.notNull()) refetchFolder(folder, asked);
                for (const LLUUID& g : gamesFolders()) refetchFolder(g, asked);
                llcoro::suspendUntilTimeout(1.f);
                if (!self()) return;
                item = item_id.notNull() ? gInventory.getItem(item_id) : nullptr;
                if (item && !item->isFinished()) item = nullptr;
                if (!item) item = search.find();
            }
            if (!(f = self())) return;
            if (!item) item = search.findWhole();
            if (!item)
            {
                fail("Your " + name + " is in Objects > Wolf Games, please try again or drag it onto the land.");
                return;
            }
        }
        rgn = gAgent.getRegion();
        if (!rgn || rgn->getRegionID() != region)
        {
            fail("You moved to a different region; your " + name + " is in Objects > Wolf Games.");
            return;
        }
        if (!where(rgn, f, why)) { fail(why); return; }
    }

    std::set<LLUUID> before;
    for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
    {
        LLViewerObject* o = gObjectList.getObject(i);
        if (o && !o->isDead() && o->isRoot()) before.insert(o->getID());
    }

    const std::string item_name = item->getName();
    const std::string item_desc = item->getDescription();
    const LLUUID group = FSCommon::getGroupForRezzing();
    const LLQuaternion yaw(atan2f(fwd.mV[VY], fwd.mV[VX]), LLVector3::z_axis);
    const LLVector3 dest(at.mV[VX], at.mV[VY], at.mV[VZ] + p.rootZ);

    f->setMessage("Rezzing your " + name + " in front of you...", false);
    rezAt(item, at, group);

    PlacingGuard placing;
    auto tell = [&](const std::string& text, bool error)
    {
        placing.done();
        if (WolfFloaterGamesSetup* w = self())
        {
            w->mBusy = false;
            w->setMessage(text, error);
            w->refreshControls();
            return;
        }
        FSCommon::report_to_nearby_chat("Wolf Games: " + text);
        if (WolfFloaterGamesSetup* w = any())
        {
            if (w->mMessage && w->mMessage->getText() == WAIT_FOR_OLD) w->setMessage("", false);
            w->refreshControls();
        }
    };

    WolfObjectProps& props = WolfObjectProps::instance();
    LLViewerObject* got = nullptr;
    S32 settle = 0;
    for (S32 t = 0; t < APPEAR_TRIES && !got; ++t)
    {
        llcoro::suspendUntilTimeout(0.5f);
        LLViewerRegion* now_rgn = gAgent.getRegion();
        if (!now_rgn || now_rgn->getRegionID() != region)
        {
            tell("You left the region while placing the " + what + ".", true);
            return;
        }
        LLViewerObject* best = nullptr;
        F32 best_d = 0.f;
        bool unnamed = false;
        for (S32 i = 0, n = gObjectList.getNumObjects(); i < n; ++i)
        {
            LLViewerObject* o = gObjectList.getObject(i);
            if (!o || o->isDead() || !o->isRoot() || o->isAvatar() || o->isAttachment() || o->isHUDAttachment()
                || before.count(o->getID()) || o->getRegion() != now_rgn) continue;
            if (!(o->permYouOwner() || (group.notNull() && o->permGroupOwner()))) continue;
            const F32 d = distXY(o->getPositionRegion(), at);
            if (d > FOUND_XY_M) continue;
            const WolfObjectProps::Props* pr = props.get(o->getID());
            if (!pr) { props.want(o); unnamed = true; continue; }
            if (pr->mName != item_name && !(pr->mDescription == item_desc || descIs(pr->mDescription, p.prefix)))
            {
                before.insert(o->getID());
                continue;
            }
            if (!best || d < best_d) { best = o; best_d = d; }
        }
        if (!best) continue;
        if (unnamed && settle < SETTLE_TRIES && t + 1 < APPEAR_TRIES) { ++settle; continue; }
        got = best;
    }
    if (!got)
    {
        LLViewerParcelMgr* pm = LLViewerParcelMgr::getInstance();
        const LLViewerRegion* now_rgn = gAgent.getRegion();
        const bool own_parcel = now_rgn && pm->inAgentParcel(now_rgn->getPosGlobalFromRegion(at));
        if (own_parcel && !pm->allowAgentBuild())
        {
            tell("This parcel does not allow building. Move to your own land or a sandbox.", true);
        }
        else
        {
            tell("The " + what + " did not appear yet. Check your parcel object limit or drag it from Objects > Wolf Games.", true);
        }
        return;
    }

    placeAt(got, dest, yaw);
    if (WolfFloaterGamesSetup* w = any()) w->mPlaced.emplace_back(got->getID(), what);
    tell("Your " + name + " is ready! Touch or sit on it to launch any game.", false);
}
