/**
 * @file wolffloatergames.cpp
 * @brief WolfViewer: In-World 3D Arcade & Parlour Table Console HUD.
 *        - Compact 3-row WolfHUDKit Gunmetal Console (168 px, zero overlap, unobstructed 3D view)
 *        - Permanent Games Room placement & click-any-machine-to-open-HUD support
 *        - Direct 3D tabletop & 3D piece clicking via ray-plane intersection in-world
 *        - Live high scores & multiplayer rooms synced via wolfgames.php
 *        - Proprietary arcade/board engines, Pinball DMD & synth SFX powered by optional WolfCore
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

#include "wolffloatergames.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <vector>

#include <boost/json.hpp>

#include "fsnearbychathub.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llaudioengine.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "lldir.h"
#include "lldispatcher.h"
#include "lldraghandle.h"
#include "llface.h"
#include "llfile.h"
#include "llfloaterreg.h"
#include "llfocusmgr.h"
#include "llfontgl.h"
#include "llframetimer.h"
#include "llhttpconstants.h"
#include "llimagepng.h"
#include "llkeyboard.h"
#include "llrender.h"
#include "llsdjson.h"
#include "lltoolbarview.h"
#include "llui.h"
#include "lluri.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewergenericmessage.h"
#include "llviewernetwork.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewerregion.h"
#include "llviewertexture.h"
#include "llviewerwindow.h"
#include "llvoavatarself.h"
#include "llvolume.h"
#include "pipeline.h"
#include "vk/wolfcoreloader.h"
#include "wolfgrid.h"
#include "wolfhudkit.h"
#include "wolfhudkitmap.h"
#include "wolfobjectprops.h"

class WolfGamesCanvas : public LLUICtrl
{
public:
    struct Params : public LLInitParam::Block<Params, LLUICtrl::Params>
    {
        Params() {}
    };

    WolfGamesCanvas(const Params& p) : LLUICtrl(p) {}
    void setOwner(WolfFloaterGames* owner) { mOwner = owner; }

    void draw() override;
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleDoubleClick(S32 x, S32 y, MASK mask) override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleKeyHere(KEY key, MASK mask) override;
    bool handleKeyUpHere(KEY key, MASK mask) override;
    void onMouseCaptureLost() override;

private:
    WolfFloaterGames* mOwner = nullptr;
    S32 mPressedHit = -1;
    S32 mHoverHit = -1;
    bool processBoardOrControlClick(S32 x, S32 y, bool doubleClick);
};

static LLDefaultChildRegistry::Register<WolfGamesCanvas> r_wolf_games_canvas("wolf_games_canvas");

namespace
{
    const char* GAME_URLS[] = {
        "https://wolf-grid.com/wolfstorm/php/wolfgames.php",
        "https://wolfstorm.app/php/wolfgames.php"
    };

    const S32 ARCADE_CHANNEL = -74820;
    const char* SND_DICE_ROLL = "2888b686-e2c2-48c0-bc92-3ec2ad4c63fd"; // Own Greedy asset

    const char* const GAME_KEYS[WolfGames::G_COUNT] = {
        "defender", "galaxian", "invaders", "chomp", "asteroids", "pinball",
        "ludo", "solitaire", "wordtiles", "marble", "chess", "draughts", "scores"
    };
    const char* const GAME_TITLES[WolfGames::G_COUNT] = {
        "Star Defender", "Galaxy Swarm", "Space Raiders", "WolfChomp", "Meteor Storm", "Wolf Pinball",
        "Ludo", "Klondike Solitaire", "Word Tiles", "Marble Solitaire", "Royal Chess", "Draughts", "Top Scores"
    };
    const char* const GAME_SHORT_TITLES[WolfGames::G_COUNT] = {
        "Defender", "Swarm", "Raiders", "Chomp", "Meteors", "Pinball",
        "Ludo", "Solitaire", "Words", "Marble", "Chess", "Draughts", "Scores"
    };

    constexpr F32 PI_F = 3.14159265f;
    const LLColor4 C_KEYTEXT(0.949f, 0.957f, 0.969f, 1.f);
    const LLColor4 C_KEYLIT(1.00f, 0.753f, 0.380f, 1.f);
    const LLColor4 C_DANGERLIT(1.00f, 0.45f, 0.45f, 1.f);

    const WolfCoreApi* wolfcoreGamesApi()
    {
        const WolfCoreApi* wc = WolfCoreLoader::api();
        if (!wc) return nullptr;
        if (wc->struct_size < offsetof(WolfCoreApi, games_render_watch) + sizeof(wc->games_render_watch))
            return nullptr;
        if (!wc->games_create || !wc->games_destroy || !wc->games_action || !wc->games_step_and_render)
            return nullptr;
        return wc;
    }

    void ensureArcadeWavs(const WolfCoreApi* wc)
    {
        if (!wc || !wc->games_synth_sfx_wav || !gDirUtilp) return;
        static bool sInit = false;
        if (sInit) return;
        sInit = true;
        for (uint32_t s = 0u; s < 10u; ++s)
        {
            const char* uuid = nullptr;
            const size_t len = wc->games_synth_sfx_wav(s, nullptr, 0u, &uuid);
            if (len == 0u || !uuid || !*uuid) continue;
            const std::string path = gDirUtilp->getExpandedFilename(LL_PATH_FS_SOUND_CACHE, uuid) + ".dsf";
            if (LLFile::isfile(path)) continue;
            std::vector<uint8_t> wav(len, 0u);
            if (wc->games_synth_sfx_wav(s, wav.data(), wav.size(), &uuid) != len) continue;
            const std::string tmp = path + ".tmp";
            LLFILE* fp = LLFile::fopen(tmp, "wb");
            if (!fp) continue;
            const size_t wrote = fwrite(wav.data(), 1, wav.size(), fp);
            fclose(fp);
            if (wrote == wav.size())
            {
                LLFile::remove(path, ENOENT);
                LLFile::rename(tmp, path);
            }
            else
            {
                LLFile::remove(tmp, ENOENT);
            }
        }
    }

    void WOLFCORE_CALL onWolfCoreSfx(void*, uint32_t sfx_id, float gain)
    {
        if (!gAudiop) return;
        if (sfx_id == WC_SFX_DICE_ROLL)
        {
            gAudiop->triggerSound(LLUUID(SND_DICE_ROLL), gAgentID, gain, LLAudioEngine::AUDIO_TYPE_UI);
            return;
        }
        const WolfCoreApi* wc = wolfcoreGamesApi();
        if (!wc || !wc->games_synth_sfx_wav) return;
        ensureArcadeWavs(wc);
        const char* uuid = nullptr;
        wc->games_synth_sfx_wav(sfx_id, nullptr, 0u, &uuid);
        if (uuid && *uuid)
        {
            gAudiop->triggerSound(LLUUID(uuid), gAgentID, gain, LLAudioEngine::AUDIO_TYPE_SFX, LLVector3d::zero);
        }
    }

    bool loadSkinImagePixels(const char* texRelPath, S32 reqW, S32 reqH, std::vector<U32>& outPixels)
    {
        if (!gDirUtilp) return false;
        const std::string path = gDirUtilp->findSkinnedFilename("textures", texRelPath);
        if (path.empty()) return false;
        LLPointer<LLImagePNG> png = new LLImagePNG();
        LLPointer<LLImageRaw> raw = new LLImageRaw();
        if (!png->load(path) || !png->decode(raw, 0.f) || !raw->getData()) return false;
        if (raw->getWidth() != reqW || raw->getHeight() != reqH) return false;
        const S32 c = raw->getComponents();
        const U8* d = raw->getData();
        const size_t total = static_cast<size_t>(reqW) * static_cast<size_t>(reqH);
        if (c == 4)
        {
            outPixels.resize(total);
            std::memcpy(outPixels.data(), d, total * sizeof(U32));
            return true;
        }
        if (c == 3)
        {
            outPixels.resize(total);
            for (size_t i = 0; i < total; ++i)
            {
                outPixels[i] = static_cast<U32>(d[i * 3 + 0])
                             | (static_cast<U32>(d[i * 3 + 1]) << 8)
                             | (static_cast<U32>(d[i * 3 + 2]) << 16)
                             | (0xffu << 24);
            }
            return true;
        }
        return false;
    }

    void ensurePinballSkinsUploaded(const WolfCoreApi* wc, WolfCoreGames* g)
    {
        static bool sUploaded = false;
        if (sUploaded || !wc || !wc->games_set_skin_image) return;
        sUploaded = true;
        std::vector<U32> px;
        if (loadSkinImagePixels("wolf_pinball_playfield.png", 512, 768, px))
        {
            wc->games_set_skin_image(g, 0u, px.data(), 512, 768);
        }
        if (loadSkinImagePixels("wolf_pinball_backbox.png", 512, 512, px))
        {
            wc->games_set_skin_image(g, 1u, px.data(), 512, 512);
        }
    }

    bool reduceMotion()
    {
        static LLCachedControl<bool> reduce(gSavedPerAccountSettings, "WolfAdventureReduceMotion", false);
        return reduce;
    }

    // Verified mesh asset UUIDs from wolf-arcade/models/stored_assets_all.json
    bool isKnownWolfArcadeMesh(const LLUUID& id)
    {
        if (id.isNull()) return false;
        static const std::set<std::string> MESHES = {
            // cabinet (6 prims)
            "e9db6f9f-6147-4d6d-bea3-743371885559",
            "18e2c82b-e164-47dc-bf0f-e696e4c3e972",
            "2586e6bd-ea25-4ecb-922a-6b4d80fed1b8",
            "a9952888-c5f5-412a-865a-a961e8328b63",
            "9f4acc38-c3b6-4b1f-9707-a8d5760f72a6",
            "9c66f1b0-cc4f-4291-831e-3b72d0354ad0",
            // table (4 prims + upgraded 8 prims with independent stools)
            "646ed8f1-5ac3-4a1c-bfb4-d75b74ae5067",
            "7ec93313-2046-4944-9906-b50f189cf729",
            "c2f8d42c-0439-4bed-842d-b66bdc39d17d",
            "2d3bd6a2-149e-437a-9358-551ac8c8bd6c",
            "2b0839ae-7430-4407-854b-931974d5879a",
            "022337fc-3f15-413e-a36b-dcb0d1f37cfe",
            "8853fe42-f053-4d7e-8c82-bee1ee96cdb9",
            "c972943f-e071-4e47-9877-f22d04bb4118",
            "36d35780-b938-4fa0-bf94-bebe9fe96a2d",
            "1bede8d4-3052-44f5-b14d-e094fef8a9f3",
            "fdeec41f-3254-4191-8156-407b4052cc07",
            "5510449a-5798-4eaf-91c4-7bf1d3956373",
            // pinball (5 legacy + 8 sculpted high-detail prims)
            "61e2af29-2d7e-40e6-a3f3-e0c74d161786",
            "4f63dfb7-4daf-4b10-87e5-c057bff55b39",
            "55ba78e1-5f31-410b-b4d9-99b1d738f07b",
            "09cc89f6-dfb3-4089-94fa-f43d23c1ea02",
            "81a74185-8151-49b7-bf9e-31dfb35ee313",
            "b43781f3-2dd0-4edd-bccb-2a81b121b1b4",
            "972865a5-100b-45a4-9814-7d1235c7e495",
            "80978576-a268-489d-a267-96c607caea0d",
            "04325d4d-1131-42ce-a6d7-06d420399846",
            "225e9596-1e22-4d07-9c05-f1d2511adfcf",
            "e9b334c3-db6f-45d0-b50e-c90cf8dafe87",
            "5daf033a-f261-4c2c-9f38-dec24514c126",
            "3e9fe565-352f-4bb3-b8b4-d9e5c563e368",
            // 11 3D board pieces
            "4b3580d3-a8fe-4987-b325-600c819a9710",
            "e106fa63-2c47-4c43-8616-30f092d5c77f",
            "aa710ef9-8412-4815-8f74-36182be909a8",
            "83ace3be-ecb2-4ae6-bbfb-5b43cd02149a",
            "ec3b8cf6-f6cc-4947-a01c-d3d8707df185",
            "0616bdb2-33cb-447f-96d8-908096d405bd",
            "434f1c12-fa4c-428d-b4fc-e7dd6dd7f649",
            "18579899-1866-44a7-b6ff-fa009ca37318",
            "572066f0-921e-4a15-aa68-df196bb02ef5",
            "3684e165-be7b-4091-97ac-9b361d8d1f3f",
            "d9fa7952-6226-4946-943a-e6134a2eaa5b",
        };
        return MESHES.count(id.asString()) > 0;
    }

    bool isWolfArcadePieceMesh(const LLUUID& id)
    {
        if (id.isNull()) return false;
        static const std::set<std::string> PIECES = {
            "4b3580d3-a8fe-4987-b325-600c819a9710",
            "e106fa63-2c47-4c43-8616-30f092d5c77f",
            "aa710ef9-8412-4815-8f74-36182be909a8",
            "83ace3be-ecb2-4ae6-bbfb-5b43cd02149a",
            "ec3b8cf6-f6cc-4947-a01c-d3d8707df185",
            "0616bdb2-33cb-447f-96d8-908096d405bd",
            "434f1c12-fa4c-428d-b4fc-e7dd6dd7f649",
            "18579899-1866-44a7-b6ff-fa009ca37318",
            "572066f0-921e-4a15-aa68-df196bb02ef5",
            "3684e165-be7b-4091-97ac-9b361d8d1f3f",
            "d9fa7952-6226-4946-943a-e6134a2eaa5b",
        };
        return PIECES.count(id.asString()) > 0;
    }

    bool linksetIsWolfArcade(LLViewerObject* obj)
    {
        if (!obj) return false;
        LLViewerObject* root = obj->getRootEdit();
        if (!root) root = obj;
        if (const WolfObjectProps::Props* p = WolfObjectProps::instance().get(root->getID()))
        {
            if (p->mDescriptionLower.rfind("wolfarcade:", 0) == 0 ||
                p->mDescriptionLower.rfind("wolf-games-", 0) == 0)
            {
                return true;
            }
        }
        auto checkMesh = [](LLViewerObject* vo) -> bool {
            if (!vo || !vo->getVolume()) return false;
            return isKnownWolfArcadeMesh(vo->getVolume()->getParams().getSculptID());
        };
        if (checkMesh(obj) || checkMesh(root)) return true;
        LLViewerObject::const_child_list_t children = root->getChildren();
        for (LLViewerObject* ch : children)
        {
            if (checkMesh(ch)) return true;
        }
        return false;
    }

    LLSD jsonToLLSD(const LLSD::Binary& bytes)
    {
        if (bytes.empty()) return LLSD();
        boost::system::error_code ec;
        std::string s(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        boost::json::value jv = boost::json::parse(s, ec);
        if (ec) return LLSD();
        return LlsdFromJson(jv);
    }

    std::string llsdToJsonStr(const LLSD& val)
    {
        return boost::json::serialize(LlsdToJson(val));
    }

    LLSD postGames(const std::string& body)
    {
        LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
            std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfGames", LLCore::HttpRequest::DEFAULT_POLICY_ID);
        LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
        options->setTimeout(15);
        options->setRetries(0);
        LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
        headers->append(HTTP_OUT_HEADER_ACCEPT, "application/json");
        headers->append(HTTP_OUT_HEADER_CONTENT_TYPE, "application/x-www-form-urlencoded");
        headers->append("X-Wolf-Agent", gAgentID.asString());
        headers->append("X-Wolf-Session", gAgentSessionID.asString());

        for (const char* url : GAME_URLS)
        {
            LLCore::HttpRequest::ptr_t req = std::make_shared<LLCore::HttpRequest>();
            LLCore::BufferArray::ptr_t raw(new LLCore::BufferArray());
            raw->append(body.data(), body.size());
            LLSD result = adapter->postRawAndSuspend(req, url, raw, options, headers);
            LLCore::HttpStatus st = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(
                result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
            if (st.getType() == 200 && result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
            {
                LLSD parsed = jsonToLLSD(result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary());
                if (parsed.isMap()) return parsed;
            }
        }
        return LLSD();
    }

    // ---- Canvas GL Primitives ----
    void noTex() { gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE); }
    void vtx(F32 x, F32 y, const LLColor4& c) { gGL.color4fv(c.mV); gGL.vertex2f(x, y); }

    void fillRect(F32 l, F32 b, F32 r, F32 t, const LLColor4& c)
    {
        noTex();
        gGL.begin(LLRender::TRIANGLES);
        vtx(l, b, c); vtx(r, b, c); vtx(r, t, c);
        vtx(l, b, c); vtx(r, t, c); vtx(l, t, c);
        gGL.end();
    }

    void gradRect(F32 l, F32 b, F32 r, F32 t, const LLColor4& top, const LLColor4& bot)
    {
        noTex();
        gGL.begin(LLRender::TRIANGLES);
        vtx(l, b, bot); vtx(r, b, bot); vtx(r, t, top);
        vtx(l, b, bot); vtx(r, t, top); vtx(l, t, top);
        gGL.end();
    }

    void strokeRect(F32 l, F32 b, F32 r, F32 t, F32 w, const LLColor4& c)
    {
        fillRect(l, b, r, b + w, c);
        fillRect(l, t - w, r, t, c);
        fillRect(l, b, l + w, t, c);
        fillRect(r - w, b, r, t, c);
    }

    void fillDiscGL(F32 cx, F32 cy, F32 r, const LLColor4& c)
    {
        noTex();
        gGL.begin(LLRender::TRIANGLES);
        constexpr S32 N = 16;
        for (S32 i = 0; i < N; ++i)
        {
            F32 a0 = (F32)i * (2.f * PI_F / N);
            F32 a1 = (F32)(i + 1) * (2.f * PI_F / N);
            vtx(cx, cy, c);
            vtx(cx + std::cos(a0) * r, cy + std::sin(a0) * r, c);
            vtx(cx + std::cos(a1) * r, cy + std::sin(a1) * r, c);
        }
        gGL.end();
    }

    void drawText(const LLFontGL* f, const std::string& s, F32 x, F32 y, const LLColor4& c,
                  LLFontGL::HAlign h = LLFontGL::HCENTER, LLFontGL::VAlign v = LLFontGL::VCENTER)
    {
        if (!f || s.empty()) return;
        f->renderUTF8(s, 0, x, y, c, h, v, LLFontGL::NORMAL, LLFontGL::DROP_SHADOW_SOFT);
    }

    void drawPipDieGL(F32 l, F32 b, F32 sz, S32 pip, bool active, bool rolling)
    {
        LLColor4 bg = rolling ? LLColor4(0.98f, 0.92f, 0.72f, 1.f) : LLColor4(0.96f, 0.94f, 0.88f, 1.f);
        fillRect(l, b, l + sz, b + sz, bg);
        strokeRect(l, b, l + sz, b + sz, 2.0f, active ? LLColor4(1.0f, 0.82f, 0.25f, 1.f) : LLColor4(0.32f, 0.36f, 0.44f, 1.f));
        if (pip < 1 || pip > 6) return;
        LLColor4 pCol = (pip == 1) ? LLColor4(0.80f, 0.12f, 0.16f, 1.f) : LLColor4(0.10f, 0.12f, 0.16f, 1.f);
        F32 pr = (pip == 1) ? sz * 0.13f : sz * 0.085f;
        auto P = [&](F32 fx, F32 fy) { fillDiscGL(l + fx * sz, b + fy * sz, pr, pCol); };
        if (pip == 1 || pip == 3 || pip == 5) P(0.50f, 0.50f);
        if (pip >= 2) { P(0.25f, 0.75f); P(0.75f, 0.25f); }
        if (pip >= 4) { P(0.25f, 0.25f); P(0.75f, 0.75f); }
        if (pip == 6) { P(0.25f, 0.50f); P(0.75f, 0.50f); }
    }

    const LLColor4 BG_TOP(0.08f, 0.10f, 0.16f, 1.f), BG_BOT(0.04f, 0.05f, 0.09f, 1.f);
    const LLColor4 COL_WHITE(0.96f, 0.97f, 0.99f, 1.f);
    const LLColor4 COL_MUTED(0.70f, 0.75f, 0.84f, 1.f);
    const LLColor4 COL_GOLD(1.00f, 0.82f, 0.28f, 1.f);
    const LLColor4 COL_CYAN(0.32f, 0.84f, 1.00f, 1.f);
    const LLColor4 COL_RED(1.00f, 0.68f, 0.68f, 1.f);

    std::map<std::string, std::string> parseKvList(const std::vector<std::string>& strings)
    {
        std::map<std::string, std::string> out;
        for (const auto& s : strings)
        {
            size_t eq = s.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            out[s.substr(0, eq)] = s.substr(eq + 1);
        }
        return out;
    }

    class WolfArcadeDispatchHandler : public LLDispatchHandler
    {
    public:
        bool operator()(const LLDispatcher*, const std::string&, const LLUUID& invoice, const sparam_t& strings) override
        {
            if (!WolfGrid::showsWolfRegion()) return true;
            WolfGames::instance().onGenericMessage(invoice, strings);
            return true;
        }
    };
    WolfArcadeDispatchHandler sArcadeHandler;

    enum EHitId
    {
        H_NONE = -1,
        H_TAB_0 = 0, // .. H_TAB_0 + G_COUNT - 1
        H_CLOSE = 30,
        H_REZ,
        H_FOCUS,
        H_SCREEN,
        H_SETUP,
        H_SFX,
        H_DELETE,
        H_ACT_LEFT,
        H_ACT_RIGHT,
        H_ACT_UP,
        H_ACT_DOWN,
        H_ACT_FIRE,
        H_ACT_BOMB,
        H_ACT_HYPER,
        H_START,
        H_NEW,
        H_PAUSE,
        H_BALT1,
        H_BALT2,
        H_BALT3,
        H_BALT4,
        H_BOARD_VIEW,
        H_JOIN_0 = 100, // .. H_JOIN_7
        H_WT_RACK_0 = 120 // .. H_WT_RACK_6
    };

    void drawHudKey(F32 l, F32 b, F32 r, F32 t, bool pressed, bool lit, const std::string& label, const LLFontGL* f, bool danger = false)
    {
        const auto cap = pressed ? WolfHudKit::CAP_DOWN : (lit ? WolfHudKit::CAP_LIT : WolfHudKit::CAP_UP);
        if (WolfHudKit::ready())
        {
            WolfHudKit::key(l, b, r, t, cap, 0.42f);
        }
        else
        {
            LLColor4 fill = pressed ? LLColor4(0.16f, 0.20f, 0.28f, 1.f)
                                    : (lit ? LLColor4(0.24f, 0.34f, 0.48f, 1.f) : LLColor4(0.12f, 0.15f, 0.22f, 1.f));
            fillRect(l, b, r, t, fill);
            strokeRect(l, b, r, t, 1.2f, danger ? C_DANGERLIT : (lit ? COL_GOLD : LLColor4(0.30f, 0.36f, 0.48f, 1.f)));
        }
        if (f && !label.empty())
        {
            LLColor4 tc = danger ? C_DANGERLIT : (lit ? C_KEYLIT : C_KEYTEXT);
            drawText(f, label, (l + r) * 0.5f, (b + t) * 0.5f - (pressed ? 1.f : 0.f), tc);
        }
    }

    void uploadRGBAToTexture(const U8* rgba, S32 texW, S32 texH, LLPointer<LLImageRaw>& scratch, LLPointer<LLViewerTexture>& tex)
    {
        if (!rgba || texW <= 0 || texH <= 0) return;
        if (scratch.isNull() || scratch->getWidth() != texW || scratch->getHeight() != texH)
        {
            scratch = new LLImageRaw(texW, texH, 4);
        }
        std::memcpy(scratch->getData(), rgba, static_cast<size_t>(texW) * static_cast<size_t>(texH) * 4u);
        if (tex.isNull())
        {
            tex = LLViewerTextureManager::getLocalTexture(scratch.get(), false);
            if (tex.notNull())
            {
                tex->setAddressMode(LLTexUnit::TAM_CLAMP);
                tex->setBoostLevel(LLGLTexture::BOOST_UI);
            }
        }
        else if (tex->hasGLTexture() && tex->getGLTexture())
        {
            tex->getGLTexture()->setSubImage(scratch.get(), 0, 0, texW, texH, true, 0);
        }
    }

    std::map<std::pair<LLUUID, U8>, LLUUID> gOrigFaceAssetIds;

    void bindTextureToObject(LLViewerObject* obj, U8 face, LLViewerTexture* tex)
    {
        if (!obj || obj->isDead() || face >= obj->getNumTEs() || !tex || !tex->hasGLTexture()) return;
        const auto key = std::make_pair(obj->getID(), face);
        if (gOrigFaceAssetIds.find(key) == gOrigFaceAssetIds.end())
        {
            LLUUID origAssetId;
            if (const LLTextureEntry* te = obj->getTE(face))
            {
                origAssetId = te->getID();
            }
            if (origAssetId.isNull())
            {
                if (LLViewerTexture* curImg = obj->getTEImage(face))
                {
                    origAssetId = curImg->getID();
                }
            }
            if (origAssetId.notNull())
            {
                gOrigFaceAssetIds[key] = origAssetId;
            }
        }
        if (obj->getRenderMaterialID(face).notNull())
        {
            obj->setRenderMaterialID(face, LLUUID::null, false);
        }
        if (obj->getTEImage(face) != tex)
        {
            obj->setTEImage(face, tex);
            obj->setTEFullbright(face, true);
        }
        if (obj->mDrawable.notNull() && face < obj->mDrawable->getNumFaces())
        {
            LLFace* facep = obj->mDrawable->getFace(face);
            if (facep && facep->getTexture() != tex)
            {
                facep->setTexture(tex);
                gPipeline.markTextured(obj->mDrawable);
                gPipeline.markRebuild(obj->mDrawable, LLDrawable::REBUILD_MATERIAL);
            }
        }
    }

    void restoreOriginalFaceTexture(const LLUUID& objId, U8 face)
    {
        if (objId.isNull()) return;
        LLViewerObject* obj = gObjectList.findObject(objId);
        if (!obj || obj->isDead() || face >= obj->getNumTEs()) return;
        const auto it = gOrigFaceAssetIds.find(std::make_pair(objId, face));
        if (it == gOrigFaceAssetIds.end() || it->second.isNull()) return;
        LLViewerFetchedTexture* origTex = LLViewerTextureManager::getFetchedTexture(
            it->second, FTT_DEFAULT, true, LLGLTexture::BOOST_NONE);
        if (!origTex) return;
        if (obj->getTEImage(face) != origTex)
        {
            obj->setTEImage(face, origTex);
        }
        if (obj->mDrawable.notNull() && face < obj->mDrawable->getNumFaces())
        {
            LLFace* facep = obj->mDrawable->getFace(face);
            if (facep && facep->getTexture() != origTex)
            {
                facep->setTexture(origTex);
                gPipeline.markTextured(obj->mDrawable);
                gPipeline.markRebuild(obj->mDrawable, LLDrawable::REBUILD_MATERIAL);
            }
        }
    }

    struct WatchEntry
    {
        LLUUID screenId;
        U8 face = 0;
        LLUUID marqueeId;
        U8 marqueeFace = 0;
        std::string gameKey;
        S32 score = 0;
        S32 hi = 0;
        S32 wave = 1;
        S32 lives = 3;
        std::string state;
        F64 updatedAt = 0.0;
        LLPointer<LLImageRaw> raw;
        LLPointer<LLViewerTexture> tex;
        LLPointer<LLImageRaw> marqueeRaw;
        LLPointer<LLViewerTexture> marqueeTex;
    };
    std::map<LLUUID, WatchEntry> gWatchScreens;

    void paintWatchScreen(WatchEntry& w, const std::string& title)
    {
        const WolfCoreApi* wc = wolfcoreGamesApi();
        if (!wc || !wc->games_render_watch) return;
        ensurePinballSkinsUploaded(wc, nullptr);
        if (w.gameKey == "pinball")
        {
            if (w.marqueeId.notNull())
            {
                std::vector<U8> rgba(512u * 512u * 4u, 0u);
                wc->games_render_watch(nullptr, w.gameKey.c_str(), title.c_str(),
                                       w.score, w.hi, w.wave, llmax(1, w.lives),
                                       LLFrameTimer::getElapsedSeconds(), rgba.data(), 512, 512);
                uploadRGBAToTexture(rgba.data(), 512, 512, w.marqueeRaw, w.marqueeTex);
                bindTextureToObject(gObjectList.findObject(w.marqueeId), w.marqueeFace, w.marqueeTex.get());
            }
            return;
        }
        std::vector<U8> rgba(512u * 512u * 4u, 0u);
        wc->games_render_watch(nullptr, w.gameKey.c_str(), title.c_str(),
                               w.score, w.hi, w.wave, w.lives,
                               LLFrameTimer::getElapsedSeconds(), rgba.data(), 512, 512);
        uploadRGBAToTexture(rgba.data(), 512, 512, w.raw, w.tex);
        bindTextureToObject(gObjectList.findObject(w.screenId), w.face, w.tex.get());
    }
} // namespace

// =========================================================================
// WolfGames Singleton
// =========================================================================
WolfGames::WolfGames()
{
    ensureDispatcher();
}

void WolfGames::ensureDispatcher()
{
    if (!gGenericDispatcher.isHandlerPresent("WolfArcade"))
    {
        gGenericDispatcher.addHandler("WolfArcade", &sArcadeHandler);
    }
}

const char* WolfGames::gameKey(EGame g)
{
    if (g < 0 || g >= G_COUNT) return "defender";
    return GAME_KEYS[g];
}

const char* WolfGames::gameTitle(EGame g)
{
    if (g < 0 || g >= G_COUNT) return "Star Defender";
    return GAME_TITLES[g];
}

const char* WolfGames::gameShortTitle(EGame g)
{
    if (g < 0 || g >= G_COUNT) return "Defender";
    return GAME_SHORT_TITLES[g];
}

bool WolfGames::isCabinetGame(EGame g)
{
    return g >= G_DEFENDER && g <= G_PINBALL;
}

bool WolfGames::isBoardGame(EGame g)
{
    return g >= G_LUDO && g <= G_DRAUGHTS;
}

bool WolfGames::supports3DPieces(EGame g)
{
    return g == G_LUDO || g == G_MARBLE || g == G_CHESS || g == G_DRAUGHTS;
}

WolfGames::EGame WolfGames::parseGameKey(const std::string& key)
{
    std::string k = key;
    std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (k == "blaster" || k == "arcade_blaster") return G_INVADERS;
    if (k == "hoops" || k == "arcade_hoops") return G_PINBALL;
    if (k == "dance" || k == "dance_machine") return G_CHOMP;
    for (S32 i = 0; i < G_COUNT; ++i)
    {
        if (k == GAME_KEYS[i]) return static_cast<EGame>(i);
    }
    return G_DEFENDER;
}

bool WolfGames::onObjectChat(const LLUUID&, S32, const std::string& message)
{
    if (LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        return false;
    }
    static const std::string PREFIX("WolfGames1|");
    if (message.compare(0, PREFIX.size(), PREFIX) != 0) return false;

    std::vector<std::string> parts;
    std::istringstream ss(message);
    std::string tok;
    while (std::getline(ss, tok, '|')) parts.push_back(tok);
    if (parts.size() >= 4 && parts[1] == "open")
    {
        std::string gKey = parts[3];
        EGame game = parseGameKey(gKey);
        LLSD openKey;
        openKey["game"] = gKey;
        openKey["no_rez"] = true;
        LLFloaterReg::showInstance("wolf_games", openKey);
        if (WolfFloaterGames* f = dynamic_cast<WolfFloaterGames*>(LLFloaterReg::findInstance("wolf_games")))
        {
            f->selectGame(game, gKey, false);
        }
        return true;
    }
    return true;
}

void WolfGames::onGenericMessage(const LLUUID&, const std::vector<std::string>& strings)
{
    if (LLGridManager::instanceExists() && LLGridManager::getInstance()->isInSecondLife())
    {
        return;
    }
    auto kv = parseKvList(strings);
    std::string kind = kv["k"];
    WolfFloaterGames* f = dynamic_cast<WolfFloaterGames*>(LLFloaterReg::findInstance("wolf_games"));
    if (kind == "open")
    {
        if (!f || !LLFloater::isVisible(f))
        {
            LLSD openKey;
            openKey["no_rez"] = true;
            openKey["game"] = kv.count("game") ? kv["game"] : "defender";
            LLFloaterReg::showInstance("wolf_games", openKey);
            f = dynamic_cast<WolfFloaterGames*>(LLFloaterReg::findInstance("wolf_games"));
        }
        if (f) f->onServerOpenOrReady(kv, true);
    }
    else if (kind == "ready")
    {
        if (f) f->onServerOpenOrReady(kv, false);
    }
    else if (kind == "err")
    {
        if (f) f->onServerError(kv);
    }
    else if (kind == "closed")
    {
        if (f) f->onServerClosed(kv);
    }
    else if (kind == "rolled")
    {
        if (f) f->onServerRolled(kv);
    }
    else if (kind == "board")
    {
        if (f) f->onServerBoard(kv);
    }
    else if (kind == "watch")
    {
        if (f) f->onServerWatch(kv);
        else
        {
            LLUUID scrId(kv["screen"]);
            if (scrId.notNull())
            {
                auto& w = gWatchScreens[scrId];
                w.screenId = scrId;
                w.face = (U8)llclamp(std::atoi(kv["face"].c_str()), 0, 8);
                w.marqueeId = kv["marquee"].empty() ? LLUUID::null : LLUUID(kv["marquee"]);
                w.marqueeFace = (U8)llclamp(std::atoi(kv["mface"].c_str()), 0, 8);
                w.gameKey = kv["game"];
                w.score = std::atoi(kv["score"].c_str());
                w.hi = std::atoi(kv["hi"].c_str());
                w.wave = llmax(1, std::atoi(kv["wave"].c_str()));
                w.lives = std::atoi(kv["lives"].c_str());
                w.state = kv["state"];
                w.updatedAt = LLFrameTimer::getElapsedSeconds();
                paintWatchScreen(w, gameTitle(parseGameKey(w.gameKey)));
            }
        }
    }
}

bool WolfGames::onWorldLeftClick(const LLPickInfo& pick, bool doubleClick)
{
    if (!WolfGrid::isOnWolfTerritories()) return false;
    LLViewerObject* obj = pick.getObject().get();
    if (!obj || obj->isDead() || obj->isAvatar() || obj->isAttachment()) return false;
    LLViewerObject* root = obj->getRootEdit();
    if (!root) root = obj;

    const LLVector3 avPos = gAgent.getPositionAgent();
    const F32 distSq = (obj->getPositionAgent() - avPos).magVecSquared();
    WolfObjectProps::instance().want(root, true);

    WolfFloaterGames* f = dynamic_cast<WolfFloaterGames*>(LLFloaterReg::findInstance("wolf_games"));
    if (f && LLFloater::isVisible(f) && f->activeRootId().notNull() && isBoardGame(f->currentGame()))
    {
        LLViewerObject* activeRoot = gObjectList.findObject(f->activeRootId());
        if (activeRoot && !activeRoot->isDead())
        {
            bool isTableClick = (root->getID() == activeRoot->getID());
            bool isPieceAboveTable = false;
            if (!isTableClick && obj->getVolume() && isWolfArcadePieceMesh(obj->getVolume()->getParams().getSculptID()))
            {
                LLVector3 diff = root->getPositionAgent() - activeRoot->getPositionAgent();
                isPieceAboveTable = (diff.mV[VX] * diff.mV[VX] + diff.mV[VY] * diff.mV[VY]) < 1.0f && diff.mV[VZ] >= 0.4f && diff.mV[VZ] <= 1.3f;
            }
            if (isTableClick || isPieceAboveTable)
            {
                LLVector3 hitAgent = gAgent.getPosAgentFromGlobal(pick.mPosGlobal);
                LLVector3 camAgent = LLViewerCamera::getInstance()->getOrigin();
                LLVector3 rootAgent = activeRoot->getPositionAgent();
                LLQuaternion invRot = ~activeRoot->getRenderRotation();
                LLVector3 localOrig = (camAgent - rootAgent) * invRot;
                LLVector3 localHit  = (hitAgent - rootAgent) * invRot;
                LLVector3 dir = localHit - localOrig;
                if (std::fabs(dir.mV[VZ]) > 1e-4f)
                {
                    F32 t = (0.803f - localOrig.mV[VZ]) / dir.mV[VZ];
                    if (t > 0.f)
                    {
                        LLVector3 pt = localOrig + dir * t;
                        if (std::fabs(pt.mV[VX]) <= 0.58f && std::fabs(pt.mV[VY]) <= 0.58f)
                        {
                            F32 fx = llclamp((0.56f - pt.mV[VY]) / 1.12f, 0.f, 0.999f) * 512.f;
                            F32 fy = llclamp((0.56f - pt.mV[VX]) / 1.12f, 0.f, 0.999f) * 512.f;
                            f->onBoardClick(fx, fy, doubleClick);
                            return true;
                        }
                    }
                }
            }
        }
    }

    if (f && LLFloater::isVisible(f) && f->currentGame() == WolfGames::G_PINBALL && f->activeRootId() == root->getID())
    {
        LLVector3 hitAgent = gAgent.getPosAgentFromGlobal(pick.mPosGlobal);
        LLVector3 localHit = (hitAgent - root->getPositionAgent()) * ~root->getRenderRotation();
        f->onPinballWorldClick(localHit.mV[VY], doubleClick);
        return true;
    }

    if (doubleClick) return false;

    if (!linksetIsWolfArcade(obj)) return false;

    if (distSq > 8.5f * 8.5f)
    {
        if (f) f->setStatus("[!] Walk closer to that machine to play.", true);
        return false;
    }
    if (!f || !LLFloater::isVisible(f) || f->activeRootId() != root->getID())
    {
        std::string cmd = "WA1|use|root=" + root->getID().asString();
        FSNearbyChat::sendChatFromViewerFinal(cmd, cmd, CHAT_TYPE_NORMAL, false, ARCADE_CHANNEL);
        return true;
    }
    return false;
}

// =========================================================================
// WolfFloaterGames Impl (thin WolfCore wrapper)
// =========================================================================
struct WolfFloaterGames::Impl
{
    WolfCoreGames* wcGames = nullptr;
    WolfCoreGamesView view{};

    LLPointer<LLImageRaw> arcadeRaw;
    LLPointer<LLImageRaw> pinballRaw;
    LLPointer<LLImageRaw> pinballBackboxRaw;
    LLPointer<LLImageRaw> tableRaw;
    LLPointer<LLViewerTexture> arcadeTex;
    LLPointer<LLViewerTexture> pinballTex;
    LLPointer<LLViewerTexture> pinballBackboxTex;
    LLPointer<LLViewerTexture> tableTex;

    bool paused = false;
    bool keys[8]{};
    bool prevFire = false, prevBomb = false, prevHyper = false, prevStart = false, prevPinUp = false;
    bool flipL = false, flipR = false, pinDown = false, pinUpNudge = false;
    S32 heldBtn = H_NONE;
    F64 clickFlipLUntil = 0.0;
    F64 clickFlipRUntil = 0.0;
    F64 clickLaunchUntil = 0.0;

    F64 lastTick = 0.0;
    bool initialized = false;
};

WolfFloaterGames::WolfFloaterGames(const LLSD& key)
:   LLFloater(key),
    mImpl(std::make_unique<Impl>())
{
    WolfGames::instance().ensureDispatcher();
    if (const WolfCoreApi* wc = wolfcoreGamesApi())
    {
        mImpl->wcGames = wc->games_create(&onWolfCoreSfx, nullptr);
        ensurePinballSkinsUploaded(wc, mImpl->wcGames);
        ensureArcadeWavs(wc);
    }
    else
    {
        setStatus("WolfCore module missing — install official WolfViewer release to play.", true);
    }
    mImpl->lastTick = LLFrameTimer::getTotalSeconds();
    mImpl->initialized = true;
}

WolfFloaterGames::~WolfFloaterGames()
{
    ++mNetGen;
    if (mImpl && mImpl->wcGames)
    {
        if (const WolfCoreApi* wc = wolfcoreGamesApi())
        {
            wc->games_destroy(mImpl->wcGames);
        }
        mImpl->wcGames = nullptr;
    }
}

bool WolfFloaterGames::postBuild()
{
    setBackgroundVisible(false);
    setBackgroundOpaque(false);
    setBorderVisible(false);
    if (LLDragHandle* dh = getDragHandle())
    {
        dh->setEnabled(false);
        dh->setVisible(false);
    }
    mCanvas = getChild<WolfGamesCanvas>("wg_canvas");
    mCanvas->setOwner(this);
    ensureFramebuffers();
    syncConsoleGeometry();
    return true;
}

void WolfFloaterGames::ensureFramebuffers()
{
    // Textures are lazily created and updated on the first rendered WolfCore frame.
}

void WolfFloaterGames::onOpen(const LLSD& key)
{
    WolfGames::instance().ensureDispatcher();
    ensureFramebuffers();
    mImpl->lastTick = LLFrameTimer::getTotalSeconds();
    mManualHudScreen = false;
    mLayoutCentered = false;

    const bool noRez = key.isMap() && key.has("no_rez") && key["no_rez"].asBoolean();
    std::string gKey = key.isString() ? key.asString() : (key.isMap() && key.has("game") ? key["game"].asString() : "");
    WolfGames::EGame target = gKey.empty() ? WolfGames::G_DEFENDER : WolfGames::parseGameKey(gKey);
    selectGame(target, gKey, !noRez);
    syncConsoleGeometry();
    if (mCanvas) gFocusMgr.setKeyboardFocus(mCanvas);
}

void WolfFloaterGames::onClose(bool app_quitting)
{
    mPendingAutoFocus = false;
    setFocusScreen(false);
    unbindActiveMachineTextures();
    if (!app_quitting && mRootId.notNull() && !mIsPermanent)
    {
        sendIntent("WA1|close|root=" + mRootId.asString());
    }
    mRootId.setNull();
    mScreenId.setNull();
    mMarqueeId.setNull();
    mIsPermanent = false;
}

void WolfFloaterGames::setStatus(const std::string& text, bool isError)
{
    mStatusText = isError ? ("[!] " + text) : text;
    mStatusIsError = isError;
}

void WolfFloaterGames::sendIntent(const std::string& payload)
{
    if (!WolfGrid::isOnWolfTerritories() || !gAgent.getRegion()) return;
    FSNearbyChat::sendChatFromViewerFinal(payload, payload, CHAT_TYPE_NORMAL, false, ARCADE_CHANNEL);
}

void WolfFloaterGames::pushTablePieces()
{
    if (mRootId.isNull() || !WolfGrid::isOnWolfTerritoriesConfirmed()) return;
    if (!WolfGames::supports3DPieces(mCurrentGame)) return;
    const WolfCoreApi* wc = wolfcoreGamesApi();
    if (!wc || !mImpl->wcGames) return;
    char state[1024] = {};
    wc->games_action(mImpl->wcGames, WC_ACT_ENCODE_PIECES, static_cast<int32_t>(mCurrentGame), 0, 0, nullptr, state, sizeof(state));
    if (!state[0]) return;
    sendIntent(llformat("WA1|pieces|root=%s|game=%s|state=%s",
        mRootId.asString().c_str(), WolfGames::gameKey(mCurrentGame), state));
}

void WolfFloaterGames::requestRez(bool permanent, bool replaceCurrent)
{
    if (mCurrentGame == WolfGames::G_SCORES)
    {
        setStatus("Select one of the 12 games above to rez its machine in-world.", true);
        return;
    }
    if (!WolfGrid::isOnWolfTerritories() || !gAgent.getRegion())
    {
        setStatus("WolfGames requires connecting to Wolf Territories Grid.", true);
        return;
    }
    if (!replaceCurrent)
    {
        unbindActiveMachineTextures();
        mRootId.setNull();
        mScreenId.setNull();
        mMarqueeId.setNull();
        mIsPermanent = false;
    }

    const LLVector3 pos = gAgent.getPositionAgent();
    LLVector3 at = gAgent.getFrameAgent().getAtAxis();
    at.mV[VZ] = 0.f;
    if (at.magVecSquared() < 0.0001f) at.setVec(1.f, 0.f, 0.f);
    at.normalize();
    F32 yawRad = std::atan2(at.mV[VY], at.mV[VX]);
    F32 yawDeg = yawRad * 180.f / PI_F;
    F32 rz = pos.mV[VZ] - 0.92f;
    if (isAgentAvatarValid()) rz = pos.mV[VZ] - gAgentAvatarp->mBodySize.mV[VZ] * 0.5f;
    F32 rx = pos.mV[VX] + at.mV[VX] * 2.1f;
    F32 ry = pos.mV[VY] + at.mV[VY] * 2.1f;

    std::string keepStr = permanent ? "1" : "auto";
    std::string cmd = llformat("WA1|rez|game=%s|keep=%s|x=%.3f|y=%.3f|z=%.3f|yaw=%.2f",
        WolfGames::gameKey(mCurrentGame), keepStr.c_str(), rx, ry, rz, yawDeg);
    sendIntent(cmd);
    setStatus("Placing " + std::string(WolfGames::gameTitle(mCurrentGame)) + " in front of you...");
}

void WolfFloaterGames::requestDeleteMachine()
{
    if (mRootId.isNull())
    {
        setStatus("No active machine selected to delete.", true);
        return;
    }
    sendIntent("WA1|delete|root=" + mRootId.asString());
    setStatus("Removing machine from region...");
}

void WolfFloaterGames::setFocusScreen(bool enable)
{
    if (!enable)
    {
        mPendingAutoFocus = false;
        if (!mFocusScreen) return;
        mFocusScreen = false;
        gAgentCamera.setFocusOnAvatar(true, true, false);
        return;
    }
    mFocusScreen = true;
    mPendingAutoFocus = true;
    mAutoFocusDeadline = LLFrameTimer::getTotalSeconds() + 3.0;
    updateCameraFocus();
}

void WolfFloaterGames::toggleFocusScreen()
{
    if (mFocusScreen) { setFocusScreen(false); return; }
    if (mScreenId.isNull()) { setStatus("No 3D screen bound yet — click Rez New or click a machine.", true); return; }
    setFocusScreen(true);
}

void WolfFloaterGames::updateCameraFocus()
{
    if (!mFocusScreen || !mPendingAutoFocus) return;
    LLViewerObject* scr = gObjectList.findObject(mScreenId);
    if (!scr || scr->isDead())
    {
        if (LLFrameTimer::getTotalSeconds() > mAutoFocusDeadline) { mPendingAutoFocus = false; mFocusScreen = false; }
        return;
    }
    const LLVector3d scrGlobal = scr->getPositionGlobal();
    if (scrGlobal.magVecSquared() < 1.0) return;

    LLViewerObject* root = scr->getRootEdit() ? (LLViewerObject*)scr->getRootEdit() : scr;
    const LLQuaternion rot = root->getRotationRegion();
    LLVector3d focusPos = scrGlobal;
    LLVector3d camPos;
    if (WolfGames::isBoardGame(mCurrentGame))
    {
        camPos = focusPos + LLVector3d(LLVector3(-0.98f, 0.f, 1.28f) * rot);
    }
    else if (mCurrentGame == WolfGames::G_PINBALL)
    {
        focusPos += LLVector3d(LLVector3(0.06f, 0.f, 0.22f) * rot);
        camPos = scrGlobal + LLVector3d(LLVector3(-1.18f, 0.f, 0.90f) * rot);
    }
    else
    {
        focusPos += LLVector3d(LLVector3(0.f, 0.f, -0.06f) * rot);
        camPos = focusPos + LLVector3d(LLVector3(-1.26f, 0.f, 0.10f) * rot);
    }
    gAgentCamera.setFocusOnAvatar(false, false);
    gAgentCamera.setCameraPosAndFocusGlobal(camPos, focusPos, mScreenId);
    mPendingAutoFocus = false;
}

void WolfFloaterGames::toggleHudScreen()
{
    mManualHudScreen = !mManualHudScreen;
    mShowHudScreen = (mCurrentGame == WolfGames::G_SCORES) || mManualHudScreen;
}

void WolfFloaterGames::toggleSfx()
{
    mSfxEnabled = !mSfxEnabled;
    if (mSfxEnabled) onWolfCoreSfx(nullptr, 0u, 0.45f);
    setStatus(mSfxEnabled ? "Arcade SFX enabled." : "Arcade SFX muted.");
}

void WolfFloaterGames::startOrResetCurrentGame()
{
    mImpl->paused = false;
    mLastScoreSubmittedScore = -1;
    if (mCurrentGame == WolfGames::G_SCORES)
    {
        onWolfCoreSfx(nullptr, 0u, mSfxEnabled ? 0.55f : 0.f);
        fetchLeaderboard(mScoresGame);
        setStatus(std::string("Playing ") + WolfGames::gameTitle(mCurrentGame) + "!");
        return;
    }
    const WolfCoreApi* wc = wolfcoreGamesApi();
    if (!wc || !mImpl->wcGames) return;
    char msg[160] = {};
    const int32_t res = wc->games_action(mImpl->wcGames, WC_ACT_START_OR_RESET, static_cast<int32_t>(mCurrentGame),
                                         mSfxEnabled ? 1 : 0, 0, nullptr, msg, sizeof(msg));
    if (res & WC_RES_PUSH_PIECES) pushTablePieces();
    setStatus(msg[0] ? std::string(msg) : (std::string("Playing ") + WolfGames::gameTitle(mCurrentGame) + "!"));
}

void WolfFloaterGames::selectGame(WolfGames::EGame game, const std::string& subVariant, bool rezOrSwap)
{
    mCurrentGame = game;
    mImpl->paused = false;
    mLastScoreSubmittedScore = -1;
    mShowHudScreen = (game == WolfGames::G_SCORES) ? true : mManualHudScreen;

    if (const WolfCoreApi* wc = wolfcoreGamesApi())
    {
        if (mImpl->wcGames && !subVariant.empty())
        {
            wc->games_action(mImpl->wcGames, WC_ACT_SELECT_GAME, static_cast<int32_t>(game), 0, 0, subVariant.c_str(), nullptr, 0);
        }
    }

    if (game == WolfGames::G_SCORES)
    {
        fetchLeaderboard(mScoresGame);
        return;
    }

    mScoresGame = game;
    fetchLeaderboard(game);

    if (rezOrSwap && WolfGrid::isOnWolfTerritories() && gAgent.getRegion())
    {
        bool swapInPlace = false;
        if (mRootId.notNull())
        {
            if (!mIsPermanent)
            {
                swapInPlace = true;
            }
            else if (LLViewerObject* curObj = gObjectList.findObject(mRootId))
            {
                swapInPlace = ((curObj->getPositionAgent() - gAgent.getPositionAgent()).magVecSquared() <= 2.8f * 2.8f);
            }
        }
        if (swapInPlace)
        {
            unbindActiveMachineTextures();
            if (mScreenId.notNull()) gOrigFaceAssetIds.erase(std::make_pair(mScreenId, mScreenFace));
            if (mMarqueeId.notNull()) gOrigFaceAssetIds.erase(std::make_pair(mMarqueeId, mMarqueeFace));
            sendIntent("WA1|game|root=" + mRootId.asString() + "|game=" + WolfGames::gameKey(game));
        }
        else
        {
            requestRez(false, false);
        }
    }

    setStatus(WolfGames::isBoardGame(game)
        ? std::string(WolfGames::gameTitle(game)) + " ready — click directly on the 3D board to play!"
        : std::string(WolfGames::gameTitle(game)) + " loaded — press Start / Coin or Fire to play!");
}

void WolfFloaterGames::onServerOpenOrReady(const std::map<std::string, std::string>& kv, bool)
{
    auto itRoot = kv.find("root");
    auto itScreen = kv.find("screen");
    auto itFace = kv.find("face");
    auto itMarquee = kv.find("marquee");
    auto itMFace = kv.find("mface");

    const LLUUID newRootId = (itRoot != kv.end()) ? LLUUID(itRoot->second) : mRootId;
    const LLUUID newScreenId = (itScreen != kv.end()) ? LLUUID(itScreen->second) : mScreenId;
    const U8 newScreenFace = (itFace != kv.end()) ? (U8)llclamp(std::atoi(itFace->second.c_str()), 0, 8) : mScreenFace;
    const LLUUID newMarqueeId = (itMarquee != kv.end() && !itMarquee->second.empty()) ? LLUUID(itMarquee->second) : LLUUID::null;
    const U8 newMarqueeFace = (itMFace != kv.end()) ? (U8)llclamp(std::atoi(itMFace->second.c_str()), 0, 8) : 0;

    if (newScreenId != mScreenId || newScreenFace != mScreenFace ||
        newMarqueeId != mMarqueeId || newMarqueeFace != mMarqueeFace)
    {
        unbindActiveMachineTextures();
    }

    auto itGame = kv.find("game");
    if (itGame != kv.end())
    {
        WolfGames::EGame g = WolfGames::parseGameKey(itGame->second);
        if (g != mCurrentGame)
        {
            mCurrentGame = g;
            mScoresGame = g;
            mShowHudScreen = mManualHudScreen;
            fetchLeaderboard(g);
            if (const WolfCoreApi* wc = wolfcoreGamesApi())
            {
                if (mImpl && mImpl->wcGames)
                {
                    wc->games_action(mImpl->wcGames, WC_ACT_SELECT_GAME, static_cast<int32_t>(g),
                                     0, 0, itGame->second.c_str(), nullptr, 0);
                }
            }
            if (mImpl)
            {
                mImpl->arcadeTex = nullptr;
                mImpl->pinballTex = nullptr;
                mImpl->pinballBackboxTex = nullptr;
                mImpl->tableTex = nullptr;
            }
        }
    }

    mRootId = newRootId;
    mScreenId = newScreenId;
    mScreenFace = newScreenFace;
    mMarqueeId = newMarqueeId;
    mMarqueeFace = newMarqueeFace;
    if (mScreenId.notNull()) gWatchScreens.erase(mScreenId);
    auto itKeep = kv.find("keep");
    mIsPermanent = (itKeep != kv.end() && itKeep->second == "1");

    auto itState = kv.find("state");
    if (itState != kv.end() && !itState->second.empty())
    {
        if (const WolfCoreApi* wc = wolfcoreGamesApi())
        {
            if (mImpl->wcGames)
            {
                wc->games_action(mImpl->wcGames, WC_ACT_APPLY_BOARD_STATE, static_cast<int32_t>(mCurrentGame),
                                 0, 0, itState->second.c_str(), nullptr, 0);
            }
        }
    }

    mFocusScreen = true;
    mPendingAutoFocus = true;
    mAutoFocusDeadline = LLFrameTimer::getTotalSeconds() + 6.0;
    updateCameraFocus();
    setStatus(std::string(WolfGames::gameTitle(mCurrentGame)) +
        (mIsPermanent ? " ready in Games Room (stays in-world)." : " ready in-world!"));
}

void WolfFloaterGames::onServerError(const std::map<std::string, std::string>& kv)
{
    auto itMsg = kv.find("msg");
    setStatus(itMsg != kv.end() ? itMsg->second : "Arcade region request failed.", true);
}

void WolfFloaterGames::onServerClosed(const std::map<std::string, std::string>& kv)
{
    auto itRoot = kv.find("root");
    if (itRoot != kv.end() && LLUUID(itRoot->second) == mRootId)
    {
        unbindActiveMachineTextures();
        mRootId.setNull();
        mScreenId.setNull();
        mMarqueeId.setNull();
        mIsPermanent = false;
        setStatus("Machine removed from region.");
    }
}

void WolfFloaterGames::onServerRolled(const std::map<std::string, std::string>& kv)
{
    auto itRoot = kv.find("root");
    if (itRoot != kv.end() && mRootId.notNull() && LLUUID(itRoot->second) != mRootId) return;
    S32 pip = llclamp(std::atoi(kv.count("die") ? kv.at("die").c_str() : "1"), 1, 6);
    if (mCurrentGame == WolfGames::G_LUDO)
    {
        const WolfCoreApi* wc = wolfcoreGamesApi();
        if (!wc || !mImpl->wcGames) return;
        std::string nowStr = llformat("%.6f", LLFrameTimer::getTotalSeconds());
        char msg[160] = {};
        wc->games_action(mImpl->wcGames, WC_ACT_LUDO_SERVER_ROLL, WC_GAME_LUDO,
                         pip, reduceMotion() ? 1 : 0, nowStr.c_str(), msg, sizeof(msg));
        if (msg[0]) setStatus(msg);
    }
}

void WolfFloaterGames::onServerBoard(const std::map<std::string, std::string>& kv)
{
    auto itRoot = kv.find("root");
    if (itRoot != kv.end() && mRootId.notNull() && LLUUID(itRoot->second) != mRootId) return;
    std::string gkey = kv.count("game") ? kv.at("game") : "";
    std::string state = kv.count("state") ? kv.at("state") : "";
    const WolfCoreApi* wc = wolfcoreGamesApi();
    if (!wc || !mImpl->wcGames) return;
    if (gkey == "chess" && mCurrentGame == WolfGames::G_CHESS)
    {
        wc->games_action(mImpl->wcGames, WC_ACT_APPLY_BOARD_STATE, WC_GAME_CHESS, 0, 0, state.c_str(), nullptr, 0);
    }
    else if (gkey == "draughts" && mCurrentGame == WolfGames::G_DRAUGHTS)
    {
        wc->games_action(mImpl->wcGames, WC_ACT_APPLY_BOARD_STATE, WC_GAME_DRAUGHTS, 0, 0, state.c_str(), nullptr, 0);
    }
}

void WolfFloaterGames::onServerWatch(const std::map<std::string, std::string>& kv)
{
    auto itRoot = kv.find("root");
    if (itRoot != kv.end() && LLUUID(itRoot->second) == mRootId) return;
    auto itScr = kv.find("screen");
    if (itScr == kv.end()) return;
    LLUUID scrId(itScr->second);
    if (scrId.isNull()) return;
    auto& w = gWatchScreens[scrId];
    w.screenId = scrId;
    w.face = (U8)llclamp(std::atoi(kv.count("face") ? kv.at("face").c_str() : "0"), 0, 8);
    w.marqueeId = (kv.count("marquee") && !kv.at("marquee").empty()) ? LLUUID(kv.at("marquee")) : LLUUID::null;
    w.marqueeFace = (U8)llclamp(std::atoi(kv.count("mface") ? kv.at("mface").c_str() : "0"), 0, 8);
    w.gameKey = kv.count("game") ? kv.at("game") : "defender";
    w.score = std::atoi(kv.count("score") ? kv.at("score").c_str() : "0");
    w.hi = std::atoi(kv.count("hi") ? kv.at("hi").c_str() : "0");
    w.wave = llmax(1, std::atoi(kv.count("wave") ? kv.at("wave").c_str() : "1"));
    if (kv.count("lives")) w.lives = std::atoi(kv.at("lives").c_str());
    w.updatedAt = LLFrameTimer::getElapsedSeconds();
    paintWatchScreen(w, WolfGames::gameTitle(WolfGames::parseGameKey(w.gameKey)));
}

void WolfFloaterGames::unbindActiveMachineTextures()
{
    restoreOriginalFaceTexture(mScreenId, mScreenFace);
    restoreOriginalFaceTexture(mMarqueeId, mMarqueeFace);
    if (mImpl)
    {
        mImpl->arcadeTex = nullptr;
        mImpl->pinballTex = nullptr;
        mImpl->pinballBackboxTex = nullptr;
        mImpl->tableTex = nullptr;
    }
}

void WolfFloaterGames::bindScreenTexture()
{
    ensureFramebuffers();
    if (mScreenId.notNull())
    {
        LLViewerObject* obj = gObjectList.findObject(mScreenId);
        if (obj && !obj->isDead() && mScreenFace < obj->getNumTEs())
        {
            LLViewerTexture* targetTex = (mCurrentGame == WolfGames::G_PINBALL)
                ? mImpl->pinballTex.get()
                : (WolfGames::isBoardGame(mCurrentGame) ? mImpl->tableTex.get() : mImpl->arcadeTex.get());
            bindTextureToObject(obj, mScreenFace, targetTex);
        }
    }
    if (mCurrentGame == WolfGames::G_PINBALL && mMarqueeId.notNull() && mImpl->pinballBackboxTex.notNull())
    {
        LLViewerObject* mobj = gObjectList.findObject(mMarqueeId);
        bindTextureToObject(mobj, mMarqueeFace, mImpl->pinballBackboxTex.get());
    }
}

void WolfFloaterGames::syncConsoleGeometry()
{
    setBorderVisible(false);
    if (LLDragHandle* dh = getDragHandle())
    {
        if (dh->getVisible()) dh->setVisible(false);
        if (dh->getEnabled()) dh->setEnabled(false);
    }
    LLView* parent = getParent();
    if (!parent) return;
    const S32 pw = parent->getRect().getWidth();
    const S32 ph = parent->getRect().getHeight();
    S32 targetW = llmin(1140, llmax(760, pw - 8));
    S32 targetH = mShowHudScreen ? llmin(560, llmax(260, ph - 60)) : 168;

    S32 tb = 0;
    if (gToolBarView)
    {
        if (LLView* bp = gToolBarView->findChildView("bottom_toolbar_panel", true))
        {
            if (bp->isInVisibleChain())
            {
                const LLRect sr = bp->calcScreenRect();
                S32 lx = 0, ly = 0;
                parent->screenPointToLocal(sr.mLeft, sr.mTop, &lx, &ly);
                tb = llclamp(ly, 0, (S32)(ph * 0.4f));
            }
        }
    }

    const LLRect r = getRect();
    if (r.getWidth() != targetW || r.getHeight() != targetH)
    {
        reshape(targetW, targetH);
    }
    if (mCanvas)
    {
        const LLRect lr = getLocalRect();
        if (mCanvas->getRect() != lr) mCanvas->setShape(lr);
    }
    S32 lx = llmax(4, (pw - targetW) / 2);
    S32 by = llclamp(tb + 4, 4, llmax(4, ph - targetH - 4));
    if (r.mLeft != lx || r.mBottom != by)
    {
        setOrigin(lx, by);
    }
    mLastTargetH = targetH;
    mLayoutCentered = true;
}

void WolfFloaterGames::onBoardClick(F32 fx, F32 fy, bool doubleClick)
{
    const WolfCoreApi* wc = wolfcoreGamesApi();
    if (!wc || !mImpl->wcGames) return;
    char msg[160] = {};
    const int32_t res = wc->games_action(mImpl->wcGames, WC_ACT_BOARD_CLICK, static_cast<int32_t>(mCurrentGame),
                                         static_cast<int32_t>(std::lround(fx * 1000.f)),
                                         static_cast<int32_t>(std::lround(fy * 1000.f)),
                                         doubleClick ? "1" : "0", msg, sizeof(msg));
    if (msg[0]) setStatus(msg);
    if (res & WC_RES_PUSH_PIECES) pushTablePieces();
    if (res & WC_RES_GAME_OVER)
    {
        const S32 sc = wc->games_action(mImpl->wcGames, WC_ACT_LAST_SCORE, static_cast<int32_t>(mCurrentGame), 0, 0, nullptr, nullptr, 0);
        onScoreFinished(mCurrentGame, sc, (res & WC_RES_WON) != 0);
    }
    if (res & WC_RES_MP_PUSH) pushMultiplayerRequest("state_push", "");
}

void WolfFloaterGames::onPinballWorldClick(F32 localY, bool)
{
    if (mCanvas) gFocusMgr.setKeyboardFocus(mCanvas);
    const WolfCoreApi* wc = wolfcoreGamesApi();
    if (!wc || !mImpl->wcGames) return;
    const F64 now = LLFrameTimer::getTotalSeconds();
    if (wc->games_action(mImpl->wcGames, WC_ACT_IS_PLAYING, WC_GAME_PINBALL, 0, 0, nullptr, nullptr, 0) == 0)
    {
        startOrResetCurrentGame();
        return;
    }
    if (wc->games_action(mImpl->wcGames, WC_ACT_PINBALL_IN_LANE, WC_GAME_PINBALL, 0, 0, nullptr, nullptr, 0) != 0)
    {
        mImpl->clickLaunchUntil = now + 0.16;
    }
    else if (localY >= 0.f)
    {
        mImpl->clickFlipLUntil = now + 0.16;
    }
    else
    {
        mImpl->clickFlipRUntil = now + 0.16;
    }
}

void WolfFloaterGames::onScoreFinished(WolfGames::EGame game, S32 score, bool won)
{
    if (!WolfGrid::isOnWolfTerritoriesConfirmed()) return;
    if (score <= 0 && !won) return;
    if (score == mLastScoreSubmittedScore) return;
    mLastScoreSubmittedScore = score;
    std::string body = "op=submit_score&game_type=" + std::string(WolfGames::gameKey(game))
        + llformat("&score=%d&won=%d", score, won ? 1 : 0);
    LLHandle<LLFloater> h = getHandle();
    U32 gen = mNetGen;
    LLCoros::instance().launch("WolfGamesScore", [h, gen, body, game]() {
        LLSD reply = postGames(body);
        WolfFloaterGames* f = dynamic_cast<WolfFloaterGames*>(h.get());
        if (!f || f->mNetGen != gen) return;
        if (reply.isMap() && reply["ok"].asBoolean() && reply.has("personal"))
        {
            S32 best = reply["personal"]["best_score"].asInteger();
            f->mPersonalBest = llmax(f->mPersonalBest, best);
            f->setStatus(llformat("%s score %d saved! Personal Best: %d", WolfGames::gameTitle(game), (S32)f->mLastScoreSubmittedScore, best));
            f->fetchLeaderboard(game);
        }
        else if (reply.isMap() && reply.has("error"))
        {
            f->setStatus(reply["error"].asString(), true);
        }
    });
}

void WolfFloaterGames::fetchLeaderboard(WolfGames::EGame game)
{
    mScoresGame = game;
    if (!WolfGrid::isOnWolfTerritoriesConfirmed()) return;
    std::string body = "op=scores&game_type=" + std::string(WolfGames::gameKey(game));
    LLHandle<LLFloater> h = getHandle();
    U32 gen = mNetGen;
    LLCoros::instance().launch("WolfGamesBoard", [h, gen, body, game]() {
        LLSD reply = postGames(body);
        WolfFloaterGames* f = dynamic_cast<WolfFloaterGames*>(h.get());
        if (!f || f->mNetGen != gen) return;
        if (!reply.isMap() || !reply["ok"].asBoolean()) return;
        f->mLeaderboard.clear();
        if (reply.has("scores") && reply["scores"].isArray())
        {
            S32 top = 0;
            for (const LLSD& row : llsd::inArray(reply["scores"]))
            {
                LeaderboardEntry e;
                e.name = row["name"].asString();
                e.best_score = row["best_score"].asInteger();
                e.wins = row["wins"].asInteger();
                e.games = row["games"].asInteger();
                if (e.best_score > top) top = e.best_score;
                f->mLeaderboard.push_back(e);
            }
            if (game == f->mCurrentGame) f->mPersonalBest = llmax(f->mPersonalBest, top);
        }
        f->mTables.clear();
        if (reply.has("tables") && reply["tables"].isArray())
        {
            for (const LLSD& row : llsd::inArray(reply["tables"]))
            {
                TableSummary ts;
                ts.id = (S64)row["id"].asInteger();
                ts.game_type = row["game_type"].asString();
                ts.label = row["label"].asString();
                ts.region = row["region"].asString();
                ts.state = row["state"].asString();
                ts.player_count = row["player_count"].asInteger();
                f->mTables.push_back(ts);
            }
        }
    });
}

void WolfFloaterGames::pushMultiplayerRequest(const std::string& op, const std::string& extra)
{
    if (!WolfGrid::isOnWolfTerritoriesConfirmed())
    {
        setStatus("Online multiplayer rooms require Wolf Territories login.", true);
        return;
    }
    const WolfCoreApi* wc = wolfcoreGamesApi();
    if (!wc || !mImpl->wcGames) return;

    const WolfGames::EGame game = mCurrentGame;
    LLSD boardState;
    S64 tid = 0;
    S32 ver = 0;
    S32 turnIdx = 0;
    std::string stateStr = "playing";

    auto splitPipe = [](const std::string& s) {
        std::vector<std::string> out;
        std::string cur;
        for (char c : s) { if (c == '|') { out.push_back(cur); cur.clear(); } else cur.push_back(c); }
        out.push_back(cur);
        return out;
    };

    char stateBuf[512] = {};
    if (game == WolfGames::G_LUDO)
    {
        wc->games_action(mImpl->wcGames, WC_ACT_MP_GET_LUDO, WC_GAME_LUDO, 0, 0, nullptr, stateBuf, sizeof(stateBuf));
        auto p = splitPipe(stateBuf);
        if (p.size() >= 7u)
        {
            tid = std::atoll(p[1].c_str());
            ver = std::atoi(p[2].c_str());
            turnIdx = std::atoi(p[3].c_str());
            stateStr = (std::atoi(p[4].c_str()) != 0) ? "finished" : "playing";
            boardState["die"] = std::atoi(p[5].c_str());
            LLSD toks;
            std::stringstream ss(p[6]);
            std::string item;
            while (std::getline(ss, item, ',')) toks.append(std::atoi(item.c_str()));
            boardState["tokens"] = toks;
        }
    }
    else if (game == WolfGames::G_WORDTILES)
    {
        wc->games_action(mImpl->wcGames, WC_ACT_MP_GET_WT, WC_GAME_WORDTILES, 0, 0, nullptr, stateBuf, sizeof(stateBuf));
        auto p = splitPipe(stateBuf);
        if (p.size() >= 7u)
        {
            tid = std::atoll(p[0].c_str());
            ver = std::atoi(p[1].c_str());
            turnIdx = std::atoi(p[2].c_str());
            stateStr = (std::atoi(p[3].c_str()) != 0) ? "finished" : "playing";
            boardState["s0"] = std::atoi(p[4].c_str());
            boardState["s1"] = std::atoi(p[5].c_str());
            boardState["grid"] = p[6];
        }
    }

    std::string regionName = gAgent.getRegion() ? gAgent.getRegion()->getName() : "";
    std::string body = "op=" + LLURI::escape(op)
        + "&game_type=" + std::string(WolfGames::gameKey(game))
        + llformat("&table_id=%lld&version=%d&turn_index=%d", (long long)tid, ver, turnIdx)
        + "&state=" + stateStr
        + "&region=" + LLURI::escape(regionName)
        + "&board_json=" + LLURI::escape(llsdToJsonStr(boardState));
    if (!extra.empty()) body += "&" + extra;

    LLHandle<LLFloater> h = getHandle();
    U32 gen = mNetGen;
    LLCoros::instance().launch("WolfGamesMulti", [h, gen, body, op]() {
        LLSD reply = postGames(body);
        WolfFloaterGames* f = dynamic_cast<WolfFloaterGames*>(h.get());
        if (!f || f->mNetGen != gen) return;
        if (!reply.isMap() || !reply["ok"].asBoolean())
        {
            if (op != "poll")
            {
                std::string err = reply.isMap() && reply.has("error") ? reply["error"].asString() : "Could not reach game server.";
                f->setStatus(err, true);
            }
            return;
        }
        if (reply["same"].asBoolean()) return;
        const WolfCoreApi* wcCb = wolfcoreGamesApi();
        if (!wcCb || !f->mImpl || !f->mImpl->wcGames) return;

        if (reply.has("table") && reply["table"].isMap())
        {
            const LLSD& tbl = reply["table"];
            S64 id = (S64)tbl["id"].asInteger();
            S32 version = tbl["version"].asInteger();
            S32 turn = tbl["turn_index"].asInteger();
            S32 seat = 0;
            if (tbl.has("players") && tbl["players"].isArray())
            {
                S32 idx = 0;
                for (const LLSD& pl : llsd::inArray(tbl["players"]))
                {
                    if (pl["avatar"].asString() == gAgentID.asString()) seat = idx;
                    ++idx;
                }
            }
            const LLSD& bd = tbl["board"];
            if (tbl["game_type"].asString() == "ludo")
            {
                std::string toks;
                if (bd.isMap() && bd.has("tokens") && bd["tokens"].isArray() && bd["tokens"].size() == 16)
                {
                    S32 i = 0;
                    for (const LLSD& tv : llsd::inArray(bd["tokens"]))
                    {
                        if (i++ > 0) toks += ",";
                        toks += llformat("%d", tv.asInteger());
                    }
                }
                std::string payload = llformat("%lld|%d|%d|%d|%s", (long long)id, version, seat, turn, toks.c_str());
                wcCb->games_action(f->mImpl->wcGames, WC_ACT_MP_SET_LUDO, WC_GAME_LUDO, 0, 0, payload.c_str(), nullptr, 0);
                f->pushTablePieces();
                if (op != "poll") f->setStatus(llformat("Online Ludo Room #%lld synced (Seat %d).", (long long)id, seat + 1));
            }
            else if (tbl["game_type"].asString() == "wordtiles")
            {
                std::string grid = (bd.isMap() && bd.has("grid")) ? bd["grid"].asString() : std::string(225, '.');
                S32 s0 = bd.isMap() ? bd["s0"].asInteger() : 0;
                S32 s1 = bd.isMap() ? bd["s1"].asInteger() : 0;
                std::string payload = llformat("%lld|%d|%d|%d|%d|%d|%s", (long long)id, version, seat, turn, s0, s1, grid.c_str());
                wcCb->games_action(f->mImpl->wcGames, WC_ACT_MP_SET_WT, WC_GAME_WORDTILES, 0, 0, payload.c_str(), nullptr, 0);
                if (op != "poll") f->setStatus(llformat("Online Word Tiles Room #%lld synced (Seat %d).", (long long)id, seat + 1));
            }
        }
    });
}

void WolfFloaterGames::draw()
{
    syncConsoleGeometry();
    ensureFramebuffers();

    const F64 now = LLFrameTimer::getTotalSeconds();
    const F32 dt = llclamp((F32)(now - mImpl->lastTick), 0.001f, 0.05f);
    mImpl->lastTick = now;

    const WolfCoreApi* wc = wolfcoreGamesApi();
    if (wc && mImpl->wcGames)
    {
        const bool clickFlipL  = (now < mImpl->clickFlipLUntil);
        const bool clickFlipR  = (now < mImpl->clickFlipRUntil);
        const bool clickLaunch = (now < mImpl->clickLaunchUntil);
        auto pollKey = [&](KEY k) { return gKeyboard && gKeyboard->getKeyDown(k); };
        const bool heldL = mImpl->keys[0] || (mImpl->heldBtn == H_ACT_LEFT)  || pollKey(KEY_LEFT)  || pollKey('A') || pollKey('a');
        const bool heldR = mImpl->keys[1] || (mImpl->heldBtn == H_ACT_RIGHT) || pollKey(KEY_RIGHT) || pollKey('D') || pollKey('d');
        const bool heldU = mImpl->keys[2] || (mImpl->heldBtn == H_ACT_UP)    || pollKey(KEY_UP)    || pollKey('W') || pollKey('w');
        const bool heldD = mImpl->keys[3] || (mImpl->heldBtn == H_ACT_DOWN)  || pollKey(KEY_DOWN)  || pollKey('S') || pollKey('s');
        const bool heldFire  = mImpl->keys[4] || (mImpl->heldBtn == H_ACT_FIRE)  || pollKey(' ') || pollKey('Z') || pollKey('z');
        const bool heldBomb  = mImpl->keys[5] || (mImpl->heldBtn == H_ACT_BOMB)  || pollKey('X') || pollKey('x');
        const bool heldHyper = mImpl->keys[6] || (mImpl->heldBtn == H_ACT_HYPER) || pollKey('C') || pollKey('c');
        const bool heldStart = mImpl->keys[7] || (mImpl->heldBtn == H_START)     || pollKey('1') || pollKey(KEY_RETURN);

        uint32_t inBits = 0u, pressBits = 0u;
        if (heldL) inBits |= WC_IN_LEFT;
        if (heldR) inBits |= WC_IN_RIGHT;
        if (heldU) inBits |= WC_IN_UP;
        if (heldD) inBits |= WC_IN_DOWN;
        if (heldFire) inBits |= WC_IN_FIRE;
        if (heldBomb) inBits |= WC_IN_BOMB;
        if (heldHyper) inBits |= WC_IN_HYPER;
        if (heldStart) inBits |= WC_IN_START;
        if (heldL) inBits |= WC_IN_FLIP_L;
        if (heldR) inBits |= WC_IN_FLIP_R;

        if (heldFire && !mImpl->prevFire) pressBits |= WC_IN_FIRE;
        if (heldBomb && !mImpl->prevBomb) pressBits |= WC_IN_BOMB;
        if (heldHyper && !mImpl->prevHyper) pressBits |= WC_IN_HYPER;
        if (heldStart && !mImpl->prevStart) pressBits |= WC_IN_START;

        if (mCurrentGame == WolfGames::G_PINBALL)
        {
            const bool shiftL = (gKeyboard && (gKeyboard->currentMask(true) & MASK_SHIFT)) || pollKey('Z') || pollKey('z');
            const bool slashR = pollKey('/') || pollKey('.');
            if (heldL || shiftL || clickFlipL) inBits |= WC_IN_FLIP_L;
            else inBits &= ~WC_IN_FLIP_L;
            if (heldR || slashR || clickFlipR) inBits |= WC_IN_FLIP_R;
            else inBits &= ~WC_IN_FLIP_R;
            if (heldD || pollKey(' ') || (mImpl->heldBtn == H_ACT_FIRE) || clickLaunch)
            {
                inBits |= WC_IN_DOWN | WC_IN_FIRE;
            }
            if (heldU && !mImpl->prevPinUp) pressBits |= WC_IN_UP;
            mImpl->prevPinUp = heldU;
        }
        mImpl->prevFire = heldFire;
        mImpl->prevBomb = heldBomb;
        mImpl->prevHyper = heldHyper;
        mImpl->prevStart = heldStart;

        mImpl->flipL = (inBits & WC_IN_FLIP_L) != 0u;
        mImpl->flipR = (inBits & WC_IN_FLIP_R) != 0u;
        mImpl->pinDown = (inBits & WC_IN_DOWN) != 0u;
        mImpl->pinUpNudge = (inBits & WC_IN_HYPER) != 0u;

        const S32 hi = llmax(mPersonalBest, mLeaderboard.empty() ? 0 : mLeaderboard.front().best_score);
        wc->games_step_and_render(mImpl->wcGames, static_cast<int32_t>(mCurrentGame), now, dt,
                                  inBits, pressBits, hi, mImpl->paused ? 1u : 0u,
                                  mSfxEnabled ? 1u : 0u, reduceMotion() ? 1u : 0u, &mImpl->view);

        if (mImpl->view.status_changed) setStatus(mImpl->view.status_text, mImpl->view.status_is_error != 0u);
        if (mImpl->view.need_push_pieces) pushTablePieces();
        if (mImpl->view.need_mp_poll) pushMultiplayerRequest("poll", "");
        if (mImpl->view.score_event_over) onScoreFinished(mCurrentGame, mImpl->view.score_event_final, mImpl->view.score_event_won != 0u);

        if (mImpl->view.main_dirty && mImpl->view.main_upload_rgba)
        {
            if (mCurrentGame == WolfGames::G_PINBALL)
            {
                uploadRGBAToTexture(mImpl->view.main_upload_rgba, mImpl->view.main_tex_w, mImpl->view.main_tex_h,
                                    mImpl->pinballRaw, mImpl->pinballTex);
                if (mImpl->view.backbox_dirty && mImpl->view.backbox_upload_rgba)
                {
                    uploadRGBAToTexture(mImpl->view.backbox_upload_rgba, mImpl->view.backbox_tex_w, mImpl->view.backbox_tex_h,
                                        mImpl->pinballBackboxRaw, mImpl->pinballBackboxTex);
                }
            }
            else if (WolfGames::isCabinetGame(mCurrentGame))
            {
                uploadRGBAToTexture(mImpl->view.main_upload_rgba, mImpl->view.main_tex_w, mImpl->view.main_tex_h,
                                    mImpl->arcadeRaw, mImpl->arcadeTex);
            }
            else if (WolfGames::isBoardGame(mCurrentGame))
            {
                uploadRGBAToTexture(mImpl->view.main_upload_rgba, mImpl->view.main_tex_w, mImpl->view.main_tex_h,
                                    mImpl->tableRaw, mImpl->tableTex);
            }
            bindScreenTexture();
        }
    }

    if (mRootId.notNull() && WolfGrid::isOnWolfTerritoriesConfirmed() && (now - mLastSyncSent) >= 0.55)
    {
        mLastSyncSent = now;
        const S32 sc = mImpl->view.score;
        const S32 wv = llmax(1, mImpl->view.wave);
        const S32 lv = mImpl->view.lives;
        sendIntent(llformat("WA1|sync|root=%s|game=%s|score=%d|hi=%d|wave=%d|lives=%d|state=play",
            mRootId.asString().c_str(), WolfGames::gameKey(mCurrentGame), sc, llmax(sc, mPersonalBest), wv, lv));
    }

    if (mFocusScreen) updateCameraFocus();

    const F64 elapsed = LLFrameTimer::getElapsedSeconds();
    static F64 sLastWatchPrune = 0.0;
    if ((elapsed - sLastWatchPrune) >= 2.0)
    {
        sLastWatchPrune = elapsed;
        for (auto it = gWatchScreens.begin(); it != gWatchScreens.end();)
        {
            if ((elapsed - it->second.updatedAt) > 8.0)
            {
                restoreOriginalFaceTexture(it->second.screenId, it->second.face);
                restoreOriginalFaceTexture(it->second.marqueeId, it->second.marqueeFace);
                it = gWatchScreens.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    LLFloater::draw();
}

// =========================================================================
// WolfGamesCanvas — Non-Overlapping 3-Row Gunmetal Console + Optional 2D View
// =========================================================================
namespace
{
    struct HitBox { F32 l, b, r, t; S32 id; };
    std::vector<HitBox> gLastHits;
}

void WolfGamesCanvas::onMouseCaptureLost()
{
    mPressedHit = -1;
    if (mOwner && mOwner->mImpl) mOwner->mImpl->heldBtn = H_NONE;
}

void WolfGamesCanvas::draw()
{
    if (!mOwner || !mOwner->mImpl || !mOwner->mImpl->initialized) return;
    gLastHits.clear();

    const F32 W = (F32)getRect().getWidth();
    const F32 H = (F32)getRect().getHeight();
    const LLFontGL* fBold = LLFontGL::getFontSansSerifBold();
    const LLFontGL* fSm   = LLFontGL::getFontSansSerifSmall();
    const LLFontGL* fBig  = LLFontGL::getFontSansSerifHuge();
    const auto& curGame = mOwner->mCurrentGame;
    const auto& impl = *mOwner->mImpl;
    const WolfCoreGamesView& view = impl.view;

    if (WolfHudKit::ready())
    {
        WolfHudKit::part(WolfHudKitMap::P_FRAME_CHROME, 0.f, 0.f, W, H, LLColor4::white, 0.45f);
    }
    else
    {
        gradRect(0.f, 0.f, W, H, BG_TOP, BG_BOT);
        strokeRect(0.f, 0.f, W, H, 1.5f, LLColor4(0.28f, 0.34f, 0.45f, 1.f));
    }

    // ── ROW 1: Top Game Selector Strip (y = H-50 .. H-6, strictly 44px tall) ──
    const F32 tabY1 = H - 6.f, tabY0 = tabY1 - 44.f;
    const F32 tabAreaW = W - 64.f;
    const F32 tabW = (tabAreaW - F32(WolfGames::G_COUNT - 1) * 2.f) / F32(WolfGames::G_COUNT);
    for (S32 i = 0; i < S32(WolfGames::G_COUNT); ++i)
    {
        F32 l = 10.f + F32(i) * (tabW + 2.f);
        F32 r = l + tabW;
        bool active = (S32(curGame) == i);
        bool pressed = (mPressedHit == (S32(H_TAB_0) + i));
        drawHudKey(l, tabY0, r, tabY1, pressed, active, WolfGames::gameShortTitle((WolfGames::EGame)i), fSm);
        gLastHits.push_back({l, tabY0, r, tabY1, S32(H_TAB_0) + i});
    }
    drawHudKey(W - 54.f, tabY0, W - 10.f, tabY1, mPressedHit == H_CLOSE, false, "X", fBold);
    gLastHits.push_back({W - 54.f, tabY0, W - 10.f, tabY1, H_CLOSE});

    // ── Optional Expanded 2D Viewport (Scores tab or manual [2D View]) ──────
    if (mOwner->mShowHudScreen && H > 220.f)
    {
        const F32 vy0 = 114.f, vy1 = tabY0 - 8.f;
        if (curGame == WolfGames::G_SCORES)
        {
            const F32 lx0 = 16.f, lx1 = llmax(380.f, W * 0.54f), rx0 = lx1 + 14.f, rx1 = W - 16.f;
            fillRect(lx0, vy0, lx1, vy1, LLColor4(0.06f, 0.08f, 0.14f, 0.96f));
            strokeRect(lx0, vy0, lx1, vy1, 1.5f, COL_GOLD);
            drawText(fBold, std::string("TOP SCORES — ") + WolfGames::gameTitle(mOwner->mScoresGame), (lx0 + lx1) * 0.5f, vy1 - 22.f, COL_GOLD);
            const auto& lb = mOwner->leaderboard();
            if (lb.empty()) drawText(fSm, "Play any game to record scores on Wolf Territories.", (lx0 + lx1) * 0.5f, (vy0 + vy1) * 0.5f, COL_MUTED);
            for (size_t i = 0; i < lb.size() && i < 10; ++i)
            {
                F32 ry = vy1 - 54.f - F32(i) * 32.f;
                if (ry - 11.f < vy0 + 8.f) break;
                fillRect(lx0 + 12.f, ry - 11.f, lx1 - 12.f, ry + 15.f, (i & 1) ? LLColor4(0.11f, 0.14f, 0.22f, 1.f) : LLColor4(0.09f, 0.11f, 0.18f, 1.f));
                drawText(fSm, llformat("%d. %s", (S32)i + 1, lb[i].name.c_str()), lx0 + 24.f, ry + 2.f, i == 0 ? COL_GOLD : COL_WHITE, LLFontGL::LEFT, LLFontGL::VCENTER);
                drawText(fBold, llformat("%d", lb[i].best_score), lx1 - 24.f, ry + 2.f, COL_CYAN, LLFontGL::RIGHT, LLFontGL::VCENTER);
            }

            fillRect(rx0, vy0, rx1, vy1, LLColor4(0.06f, 0.08f, 0.14f, 0.96f));
            strokeRect(rx0, vy0, rx1, vy1, 1.5f, COL_CYAN);
            drawText(fBold, "OPEN ONLINE BOARD ROOMS", (rx0 + rx1) * 0.5f, vy1 - 22.f, COL_CYAN);
            const auto& tbls = mOwner->tables();
            if (tbls.empty()) drawText(fSm, "Open Ludo or Word Tiles and click Online Room!", (rx0 + rx1) * 0.5f, (vy0 + vy1) * 0.5f, COL_MUTED);
            for (size_t i = 0; i < tbls.size() && i < 8; ++i)
            {
                F32 ry = vy1 - 56.f - F32(i) * 40.f;
                if (ry - 14.f < vy0 + 8.f) break;
                fillRect(rx0 + 12.f, ry - 14.f, rx1 - 12.f, ry + 18.f, LLColor4(0.12f, 0.15f, 0.24f, 1.f));
                drawText(fSm, llformat("#%lld %s (%s, %dp)", (long long)tbls[i].id, tbls[i].game_type.c_str(), tbls[i].region.c_str(), tbls[i].player_count),
                         rx0 + 22.f, ry + 2.f, COL_WHITE, LLFontGL::LEFT, LLFontGL::VCENTER);
                F32 jl = rx1 - 82.f, jr = rx1 - 18.f;
                drawHudKey(jl, ry - 10.f, jr, ry + 14.f, mPressedHit == (S32(H_JOIN_0) + S32(i)), true, "JOIN", fSm);
                gLastHits.push_back({jl, ry - 10.f, jr, ry + 14.f, S32(H_JOIN_0) + S32(i)});
            }
        }
        else if (WolfGames::isCabinetGame(curGame))
        {
            auto drawPreviewQuad = [&](LLViewerTexture* tex, F32 x, F32 y, F32 w, F32 h) {
                if (WolfHudKit::ready()) WolfHudKit::part(WolfHudKitMap::P_SCREEN, x - 4.f, y - 4.f, x + w + 4.f, y + h + 4.f, LLColor4::white, 0.4f);
                else fillRect(x - 2.f, y - 2.f, x + w + 2.f, y + h + 2.f, LLColor4(0.02f, 0.03f, 0.06f, 1.f));
                if (!tex || !tex->hasGLTexture()) return;
                gGL.getTexUnit(0)->bind(tex);
                gGL.color4f(1.f, 1.f, 1.f, 1.f);
                gGL.begin(LLRender::TRIANGLES);
                gGL.texCoord2f(0.f, 0.f); gGL.vertex2f(x, y);
                gGL.texCoord2f(1.f, 0.f); gGL.vertex2f(x + w, y);
                gGL.texCoord2f(1.f, 1.f); gGL.vertex2f(x + w, y + h);
                gGL.texCoord2f(0.f, 0.f); gGL.vertex2f(x, y);
                gGL.texCoord2f(1.f, 1.f); gGL.vertex2f(x + w, y + h);
                gGL.texCoord2f(0.f, 1.f); gGL.vertex2f(x, y + h);
                gGL.end();
                gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
            };
            const bool isPin = (curGame == WolfGames::G_PINBALL);
            const F32 sh = llclamp(vy1 - vy0, 140.f, 380.f);
            const F32 sw = sh * (isPin ? (2.f / 3.f) : (4.f / 3.f));
            const F32 sx0 = 22.f, sy0 = vy0 + (vy1 - vy0 - sh) * 0.5f;
            drawPreviewQuad(isPin ? impl.pinballTex.get() : impl.arcadeTex.get(), sx0, sy0, sw, sh);
            F32 rx0 = sx0 + sw + 18.f;
            if (isPin)
            {
                const F32 bbW = llmin(sh * 0.65f, (W - 320.f) - (sx0 + sw + 14.f));
                if (bbW >= 110.f)
                {
                    const F32 bx0 = sx0 + sw + 14.f;
                    const F32 by0 = sy0 + (sh - bbW) * 0.5f;
                    drawPreviewQuad(impl.pinballBackboxTex.get(), bx0, by0, bbW, bbW);
                    rx0 = bx0 + bbW + 18.f;
                }
            }
            const F32 rx1 = W - 18.f;
            if (WolfHudKit::ready()) WolfHudKit::part(WolfHudKitMap::P_WELL, rx0, sy0 - 4.f, rx1, sy0 + sh + 4.f, LLColor4::white, 0.4f);
            else fillRect(rx0, sy0 - 4.f, rx1, sy0 + sh + 4.f, LLColor4(0.06f, 0.08f, 0.14f, 1.f));
            drawText(fBold, std::string(WolfGames::gameTitle(curGame)) + " HIGH SCORES", (rx0 + rx1) * 0.5f, sy0 + sh - 18.f, COL_GOLD);
            const auto& lb = mOwner->leaderboard();
            for (size_t i = 0; i < lb.size() && i < 10; ++i)
            {
                F32 ry = sy0 + sh - 48.f - F32(i) * 28.f;
                if (ry < sy0 + 28.f) break;
                drawText(fSm, llformat("%d. %s", (S32)i + 1, lb[i].name.c_str()), rx0 + 16.f, ry, i == 0 ? COL_GOLD : COL_WHITE, LLFontGL::LEFT, LLFontGL::VCENTER);
                drawText(fBold, llformat("%d", lb[i].best_score), rx1 - 16.f, ry, COL_CYAN, LLFontGL::RIGHT, LLFontGL::VCENTER);
            }
        }
        else if (WolfGames::isBoardGame(curGame))
        {
            const F32 ssz = llclamp(vy1 - vy0, 180.f, 380.f);
            const F32 sx0 = 22.f, sy0 = vy0 + (vy1 - vy0 - ssz) * 0.5f;
            if (WolfHudKit::ready()) WolfHudKit::part(WolfHudKitMap::P_SCREEN, sx0 - 4.f, sy0 - 4.f, sx0 + ssz + 4.f, sy0 + ssz + 4.f, LLColor4::white, 0.4f);
            else fillRect(sx0 - 2.f, sy0 - 2.f, sx0 + ssz + 2.f, sy0 + ssz + 2.f, LLColor4(0.02f, 0.03f, 0.06f, 1.f));
            if (impl.tableTex.notNull() && impl.tableTex->hasGLTexture())
            {
                gGL.getTexUnit(0)->bind(impl.tableTex.get());
                gGL.color4f(1.f, 1.f, 1.f, 1.f);
                gGL.begin(LLRender::TRIANGLES);
                gGL.texCoord2f(0.f, 0.f); gGL.vertex2f(sx0, sy0);
                gGL.texCoord2f(1.f, 0.f); gGL.vertex2f(sx0 + ssz, sy0);
                gGL.texCoord2f(1.f, 1.f); gGL.vertex2f(sx0 + ssz, sy0 + ssz);
                gGL.texCoord2f(0.f, 0.f); gGL.vertex2f(sx0, sy0);
                gGL.texCoord2f(1.f, 1.f); gGL.vertex2f(sx0 + ssz, sy0 + ssz);
                gGL.texCoord2f(0.f, 1.f); gGL.vertex2f(sx0, sy0 + ssz);
                gGL.end();
                gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
            }
            gLastHits.push_back({sx0, sy0, sx0 + ssz, sy0 + ssz, H_BOARD_VIEW});

            const F32 rx0 = sx0 + ssz + 18.f, rx1 = W - 18.f;
            if (WolfHudKit::ready()) WolfHudKit::part(WolfHudKitMap::P_WELL, rx0, sy0 - 4.f, rx1, sy0 + ssz + 4.f, LLColor4::white, 0.4f);
            else fillRect(rx0, sy0 - 4.f, rx1, sy0 + ssz + 4.f, LLColor4(0.06f, 0.08f, 0.14f, 1.f));
            drawText(fBold, std::string(WolfGames::gameTitle(curGame)) + " LEADERBOARD", (rx0 + rx1) * 0.5f, sy0 + ssz - 22.f, COL_CYAN);
            const auto& lb = mOwner->leaderboard();
            for (size_t i = 0; i < lb.size() && i < 8; ++i)
            {
                F32 ry = sy0 + ssz - 54.f - F32(i) * 26.f;
                drawText(fSm, llformat("%d. %s", (S32)i + 1, lb[i].name.c_str()), rx0 + 18.f, ry, i == 0 ? COL_GOLD : COL_WHITE, LLFontGL::LEFT, LLFontGL::VCENTER);
                drawText(fBold, llformat("%d", lb[i].best_score), rx1 - 18.f, ry, COL_CYAN, LLFontGL::RIGHT, LLFontGL::VCENTER);
            }
            drawText(fSm, "Tip: Click [2D View] again to hide and play directly on the 3D table!", (rx0 + rx1) * 0.5f, sy0 + 18.f, COL_GOLD);
        }
    }

    // ── ROW 2: LED Readout + Machine Controls (y = 62..106, 44px tall) ────────
    const F32 midY0 = 62.f, midY1 = 106.f;
    struct MBtn { F32 w; S32 id; const char* lbl; bool lit; bool gapBefore; bool danger; };
    const MBtn mBtns[] = {
        {78.f, H_REZ,    "Rez New",   false, false, false},
        {64.f, H_FOCUS,  "Focus",     mOwner->mFocusScreen, false, false},
        {74.f, H_SCREEN, "2D View",   mOwner->mShowHudScreen, false, false},
        {84.f, H_SETUP,  "Furniture", false, false, false},
        {54.f, H_SFX,    mOwner->mSfxEnabled ? "SFX" : "Mute", mOwner->mSfxEnabled, false, false},
        {66.f, H_DELETE, "Delete",    mOwner->mRootId.notNull(), true,  true},
    };
    F32 totalRightW = 0.f;
    for (const auto& b : mBtns) totalRightW += b.w + (b.gapBefore ? 12.f : 4.f);
    const F32 ledX0 = 10.f;
    const F32 ledX1 = llmax(300.f, W - totalRightW - 14.f);

    if (WolfHudKit::ready()) WolfHudKit::part(WolfHudKitMap::P_WELL, ledX0, midY0, ledX1, midY1, LLColor4::white, 0.35f);
    else fillRect(ledX0, midY0, ledX1, midY1, LLColor4(0.05f, 0.07f, 0.12f, 1.f));

    std::string ledTop = llformat("%s  |  SCORE %06d  |  HI %06d  |  W%d  %dUP",
        WolfGames::gameShortTitle(curGame), view.score, llmax(view.score, mOwner->mPersonalBest),
        llmax(1, view.wave), view.lives);
    std::transform(ledTop.begin(), ledTop.end(), ledTop.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    drawText(fBold, ledTop, ledX0 + 10.f, 92.f, COL_GOLD, LLFontGL::LEFT, LLFontGL::VCENTER);
    drawText(fSm, mOwner->mStatusText, ledX0 + 10.f, 72.f, mOwner->mStatusIsError ? COL_RED : LLColor4(0.75f, 0.90f, 1.0f, 1.f), LLFontGL::LEFT, LLFontGL::VCENTER);

    F32 mx = ledX1 + 8.f;
    for (const auto& b : mBtns)
    {
        if (b.gapBefore) mx += 8.f;
        drawHudKey(mx, midY0, mx + b.w, midY1, mPressedHit == b.id, b.lit, b.lbl, fSm, b.danger);
        gLastHits.push_back({mx, midY0, mx + b.w, midY1, b.id});
        mx += b.w + 4.f;
    }

    // ── ROW 3: Context-Sensitive Controls / Tile Rack / Dice (y = 8..52, 44px tall) ──
    const F32 botY0 = 8.f, botY1 = 52.f;
    if (WolfGames::isCabinetGame(curGame))
    {
        bool attractOrOver = (view.playing == 0u) || (view.game_over != 0u);
        F32 cx = 10.f;
        if (curGame == WolfGames::G_PINBALL)
        {
            const MBtn pBtns[] = {
                {128.f, H_ACT_LEFT, "< FLIP L (A/Z)", impl.flipL, false, false},
                {144.f, H_ACT_DOWN, "LAUNCH (Space)", impl.pinDown, false, false},
                {92.f,  H_ACT_HYPER,"NUDGE (C)",      impl.pinUpNudge, false, false},
                {128.f, H_ACT_RIGHT,"FLIP R (D/) >",  impl.flipR, false, false},
            };
            for (const auto& b : pBtns)
            {
                drawHudKey(cx, botY0, cx + b.w, botY1, mPressedHit == b.id || b.lit, b.lit, b.lbl, fBold);
                gLastHits.push_back({cx, botY0, cx + b.w, botY1, b.id});
                cx += b.w + 6.f;
            }
        }
        else
        {
            const MBtn cBtns[] = {
                {64.f, H_ACT_LEFT,  "<", mPressedHit == H_ACT_LEFT || impl.keys[0] || (impl.heldBtn == H_ACT_LEFT), false, false},
                {68.f, H_ACT_UP,    curGame == WolfGames::G_ASTEROIDS ? "THRUST" : "^", mPressedHit == H_ACT_UP || impl.keys[2] || (impl.heldBtn == H_ACT_UP), false, false},
                {64.f, H_ACT_DOWN,  "v", mPressedHit == H_ACT_DOWN || impl.keys[3] || (impl.heldBtn == H_ACT_DOWN), false, false},
                {64.f, H_ACT_RIGHT, ">", mPressedHit == H_ACT_RIGHT || impl.keys[1] || (impl.heldBtn == H_ACT_RIGHT), false, false},
            };
            for (const auto& b : cBtns)
            {
                drawHudKey(cx, botY0, cx + b.w, botY1, b.lit, false, b.lbl, fBold);
                gLastHits.push_back({cx, botY0, cx + b.w, botY1, b.id});
                cx += b.w + 4.f;
            }
            cx += 8.f;
            if (curGame != WolfGames::G_CHOMP)
            {
                bool fireLit = mPressedHit == H_ACT_FIRE || impl.keys[4] || (impl.heldBtn == H_ACT_FIRE);
                drawHudKey(cx, botY0, cx + 110.f, botY1, fireLit, fireLit, "FIRE", fBold);
                gLastHits.push_back({cx, botY0, cx + 110.f, botY1, H_ACT_FIRE});
                cx += 116.f;
            }
            if (curGame == WolfGames::G_DEFENDER)
            {
                drawHudKey(cx, botY0, cx + 98.f, botY1, mPressedHit == H_ACT_BOMB, false, "SMART BOMB", fSm);
                gLastHits.push_back({cx, botY0, cx + 98.f, botY1, H_ACT_BOMB});
                cx += 104.f;
            }
            if (curGame == WolfGames::G_DEFENDER || curGame == WolfGames::G_ASTEROIDS)
            {
                drawHudKey(cx, botY0, cx + 96.f, botY1, mPressedHit == H_ACT_HYPER, false, "HYPERSPACE", fSm);
                gLastHits.push_back({cx, botY0, cx + 96.f, botY1, H_ACT_HYPER});
            }
        }
        drawHudKey(W - 284.f, botY0, W - 158.f, botY1, mPressedHit == H_START, attractOrOver, "START / COIN", fBold);
        gLastHits.push_back({W - 284.f, botY0, W - 158.f, botY1, H_START});
        drawHudKey(W - 152.f, botY0, W - 84.f, botY1, mPressedHit == H_NEW, false, "NEW", fSm);
        gLastHits.push_back({W - 152.f, botY0, W - 84.f, botY1, H_NEW});
        drawHudKey(W - 78.f, botY0, W - 10.f, botY1, mPressedHit == H_PAUSE, impl.paused, "PAUSE", fSm);
        gLastHits.push_back({W - 78.f, botY0, W - 10.f, botY1, H_PAUSE});
    }
    else if (curGame == WolfGames::G_LUDO)
    {
        static const char* const LUDO_SEATS[4] = { "Red", "Blue", "Yellow", "Green" };
        drawPipDieGL(10.f, botY0, 44.f, view.ludo_pip > 0 ? view.ludo_pip : 6,
                     view.ludo_rolled != 0u || view.ludo_rolling != 0u, view.ludo_rolling != 0u);
        gLastHits.push_back({10.f, botY0, 54.f, botY1, H_BALT1});
        drawHudKey(62.f, botY0, 158.f, botY1, mPressedHit == H_BALT1, view.ludo_my_turn != 0u, "Roll 3D Die", fBold);
        gLastHits.push_back({62.f, botY0, 158.f, botY1, H_BALT1});

        F32 px = 172.f;
        for (S32 p = 0; p < 4; ++p)
        {
            std::string badge = llformat("%s:%d/4", LUDO_SEATS[p], view.ludo_done[p]);
            drawText(fSm, badge, px, (botY0 + botY1) * 0.5f,
                     p == view.ludo_turn ? COL_GOLD : COL_MUTED, LLFontGL::LEFT, LLFontGL::VCENTER);
            px += 82.f;
        }
        drawHudKey(W - 356.f, botY0, W - 252.f, botY1, mPressedHit == H_NEW, false, "New Game", fSm);
        gLastHits.push_back({W - 356.f, botY0, W - 252.f, botY1, H_NEW});
        drawHudKey(W - 246.f, botY0, W - 122.f, botY1, mPressedHit == H_BALT2, view.ludo_online != 0u, "Online Room", fSm);
        gLastHits.push_back({W - 246.f, botY0, W - 122.f, botY1, H_BALT2});
        drawHudKey(W - 116.f, botY0, W - 10.f, botY1, mPressedHit == H_BALT3, false, "Sync Room", fSm);
        gLastHits.push_back({W - 116.f, botY0, W - 10.f, botY1, H_BALT3});
    }
    else if (curGame == WolfGames::G_WORDTILES)
    {
        F32 rx = 10.f;
        for (S32 i = 0; i < view.wt_rack_count && i < 7; ++i)
        {
            const auto& tl = view.wt_rack[i];
            F32 l = rx + F32(i) * 48.f, r = l + 44.f;
            fillRect(l, botY0, r, botY1, tl.used ? LLColor4(0.18f, 0.20f, 0.26f, 1.f) : LLColor4(0.95f, 0.89f, 0.72f, 1.f));
            strokeRect(l, botY0, r, botY1, tl.selected ? 2.5f : 1.0f,
                       tl.selected ? COL_GOLD : LLColor4(0.45f, 0.34f, 0.18f, 1.f));
            if (!tl.used)
            {
                drawText(fBig, std::string(1, tl.letter), l + 19.f, botY0 + 23.f, LLColor4(0.10f, 0.10f, 0.12f, 1.f));
                drawText(fSm, llformat("%d", (S32)tl.points), r - 8.f, botY0 + 10.f, LLColor4(0.32f, 0.22f, 0.12f, 1.f));
                gLastHits.push_back({l, botY0, r, botY1, S32(H_WT_RACK_0) + i});
            }
        }
        F32 bx = W - 498.f;
        const MBtn wBtns[] = {
            {96.f, H_BALT1, "Play Word", view.wt_staged_count > 0, false, false},
            {78.f, H_BALT3, "Recall",    false, false, false},
            {78.f, H_BALT2, "Pass",      false, false, false},
            {96.f, H_NEW,   "New Game",  false, false, false},
            {116.f,S32(H_TAB_0) + S32(WolfGames::G_SCORES), "Online / Top", false, false, false},
        };
        for (const auto& b : wBtns)
        {
            drawHudKey(bx, botY0, bx + b.w, botY1, mPressedHit == b.id, b.lit, b.lbl, fSm);
            gLastHits.push_back({bx, botY0, bx + b.w, botY1, b.id});
            bx += b.w + 6.f;
        }
    }
    else
    {
        const S32 scoresHit = S32(H_TAB_0) + S32(WolfGames::G_SCORES);
        F32 cx = 10.f;
        for (S32 i = 0; i < view.row3_btn_count && i < 6; ++i)
        {
            const auto& b = view.row3_btns[i];
            S32 mappedId = (b.hit_id == 30) ? H_NEW
                         : (b.hit_id == 200) ? scoresHit
                         : (H_BALT1 + llclamp(b.hit_id - 1, 0, 3));
            drawHudKey(cx, botY0, cx + b.width, botY1, mPressedHit == mappedId, b.lit != 0u, b.label, fSm);
            gLastHits.push_back({cx, botY0, cx + b.width, botY1, mappedId});
            cx += b.width + 6.f;
        }
        if (view.row3_note[0] && cx + 80.f < W - 12.f)
        {
            drawText(fSm, view.row3_note, cx + 10.f, (botY0 + botY1) * 0.5f, COL_CYAN, LLFontGL::LEFT, LLFontGL::VCENTER);
        }
    }
}

bool WolfGamesCanvas::handleHover(S32 x, S32 y, MASK)
{
    mHoverHit = H_NONE;
    for (size_t i = gLastHits.size(); i-- > 0;)
    {
        const auto& h = gLastHits[i];
        if (x >= h.l && x <= h.r && y >= h.b && y <= h.t) { mHoverHit = h.id; break; }
    }
    return true;
}

bool WolfGamesCanvas::handleMouseUp(S32, S32, MASK)
{
    if (hasMouseCapture()) gFocusMgr.setMouseCapture(nullptr);
    mPressedHit = -1;
    if (mOwner && mOwner->mImpl) mOwner->mImpl->heldBtn = H_NONE;
    return true;
}

bool WolfGamesCanvas::handleDoubleClick(S32 x, S32 y, MASK)
{
    return processBoardOrControlClick(x, y, true);
}

bool WolfGamesCanvas::handleMouseDown(S32 x, S32 y, MASK)
{
    return processBoardOrControlClick(x, y, false);
}

bool WolfGamesCanvas::processBoardOrControlClick(S32 x, S32 y, bool doubleClick)
{
    if (!mOwner || !mOwner->mImpl) return false;
    gFocusMgr.setKeyboardFocus(this);
    auto& impl = *mOwner->mImpl;
    const auto g = mOwner->mCurrentGame;

    S32 hit = H_NONE;
    HitBox hitBox{0.f, 0.f, 0.f, 0.f, H_NONE};
    for (size_t i = gLastHits.size(); i-- > 0;)
    {
        const auto& h = gLastHits[i];
        if (x >= h.l && x <= h.r && y >= h.b && y <= h.t) { hit = h.id; hitBox = h; break; }
    }
    if (!doubleClick) mPressedHit = hit;

    if (hit == H_BOARD_VIEW && WolfGames::isBoardGame(g))
    {
        const F32 bw = llmax(1.f, hitBox.r - hitBox.l);
        const F32 bh = llmax(1.f, hitBox.t - hitBox.b);
        F32 u = llclamp((F32(x) - hitBox.l) / bw, 0.f, 0.999f);
        F32 v = llclamp((hitBox.t - F32(y)) / bh, 0.f, 0.999f);
        mOwner->onBoardClick(u * 512.f, v * 512.f, doubleClick);
        return true;
    }
    if (doubleClick) return true;

    if (hit >= S32(H_TAB_0) && hit < S32(H_TAB_0) + S32(WolfGames::G_COUNT))
    {
        mOwner->selectGame((WolfGames::EGame)(hit - S32(H_TAB_0)), "", true);
        return true;
    }
    if (hit == H_CLOSE) { mOwner->closeFloater(false); return true; }
    if (hit == H_REZ) { mOwner->requestRez(false, false); return true; }
    if (hit == H_DELETE) { mOwner->requestDeleteMachine(); return true; }
    if (hit == H_FOCUS) { mOwner->toggleFocusScreen(); return true; }
    if (hit == H_SCREEN) { mOwner->toggleHudScreen(); return true; }
    if (hit == H_SETUP)
    {
        const char* setupKey = "defender_cabinet";
        switch (g)
        {
            case WolfGames::G_DEFENDER:  setupKey = "defender_cabinet"; break;
            case WolfGames::G_GALAXIAN:  setupKey = "galaxian_cabinet"; break;
            case WolfGames::G_INVADERS:  setupKey = "invaders_cabinet"; break;
            case WolfGames::G_CHOMP:     setupKey = "chomp_cabinet"; break;
            case WolfGames::G_ASTEROIDS: setupKey = "asteroids_cabinet"; break;
            case WolfGames::G_PINBALL:   setupKey = "pinball_machine"; break;
            case WolfGames::G_LUDO:      setupKey = "ludo_table"; break;
            case WolfGames::G_SOLITAIRE: setupKey = "solitaire_table"; break;
            case WolfGames::G_WORDTILES: setupKey = "wordtiles_table"; break;
            case WolfGames::G_MARBLE:    setupKey = "marble_table"; break;
            case WolfGames::G_CHESS:     setupKey = "chess_table"; break;
            case WolfGames::G_DRAUGHTS:  setupKey = "draughts_table"; break;
            case WolfGames::G_SCORES:    setupKey = "games_board"; break;
            default:                     setupKey = "defender_cabinet"; break;
        }
        LLFloaterReg::showInstance("wolf_games_setup", LLSD(setupKey));
        return true;
    }
    if (hit == H_SFX) { mOwner->toggleSfx(); return true; }
    if (hit == H_START || hit == H_NEW) { mOwner->startOrResetCurrentGame(); return true; }
    if (hit == H_PAUSE) { impl.paused = !impl.paused; return true; }

    if (hit == H_ACT_LEFT || hit == H_ACT_RIGHT || hit == H_ACT_UP || hit == H_ACT_DOWN ||
        hit == H_ACT_FIRE || hit == H_ACT_BOMB || hit == H_ACT_HYPER)
    {
        impl.heldBtn = hit;
        gFocusMgr.setMouseCapture(this);
        return true;
    }

    if (hit >= S32(H_JOIN_0) && hit < S32(H_JOIN_0) + 8)
    {
        size_t idx = (size_t)(hit - S32(H_JOIN_0));
        if (idx < mOwner->tables().size())
        {
            const auto& ts = mOwner->tables()[idx];
            WolfGames::EGame target = WolfGames::parseGameKey(ts.game_type);
            mOwner->selectGame(target, "", true);
            mOwner->pushMultiplayerRequest("join", llformat("table_id=%lld", (long long)ts.id));
        }
        return true;
    }

    const WolfCoreApi* wc = wolfcoreGamesApi();
    if (!wc || !impl.wcGames) return true;

    if (hit == H_BALT1 || hit == H_BALT2 || hit == H_BALT3 || hit == H_BALT4)
    {
        if (g == WolfGames::G_LUDO && hit == H_BALT1)
        {
            const bool hasServer = (mOwner->mRootId.notNull() && WolfGrid::isOnWolfTerritoriesConfirmed());
            if (wc->games_action(impl.wcGames, WC_ACT_LUDO_TRY_ROLL, WC_GAME_LUDO,
                                 reduceMotion() ? 1 : 0, hasServer ? 1 : 0, nullptr, nullptr, 0) != 0)
            {
                if (mOwner->mSfxEnabled) onWolfCoreSfx(nullptr, WC_SFX_DICE_ROLL, 0.55f);
                if (hasServer) mOwner->sendIntent("WA1|roll|root=" + mOwner->mRootId.asString());
            }
            return true;
        }
        const int32_t bIdx = (hit - H_BALT1) + 1;
        char msg[160] = {};
        const int32_t res = wc->games_action(impl.wcGames, WC_ACT_HUD_BTN, static_cast<int32_t>(g),
                                             bIdx, 0, nullptr, msg, sizeof(msg));
        if (msg[0]) mOwner->setStatus(msg, (res & WC_RES_ERROR_STATUS) != 0);
        if (res & WC_RES_PUSH_PIECES) mOwner->pushTablePieces();
        if (res & WC_RES_GAME_OVER)
        {
            const S32 sc = wc->games_action(impl.wcGames, WC_ACT_LAST_SCORE, static_cast<int32_t>(g), 0, 0, nullptr, nullptr, 0);
            mOwner->onScoreFinished(g, sc, (res & WC_RES_WON) != 0);
        }
        if (res & WC_RES_MP_PUSH)
        {
            if (g == WolfGames::G_LUDO && bIdx == 2) mOwner->pushMultiplayerRequest("new", "label=" + LLURI::escape("Ludo Table"));
            else if (g == WolfGames::G_LUDO && bIdx == 3) mOwner->pushMultiplayerRequest("poll", "");
            else mOwner->pushMultiplayerRequest("state_push", "");
        }
        return true;
    }

    if (g == WolfGames::G_WORDTILES && hit >= S32(H_WT_RACK_0) && hit < S32(H_WT_RACK_0) + 7)
    {
        wc->games_action(impl.wcGames, WC_ACT_HUD_BTN, WC_GAME_WORDTILES,
                         120 + (hit - S32(H_WT_RACK_0)), 0, nullptr, nullptr, 0);
        return true;
    }

    return true;
}

bool WolfGamesCanvas::handleKeyHere(KEY key, MASK)
{
    if (!mOwner || !mOwner->mImpl) return false;
    auto& k = mOwner->mImpl->keys;
    if (key == KEY_LEFT || key == 'a' || key == 'A') { k[0] = true; return true; }
    if (key == KEY_RIGHT || key == 'd' || key == 'D') { k[1] = true; return true; }
    if (key == KEY_UP || key == 'w' || key == 'W') { k[2] = true; return true; }
    if (key == KEY_DOWN || key == 's' || key == 'S') { k[3] = true; return true; }
    if (key == ' ' || key == 'z' || key == 'Z') { k[4] = true; return true; }
    if (key == '/' || key == '.' || key == KEY_SHIFT) { return true; }
    if (key == 'x' || key == 'X') { k[5] = true; return true; }
    if (key == 'c' || key == 'C') { k[6] = true; return true; }
    if (key == '1' || key == KEY_RETURN) { k[7] = true; return true; }
    if (key == 'p' || key == 'P') { mOwner->mImpl->paused = !mOwner->mImpl->paused; return true; }
    if (key == KEY_ESCAPE)
    {
        if (mOwner->mFocusScreen) { mOwner->setFocusScreen(false); return true; }
    }
    return false;
}

bool WolfGamesCanvas::handleKeyUpHere(KEY key, MASK)
{
    if (!mOwner || !mOwner->mImpl) return false;
    auto& k = mOwner->mImpl->keys;
    if (key == KEY_LEFT || key == 'a' || key == 'A') { k[0] = false; return true; }
    if (key == KEY_RIGHT || key == 'd' || key == 'D') { k[1] = false; return true; }
    if (key == KEY_UP || key == 'w' || key == 'W') { k[2] = false; return true; }
    if (key == KEY_DOWN || key == 's' || key == 'S') { k[3] = false; return true; }
    if (key == ' ' || key == 'z' || key == 'Z') { k[4] = false; return true; }
    if (key == 'x' || key == 'X') { k[5] = false; return true; }
    if (key == 'c' || key == 'C') { k[6] = false; return true; }
    if (key == '1' || key == KEY_RETURN) { k[7] = false; return true; }
    return false;
}
