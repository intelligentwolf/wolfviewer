/**
 * @file wolfimsync.cpp
 * @brief WolfViewer: V26.5 encrypted 1-to-1 IM history sync & Wolf Territories account privacy controls.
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

#include "wolfimsync.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <deque>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <boost/json.hpp>
#include <boost/regex.hpp>

#include "fsfloaterim.h"
#include "llagent.h"
#include "llagentui.h"
#include "llapp.h"
#include "llavatarnamecache.h"
#include "llcachename.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "lldir.h"
#include "lleventcoro.h"
#include "llfile.h"
#include "llframetimer.h"
#include "llhttpconstants.h"
#include "llimview.h"
#include "lllogchat.h"
#include "llmutelist.h"
#include "llnotificationsutil.h"
#include "llsdjson.h"
#include "llsdserialize.h"
#include "llstartup.h"
#include "llurlaction.h"
#include "llurlregistry.h"
#include "llviewercontrol.h"
#include "llviewerregion.h"
#include "wolfgrid.h"

namespace
{
    const char* PRIVACY_API = "https://www.wolf-grid.com/imhistoryprivacy.php";
    constexpr F64 kSyncIntervalS = 300.0;       // background catch-up interval while logged in
    constexpr F64 kPriorityGapS = 15.0;         // minimum gap after a sync before prioritizing another peer
    constexpr F64 kRetrySyncFailS = 45.0;       // backoff after capability error
    constexpr F64 kOwnRetryS = 60.0;            // retry interval for failed account privacy status read
    constexpr S32 kPageLimit = 100;             // V26.5 PersistentChatHistoryRequest page size
    constexpr S32 kMaxPagesPerConv = 5;         // up to 500 messages per conversation per sync pass
    constexpr size_t kMaxKnownIdsPerConv = 300; // cap stored recent msg_ids per conversation

    // Account privacy state (Wolf Territories logins only)
    WolfImSync::Own sOwn = WolfImSync::Own::UNAVAILABLE;
    bool sOwnOptedOut = false;
    S32 sOwnCount = -1;
    bool sOwnAsked = false;
    F64 sOwnRetryAt = 0.0;
    LLUUID sOwnSession;
    std::string sOwnError;

    // V26.5 sync loop state
    LLUUID sSyncSession;
    bool sSyncInFlight = false;
    F64 sNextSyncAt = 0.0;
    LLUUID sPriorityPeer;
    std::unordered_set<std::string> sSessionSyncedConvs;

    LLSD jsonToLlsd(const LLSD::Binary& bytes)
    {
        std::string text(bytes.begin(), bytes.end());
        boost::system::error_code ec;
        boost::json::value v = boost::json::parse(text, ec);
        if (ec)
        {
            return LLSD();
        }
        return LlsdFromJson(v);
    }

    int httpCode(const LLCore::HttpStatus& status)
    {
        return status.isHttpStatus() ? static_cast<int>(status.getType()) : 0;
    }

    LLCore::HttpOptions::ptr_t makeCapHttpOptions(const std::string& url)
    {
        if (url.rfind("https://www.wolf-grid.com/", 0) == 0 || url.rfind("https://wolf-grid.com/", 0) == 0)
        {
            LLCore::HttpOptions::ptr_t opts = WolfGrid::makeVerifiedHttpOptions();
            opts->setTimeout(20);
            return opts;
        }
        LLCore::HttpOptions::ptr_t opts = std::make_shared<LLCore::HttpOptions>();
        opts->setFollowRedirects(false);
        opts->setTimeout(20);
        return opts;
    }

    LLSD postPrivacyApi(const std::string& body, LLCore::HttpStatus& status)
    {
        LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
            std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfImSyncPrivacy", LLCore::HttpRequest::DEFAULT_POLICY_ID);
        LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
        LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
        options->setTimeout(20);
        LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
        headers->append(HTTP_OUT_HEADER_ACCEPT, "application/json");
        headers->append(HTTP_OUT_HEADER_CONTENT_TYPE, "application/x-www-form-urlencoded");
        headers->append("X-Wolf-Agent", gAgentID.asString());
        headers->append("X-Wolf-Session", gAgentSessionID.asString());
        LLCore::BufferArray::ptr_t raw(new LLCore::BufferArray());
        raw->append(body.data(), body.size());
        LLSD result = adapter->postRawAndSuspend(request, PRIVACY_API, raw, options, headers);
        status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(
            result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
        if (result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
        {
            return jsonToLlsd(result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary());
        }
        return LLSD();
    }

    void showNotice(const std::string& message)
    {
        LLSD args;
        args["MESSAGE"] = message;
        LLNotificationsUtil::add("WolfImSyncNotice", args);
    }

    void ownStatusCoro(LLUUID session)
    {
        LLCore::HttpStatus status;
        LLSD reply = postPrivacyApi("action=status", status);
        if (session != gAgentSessionID)
        {
            return;
        }
        if (reply.isMap() && reply["success"].asBoolean())
        {
            sOwnOptedOut = reply["opted_out"].asBoolean();
            sOwnCount = reply.has("count") ? reply["count"].asInteger() : -1;
            sOwn = WolfImSync::Own::KNOWN;
            sOwnError.clear();
            return;
        }
        const int code = httpCode(status);
        // 401/403: visitor from another grid or closed account (no Wolf sync settings to change here)
        if (code == 401 || code == 403)
        {
            sOwn = WolfImSync::Own::UNAVAILABLE;
            sOwnError = (reply.isMap() && reply.has("error")) ? reply["error"].asString() : std::string();
            return;
        }
        sOwn = WolfImSync::Own::LOADING;
        sOwnError = (reply.isMap() && reply.has("error"))
            ? reply["error"].asString()
            : std::string("Your sync status could not be loaded from Wolf Territories just now.");
        sOwnAsked = false;
        sOwnRetryAt = LLFrameTimer::getElapsedSeconds() + kOwnRetryS;
        LL_WARNS("WolfImSync") << "own status failed (" << status.toString() << ")" << LL_ENDL;
    }

    void ownSetCoro(LLUUID session, bool want_enabled)
    {
        LLCore::HttpStatus status;
        LLSD reply = postPrivacyApi(std::string("action=set&opted_out=") + (want_enabled ? "0" : "1"), status);
        if (session != gAgentSessionID)
        {
            return;
        }
        sOwn = WolfImSync::Own::KNOWN;
        if (reply.isMap() && reply["success"].asBoolean())
        {
            sOwnOptedOut = reply["opted_out"].asBoolean();
            if (reply.has("count"))
            {
                sOwnCount = reply["count"].asInteger();
            }
            sOwnError.clear();
            LL_INFOS("WolfImSync") << "IM sync preference saved: " << (sOwnOptedOut ? "disabled" : "enabled") << LL_ENDL;
            if (!sOwnOptedOut)
            {
                sNextSyncAt = 0.0;
            }
            return;
        }
        sOwnError = (reply.isMap() && reply.has("error"))
            ? reply["error"].asString()
            : std::string("Your sync preference could not be saved just now. Please try again in a minute.");
        LL_WARNS("WolfImSync") << "own set failed (" << status.toString() << "): " << sOwnError << LL_ENDL;
        showNotice(sOwnError);
    }

    std::string syncStatePath()
    {
        if (!gDirUtilp || gDirUtilp->getLindenUserDir().empty())
        {
            return std::string();
        }
        return gDirUtilp->getExpandedFilename(LL_PATH_PER_ACCOUNT_CHAT_LOGS, "wolf_im_sync_state.llsd");
    }

    LLSD loadSyncState()
    {
        const std::string path = syncStatePath();
        if (path.empty() || !LLFile::isfile(path))
        {
            return LLSD::emptyMap();
        }
        llifstream file(path.c_str());
        if (!file.is_open())
        {
            return LLSD::emptyMap();
        }
        LLSD state;
        LLSDSerialize::fromXML(state, file);
        return state.isMap() ? state : LLSD::emptyMap();
    }

    void saveSyncState(const LLSD& state)
    {
        const std::string path = syncStatePath();
        if (path.empty())
        {
            return;
        }
        llofstream file(path.c_str());
        if (!file.is_open())
        {
            LL_WARNS("WolfImSync") << "Unable to write sync state to " << path << LL_ENDL;
            return;
        }
        LLSDSerialize::toPrettyXML(state, file);
    }

    void ownWipeCoro(LLUUID session)
    {
        LLCore::HttpStatus status;
        LLSD reply = postPrivacyApi("action=wipe", status);
        if (session != gAgentSessionID)
        {
            return;
        }
        sOwn = WolfImSync::Own::KNOWN;
        if (reply.isMap() && reply["success"].asBoolean())
        {
            sOwnOptedOut = reply["opted_out"].asBoolean();
            sOwnCount = reply.has("count") ? reply["count"].asInteger() : 0;
            const S32 deleted = reply.has("deleted") ? reply["deleted"].asInteger() : 0;
            sOwnError.clear();
            saveSyncState(LLSD::emptyMap());
            sSessionSyncedConvs.clear();
            LL_INFOS("WolfImSync") << "wiped " << deleted << " encrypted server IM(s)" << LL_ENDL;
            showNotice(llformat("Wiped %d encrypted synced message(s) from the Wolf Territories server. Local transcript files on this computer were not touched.", deleted));
            return;
        }
        sOwnError = (reply.isMap() && reply.has("error"))
            ? reply["error"].asString()
            : std::string("Your synced IM history could not be wiped just now. Please try again in a minute.");
        LL_WARNS("WolfImSync") << "own wipe failed (" << status.toString() << "): " << sOwnError << LL_ENDL;
        showNotice(sOwnError);
    }

    /** Parse ISO-8601 UTC timestamp ("YYYY-MM-DDTHH:MM:SS...") into Unix seconds; returns 0 on failure. */
    U32 parseIsoUtcTimestamp(const std::string& iso)
    {
        int yr = 0, mo = 0, dy = 0, hr = 0, mn = 0, sc = 0;
        if (std::sscanf(iso.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &yr, &mo, &dy, &hr, &mn, &sc) < 6)
        {
            return 0;
        }
        std::tm tm_utc = {};
        tm_utc.tm_year = yr - 1900;
        tm_utc.tm_mon = mo - 1;
        tm_utc.tm_mday = dy;
        tm_utc.tm_hour = hr;
        tm_utc.tm_min = mn;
        tm_utc.tm_sec = sc;
        tm_utc.tm_isdst = 0;
#ifdef LL_WINDOWS
        const time_t t = _mkgmtime(&tm_utc);
#else
        const time_t t = timegm(&tm_utc);
#endif
        return (t > 0) ? static_cast<U32>(t) : 0U;
    }

    /** Matches LLIMModel::LLIMSession::buildHistoryFileName for P2P chats. */
    std::string buildPeerHistoryBaseName(const std::string& user_name)
    {
        if (user_name.empty())
        {
            return std::string();
        }
        if (gSavedSettings.getBOOL("UseLegacyIMLogNames"))
        {
            return user_name.substr(0, user_name.find(" Resident"));
        }
        return LLCacheName::buildUsername(user_name);
    }

    std::string stripUtf8Bom(std::string line)
    {
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF
            && static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF)
        {
            line.erase(0, 3);
        }
        return line;
    }

    /** Resolve an avatar's account username via LLAvatarNameCache, waiting briefly in coroutine on cache miss. */
    bool resolveAvatarUserName(const LLUUID& peer_id, const LLUUID& session, std::string& out_username, std::string& out_full_name)
    {
        LLAvatarName av_name;
        if (LLAvatarNameCache::get(peer_id, &av_name))
        {
            out_username = av_name.getUserName();
            out_full_name = av_name.getCompleteName();
            return !out_username.empty();
        }
        bool done = false;
        LLAvatarNameCache::callback_connection_t conn = LLAvatarNameCache::get(
            peer_id,
            [&done, &out_username, &out_full_name](const LLUUID&, const LLAvatarName& name)
            {
                out_username = name.getUserName();
                out_full_name = name.getCompleteName();
                done = true;
            });
        // Poll briefly using coroutine yield so name cache replies have time to arrive without blocking main loop.
        for (int i = 0; i < 6 && !done; ++i)
        {
            llcoro::suspendUntilTimeout(0.25f);
            if (session != gAgentSessionID || LLApp::isExiting() || gDisconnected)
            {
                conn.disconnect();
                return false;
            }
            if (LLAvatarNameCache::get(peer_id, &av_name))
            {
                out_username = av_name.getUserName();
                out_full_name = av_name.getCompleteName();
                conn.disconnect();
                return !out_username.empty();
            }
        }
        conn.disconnect();
        return done && !out_username.empty();
    }

    /** Rewrites /mention URLs cleanly to match LLLogChat::saveHistory. */
    std::string normalizeMentions(const std::string& line)
    {
        if (line.find("/mention") == std::string::npos)
        {
            return line;
        }
        static const boost::regex mention_regex(
            APP_HEADER_REGEX "/agent/[\\da-f-]+/mention", boost::regex::perl | boost::regex::icase);
        return boost::regex_replace(line, mention_regex, [](const boost::smatch& match) -> std::string
        {
            std::string url = match[0].str();
            std::string username = LLUrlAction::getURLLabel(url);
            return "[" + username + "](" + url + ")";
        });
    }

    std::string formatTranscriptLine(const std::string& from_name, const LLUUID& from_id, const std::string& body, U32 utc_ts, bool use_timestamp, bool with_date)
    {
        LLSD item;
        if (use_timestamp)
        {
            item["time"] = LLLogChat::timestamp2LogString(utc_ts, with_date);
        }
        item["from"] = from_name;
        item["from_id"] = from_id;
        item["message"] = normalizeMentions(body);
        std::ostringstream ostr;
        ostr << LLChatLogFormatter(item);
        return ostr.str();
    }

    LLUUID extractPeerFromConversation(const LLSD& conv, std::string& out_conv_id)
    {
        out_conv_id = conv["conversation_id"].asString();
        if (out_conv_id.empty())
        {
            return LLUUID::null;
        }
        LLUUID peer_id;
        if (conv.has("other_participant_id") && LLUUID::parseUUID(conv["other_participant_id"].asString(), &peer_id)
            && peer_id.notNull() && peer_id != gAgentID)
        {
            return peer_id;
        }
        if (conv.has("participants") && conv["participants"].isArray())
        {
            for (const LLSD& p : llsd::inArray(conv["participants"]))
            {
                if (LLUUID::parseUUID(p.asString(), &peer_id) && peer_id.notNull() && peer_id != gAgentID)
                {
                    return peer_id;
                }
            }
        }
        // Fallback: "{uuid1}_{uuid2}"
        const size_t sep = out_conv_id.find('_');
        if (sep != std::string::npos)
        {
            LLUUID a, b;
            if (LLUUID::parseUUID(out_conv_id.substr(0, sep), &a) && a.notNull() && a != gAgentID)
            {
                return a;
            }
            if (LLUUID::parseUUID(out_conv_id.substr(sep + 1), &b) && b.notNull() && b != gAgentID)
            {
                return b;
            }
        }
        return LLUUID::null;
    }

    std::unordered_set<std::string> readExistingTranscriptLines(const std::string& log_path)
    {
        std::unordered_set<std::string> lines;
        if (!LLFile::isfile(log_path))
        {
            return lines;
        }
        llifstream in(log_path.c_str(), std::ios_base::binary);
        if (!in.is_open())
        {
            return lines;
        }
        std::string raw;
        bool first = true;
        while (std::getline(in, raw))
        {
            if (!raw.empty() && raw.back() == '\r')
            {
                raw.pop_back();
            }
            if (first)
            {
                raw = stripUtf8Bom(raw);
                first = false;
            }
            if (!raw.empty())
            {
                lines.insert(raw);
            }
        }
        return lines;
    }

    void syncConversationsCoro(LLUUID session, std::string list_cap, std::string page_cap, LLUUID priority_peer)
    {
        sSyncInFlight = true;
        LL_DEBUGS("WolfImSync") << "starting V26.5 IM history sync pass" << LL_ENDL;

        LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t list_adapter =
            std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfImSyncList", LLCore::HttpRequest::DEFAULT_POLICY_ID);
        LLCore::HttpRequest::ptr_t list_req = std::make_shared<LLCore::HttpRequest>();
        LLSD list_res = list_adapter->getAndSuspend(list_req, list_cap, makeCapHttpOptions(list_cap));

        if (session != gAgentSessionID || LLApp::isExiting() || gDisconnected)
        {
            sSyncInFlight = false;
            return;
        }

        LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(
            list_res[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
        if (!status)
        {
            LL_WARNS("WolfImSync") << "PersistentChatConversationsRequest failed: " << status.toString() << LL_ENDL;
            sNextSyncAt = LLFrameTimer::getElapsedSeconds() + kRetrySyncFailS;
            sSyncInFlight = false;
            return;
        }

        // Source: llcorehttputil.cpp:514-521 - top-level LLSD arrays from HTTP caps are wrapped under HTTP_RESULTS_CONTENT.
        LLSD convs = list_res.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_CONTENT)
            ? list_res[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_CONTENT]
            : list_res;
        if (!convs.isArray())
        {
            sNextSyncAt = LLFrameTimer::getElapsedSeconds() + kSyncIntervalS;
            sSyncInFlight = false;
            return;
        }

        struct ConvWork
        {
            std::string conv_id;
            std::string last_msg_id;
            LLUUID peer_id;
            bool prioritized = false;
        };
        std::vector<ConvWork> work;
        for (const LLSD& conv : llsd::inArray(convs))
        {
            if (!conv.isMap() || conv["conversation_type"].asString() != "direct")
            {
                continue;
            }
            std::string conv_id;
            LLUUID peer_id = extractPeerFromConversation(conv, conv_id);
            if (peer_id.isNull() || conv_id.empty())
            {
                continue;
            }
            ConvWork cw;
            cw.conv_id = conv_id;
            cw.last_msg_id = conv["last_msg_id"].asString();
            cw.peer_id = peer_id;
            cw.prioritized = (priority_peer.notNull() && peer_id == priority_peer);
            work.push_back(cw);
        }

        std::stable_sort(work.begin(), work.end(), [](const ConvWork& a, const ConvWork& b)
        {
            return a.prioritized && !b.prioritized;
        });

        LLSD state = loadSyncState();
        if (!state["cursors"].isMap())
        {
            state["cursors"] = LLSD::emptyMap();
        }
        if (!state["known_ids"].isMap())
        {
            state["known_ids"] = LLSD::emptyMap();
        }
        bool state_dirty = false;

        std::string self_full_name;
        LLAgentUI::buildFullname(self_full_name);

        for (const ConvWork& cw : work)
        {
            if (session != gAgentSessionID || LLApp::isExiting() || gDisconnected)
            {
                break;
            }
            const bool already_current = !cw.last_msg_id.empty()
                && state["cursors"][cw.conv_id].asString() == cw.last_msg_id;
            const bool force_first_check = cw.prioritized && sSessionSyncedConvs.count(cw.conv_id) == 0;
            if (already_current && !force_first_check)
            {
                continue;
            }

            const LLSD& known_for_conv = state["known_ids"][cw.conv_id];
            std::unordered_set<std::string> known_set;
            if (known_for_conv.isArray())
            {
                for (const LLSD& k : llsd::inArray(known_for_conv))
                {
                    known_set.insert(k.asString());
                }
            }

            std::vector<LLSD> fetched_newest_first;
            std::string before_msg_id;
            bool cap_failed = false;

            for (S32 page = 0; page < kMaxPagesPerConv; ++page)
            {
                LLSD body;
                body["conversation_id"] = cw.conv_id;
                body["limit"] = kPageLimit;
                if (!before_msg_id.empty())
                {
                    body["before_msg_id"] = before_msg_id;
                }

                LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t page_adapter =
                    std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfImSyncPage", LLCore::HttpRequest::DEFAULT_POLICY_ID);
                LLCore::HttpRequest::ptr_t page_req = std::make_shared<LLCore::HttpRequest>();
                LLSD page_res = page_adapter->postAndSuspend(page_req, page_cap, body, makeCapHttpOptions(page_cap));

                if (session != gAgentSessionID || LLApp::isExiting() || gDisconnected)
                {
                    cap_failed = true;
                    break;
                }

                LLCore::HttpStatus pstatus = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(
                    page_res[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
                if (!pstatus || !page_res["messages"].isArray())
                {
                    LL_WARNS("WolfImSync") << "PersistentChatHistoryRequest failed for " << cw.conv_id << ": " << pstatus.toString() << LL_ENDL;
                    cap_failed = true;
                    break;
                }

                const LLSD& msgs = page_res["messages"];
                if (msgs.size() == 0)
                {
                    break;
                }

                bool hit_known = false;
                std::string oldest_id_in_page;
                for (const LLSD& msg : llsd::inArray(msgs))
                {
                    if (!msg.isMap())
                    {
                        continue;
                    }
                    const std::string msg_id = msg["msg_id"].asString();
                    if (msg_id.empty())
                    {
                        continue;
                    }
                    oldest_id_in_page = msg_id;
                    if (known_set.count(msg_id) > 0)
                    {
                        hit_known = true;
                        break;
                    }
                    fetched_newest_first.push_back(msg);
                }

                if (hit_known || msgs.size() < kPageLimit || oldest_id_in_page.empty() || oldest_id_in_page == before_msg_id)
                {
                    break;
                }
                before_msg_id = oldest_id_in_page;
            }

            if (cap_failed)
            {
                if (session != gAgentSessionID || LLApp::isExiting() || gDisconnected)
                {
                    break;
                }
                continue;
            }

            sSessionSyncedConvs.insert(cw.conv_id);
            if (fetched_newest_first.empty())
            {
                if (!cw.last_msg_id.empty() && state["cursors"][cw.conv_id].asString() != cw.last_msg_id)
                {
                    state["cursors"][cw.conv_id] = cw.last_msg_id;
                    state_dirty = true;
                }
                continue;
            }

            // Order oldest -> newest for chronological append
            std::reverse(fetched_newest_first.begin(), fetched_newest_first.end());

            // Resolve peer username to match WolfViewer's exact P2P transcript filename
            std::string peer_username;
            std::string peer_complete_name;
            resolveAvatarUserName(cw.peer_id, session, peer_username, peer_complete_name);
            if (peer_username.empty())
            {
                for (const LLSD& msg : fetched_newest_first)
                {
                    LLUUID fid;
                    if (LLUUID::parseUUID(msg["from_id"].asString(), &fid) && fid == cw.peer_id && !msg["from_name"].asString().empty())
                    {
                        peer_username = msg["from_name"].asString();
                        break;
                    }
                }
            }
            if (peer_username.empty())
            {
                // Keep cursor unchanged so the next pass retries once avatar name resolves.
                continue;
            }

            const std::string base_name = buildPeerHistoryBaseName(peer_username);
            const std::string log_path = LLLogChat::makeLogFileName(base_name);
            if (base_name.empty() || log_path.empty())
            {
                continue;
            }

            const LLUUID p2p_session_id = LLIMMgr::computeSessionID(IM_NOTHING_SPECIAL, cw.peer_id);
            if (LLLogChat::instanceExists() && !LLLogChat::getInstance()->historyThreadsFinished(p2p_session_id))
            {
                // Avoid racing a background history loader on the same transcript file.
                continue;
            }

            const std::unordered_set<std::string> preexisting_lines = readExistingTranscriptLines(log_path);
            const bool log_ts = gSavedPerAccountSettings.getBOOL("LogTimestamp");
            const bool log_ts_date = gSavedPerAccountSettings.getBOOL("LogTimestampDate");

            std::vector<std::string> lines_to_append;
            std::vector<std::string> synced_msg_ids;

            for (const LLSD& msg : fetched_newest_first)
            {
                const std::string msg_id = msg["msg_id"].asString();
                LLUUID from_id;
                LLUUID::parseUUID(msg["from_id"].asString(), &from_id);

                std::string from_name = msg["from_name"].asString();
                if (from_name.empty())
                {
                    from_name = (from_id == gAgentID) ? self_full_name : (!peer_complete_name.empty() ? peer_complete_name : peer_username);
                }

                std::string text = msg.has("message") ? msg["message"].asString() : msg["text"].asString();
                if (text.empty())
                {
                    synced_msg_ids.push_back(msg_id);
                    continue;
                }

                if (from_id != gAgentID && LLMuteList::instanceExists()
                    && LLMuteList::getInstance()->isMuted(from_id, from_name, LLMute::flagTextChat))
                {
                    synced_msg_ids.push_back(msg_id);
                    continue;
                }

                const U32 utc_ts = parseIsoUtcTimestamp(msg["created_at"].asString());
                const std::string exact_line = formatTranscriptLine(from_name, from_id, text, utc_ts, log_ts, log_ts_date);

                bool already_in_file = preexisting_lines.count(exact_line) > 0;
                if (!already_in_file && log_ts && utc_ts >= 60)
                {
                    // Guard against <=60s skew between local client log timestamp and server archival timestamp.
                    const std::string minus_line = formatTranscriptLine(from_name, from_id, text, utc_ts - 60, true, log_ts_date);
                    const std::string plus_line = formatTranscriptLine(from_name, from_id, text, utc_ts + 60, true, log_ts_date);
                    already_in_file = preexisting_lines.count(minus_line) > 0 || preexisting_lines.count(plus_line) > 0;
                }

                if (!already_in_file)
                {
                    lines_to_append.push_back(exact_line);
                }
                synced_msg_ids.push_back(msg_id);
            }

            if (!lines_to_append.empty())
            {
                llofstream out(log_path.c_str(), std::ios_base::app);
                if (!out.is_open())
                {
                    LL_WARNS("WolfImSync") << "Couldn't open chat history log for append: " << log_path << LL_ENDL;
                    continue;
                }
                for (const std::string& line : lines_to_append)
                {
                    out << line << '\n';
                }
                out.flush();
                out.close();

                LL_INFOS("WolfImSync") << "Synced " << lines_to_append.size() << " IM(s) for peer " << cw.peer_id << LL_ENDL;

                // Refresh any open or loaded P2P session view for this peer.
                FSFloaterIM* im_floater = FSFloaterIM::findInstance(p2p_session_id);
                if (im_floater)
                {
                    im_floater->reloadMessages(true);
                }
                else if (LLIMModel::instanceExists())
                {
                    if (LLIMModel::LLIMSession* im_session = LLIMModel::getInstance()->findIMSession(p2p_session_id))
                    {
                        im_session->loadHistory();
                    }
                }
            }

            // Record synced message IDs & cursor
            std::deque<std::string> merged_ids;
            if (known_for_conv.isArray())
            {
                for (const LLSD& existing_id : llsd::inArray(known_for_conv))
                {
                    merged_ids.push_back(existing_id.asString());
                }
            }
            for (const std::string& sid : synced_msg_ids)
            {
                if (known_set.insert(sid).second)
                {
                    merged_ids.push_back(sid);
                }
            }
            while (merged_ids.size() > kMaxKnownIdsPerConv)
            {
                merged_ids.pop_front();
            }
            LLSD next_known = LLSD::emptyArray();
            for (const std::string& id : merged_ids)
            {
                next_known.append(id);
            }
            state["known_ids"][cw.conv_id] = next_known;
            if (!cw.last_msg_id.empty())
            {
                state["cursors"][cw.conv_id] = cw.last_msg_id;
            }
            state_dirty = true;
        }

        if (state_dirty)
        {
            saveSyncState(state);
        }
        sPriorityPeer.setNull();
        sNextSyncAt = LLFrameTimer::getElapsedSeconds() + kSyncIntervalS;
        sSyncInFlight = false;
    }
}

namespace WolfImSync
{
void idle()
{
    if (LLStartUp::getStartupState() < STATE_STARTED || !gAgent.getRegion())
    {
        return;
    }

    const F64 now = LLFrameTimer::getElapsedSeconds();

    // 1. Wolf Territories account privacy status (for Preferences > Privacy > Logs & Transcripts)
    if (gAgentSessionID != sOwnSession)
    {
        sOwnSession = gAgentSessionID;
        sOwn = WolfGrid::isOnWolfTerritories() ? Own::LOADING : Own::UNAVAILABLE;
        sOwnOptedOut = false;
        sOwnCount = -1;
        sOwnAsked = false;
        sOwnRetryAt = 0.0;
        sOwnError.clear();
    }

    if (WolfGrid::isOnWolfTerritories())
    {
        if (!sOwnAsked && now >= sOwnRetryAt && sOwn != Own::SAVING && sOwn != Own::WIPING)
        {
            sOwnAsked = true;
            const LLUUID session = gAgentSessionID;
            LLCoros::instance().launch("WolfImSyncOwnStatus", [session]() { ownStatusCoro(session); });
        }
    }

    // 2. V26.5 Persistent Chat capability sync (works on any grid offering the Linden V26.5 IM history caps)
    if (gAgentSessionID != sSyncSession)
    {
        sSyncSession = gAgentSessionID;
        sSyncInFlight = false;
        sNextSyncAt = now + 2.0; // short settle delay after login so caps & mute list finish arriving
        sPriorityPeer.setNull();
        sSessionSyncedConvs.clear();
    }

    if (sSyncInFlight || now < sNextSyncAt)
    {
        return;
    }
    if (WolfGrid::isOnWolfTerritories() && sOwn == Own::KNOWN && sOwnOptedOut)
    {
        return;
    }
    if (!gAgent.getRegion()->capabilitiesReceived() || !LLMuteList::instanceExists() || !LLMuteList::getInstance()->isLoaded())
    {
        return;
    }
    if (gSavedPerAccountSettings.getS32("KeepConversationLogTranscripts") <= 1
        || !gDirUtilp || gDirUtilp->getLindenUserDir().empty())
    {
        return;
    }

    const std::string list_cap = gAgent.getRegionCapability("PersistentChatConversationsRequest");
    const std::string page_cap = gAgent.getRegionCapability("PersistentChatHistoryRequest");
    if (list_cap.empty() || page_cap.empty())
    {
        // Capabilities haven't arrived or region doesn't support V26.5 IM history; re-check later.
        sNextSyncAt = now + kSyncIntervalS;
        return;
    }

    const LLUUID session = gAgentSessionID;
    const LLUUID prio = sPriorityPeer;
    LLCoros::instance().launch("WolfImSyncRun", [session, list_cap, page_cap, prio]() {
        syncConversationsCoro(session, list_cap, page_cap, prio);
    });
}

void prioritizePeer(const LLUUID& peer_id)
{
    if (peer_id.isNull() || LLStartUp::getStartupState() < STATE_STARTED)
    {
        return;
    }
    sPriorityPeer = peer_id;
    const F64 soon = LLFrameTimer::getElapsedSeconds() + 0.5;
    if (sNextSyncAt > soon + kPriorityGapS)
    {
        sNextSyncAt = soon;
    }
}

Own ownState()
{
    return sOwn;
}

bool ownEnabled()
{
    return !sOwnOptedOut;
}

S32 ownStoredCount()
{
    return sOwnCount;
}

std::string ownStatusText()
{
    if (!WolfGrid::isOnWolfTerritories() || LLStartUp::getStartupState() < STATE_STARTED)
    {
        return "Wolf Territories residents only (log in to manage).";
    }
    if (!sOwnError.empty())
    {
        return sOwnError;
    }
    switch (sOwn)
    {
        case Own::UNAVAILABLE:
            return "Wolf Territories residents only.";
        case Own::LOADING:
            return "Checking encrypted sync status...";
        case Own::SAVING:
            return "Saving sync preference...";
        case Own::WIPING:
            return "Wiping encrypted messages on server...";
        case Own::KNOWN:
            if (sOwnOptedOut)
            {
                return (sOwnCount > 0)
                    ? llformat("Sync paused (%d message(s) still stored on server until expiry or wipe).", sOwnCount)
                    : "Sync disabled for this account.";
            }
            const bool local_saving_on = gSavedPerAccountSettings.getS32("KeepConversationLogTranscripts") > 0
                || gSavedPerAccountSettings.getBOOL("LogInstantMessages");
            std::string status = (sOwnCount >= 0)
                ? llformat("Active: 14-day encrypted backup (%d message(s) stored on server).", sOwnCount)
                : "Active: 14-day encrypted backup enabled.";
            if (!local_saving_on)
            {
                status += " (Enable local transcripts above to save synced history to disk.)";
            }
            return status;
    }
    return std::string();
}

void setOwn(bool sync_enabled)
{
    if (!WolfGrid::isOnWolfTerritories() || LLStartUp::getStartupState() < STATE_STARTED)
    {
        return;
    }
    if (sOwn == Own::SAVING || sOwn == Own::WIPING)
    {
        return;
    }
    sOwn = Own::SAVING;
    sOwnError.clear();
    const LLUUID session = gAgentSessionID;
    LLCoros::instance().launch("WolfImSyncOwnSet", [session, sync_enabled]() { ownSetCoro(session, sync_enabled); });
}

void wipeOwn()
{
    if (!WolfGrid::isOnWolfTerritories() || LLStartUp::getStartupState() < STATE_STARTED)
    {
        return;
    }
    if (sOwn == Own::SAVING || sOwn == Own::WIPING)
    {
        return;
    }
    sOwn = Own::WIPING;
    sOwnError.clear();
    const LLUUID session = gAgentSessionID;
    LLCoros::instance().launch("WolfImSyncOwnWipe", [session]() { ownWipeCoro(session); });
}
}
