/**
 * @file wolfsecretstore.h
 * @brief Encrypted storage wrapper (gSecAPIHandler) for API keys and OAuth tokens.
 */

#pragma once

#include <functional>
#include <string>
#include "llsd.h"

namespace WolfSecretStore
{
    // Global translation API keys (backed by gSecAPIHandler type "wolf_api_keys").
    // Mutators return true only when the change was durably persisted.
    std::string getGoogleTranslateKey();
    bool        setGoogleTranslateKey(const std::string& key);

    LLSD        getAzureTranslateKey();
    bool        setAzureTranslateKey(const LLSD& key);

    LLSD        getDeepLTranslateKey();
    bool        setDeepLTranslateKey(const LLSD& key);

    // Per-account OAuth tokens (backed by gSecAPIHandler type "wolf_account_oauth", scoped by gAgentID).
    // Mutators return true only when the change was durably persisted.
    std::string getFlickrToken();
    std::string getFlickrTokenSecret();
    bool        setFlickrTokens(const std::string& token, const std::string& secret);

    std::string getPrimfeedOAuthToken();
    bool        setPrimfeedOAuthToken(const std::string& token);

    // Durable one-time migration of legacy plaintext secrets directly from raw settings XML
    // files (bypasses Persist=0 load suppression). Leaves legacy values intact and notifies
    // the user if encrypted storage fails to persist.
    bool migrateLegacyGlobalSecretsFromFile(const std::string& settings_xml_path);
    bool migrateLegacyAccountSecretsFromFile(const std::string& per_account_xml_path);

    // Shows a visible modal alert when saving/deleting/migrating credentials fails.
    // When retry_fn is provided, offers Retry / Cancel buttons.
    void notifyCredentialSaveFailure(std::function<void()> retry_fn = nullptr);
}
