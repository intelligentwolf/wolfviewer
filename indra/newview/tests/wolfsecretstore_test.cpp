/**
 * @file wolfsecretstore_test.cpp
 * @brief Unit tests for WolfSecretStore durable migration, rollback, and retry notifications (WV-F004/F011/F012).
 */

#include "../llviewerprecompiledheaders.h"
#include "../test/lltut.h"

#include "../llmachineid.h"
#include "../llsecapi.h"
#include "../llsechandler_basic.h"
#include "../llviewernetwork.h"
#include "../wolfkeystore.h"
#include "../wolfsecretstore.h"
#include "../../llcommon/llfile.h"
#include "../../llcommon/llsdserialize.h"
#include "../../llui/llnotificationsutil.h"
#include "../../llxml/llcontrol.h"

#include <fstream>
#include <functional>
#include <string>
#include <vector>
#include <sys/stat.h>

// Viewer globals required by wolfsecretstore.cpp and llsechandler_basic.cpp.
LLControlGroup gSavedSettings("Global");
LLControlGroup gSavedPerAccountSettings("PerAccount");
LLUUID gAgentID;
LLUUID gAgentSessionID;
std::string gAgentUsername;
LLPointer<LLSecAPIHandler> gSecAPIHandler;

unsigned char gMACAddress[MAC_ADDRESS_BYTES] = { 0x4D, 0x15, 0x2E, 0x1F, 0x59, 0x02 };

S32 LLMachineID::getUniqueID(unsigned char* unique_id, size_t len)
{
    std::memcpy(unique_id, gMACAddress, len);
    return 1;
}
S32 LLMachineID::getLegacyID(unsigned char* /*unique_id*/, size_t /*len*/) { return 0; }
S32 LLMachineID::init() { return 1; }

LLCertException::LLCertException(const LLSD& cert_data, const std::string& msg)
    : LLException(msg),
      mCertData(cert_data)
{
}

LLSD LLCredential::getLoginParams() { return LLSD::emptyMap(); }
void LLCredential::identifierType(std::string& /*idType*/) {}
void LLCredential::authenticatorType(std::string& /*authType*/) {}

// Lightweight LLNotificationsUtil stub capturing notifications and retry functors.
namespace
{
    struct CapturedNotification
    {
        std::string name;
        std::function<void(const LLSD&, const LLSD&)> functor;
    };

    std::vector<CapturedNotification> sCapturedNotifications;
}

namespace LLNotificationsUtil
{
    LLNotificationPtr add(const std::string& name)
    {
        sCapturedNotifications.push_back({ name, nullptr });
        return LLNotificationPtr();
    }
    LLNotificationPtr add(const std::string& name, const LLSD& /*substitutions*/)
    {
        sCapturedNotifications.push_back({ name, nullptr });
        return LLNotificationPtr();
    }
    LLNotificationPtr add(const std::string& name, const LLSD& /*substitutions*/, const LLSD& /*payload*/)
    {
        sCapturedNotifications.push_back({ name, nullptr });
        return LLNotificationPtr();
    }
    LLNotificationPtr add(const std::string& name, const LLSD& /*substitutions*/, const LLSD& /*payload*/, const std::string& /*functor_name*/)
    {
        sCapturedNotifications.push_back({ name, nullptr });
        return LLNotificationPtr();
    }
    LLNotificationPtr add(const std::string& name, const LLSD& /*substitutions*/, const LLSD& /*payload*/,
                          std::function<void(const LLSD&, const LLSD&)> functor)
    {
        sCapturedNotifications.push_back({ name, functor });
        return LLNotificationPtr();
    }
    S32 getSelectedOption(const LLSD& /*notification*/, const LLSD& response)
    {
        return response.has("option") ? response["option"].asInteger() : -1;
    }
    void cancel(LLNotificationPtr /*pNotif*/) {}
    LLNotificationPtr find(LLUUID /*uuid*/) { return LLNotificationPtr(); }
}

namespace
{
    void writeXmlFile(const std::string& path, const LLSD& data)
    {
        std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
        LLSDSerialize::toPrettyXML(data, out);
    }

    LLSD readXmlFile(const std::string& path)
    {
        LLSD out;
        std::ifstream in(path.c_str(), std::ios::binary);
        LLSDSerialize::fromXML(out, in);
        return out;
    }

