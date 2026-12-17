/**
 * @file wolfsecretstore.h
 * @brief Encrypted storage wrapper (gSecAPIHandler) for API keys and OAuth tokens.
 */

#pragma once

#include <string>
#include "llsd.h"

namespace WolfSecretStore
{
    // Global translation API keys (backed by gSecAPIHandler type "wolf_api_keys")
    std::string getGoogleTranslateKey();
    void        setGoogleTranslateKey(const std::string& key);

    LLSD        getAzureTranslateKey();
    void        setAzureTranslateKey(const LLSD& key);

    LLSD        getDeepLTranslateKey();
    void        setDeepLTranslateKey(const LLSD& key);

    // Per-account OAuth tokens (backed by gSecAPIHandler type "wolf_account_oauth", scoped by gAgentID)
    std::string getFlickrToken();
    std::string getFlickrTokenSecret();
    void        setFlickrTokens(const std::string& token, const std::string& secret);

    std::string getPrimfeedOAuthToken();
    void        setPrimfeedOAuthToken(const std::string& token);
}
