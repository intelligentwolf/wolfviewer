/**
 * @file wolfsecretstore.cpp
 * @brief Encrypted storage & durable transparent XML migration for API keys and OAuth tokens.
 */

#include "llviewerprecompiledheaders.h"
#include "wolfsecretstore.h"

#include "llagentdata.h"
#include "llcontrol.h"
#include "llfile.h"
#include "llnotificationsutil.h"
#include "llsdserialize.h"
#include "llsecapi.h"
#include "llstring.h"
#include "llviewercontrol.h"

#include <cerrno>
#include <fcntl.h>
#include <sstream>
#include <vector>
#if LL_WINDOWS
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

namespace
{
    const char* const API_KEYS_TYPE      = "wolf_api_keys";
    const char* const ACCOUNT_OAUTH_TYPE = "wolf_account_oauth";

    const char* const GLOBAL_STRING_KEYS[] = {
        "GoogleTranslateAPIKey"
    };
    const char* const GLOBAL_LLSD_KEYS[] = {
        "AzureTranslateAPIKey",
        "DeepLTranslateAPIKey"
    };
    const char* const ACCOUNT_STRING_KEYS[] = {
        "ExodusFlickrToken",
        "ExodusFlickrTokenSecret",
        "FSPrimfeedOAuthToken"
    };

    std::string scopedAccountKey(const char* name)
    {
        if (gAgentID.notNull())
        {
            return gAgentID.asString() + ":" + name;
        }
        return std::string(name);
    }

    std::string dirOf(const std::string& path)
    {
        const size_t pos = path.find_last_of("/\\");
        if (pos == std::string::npos)
        {
            return ".";
        }
        return (pos == 0) ? path.substr(0, 1) : path.substr(0, pos);
    }

    bool atomicWriteSettingsXml(const std::string& path, const LLSD& settings)
    {
        std::ostringstream oss;
        LLSDSerialize::toPrettyXML(settings, oss);
        const std::string data = oss.str();
        const std::string tmp_path = path + ".tmp";

        bool write_ok = false;
#if LL_WINDOWS
        int fd = -1;
        const std::wstring wtmp = ll_convert<std::wstring>(tmp_path);
        if (_wsopen_s(&fd, wtmp.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _SH_DENYRW, _S_IREAD | _S_IWRITE) == 0 && fd >= 0)
        {
            size_t offset = 0;
            write_ok = true;
            while (offset < data.size())
            {
                const int chunk = static_cast<int>(std::min<size_t>(data.size() - offset, 1 << 20));
                const int n = _write(fd, data.data() + offset, chunk);
                if (n <= 0)
                {
                    write_ok = false;
                    break;
                }
                offset += static_cast<size_t>(n);
            }
            if (write_ok && _commit(fd) != 0)
            {
                write_ok = false;
            }
            if (_close(fd) != 0)
            {
                write_ok = false;
            }
        }
#else
        int fd = ::open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0)
        {
            (void)::fchmod(fd, 0600);
            size_t offset = 0;
            write_ok = true;
            while (offset < data.size())
            {
                const ssize_t n = ::write(fd, data.data() + offset, data.size() - offset);
                if (n < 0)
                {
                    if (errno == EINTR)
                    {
                        continue;
                    }
                    write_ok = false;
                    break;
                }
                offset += static_cast<size_t>(n);
            }
            if (write_ok && ::fsync(fd) != 0)
            {
                write_ok = false;
            }
            if (::close(fd) != 0)
            {
                write_ok = false;
            }
        }
#endif
        if (!write_ok)
        {
            LL_WARNS("SecretStore") << "Failed writing temporary settings file during secret migration: " << tmp_path << LL_ENDL;
            LLFile::remove(tmp_path);
            return false;
        }