    void declareTestControls()
    {
        if (!gSavedSettings.getControl("GoogleTranslateAPIKey"))
        {
            gSavedSettings.declareString("GoogleTranslateAPIKey", "", "Google key", LLControlVariable::PERSIST_NO);
        }
        if (!gSavedSettings.getControl("AzureTranslateAPIKey"))
        {
            gSavedSettings.declareLLSD("AzureTranslateAPIKey", LLSD(), "Azure key", LLControlVariable::PERSIST_NO);
        }
        if (!gSavedSettings.getControl("DeepLTranslateAPIKey"))
        {
            gSavedSettings.declareLLSD("DeepLTranslateAPIKey", LLSD(), "DeepL key", LLControlVariable::PERSIST_NO);
        }
        if (!gSavedPerAccountSettings.getControl("ExodusFlickrToken"))
        {
            gSavedPerAccountSettings.declareString("ExodusFlickrToken", "", "Flickr tok", LLControlVariable::PERSIST_NO);
        }
        if (!gSavedPerAccountSettings.getControl("ExodusFlickrTokenSecret"))
        {
            gSavedPerAccountSettings.declareString("ExodusFlickrTokenSecret", "", "Flickr sec", LLControlVariable::PERSIST_NO);
        }
        if (!gSavedPerAccountSettings.getControl("FSPrimfeedOAuthToken"))
        {
            gSavedPerAccountSettings.declareString("FSPrimfeedOAuthToken", "", "Primfeed tok", LLControlVariable::PERSIST_NO);
        }
    }

    struct SecretStoreGuard
    {
        std::vector<std::string> files;
        ~SecretStoreGuard()
        {
            LLSecAPIBasicHandler::setWriteFailureForTesting(false);
            LLSecAPIBasicHandler::setRenameFailureForTesting(false);
            LLSecAPIBasicHandler::setRandBytesFailureForTesting(false);
            WolfKeyStore::setDisableOsKeyringForTesting(false);
            WolfKeyStore::setMockOsMasterKeyForTesting(nullptr);
            gSecAPIHandler = nullptr;
            gAgentID.setNull();
            sCapturedNotifications.clear();
            for (const std::string& f : files)
            {
                LLFile::remove(f, ENOENT);
            }
        }
    };
}

namespace tut
{
    struct wolfsecretstore_data
    {
    };

    typedef test_group<wolfsecretstore_data> wolfsecretstore_group;
    typedef wolfsecretstore_group::object wolfsecretstore_object;
    wolfsecretstore_group wolfsecretstore_test_group("WolfSecretStore");

    // 1. Legacy global Persist=0 XML secrets migrate to WVV2 vault and are stripped from XML.
    template<> template<>
    void wolfsecretstore_object::test<1>()
    {
        declareTestControls();
        const std::string vault = "wolf_ss_global_vault.tmp";
        const std::string xml = "wolf_ss_global_settings.xml";
        SecretStoreGuard guard;
        guard.files = { vault, vault + ".tmp", vault + ".corrupt.bak", xml, xml + ".tmp" };
        LLFile::remove(vault, ENOENT);
        WolfKeyStore::setDisableOsKeyringForTesting(true);

        LLSD azure_val = LLSD::emptyMap();
        azure_val["id"] = "azure-key-123";
        azure_val["region"] = "westeurope";
        azure_val["endpoint"] = "https://api.cognitive.microsofttranslator.com";

        LLSD deepl_val = LLSD::emptyMap();
        deepl_val["id"] = "deepl-key-456";
        deepl_val["domain"] = "https://api-free.deepl.com";

        LLSD raw = LLSD::emptyMap();
        raw["GoogleTranslateAPIKey"]["Value"] = "google-key-789";
        raw["GoogleTranslateAPIKey"]["Persist"] = 0;
        raw["AzureTranslateAPIKey"]["Value"] = azure_val;
        raw["AzureTranslateAPIKey"]["Persist"] = 0;
        raw["DeepLTranslateAPIKey"]["Value"] = deepl_val;
        raw["DeepLTranslateAPIKey"]["Persist"] = 0;
        raw["UnrelatedSetting"]["Value"] = "keep-me";
        writeXmlFile(xml, raw);

        LLPointer<LLSecAPIBasicHandler> h = new LLSecAPIBasicHandler(vault, "missing_pw.dat");
        h->init();
        gSecAPIHandler = h;

        ensure("global migration succeeds", WolfSecretStore::migrateLegacyGlobalSecretsFromFile(xml));
        ensure("no failure notification on clean migration", sCapturedNotifications.empty());

        LLSD rewritten = readXmlFile(xml);
        ensure("Google key stripped from XML", !rewritten.has("GoogleTranslateAPIKey"));
        ensure("Azure key stripped from XML", !rewritten.has("AzureTranslateAPIKey"));
        ensure("DeepL key stripped from XML", !rewritten.has("DeepLTranslateAPIKey"));
        ensure_equals("unrelated setting preserved", rewritten["UnrelatedSetting"]["Value"].asString(), std::string("keep-me"));
#if !LL_WINDOWS
        struct stat st;
        ensure_equals("stat rewritten settings xml", ::stat(xml.c_str(), &st), 0);
        ensure_equals("rewritten settings xml mode is 0600", static_cast<int>(st.st_mode & 0777), 0600);
#endif
        ensure("Google control not persisted", !gSavedSettings.getControl("GoogleTranslateAPIKey")->isPersisted());
        ensure("Azure control not persisted", !gSavedSettings.getControl("AzureTranslateAPIKey")->isPersisted());
        ensure("DeepL control not persisted", !gSavedSettings.getControl("DeepLTranslateAPIKey")->isPersisted());

        // Reload fresh handler from disk and verify durable recovery.
        gSecAPIHandler = nullptr;
        LLPointer<LLSecAPIBasicHandler> h2 = new LLSecAPIBasicHandler(vault, "missing_pw.dat");
        h2->init();
        gSecAPIHandler = h2;
        ensure_equals("Google key persisted in vault", WolfSecretStore::getGoogleTranslateKey(), std::string("google-key-789"));
        ensure_equals("Azure id persisted in vault", WolfSecretStore::getAzureTranslateKey()["id"].asString(), std::string("azure-key-123"));
        ensure_equals("DeepL id persisted in vault", WolfSecretStore::getDeepLTranslateKey()["id"].asString(), std::string("deepl-key-456"));
    }

