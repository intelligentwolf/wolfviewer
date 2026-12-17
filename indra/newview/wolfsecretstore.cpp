/**
 * @file wolfsecretstore.cpp
 * @brief Encrypted storage & transparent XML migration for API keys and OAuth tokens.
 */

#include "llviewerprecompiledheaders.h"
#include "wolfsecretstore.h"

#include "llagent.h"
#include "llsecapi.h"
#include "llviewercontrol.h"

namespace
{
    const char* const API_KEYS_TYPE      = "wolf_api_keys";
    const char* const ACCOUNT_OAUTH_TYPE = "wolf_account_oauth";

    std::string scopedAccountKey(const char* name)
    {
        if (gAgentID.notNull())
        {
            return gAgentID.asString() + ":" + name;
        }
        return std::string(name);
    }

    std::string readGlobalStringSecret(const char* control_name)
    {
        std::string val = gSavedSettings.getString(control_name);
        if (!val.empty())
        {
            if (gSecAPIHandler)
            {
                gSecAPIHandler->setProtectedData(API_KEYS_TYPE, control_name, LLSD(val));
                gSecAPIHandler->syncProtectedMap();
                gSavedSettings.setString(control_name, std::string());
            }
            return val;
        }
        if (gSecAPIHandler)
        {
            LLSD stored = gSecAPIHandler->getProtectedData(API_KEYS_TYPE, control_name);
            if (stored.isString())
            {
                return stored.asString();
            }
        }
        return std::string();
    }

    void writeGlobalStringSecret(const char* control_name, const std::string& value)
    {
        if (gSecAPIHandler)
        {
            if (value.empty())
            {
                gSecAPIHandler->deleteProtectedData(API_KEYS_TYPE, control_name);
            }
            else
            {
                gSecAPIHandler->setProtectedData(API_KEYS_TYPE, control_name, LLSD(value));
            }
            gSecAPIHandler->syncProtectedMap();
            gSavedSettings.setString(control_name, std::string());
        }
        else
        {
            gSavedSettings.setString(control_name, value);
        }
    }

    LLSD readGlobalLLSDSecret(const char* control_name)
    {
        LLSD val = gSavedSettings.getLLSD(control_name);
        if (val.isMap() && !val["id"].asString().empty())
        {
            if (gSecAPIHandler)
            {
                gSecAPIHandler->setProtectedData(API_KEYS_TYPE, control_name, val);
                gSecAPIHandler->syncProtectedMap();
                gSavedSettings.setLLSD(control_name, LLSD());
            }
            return val;
        }
        if (gSecAPIHandler)
        {
            LLSD stored = gSecAPIHandler->getProtectedData(API_KEYS_TYPE, control_name);
            if (stored.isMap())
            {
                return stored;
            }
        }
        return LLSD();
    }

    void writeGlobalLLSDSecret(const char* control_name, const LLSD& value)
    {
        const bool empty = !value.isMap() || value["id"].asString().empty();
        if (gSecAPIHandler)
        {
            if (empty)
            {
                gSecAPIHandler->deleteProtectedData(API_KEYS_TYPE, control_name);
            }
            else
            {
                gSecAPIHandler->setProtectedData(API_KEYS_TYPE, control_name, value);
            }
            gSecAPIHandler->syncProtectedMap();
            gSavedSettings.setLLSD(control_name, LLSD());
        }
        else
        {
            gSavedSettings.setLLSD(control_name, empty ? LLSD() : value);
        }
    }

    std::string readAccountStringSecret(const char* control_name)
    {
        std::string val = gSavedPerAccountSettings.getString(control_name);
        if (!val.empty())
        {
            if (gSecAPIHandler && gAgentID.notNull())
            {
                gSecAPIHandler->setProtectedData(ACCOUNT_OAUTH_TYPE, scopedAccountKey(control_name), LLSD(val));
                gSecAPIHandler->syncProtectedMap();
                gSavedPerAccountSettings.setString(control_name, std::string());
            }
            return val;
        }
        if (gSecAPIHandler)
        {
            LLSD stored = gSecAPIHandler->getProtectedData(ACCOUNT_OAUTH_TYPE, scopedAccountKey(control_name));
            if (stored.isString())
            {
                return stored.asString();
            }
        }
        return std::string();
    }

    void writeAccountStringSecret(const char* control_name, const std::string& value)
    {
        if (gSecAPIHandler && gAgentID.notNull())
        {
            const std::string key = scopedAccountKey(control_name);
            if (value.empty())
            {
                gSecAPIHandler->deleteProtectedData(ACCOUNT_OAUTH_TYPE, key);
            }
            else
            {
                gSecAPIHandler->setProtectedData(ACCOUNT_OAUTH_TYPE, key, LLSD(value));
            }
            gSecAPIHandler->syncProtectedMap();
            gSavedPerAccountSettings.setString(control_name, std::string());
        }
        else
        {
            gSavedPerAccountSettings.setString(control_name, value);
        }
    }
}

namespace WolfSecretStore
{
    std::string getGoogleTranslateKey()
    {
        return readGlobalStringSecret("GoogleTranslateAPIKey");
    }

    void setGoogleTranslateKey(const std::string& key)
    {
        writeGlobalStringSecret("GoogleTranslateAPIKey", key);
    }

    LLSD getAzureTranslateKey()
    {
        return readGlobalLLSDSecret("AzureTranslateAPIKey");
    }

    void setAzureTranslateKey(const LLSD& key)
    {
        writeGlobalLLSDSecret("AzureTranslateAPIKey", key);
    }

    LLSD getDeepLTranslateKey()
    {
        return readGlobalLLSDSecret("DeepLTranslateAPIKey");
    }

    void setDeepLTranslateKey(const LLSD& key)
    {
        writeGlobalLLSDSecret("DeepLTranslateAPIKey", key);
    }

    std::string getFlickrToken()
    {
        return readAccountStringSecret("ExodusFlickrToken");
    }

    std::string getFlickrTokenSecret()
    {
        return readAccountStringSecret("ExodusFlickrTokenSecret");
    }

    void setFlickrTokens(const std::string& token, const std::string& secret)
    {
        writeAccountStringSecret("ExodusFlickrToken", token);
        writeAccountStringSecret("ExodusFlickrTokenSecret", secret);
    }

    std::string getPrimfeedOAuthToken()
    {
        return readAccountStringSecret("FSPrimfeedOAuthToken");
    }

    void setPrimfeedOAuthToken(const std::string& token)
    {
        writeAccountStringSecret("FSPrimfeedOAuthToken", token);
    }
}
