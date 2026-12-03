/**
 * @file wolffloatergames.h
 * @brief WolfViewer: In-World 3D Arcade & Parlour Table Console HUD.
 *        Rezzes a real sculpted 3D arcade cabinet or parlour table via wolf-arcade plugin,
 *        streams a 60 FPS 512x384 / 512x512 RGBA framebuffer onto the in-world screen prim,
 *        and provides a compact non-overlapping WolfHUDKit Gunmetal Console HUD with top Game Selector.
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

#ifndef WOLF_FLOATERGAMES_H
#define WOLF_FLOATERGAMES_H

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "llfloater.h"
#include "llsingleton.h"
#include "lluictrl.h"
#include "lluuid.h"

class LLPickInfo;
class WolfGamesCanvas;

class WolfGames : public LLSingleton<WolfGames>
{
    LLSINGLETON(WolfGames);
    ~WolfGames() override = default;

public:
    enum EGame
    {
        G_DEFENDER = 0,
        G_GALAXIAN,
        G_INVADERS,
        G_CHOMP,
        G_ASTEROIDS,
        G_PINBALL,
        G_LUDO,
        G_SOLITAIRE,
        G_WORDTILES,
        G_MARBLE,
        G_CHESS,
        G_DRAUGHTS,
        G_SCORES,
        G_COUNT
    };

    static const char* gameKey(EGame g);
    static const char* gameTitle(EGame g);
    static const char* gameShortTitle(EGame g);
    static bool isCabinetGame(EGame g);
    static bool isBoardGame(EGame g);
    static bool supports3DPieces(EGame g);
    static EGame parseGameKey(const std::string& key);

    void ensureDispatcher();
    bool onObjectChat(const LLUUID& from_id, S32 chat_type, const std::string& message);
    void onGenericMessage(const LLUUID& invoice, const std::vector<std::string>& strings);
    bool onWorldLeftClick(const LLPickInfo& pick, bool doubleClick = false);
};

class WolfFloaterGames : public LLFloater
{
public:
    WolfFloaterGames(const LLSD& key);
    ~WolfFloaterGames() override;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void onClose(bool app_quitting) override;
    void draw() override;

    void selectGame(WolfGames::EGame game, const std::string& subVariant = std::string(), bool rezOrSwap = true);
    void setStatus(const std::string& text, bool isError = false);
    void onScoreFinished(WolfGames::EGame game, S32 score, bool won);
    void fetchLeaderboard(WolfGames::EGame game);
    void pushMultiplayerRequest(const std::string& op, const std::string& params);
    void onBoardClick(F32 fx, F32 fy, bool doubleClick = false);
    void onPinballWorldClick(F32 localY, bool doubleClick = false);

    // Server plugin callbacks ("WolfArcade" GenericMessage)
    void onServerOpenOrReady(const std::map<std::string, std::string>& kv, bool fromWorldClick);
    void onServerError(const std::map<std::string, std::string>& kv);
    void onServerClosed(const std::map<std::string, std::string>& kv);
    void onServerWatch(const std::map<std::string, std::string>& kv);
    void onServerRolled(const std::map<std::string, std::string>& kv);
    void onServerBoard(const std::map<std::string, std::string>& kv);

    void requestRez(bool permanent, bool replaceCurrent = false);
    void requestDeleteMachine();
    void toggleFocusScreen();
    void setFocusScreen(bool enable);
    void toggleHudScreen();
    void toggleSfx();
    void startOrResetCurrentGame();
    void pushTablePieces();

    struct LeaderboardEntry
    {
        std::string name;
        S32 best_score = 0;
        S32 wins = 0;
        S32 games = 0;
    };

    struct TableSummary
    {
        S64 id = 0;
        std::string game_type;
        std::string label;
        std::string region;
        std::string state;
        S32 player_count = 0;
    };

    const std::vector<LeaderboardEntry>& leaderboard() const { return mLeaderboard; }
    const std::vector<TableSummary>& tables() const { return mTables; }
    WolfGames::EGame scoresGame() const { return mScoresGame; }
    WolfGames::EGame currentGame() const { return mCurrentGame; }
    const LLUUID& activeRootId() const { return mRootId; }
    bool isPermanentMachine() const { return mIsPermanent; }

private:
    friend class WolfGamesCanvas;

    struct Impl;
    std::unique_ptr<Impl> mImpl;

    WolfGamesCanvas* mCanvas = nullptr;
    WolfGames::EGame mCurrentGame = WolfGames::G_DEFENDER;
    WolfGames::EGame mScoresGame = WolfGames::G_DEFENDER;
    std::string mStatusText = "Rezzing arcade cabinet in front of you...";
    bool mStatusIsError = false;
    bool mShowHudScreen = false;
    bool mManualHudScreen = false;
    bool mFocusScreen = false;
    bool mPendingAutoFocus = false;
    F64 mAutoFocusDeadline = 0.0;
    bool mSfxEnabled = true;
    bool mLayoutCentered = false;
    S32 mLastTargetH = 168;

    // In-world linked session state
    LLUUID mRootId;
    LLUUID mScreenId;
    U8 mScreenFace = 0;
    LLUUID mMarqueeId;
    U8 mMarqueeFace = 0;
    bool mIsPermanent = false;
    S32 mPersonalBest = 0;
    F64 mLastSyncSent = 0.0;
    F64 mLastScoreSubmittedScore = -1;

    U32 mNetGen = 0;
    std::vector<LeaderboardEntry> mLeaderboard;
    std::vector<TableSummary> mTables;

    void sendIntent(const std::string& payload);
    void ensureFramebuffers();
    void bindScreenTexture();
    void unbindActiveMachineTextures();
    void syncConsoleGeometry();
    void updateCameraFocus();
};

#endif // WOLF_FLOATERGAMES_H
