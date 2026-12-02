/**
 * @file wolfgamessetup.h
 * @brief WolfViewer: "Set up a Board Games Table or Arcade Cabinet here".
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

#ifndef WOLF_GAMESSETUP_H
#define WOLF_GAMESSETUP_H

#include <string>
#include <utility>
#include <vector>

#include "llfloater.h"
#include "llhandle.h"
#include "lluuid.h"

class LLComboBox;
class LLTextEditor;

class WolfFloaterGamesSetup : public LLFloater
{
public:
    WolfFloaterGamesSetup(const LLSD& key);

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void onClose(bool app_quitting) override;

private:
    void setMessage(const std::string& text, bool error);
    void onPut();
    void onDeliverPack();
    void refreshControls();

    static void putCoro(LLHandle<LLFloater> h, U32 gen, S32 pieceIndex);
    static void packCoro(LLHandle<LLFloater> h, U32 gen);

    bool mBusy = false;
    U32 mGen = 0;
    std::vector<std::pair<LLUUID, std::string>> mPlaced;
    LLComboBox* mWhich = nullptr;
    LLTextEditor* mMessage = nullptr;
};

#endif // WOLF_GAMESSETUP_H