    // 2. Legacy per-account Persist=0 XML secrets migrate scoped by gAgentID and are stripped from XML.
    template<> template<>
    void wolfsecretstore_object::test<2>()
    {
        declareTestControls();
        const std::string vault = "wolf_ss_acct_vault.tmp";
        const std::string xml = "wolf_ss_acct_settings.xml";
        SecretStoreGuard guard;
        guard.files = { vault, vault + ".tmp", vault + ".corrupt.bak", xml, xml + ".tmp" };
        LLFile::remove(vault, ENOENT);
        WolfKeyStore::setDisableOsKeyringForTesting(true);
        gAgentID.set("11111111-2222-3333-4444-555555555555");

        LLSD raw = LLSD::emptyMap();
        raw["ExodusFlickrToken"]["Value"] = "flickr-tok-1";
        raw["ExodusFlickrTokenSecret"]["Value"] = "flickr-sec-2";
        raw["FSPrimfeedOAuthToken"]["Value"] = "primfeed-tok-3";
        raw["KeepSetting"]["Value"] = 42;
        writeXmlFile(xml, raw);

        LLPointer<LLSecAPIBasicHandler> h = new LLSecAPIBasicHandler(vault, "missing_pw.dat");
        h->init();
        gSecAPIHandler = h;

        ensure("account migration succeeds", WolfSecretStore::migrateLegacyAccountSecretsFromFile(xml));
        LLSD rewritten = readXmlFile(xml);
        ensure("Flickr token stripped", !rewritten.has("ExodusFlickrToken"));
        ensure("Flickr secret stripped", !rewritten.has("ExodusFlickrTokenSecret"));
        ensure("Primfeed token stripped", !rewritten.has("FSPrimfeedOAuthToken"));
        ensure_equals("KeepSetting intact", rewritten["KeepSetting"]["Value"].asInteger(), 42);

        ensure_equals("Flickr token loaded", WolfSecretStore::getFlickrToken(), std::string("flickr-tok-1"));
        ensure_equals("Flickr secret loaded", WolfSecretStore::getFlickrTokenSecret(), std::string("flickr-sec-2"));
        ensure_equals("Primfeed token loaded", WolfSecretStore::getPrimfeedOAuthToken(), std::string("primfeed-tok-3"));

        // Different account must NOT see the first account's scoped tokens.
        gAgentID.set("aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee");
        ensure("other account sees empty Flickr token", WolfSecretStore::getFlickrToken().empty());
        ensure("other account sees empty Primfeed token", WolfSecretStore::getPrimfeedOAuthToken().empty());
    }