        if (LLFile::rename(tmp_path, path) != 0)
        {
            LL_WARNS("SecretStore") << "Failed renaming temporary settings file during secret migration: " << path << LL_ENDL;
            LLFile::remove(tmp_path);
            return false;
        }

#if !LL_WINDOWS
        const std::string parent = dirOf(path);
        int dfd = ::open(parent.c_str(), O_RDONLY);
        if (dfd >= 0)
        {
            (void)::fsync(dfd);
            ::close(dfd);
        }
#endif
        return true;
    }

    bool readRawSettingsXml(const std::string& path, LLSD& out_settings, bool& out_exists)
    {
        out_exists = false;
        if (path.empty())
        {
            return true;
        }
        llstat st;
        if (LLFile::stat(path, &st) != 0)
        {
            return true;
        }
        out_exists = true;

        llifstream infile;
        infile.open(path.c_str());
        if (!infile.is_open())
        {
            LL_WARNS("SecretStore") << "Unable to open settings file for legacy secret migration: " << path << LL_ENDL;
            return false;
        }
        if (LLSDSerialize::fromXML(out_settings, infile) == LLSDParser::PARSE_FAILURE || !out_settings.isMap())
        {
            LL_WARNS("SecretStore") << "Unable to parse settings XML for legacy secret migration: " << path << LL_ENDL;
            return false;
        }
        return true;
    }

    bool isNonEmptyMapWithId(const LLSD& val)
    {
        return val.isMap() && !val["id"].asString().empty();
    }

    bool storedValueMatchesString(const char* data_type, const std::string& key, const std::string& expected)
    {
        if (!gSecAPIHandler)
        {
            return false;
        }
        LLSD stored = gSecAPIHandler->getProtectedData(data_type, key);
        if (expected.empty())
        {
            return !stored.isDefined() || stored.asString().empty();
        }
        return stored.isString() && stored.asString() == expected;
    }

    bool storedValueMatchesLLSDMap(const char* data_type, const std::string& key, const LLSD& expected)
    {
        if (!gSecAPIHandler)
        {
            return false;
        }
        LLSD stored = gSecAPIHandler->getProtectedData(data_type, key);
        if (!isNonEmptyMapWithId(expected))
        {
            return !stored.isDefined() || !isNonEmptyMapWithId(stored);
        }
        return stored.isMap()
            && stored["id"].asString() == expected["id"].asString()
            && stored["region"].asString() == expected["region"].asString()
            && stored["endpoint"].asString() == expected["endpoint"].asString()
            && stored["domain"].asString() == expected["domain"].asString();
    }

    void setControlPersist(LLControlGroup& group, const char* control_name, LLControlVariable::ePersist persist)
    {
        if (LLControlVariable* ctrl = group.getControl(control_name))
        {
            ctrl->setPersist(persist);
        }
    }

    std::string readGlobalStringSecret(const char* control_name)
    {
        std::string val = gSavedSettings.getString(control_name);
        if (!val.empty())
        {
            if (gSecAPIHandler)
            {
                gSecAPIHandler->setProtectedData(API_KEYS_TYPE, control_name, LLSD(val));
                if (gSecAPIHandler->syncProtectedMap() && storedValueMatchesString(API_KEYS_TYPE, control_name, val))
                {
                    gSavedSettings.setString(control_name, std::string());
                    setControlPersist(gSavedSettings, control_name, LLControlVariable::PERSIST_NO);
                }
                else
                {
                    gSecAPIHandler->rollbackProtectedMap();
                    LL_WARNS("SecretStore") << "Failed persisting migrated secret " << control_name << "; retaining legacy setting." << LL_ENDL;
                    setControlPersist(gSavedSettings, control_name, LLControlVariable::PERSIST_NONDFT);
                }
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

    bool writeGlobalStringSecret(const char* control_name, const std::string& value)
    {
        if (!gSecAPIHandler)
        {
            LL_WARNS("SecretStore") << "Security handler unavailable; cannot persist " << control_name << LL_ENDL;
            return false;
        }
        if (value.empty())
        {
            gSecAPIHandler->deleteProtectedData(API_KEYS_TYPE, control_name);
        }
        else
        {
            gSecAPIHandler->setProtectedData(API_KEYS_TYPE, control_name, LLSD(value));
        }
        if (!gSecAPIHandler->syncProtectedMap() || !storedValueMatchesString(API_KEYS_TYPE, control_name, value))
        {
            gSecAPIHandler->rollbackProtectedMap();
            LL_WARNS("SecretStore") << "Failed persisting secret " << control_name << "; rolled back in-memory state." << LL_ENDL;
            return false;
        }
        gSavedSettings.setString(control_name, std::string());
        setControlPersist(gSavedSettings, control_name, LLControlVariable::PERSIST_NO);
        return true;
    }

    LLSD readGlobalLLSDSecret(const char* control_name)
    {
        LLSD val = gSavedSettings.getLLSD(control_name);
        if (isNonEmptyMapWithId(val))
        {
            if (gSecAPIHandler)
            {
                gSecAPIHandler->setProtectedData(API_KEYS_TYPE, control_name, val);
                if (gSecAPIHandler->syncProtectedMap() && storedValueMatchesLLSDMap(API_KEYS_TYPE, control_name, val))
                {
                    gSavedSettings.setLLSD(control_name, LLSD());
                    setControlPersist(gSavedSettings, control_name, LLControlVariable::PERSIST_NO);
                }
                else
                {
                    gSecAPIHandler->rollbackProtectedMap();
                    LL_WARNS("SecretStore") << "Failed persisting migrated secret " << control_name << "; retaining legacy setting." << LL_ENDL;
                    setControlPersist(gSavedSettings, control_name, LLControlVariable::PERSIST_NONDFT);
                }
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

    bool writeGlobalLLSDSecret(const char* control_name, const LLSD& value)
    {
        if (!gSecAPIHandler)
        {
            LL_WARNS("SecretStore") << "Security handler unavailable; cannot persist " << control_name << LL_ENDL;
            return false;
        }
        const bool empty = !isNonEmptyMapWithId(value);
        if (empty)
        {
            gSecAPIHandler->deleteProtectedData(API_KEYS_TYPE, control_name);
        }
        else
        {
            gSecAPIHandler->setProtectedData(API_KEYS_TYPE, control_name, value);
        }
        if (!gSecAPIHandler->syncProtectedMap() || !storedValueMatchesLLSDMap(API_KEYS_TYPE, control_name, empty ? LLSD() : value))
        {
            gSecAPIHandler->rollbackProtectedMap();
            LL_WARNS("SecretStore") << "Failed persisting secret " << control_name << "; rolled back in-memory state." << LL_ENDL;
            return false;
        }
        gSavedSettings.setLLSD(control_name, LLSD());
        setControlPersist(gSavedSettings, control_name, LLControlVariable::PERSIST_NO);
        return true;
    }

    std::string readAccountStringSecret(const char* control_name)
    {
        std::string val = gSavedPerAccountSettings.getString(control_name);
        if (!val.empty())
        {
            if (gSecAPIHandler && gAgentID.notNull())
            {
                const std::string key = scopedAccountKey(control_name);
                gSecAPIHandler->setProtectedData(ACCOUNT_OAUTH_TYPE, key, LLSD(val));
                if (gSecAPIHandler->syncProtectedMap() && storedValueMatchesString(ACCOUNT_OAUTH_TYPE, key, val))
                {
                    gSavedPerAccountSettings.setString(control_name, std::string());
                    setControlPersist(gSavedPerAccountSettings, control_name, LLControlVariable::PERSIST_NO);
                }
                else
                {
                    gSecAPIHandler->rollbackProtectedMap();
                    LL_WARNS("SecretStore") << "Failed persisting migrated account secret " << control_name << "; retaining legacy setting." << LL_ENDL;
                    setControlPersist(gSavedPerAccountSettings, control_name, LLControlVariable::PERSIST_NONDFT);
                }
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

    bool writeAccountStringSecret(const char* control_name, const std::string& value)
    {
        if (!gSecAPIHandler || gAgentID.isNull())
        {
            LL_WARNS("SecretStore") << "Security handler or agent ID unavailable; cannot persist " << control_name << LL_ENDL;
            return false;
        }
        const std::string key = scopedAccountKey(control_name);
        if (value.empty())
        {
            gSecAPIHandler->deleteProtectedData(ACCOUNT_OAUTH_TYPE, key);
        }
        else
        {
            gSecAPIHandler->setProtectedData(ACCOUNT_OAUTH_TYPE, key, LLSD(value));
        }
        if (!gSecAPIHandler->syncProtectedMap() || !storedValueMatchesString(ACCOUNT_OAUTH_TYPE, key, value))
        {
            gSecAPIHandler->rollbackProtectedMap();
            LL_WARNS("SecretStore") << "Failed persisting account secret " << control_name << "; rolled back in-memory state." << LL_ENDL;
            return false;
        }
        gSavedPerAccountSettings.setString(control_name, std::string());
        setControlPersist(gSavedPerAccountSettings, control_name, LLControlVariable::PERSIST_NO);
        return true;
    }

    struct MigratedEntry
    {
        std::string control_name;
        std::string store_key;
        LLSD        value;
        bool        is_llsd_map = false;
    };

    void retainLegacyEntries(LLControlGroup& group, const std::vector<MigratedEntry>& entries)
    {
        for (const auto& entry : entries)
        {
            if (LLControlVariable* ctrl = group.getControl(entry.control_name))
            {
                ctrl->setPersist(LLControlVariable::PERSIST_NONDFT);
                ctrl->setValue(entry.value, true);
            }
        }
    }

    void clearMigratedEntries(LLControlGroup& group, const std::vector<MigratedEntry>& entries)
    {
        for (const auto& entry : entries)
        {
            if (LLControlVariable* ctrl = group.getControl(entry.control_name))
            {
                if (entry.is_llsd_map)
                {
                    ctrl->setValue(LLSD(), true);
                }
                else
                {
                    ctrl->setValue(LLSD(std::string()), true);
                }
                ctrl->setPersist(LLControlVariable::PERSIST_NO);
            }
        }
    }

    bool verifyMigratedEntries(const char* data_type, const std::vector<MigratedEntry>& entries)
    {
        for (const auto& entry : entries)
        {
            if (entry.is_llsd_map)
            {
                if (!storedValueMatchesLLSDMap(data_type, entry.store_key, entry.value))
                {
                    return false;
                }
            }
            else
            {
                if (!storedValueMatchesString(data_type, entry.store_key, entry.value.asString()))
                {
                    return false;
                }
            }
        }
        return true;
    }
}

namespace WolfSecretStore
{
    std::string getGoogleTranslateKey()
    {
        return readGlobalStringSecret("GoogleTranslateAPIKey");
    }

    bool setGoogleTranslateKey(const std::string& key)
    {
        return writeGlobalStringSecret("GoogleTranslateAPIKey", key);
    }

    LLSD getAzureTranslateKey()
    {
        return readGlobalLLSDSecret("AzureTranslateAPIKey");
    }

    bool setAzureTranslateKey(const LLSD& key)
    {
        return writeGlobalLLSDSecret("AzureTranslateAPIKey", key);
    }

    LLSD getDeepLTranslateKey()
    {
        return readGlobalLLSDSecret("DeepLTranslateAPIKey");
    }

    bool setDeepLTranslateKey(const LLSD& key)
    {
        return writeGlobalLLSDSecret("DeepLTranslateAPIKey", key);
    }

    std::string getFlickrToken()
    {
        return readAccountStringSecret("ExodusFlickrToken");
    }

    std::string getFlickrTokenSecret()
    {
        return readAccountStringSecret("ExodusFlickrTokenSecret");
    }

    bool setFlickrTokens(const std::string& token, const std::string& secret)
    {
        if (!gSecAPIHandler || gAgentID.isNull())
        {
            LL_WARNS("SecretStore") << "Security handler or agent ID unavailable; cannot persist Flickr tokens." << LL_ENDL;
            return false;
        }
        const std::string token_key = scopedAccountKey("ExodusFlickrToken");
        const std::string secret_key = scopedAccountKey("ExodusFlickrTokenSecret");
        if (token.empty())
        {
            gSecAPIHandler->deleteProtectedData(ACCOUNT_OAUTH_TYPE, token_key);
        }
        else
        {
            gSecAPIHandler->setProtectedData(ACCOUNT_OAUTH_TYPE, token_key, LLSD(token));
        }
        if (secret.empty())
        {
            gSecAPIHandler->deleteProtectedData(ACCOUNT_OAUTH_TYPE, secret_key);
        }
        else
        {
            gSecAPIHandler->setProtectedData(ACCOUNT_OAUTH_TYPE, secret_key, LLSD(secret));
        }
        if (!gSecAPIHandler->syncProtectedMap()
            || !storedValueMatchesString(ACCOUNT_OAUTH_TYPE, token_key, token)
            || !storedValueMatchesString(ACCOUNT_OAUTH_TYPE, secret_key, secret))
        {
            gSecAPIHandler->rollbackProtectedMap();
            LL_WARNS("SecretStore") << "Failed persisting Flickr OAuth tokens; rolled back in-memory state." << LL_ENDL;
            return false;
        }
        gSavedPerAccountSettings.setString("ExodusFlickrToken", std::string());
        gSavedPerAccountSettings.setString("ExodusFlickrTokenSecret", std::string());
        setControlPersist(gSavedPerAccountSettings, "ExodusFlickrToken", LLControlVariable::PERSIST_NO);
        setControlPersist(gSavedPerAccountSettings, "ExodusFlickrTokenSecret", LLControlVariable::PERSIST_NO);
        return true;
    }

    std::string getPrimfeedOAuthToken()
    {
        return readAccountStringSecret("FSPrimfeedOAuthToken");
    }

    bool setPrimfeedOAuthToken(const std::string& token)
    {
        return writeAccountStringSecret("FSPrimfeedOAuthToken", token);
    }

    bool migrateLegacyGlobalSecretsFromFile(const std::string& settings_xml_path)
    {
        LLSD settings;
        bool exists = false;
        if (!readRawSettingsXml(settings_xml_path, settings, exists))
        {
            return false;
        }
        if (!exists)
        {
            return true;
        }

        std::vector<MigratedEntry> entries;
        for (const char* name : GLOBAL_STRING_KEYS)
        {
            if (settings.has(name) && settings[name].isMap() && settings[name].has("Value"))
            {
                const std::string val = settings[name]["Value"].asString();
                if (!val.empty())
                {
                    entries.push_back({ name, name, LLSD(val), false });
                }
            }
        }
        for (const char* name : GLOBAL_LLSD_KEYS)
        {
            if (settings.has(name) && settings[name].isMap() && settings[name].has("Value"))
            {
                const LLSD val = settings[name]["Value"];
                if (isNonEmptyMapWithId(val))
                {
                    entries.push_back({ name, name, val, true });
                }
            }
        }
        if (entries.empty())
        {
            return true;
        }

        if (!gSecAPIHandler)
        {
            LL_WARNS("SecretStore") << "Security handler unavailable; retaining legacy global secrets." << LL_ENDL;
            retainLegacyEntries(gSavedSettings, entries);
            notifyCredentialSaveFailure([settings_xml_path]() {
                migrateLegacyGlobalSecretsFromFile(settings_xml_path);
            });
            return false;
        }

        for (const auto& entry : entries)
        {
            gSecAPIHandler->setProtectedData(API_KEYS_TYPE, entry.store_key, entry.value);
        }

        if (!gSecAPIHandler->syncProtectedMap() || !verifyMigratedEntries(API_KEYS_TYPE, entries))
        {
            gSecAPIHandler->rollbackProtectedMap();
            LL_WARNS("SecretStore") << "Legacy global secret migration failed; keeping legacy values intact." << LL_ENDL;
            retainLegacyEntries(gSavedSettings, entries);
            notifyCredentialSaveFailure([settings_xml_path]() {
                migrateLegacyGlobalSecretsFromFile(settings_xml_path);
            });
            return false;
        }

        for (const auto& entry : entries)
        {
            settings.erase(entry.control_name);
        }
        if (!atomicWriteSettingsXml(settings_xml_path, settings))
        {
            notifyCredentialSaveFailure([settings_xml_path]() {
                migrateLegacyGlobalSecretsFromFile(settings_xml_path);
            });
            return false;
        }

        clearMigratedEntries(gSavedSettings, entries);
        LL_INFOS("SecretStore") << "Migrated " << entries.size() << " legacy global secret(s) into encrypted storage." << LL_ENDL;
        return true;
    }

    bool migrateLegacyAccountSecretsFromFile(const std::string& per_account_xml_path)
    {
        if (gAgentID.isNull())
        {
            return true;
        }
        LLSD settings;
        bool exists = false;
        if (!readRawSettingsXml(per_account_xml_path, settings, exists))
        {
            return false;
        }
        if (!exists)
        {
            return true;
        }

        std::vector<MigratedEntry> entries;
        for (const char* name : ACCOUNT_STRING_KEYS)
        {
            if (settings.has(name) && settings[name].isMap() && settings[name].has("Value"))
            {
                const std::string val = settings[name]["Value"].asString();
                if (!val.empty())
                {
                    entries.push_back({ name, scopedAccountKey(name), LLSD(val), false });
                }
            }
        }
        if (entries.empty())
        {
            return true;
        }

        if (!gSecAPIHandler)
        {
            LL_WARNS("SecretStore") << "Security handler unavailable; retaining legacy account secrets." << LL_ENDL;
            retainLegacyEntries(gSavedPerAccountSettings, entries);
            notifyCredentialSaveFailure([per_account_xml_path]() {
                migrateLegacyAccountSecretsFromFile(per_account_xml_path);
            });
            return false;
        }

        for (const auto& entry : entries)
        {
            gSecAPIHandler->setProtectedData(ACCOUNT_OAUTH_TYPE, entry.store_key, entry.value);
        }

        if (!gSecAPIHandler->syncProtectedMap() || !verifyMigratedEntries(ACCOUNT_OAUTH_TYPE, entries))
        {
            gSecAPIHandler->rollbackProtectedMap();
            LL_WARNS("SecretStore") << "Legacy account secret migration failed; keeping legacy values intact." << LL_ENDL;
            retainLegacyEntries(gSavedPerAccountSettings, entries);
            notifyCredentialSaveFailure([per_account_xml_path]() {
                migrateLegacyAccountSecretsFromFile(per_account_xml_path);
            });
            return false;
        }

        for (const auto& entry : entries)
        {
            settings.erase(entry.control_name);
        }
        if (!atomicWriteSettingsXml(per_account_xml_path, settings))
        {
            notifyCredentialSaveFailure([per_account_xml_path]() {
                migrateLegacyAccountSecretsFromFile(per_account_xml_path);
            });
            return false;
        }

        clearMigratedEntries(gSavedPerAccountSettings, entries);
        LL_INFOS("SecretStore") << "Migrated " << entries.size() << " legacy account secret(s) into encrypted storage." << LL_ENDL;
        return true;
    }

    void notifyCredentialSaveFailure(std::function<void()> retry_fn)
    {
        if (retry_fn)
        {
            LLNotificationsUtil::add("WolfCredentialSaveFailed", LLSD(), LLSD(),
                [retry_fn](const LLSD& notification, const LLSD& response)
                {
                    if (LLNotificationsUtil::getSelectedOption(notification, response) == 0)
                    {
                        retry_fn();
                    }
                });
        }
        else
        {
            LLNotificationsUtil::add("WolfCredentialSaveFailedNoRetry");
        }
    }
}