    // 3. Failed migration retains legacy values (PERSIST_NONDFT + XML untouched), fires modal with Retry, and succeeds on Retry.
    template<> template<>
    void wolfsecretstore_object::test<3>()
    {
        declareTestControls();
        const std::string vault = "wolf_ss_retry_vault.tmp";
        const std::string xml = "wolf_ss_retry_settings.xml";
        const std::string saved_xml = "wolf_ss_retry_saved.xml";
        SecretStoreGuard guard;
        guard.files = { vault, vault + ".tmp", vault + ".corrupt.bak", xml, xml + ".tmp", saved_xml };
        LLFile::remove(vault, ENOENT);
        WolfKeyStore::setDisableOsKeyringForTesting(true);

        LLSD raw = LLSD::emptyMap();
        raw["GoogleTranslateAPIKey"]["Value"] = "google-retry-key";
        writeXmlFile(xml, raw);

        LLPointer<LLSecAPIBasicHandler> h = new LLSecAPIBasicHandler(vault, "missing_pw.dat");
        h->init();
        gSecAPIHandler = h;

        LLSecAPIBasicHandler::setWriteFailureForTesting(true);
        ensure("migration fails when write fails", !WolfSecretStore::migrateLegacyGlobalSecretsFromFile(xml));
        ensure("vault rolled back on failed migration",
               gSecAPIHandler->getProtectedData("wolf_api_keys", "GoogleTranslateAPIKey").isUndefined());
        ensure("raw XML still holds legacy secret after failed migration",
               readXmlFile(xml)["GoogleTranslateAPIKey"]["Value"].asString() == "google-retry-key");
        ensure("control flipped to PERSIST_NONDFT so saveToFile preserves it",
               gSavedSettings.getControl("GoogleTranslateAPIKey")->isPersisted());
        gSavedSettings.saveToFile(saved_xml, true);
        ensure_equals("saveToFile retains legacy key during failure",
                      readXmlFile(saved_xml)["GoogleTranslateAPIKey"]["Value"].asString(),
                      std::string("google-retry-key"));
        ensure_equals("modal notification fired", sCapturedNotifications.size(), static_cast<size_t>(1));
        ensure_equals("retry notification name", sCapturedNotifications[0].name, std::string("WolfCredentialSaveFailed"));
        ensure("retry functor present", static_cast<bool>(sCapturedNotifications[0].functor));

        // Clear fault and trigger Retry (option 0).
        LLSecAPIBasicHandler::setWriteFailureForTesting(false);
        LLSD response;
        response["option"] = 0;
        sCapturedNotifications[0].functor(LLSD(), response);

        ensure("raw XML stripped after retry", !readXmlFile(xml).has("GoogleTranslateAPIKey"));
        ensure("control cleared to PERSIST_NO after retry",
               !gSavedSettings.getControl("GoogleTranslateAPIKey")->isPersisted());
        ensure_equals("migrated key readable from vault after retry",
                      WolfSecretStore::getGoogleTranslateKey(), std::string("google-retry-key"));
    }

    // 4. Runtime write failure returns false and rolls back to prior durable value.
    template<> template<>
    void wolfsecretstore_object::test<4>()
    {
        declareTestControls();
        const std::string vault = "wolf_ss_rollback_vault.tmp";
        SecretStoreGuard guard;
        guard.files = { vault, vault + ".tmp", vault + ".corrupt.bak" };
        LLFile::remove(vault, ENOENT);
        WolfKeyStore::setDisableOsKeyringForTesting(true);
        gAgentID.set("22222222-3333-4444-5555-666666666666");

        LLPointer<LLSecAPIBasicHandler> h = new LLSecAPIBasicHandler(vault, "missing_pw.dat");
        h->init();
        gSecAPIHandler = h;

        ensure("initial Google key save succeeds", WolfSecretStore::setGoogleTranslateKey("old-google"));
        ensure("initial Flickr save succeeds", WolfSecretStore::setFlickrTokens("old-tok", "old-sec"));

        LLSecAPIBasicHandler::setRenameFailureForTesting(true);
        ensure("Google overwrite fails on rename error", !WolfSecretStore::setGoogleTranslateKey("new-google"));
        ensure_equals("Google key rolled back", WolfSecretStore::getGoogleTranslateKey(), std::string("old-google"));
        ensure("Flickr overwrite fails on rename error", !WolfSecretStore::setFlickrTokens("new-tok", "new-sec"));
        ensure_equals("Flickr token rolled back", WolfSecretStore::getFlickrToken(), std::string("old-tok"));
        ensure_equals("Flickr secret rolled back", WolfSecretStore::getFlickrTokenSecret(), std::string("old-sec"));
    }
}
