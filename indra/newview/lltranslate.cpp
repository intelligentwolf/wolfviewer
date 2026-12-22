/**
* @file lltranslate.cpp
* @brief Functions for translating text via Google Translate.
*
 * $LicenseInfo:firstyear=2009&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "lltranslate.h"

#include <curl/curl.h>

#include "llagent.h"
#include "llbufferstream.h"
#include "lldbstrings.h"
#include "lltimer.h"
#include "lltrans.h"
#include "llui.h"
#include "llversioninfo.h"
#include "llviewercontrol.h"
#include "llviewernetwork.h"
#include "wolfsecretstore.h"
#include "wolfslcompliance.h"
#include "llcoros.h"
#include "llcorehttputil.h"
#include "httpcommon.h"
#include "llurlregistry.h"
#include "stringize.h"

#include <algorithm>
#include <boost/json.hpp>

namespace
{
    bool isAllowedTranslationUrl(LLTranslate::EService service, const std::string& url)
    {
        const size_t scheme_end = url.find("://");
        if (scheme_end == std::string::npos || scheme_end == 0)
        {
            return false;
        }
        std::string scheme = url.substr(0, scheme_end);
        LLStringUtil::toLower(scheme);

        const size_t host_start = scheme_end + 3;
        if (host_start >= url.size())
        {
            return false;
        }
        size_t host_end = url.find_first_of("/?#", host_start);
        if (host_end == std::string::npos)
        {
            host_end = url.size();
        }
        std::string authority = url.substr(host_start, host_end - host_start);
        if (authority.empty() || authority.find_first_of(" \t\r\n@") != std::string::npos)
        {
            return false;
        }

        std::string host;
        if (authority.front() == '[')
        {
            const size_t rb = authority.find(']');
            if (rb == std::string::npos || rb == 1)
            {
                return false;
            }
            host = authority.substr(0, rb + 1);
        }
        else
        {
            const size_t colon = authority.find(':');
            host = (colon == std::string::npos) ? authority : authority.substr(0, colon);
        }
        if (host.empty())
        {
            return false;
        }
        LLStringUtil::toLower(host);

        if (scheme == "https")
        {
            return true;
        }
        if (service == LLTranslate::SERVICE_LIBRE && scheme == "http")
        {
            return (host == "localhost" || host == "127.0.0.1" || host == "[::1]");
        }
        return false;
    }
}

static const std::string AZURE_NOTRANSLATE_OPENING_TAG("<div translate=\"no\">");
static const std::string AZURE_NOTRANSLATE_CLOSING_TAG("</div>");

/**
* Handler of an HTTP machine translation service.
*
* Derived classes know the service URL
* and how to parse the translation result.
*/
class LLTranslationAPIHandler
{
public:
    typedef std::pair<std::string, std::string> LanguagePair_t;

    /**
    * Get URL for translation of the given string.
    *
    * Sending HTTP GET request to the URL will initiate translation.
    *
    * @param[out] url        Place holder for the result.
    * @param      from_lang  Source language. Leave empty for auto-detection.
    * @param      to_lang    Target language.
    * @param      text       Text to translate.
    */
    virtual std::string getTranslateURL(
        const std::string &from_lang,
        const std::string &to_lang,
        const std::string &text) const = 0;

    /**
    * Get URL to verify the given API key.
    *
    * Sending request to the URL verifies the key.
    * Positive HTTP response (code 200) means that the key is valid.
    *
    * @param[out] url  Place holder for the URL.
    * @param[in]  key  Key to verify.
    */
    virtual std::string getKeyVerificationURL(
        const LLSD &key) const = 0;

    /**
    * Check API verification response.
    *
    * @param[out] bool  true if valid.
    * @param[in]  response
    * @param[in]  status
    */
    virtual bool checkVerificationResponse(
        const LLSD &response,
        int status) const = 0;

    /**
    * Parse translation response.
    *
    * @param[in,out] status        HTTP status. May be modified while parsing.
    * @param         body          Response text.
    * @param[out]    translation   Translated text.
    * @param[out]    detected_lang Detected source language. May be empty.
    * @param[out]    err_msg       Error message (in case of error).
    */
    virtual bool parseResponse(
        const LLSD& http_response,
        int& status,
        const std::string& body,
        std::string& translation,
        std::string& detected_lang,
        std::string& err_msg) const = 0;

    /**
    * @return if the handler is configured to function properly
    */
    virtual bool isConfigured() const = 0;

    virtual LLTranslate::EService getCurrentService() = 0;

    virtual void verifyKey(const LLSD &key, LLTranslate::KeyVerificationResult_fn fnc) = 0;
    virtual void translateMessage(LanguagePair_t fromTo, std::string msg, LLTranslate::TranslationSuccess_fn success, LLTranslate::TranslationFailure_fn failure);


    virtual ~LLTranslationAPIHandler() {}

    void verifyKeyCoro(LLTranslate::EService service, LLSD key, LLTranslate::KeyVerificationResult_fn fnc);
    void translateMessageCoro(LanguagePair_t fromTo, std::string msg, LLTranslate::TranslationSuccess_fn success, LLTranslate::TranslationFailure_fn failure);

    virtual void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent) const = 0;
    virtual void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent, const LLSD &key) const = 0;
    virtual LLSD sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
                                       LLCore::HttpRequest::ptr_t request,
                                       LLCore::HttpOptions::ptr_t options,
                                       LLCore::HttpHeaders::ptr_t headers,
                                       const std::string & url,
                                       const std::string & msg,
                                       const std::string& from_lang,
                                       const std::string& to_lang) const = 0;
    virtual LLSD verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
        LLCore::HttpRequest::ptr_t request,
        LLCore::HttpOptions::ptr_t options,
        LLCore::HttpHeaders::ptr_t headers,
        const std::string & url) const = 0;
};

void LLTranslationAPIHandler::translateMessage(LanguagePair_t fromTo, std::string msg, LLTranslate::TranslationSuccess_fn success, LLTranslate::TranslationFailure_fn failure)
{
    LLCoros::instance().launch("Translation", boost::bind(&LLTranslationAPIHandler::translateMessageCoro,
        this, fromTo, msg, success, failure));

}

void LLTranslationAPIHandler::verifyKeyCoro(LLTranslate::EService service, LLSD key, LLTranslate::KeyVerificationResult_fn fnc)
{
    LLCore::HttpRequest::policy_t httpPolicy(LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t
        httpAdapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("verifyKeyCoro", httpPolicy);
    LLCore::HttpRequest::ptr_t httpRequest = std::make_shared<LLCore::HttpRequest>();
    LLCore::HttpOptions::ptr_t httpOpts = std::make_shared<LLCore::HttpOptions>();
    LLCore::HttpHeaders::ptr_t httpHeaders = std::make_shared<LLCore::HttpHeaders>();


    std::string user_agent = stringize(
        LLVersionInfo::instance().getChannel(), ' ',
        LLVersionInfo::instance().getMajor(), '.',
        LLVersionInfo::instance().getMinor(), '.',
        LLVersionInfo::instance().getPatch(), " (",
        LLVersionInfo::instance().getBuild(), ')');

    initHttpHeader(httpHeaders, user_agent, key);

    // WV-F010: Require TLS peer and hostname verification and disallow redirects
    // on credential-bearing translation calls.
    httpOpts->setFollowRedirects(false);
    httpOpts->setSSLVerifyPeer(true);
    httpOpts->setSSLVerifyHost(true);

    std::string url = this->getKeyVerificationURL(key);
    if (url.empty())
    {
        LL_INFOS("Translate") << "No translation URL" << LL_ENDL;
        if (fnc != nullptr)
        {
            fnc(service, false, HTTP_BAD_REQUEST);
        }
        return;
    }

    if (!isAllowedTranslationUrl(service, url))
    {
        LL_WARNS("Translate") << "Refusing insecure or invalid translation verification URL: "
                              << LLCore::sanitizeUrlForLog(url) << LL_ENDL;
        if (fnc != nullptr)
        {
            fnc(service, false, HTTP_BAD_REQUEST);
        }
        return;
    }

    LLSD result = verifyAndSuspend(httpAdapter, httpRequest, httpOpts, httpHeaders, url);

    LLSD httpResults = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(httpResults);

    bool bOk = true;
    int parseResult = status.getType();
    if (!checkVerificationResponse(httpResults, parseResult))
    {
        bOk = false;
    }

    if (fnc != nullptr)
    {
        fnc(service, bOk, parseResult);
    }
}

void LLTranslationAPIHandler::translateMessageCoro(LanguagePair_t fromTo, std::string msg,
    LLTranslate::TranslationSuccess_fn success, LLTranslate::TranslationFailure_fn failure)
{
    LLCore::HttpRequest::policy_t httpPolicy(LLCore::HttpRequest::DEFAULT_POLICY_ID);
    LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t
        httpAdapter = std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("translateMessageCoro", httpPolicy);
    LLCore::HttpRequest::ptr_t httpRequest = std::make_shared<LLCore::HttpRequest>();
    LLCore::HttpOptions::ptr_t httpOpts = std::make_shared<LLCore::HttpOptions>();
    LLCore::HttpHeaders::ptr_t httpHeaders = std::make_shared<LLCore::HttpHeaders>();


    std::string user_agent = stringize(
        LLVersionInfo::instance().getChannel(), ' ',
        LLVersionInfo::instance().getMajor(), '.',
        LLVersionInfo::instance().getMinor(), '.',
        LLVersionInfo::instance().getPatch(), " (",
        LLVersionInfo::instance().getBuild(), ')');

    initHttpHeader(httpHeaders, user_agent);
    // WV-F010: Require TLS peer and hostname verification and disallow redirects
    // on credential-bearing translation calls.
    httpOpts->setFollowRedirects(false);
    httpOpts->setSSLVerifyPeer(true);
    httpOpts->setSSLVerifyHost(true);

    std::string url = this->getTranslateURL(fromTo.first, fromTo.second, msg);
    if (url.empty())
    {
        LL_INFOS("Translate") << "No translation URL" << LL_ENDL;
        return;
    }

    if (!isAllowedTranslationUrl(getCurrentService(), url))
    {
        LL_WARNS("Translate") << "Refusing insecure or invalid translation URL: "
                              << LLCore::sanitizeUrlForLog(url) << LL_ENDL;
        if (failure != nullptr)
        {
            failure(HTTP_BAD_REQUEST, LLTrans::getString("TranslationResponseParseError"));
        }
        return;
    }

    LLSD result = sendMessageAndSuspend(httpAdapter, httpRequest, httpOpts, httpHeaders, url, msg, fromTo.first, fromTo.second);

    if (LLApp::isQuitting())
    {
        return;
    }

    LLSD httpResults = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS];
    LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(httpResults);

    std::string translation, err_msg;
    std::string detected_lang(fromTo.second);

    int parseResult = status.getType();
    const LLSD::Binary &rawBody = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary();
    std::string body(rawBody.begin(), rawBody.end());

    bool res = false;

    try
    {
        res = parseResponse(httpResults, parseResult, body, translation, detected_lang, err_msg);
    }
    catch (std::out_of_range&)
    {
        // WV-F009: Do not log translation response bodies (may contain private chat text).
        LL_WARNS("Translate") << "Out of range exception parsing translation response ("
                              << body.size() << " bytes, status " << parseResult << ")" << LL_ENDL;
    }
    catch (...)
    {
        LOG_UNHANDLED_EXCEPTION(STRINGIZE("parsing translation response (" << body.size() << " bytes, status " << parseResult << ")"));
    }

    if (res)
    {
        // Fix up the response
        LLStringUtil::replaceString(translation, "&lt;", "<");
        LLStringUtil::replaceString(translation, "&gt;", ">");
        LLStringUtil::replaceString(translation, "&quot;", "\"");
        LLStringUtil::replaceString(translation, "&#39;", "'");
        LLStringUtil::replaceString(translation, "&amp;", "&");
        LLStringUtil::replaceString(translation, "&apos;", "'");

        if (success != nullptr)
            success(translation, detected_lang);
    }
    else
    {
        if (err_msg.empty() && httpResults.has("error_body"))
        {
            err_msg = httpResults["error_body"].asString();
        }

        if (err_msg.empty())
        {
            err_msg = LLTrans::getString("TranslationResponseParseError");
        }

        LL_WARNS() << "Translation request failed: " << err_msg << LL_ENDL;
        if (failure != nullptr)
            failure(status, err_msg);
    }
}

//=========================================================================
/// Google Translate v2 API handler.
class LLGoogleTranslationHandler : public LLTranslationAPIHandler
{
    LOG_CLASS(LLGoogleTranslationHandler);

public:
    std::string getTranslateURL(
        const std::string &from_lang,
        const std::string &to_lang,
        const std::string &text) const override;
    std::string getKeyVerificationURL(
        const LLSD &key) const override;
    bool checkVerificationResponse(
        const LLSD &response,
        int status) const override;
    bool parseResponse(
        const LLSD& http_response,
        int& status,
        const std::string& body,
        std::string& translation,
        std::string& detected_lang,
        std::string& err_msg) const override;
    bool isConfigured() const override;

    LLTranslate::EService getCurrentService() override { return LLTranslate::EService::SERVICE_GOOGLE; }

    void verifyKey(const LLSD &key, LLTranslate::KeyVerificationResult_fn fnc) override;

    void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent) const override;
    void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent, const LLSD &key) const override;
    LLSD sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
        LLCore::HttpRequest::ptr_t request,
        LLCore::HttpOptions::ptr_t options,
        LLCore::HttpHeaders::ptr_t headers,
        const std::string & url,
        const std::string & msg,
        const std::string& from_lang,
        const std::string& to_lang) const override;

    LLSD verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
        LLCore::HttpRequest::ptr_t request,
        LLCore::HttpOptions::ptr_t options,
        LLCore::HttpHeaders::ptr_t headers,
        const std::string & url) const override;

private:
    static void parseErrorResponse(
        const boost::json::value& root,
        int& status,
        std::string& err_msg);
    static bool parseTranslation(
        const boost::json::value& root,
        std::string& translation,
        std::string& detected_lang);
    static std::string getAPIKey();
};

//-------------------------------------------------------------------------
// virtual
std::string LLGoogleTranslationHandler::getTranslateURL(
    const std::string &from_lang,
    const std::string &to_lang,
    const std::string &text) const
{
    std::string url = std::string("https://www.googleapis.com/language/translate/v2?key=")
        + getAPIKey() + "&q=" + LLURI::escape(text) + "&target=" + to_lang;
    if (!from_lang.empty())
    {
        url += "&source=" + from_lang;
    }
    return url;
}

// virtual
std::string LLGoogleTranslationHandler::getKeyVerificationURL(
    const LLSD& key) const
{
    std::string url = std::string("https://www.googleapis.com/language/translate/v2/languages?key=")
        + key.asString() +"&target=en";
    return url;
}

//virtual
bool LLGoogleTranslationHandler::checkVerificationResponse(
    const LLSD &response,
    int status) const
{
    return status == HTTP_OK;
}

// virtual
bool LLGoogleTranslationHandler::parseResponse(
    const LLSD& http_response,
    int& status,
    const std::string& body,
    std::string& translation,
    std::string& detected_lang,
    std::string& err_msg) const
{
    const std::string& text = !body.empty() ? body : http_response["error_body"].asStringRef();

    boost::system::error_code ec;
    boost::json::value root = boost::json::parse(text, ec);
    if (ec.failed())
    {
        err_msg = ec.what();
        return false;
    }

    if (root.is_object())
    {
        // Request succeeded, extract translation from the XML body.
        if (parseTranslation(root, translation, detected_lang))
            return true;

        // Request failed. Extract error message from the XML body.
        parseErrorResponse(root, status, err_msg);
    }

    return false;
}

// virtual
bool LLGoogleTranslationHandler::isConfigured() const
{
    return !getAPIKey().empty();
}

// static
void LLGoogleTranslationHandler::parseErrorResponse(
    const boost::json::value& root,
    int& status,
    std::string& err_msg)
{
    boost::system::error_code ec;
    auto message = root.find_pointer("/data/message", ec);
    auto code = root.find_pointer("/data/code", ec);
    if (!message || !code)
    {
        return;
    }

    auto message_val = boost::json::try_value_to<std::string>(*message);
    auto code_val = boost::json::try_value_to<int>(*code);
    if (!message_val || !code_val)
    {
        return;
    }

    err_msg = message_val.value();
    status = code_val.value();
}

// static
bool LLGoogleTranslationHandler::parseTranslation(
    const boost::json::value& root,
    std::string& translation,
    std::string& detected_lang)
{
    boost::system::error_code ec;
    auto translated_text = root.find_pointer("/data/translations/0/translatedText", ec);
    if (!translated_text) return false;

    auto text_val = boost::json::try_value_to<std::string>(*translated_text);
    if (!text_val)
    {
        LL_WARNS() << "Failed to parse translation" << text_val.error() << LL_ENDL;
        return false;
    }

    translation = text_val.value();

    auto language = root.find_pointer("/data/translations/0/detectedSourceLanguage", ec);
    if (language)
    {
        auto lang_val = boost::json::try_value_to<std::string>(*language);
        detected_lang = lang_val ? lang_val.value() : "";
    }

    return true;
}

// static
std::string LLGoogleTranslationHandler::getAPIKey()
{
    return WolfSecretStore::getGoogleTranslateKey();
}

/*virtual*/
void LLGoogleTranslationHandler::verifyKey(const LLSD &key, LLTranslate::KeyVerificationResult_fn fnc)
{
    LLCoros::instance().launch("Google /Verify Key", boost::bind(&LLTranslationAPIHandler::verifyKeyCoro,
        this, LLTranslate::SERVICE_GOOGLE, key, fnc));
}

/*virtual*/
void LLGoogleTranslationHandler::initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent) const
{
    headers->append(HTTP_OUT_HEADER_ACCEPT, HTTP_CONTENT_JSON);
    headers->append(HTTP_OUT_HEADER_USER_AGENT, user_agent);
}

/*virtual*/
void LLGoogleTranslationHandler::initHttpHeader(
    LLCore::HttpHeaders::ptr_t headers,
    const std::string& user_agent,
    const LLSD &key) const
{
    initHttpHeader(headers, user_agent);
}

LLSD LLGoogleTranslationHandler::sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
    LLCore::HttpRequest::ptr_t request,
    LLCore::HttpOptions::ptr_t options,
    LLCore::HttpHeaders::ptr_t headers,
    const std::string & url,
    const std::string & msg,
    const std::string& from_lang,
    const std::string& to_lang) const
{
    return adapter->getRawAndSuspend(request, url, options, headers);
}

LLSD LLGoogleTranslationHandler::verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
    LLCore::HttpRequest::ptr_t request,
    LLCore::HttpOptions::ptr_t options,
    LLCore::HttpHeaders::ptr_t headers,
    const std::string & url) const
{
    return adapter->getAndSuspend(request, url, options, headers);
}

//=========================================================================
/// Microsoft Translator v2 API handler.
class LLAzureTranslationHandler : public LLTranslationAPIHandler
{
    LOG_CLASS(LLAzureTranslationHandler);

public:
    std::string getTranslateURL(
        const std::string &from_lang,
        const std::string &to_lang,
        const std::string &text) const override;
    std::string getKeyVerificationURL(
        const LLSD &key) const override;
    bool checkVerificationResponse(
        const LLSD &response,
        int status) const override;
    bool parseResponse(
        const LLSD& http_response,
        int& status,
        const std::string& body,
        std::string& translation,
        std::string& detected_lang,
        std::string& err_msg) const override;
    bool isConfigured() const override;

    LLTranslate::EService getCurrentService() override { return LLTranslate::EService::SERVICE_AZURE; }

    void verifyKey(const LLSD &key, LLTranslate::KeyVerificationResult_fn fnc) override;

    void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent) const override;
    void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent, const LLSD &key) const override;
    LLSD sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
        LLCore::HttpRequest::ptr_t request,
        LLCore::HttpOptions::ptr_t options,
        LLCore::HttpHeaders::ptr_t headers,
        const std::string & url,
        const std::string & msg,
        const std::string& from_lang,
        const std::string& to_lang) const override;

    LLSD verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
        LLCore::HttpRequest::ptr_t request,
        LLCore::HttpOptions::ptr_t options,
        LLCore::HttpHeaders::ptr_t headers,
        const std::string & url) const override;
private:
    static std::string parseErrorResponse(
        const std::string& body);
    static LLSD getAPIKey();
    static std::string getAPILanguageCode(const std::string& lang);

};

//-------------------------------------------------------------------------
// virtual
std::string LLAzureTranslationHandler::getTranslateURL(
    const std::string &from_lang,
    const std::string &to_lang,
    const std::string &text) const
{
    std::string url;
    LLSD key = getAPIKey();
    if (key.isMap())
    {
        std::string endpoint = key["endpoint"].asString();

        if (*endpoint.rbegin() != '/')
        {
            endpoint += "/";
        }
        url = endpoint + std::string("translate?api-version=3.0&to=")
            + getAPILanguageCode(to_lang);
    }
    return url;
}


// virtual
std::string LLAzureTranslationHandler::getKeyVerificationURL(
    const LLSD& key) const
{
    std::string url;
    if (key.isMap())
    {
        std::string endpoint = key["endpoint"].asString();
        if (*endpoint.rbegin() != '/')
        {
            endpoint += "/";
        }
        url = endpoint + std::string("translate?api-version=3.0&to=en");
    }
    return url;
}

//virtual
bool LLAzureTranslationHandler::checkVerificationResponse(
    const LLSD &response,
    int status) const
{
    if (status == HTTP_UNAUTHORIZED)
    {
        LL_DEBUGS("Translate") << "Key unathorised" << LL_ENDL;
        return false;
    }

    if (status == HTTP_NOT_FOUND)
    {
        LL_DEBUGS("Translate") << "Either endpoint doesn't have requested resource" << LL_ENDL;
        return false;
    }

    if (status != HTTP_BAD_REQUEST)
    {
        LL_DEBUGS("Translate") << "Unexpected error code" << LL_ENDL;
        return false;
    }

    if (!response.has("error_body"))
    {
        LL_DEBUGS("Translate") << "Unexpected response, no error returned" << LL_ENDL;
        return false;
    }

    // Expected: "{\"error\":{\"code\":400000,\"message\":\"One of the request inputs is not valid.\"}}"
    // But for now just verify response is a valid json

    boost::system::error_code ec;
    boost::json::value root = boost::json::parse(response["error_body"].asString(), ec);
    if (ec.failed())
    {
        LL_DEBUGS("Translate") << "Failed to parse error_body:" << ec.what() << LL_ENDL;
        return false;
    }

    return true;
}

// virtual
bool LLAzureTranslationHandler::parseResponse(
    const LLSD& http_response,
    int& status,
    const std::string& body,
    std::string& translation,
    std::string& detected_lang,
    std::string& err_msg) const
{
    if (status != HTTP_OK)
    {
        if (http_response.has("error_body"))
            err_msg = parseErrorResponse(http_response["error_body"].asString());
        return false;
    }

    //Example:
    // "[{\"detectedLanguage\":{\"language\":\"en\",\"score\":1.0},\"translations\":[{\"text\":\"Hello, what is your name?\",\"to\":\"en\"}]}]"

    boost::system::error_code ec;
    boost::json::value root = boost::json::parse(body, ec);
    if (ec.failed())
    {
        err_msg = ec.what();
        return false;
    }
    auto language = root.find_pointer("/0/detectedLanguage/language", ec);
    if (!language) return false;

    auto translated_text = root.find_pointer("/0/translations/0/text", ec);
    if (!translated_text) return false;

    auto lang_val = boost::json::try_value_to<std::string>(*language);
    auto text_val = boost::json::try_value_to<std::string>(*translated_text);
    if (!lang_val || !text_val)
    {
        LL_WARNS() << "Failed to parse translation" << lang_val.error() << text_val.error() << LL_ENDL;
        return false;
    }

    detected_lang = lang_val.value();
    translation = text_val.value();

    return true;
}

// virtual
bool LLAzureTranslationHandler::isConfigured() const
{
    return getAPIKey().isMap();
}

//static
std::string LLAzureTranslationHandler::parseErrorResponse(
    const std::string& body)
{
    // Expected: "{\"error\":{\"code\":400000,\"message\":\"One of the request inputs is not valid.\"}}"
    // But for now just verify response is a valid json with an error

    boost::system::error_code ec;
    boost::json::value root = boost::json::parse(body, ec);
    if (ec.failed())
    {
        return {};
    }

    auto err_msg = root.find_pointer("/error/message", ec);
    if (!err_msg)
    {
        return {};
    }

    auto err_msg_val = boost::json::try_value_to<std::string>(*err_msg);
    if (!err_msg_val)
    {
        return {};
    }
    return err_msg_val.value();
}

// static
LLSD LLAzureTranslationHandler::getAPIKey()
{
    return WolfSecretStore::getAzureTranslateKey();
}

// static
std::string LLAzureTranslationHandler::getAPILanguageCode(const std::string& lang)
{
    return lang == "zh" ? "zh-CHT" : lang; // treat Chinese as Traditional Chinese
}

/*virtual*/
void LLAzureTranslationHandler::verifyKey(const LLSD &key, LLTranslate::KeyVerificationResult_fn fnc)
{
    LLCoros::instance().launch("Azure /Verify Key", boost::bind(&LLTranslationAPIHandler::verifyKeyCoro,
        this, LLTranslate::SERVICE_AZURE, key, fnc));
}
/*virtual*/
void LLAzureTranslationHandler::initHttpHeader(
    LLCore::HttpHeaders::ptr_t headers,
    const std::string& user_agent) const
{
    initHttpHeader(headers, user_agent, getAPIKey());
}

/*virtual*/
void LLAzureTranslationHandler::initHttpHeader(
    LLCore::HttpHeaders::ptr_t headers,
    const std::string& user_agent,
    const LLSD &key) const
{
    headers->append(HTTP_OUT_HEADER_CONTENT_TYPE, HTTP_CONTENT_JSON);
    headers->append(HTTP_OUT_HEADER_USER_AGENT, user_agent);

    if (key.has("id"))
    {
        // Token based autorization
        headers->append("Ocp-Apim-Subscription-Key", key["id"].asString());
    }
    if (key.has("region"))
    {
        // ex: "westeurope"
        headers->append("Ocp-Apim-Subscription-Region", key["region"].asString());
    }
}

LLSD LLAzureTranslationHandler::sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
    LLCore::HttpRequest::ptr_t request,
    LLCore::HttpOptions::ptr_t options,
    LLCore::HttpHeaders::ptr_t headers,
    const std::string & url,
    const std::string & msg,
    const std::string& from_lang,
    const std::string& to_lang) const
{
    LLCore::BufferArray::ptr_t rawbody(new LLCore::BufferArray);
    LLCore::BufferArrayStream outs(rawbody.get());

    static const std::string allowed_chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz "
                                             "0123456789"
                                             "-._~";

    outs << "[{\"text\":\"";
    outs << LLURI::escape(msg, allowed_chars);
    outs << "\"}]";

    return adapter->postRawAndSuspend(request, url, rawbody, options, headers);
}

LLSD LLAzureTranslationHandler::verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
    LLCore::HttpRequest::ptr_t request,
    LLCore::HttpOptions::ptr_t options,
    LLCore::HttpHeaders::ptr_t headers,
    const std::string & url) const
{
    LLCore::BufferArray::ptr_t rawbody(new LLCore::BufferArray);
    LLCore::BufferArrayStream outs(rawbody.get());
    outs << "[{\"intentionally_invalid_400\"}]";

    return adapter->postRawAndSuspend(request, url, rawbody, options, headers);
}

//=========================================================================
/// DeepL Translator API handler.
class LLDeepLTranslationHandler: public LLTranslationAPIHandler
{
    LOG_CLASS(LLDeepLTranslationHandler);

public:
    std::string getTranslateURL(
        const std::string& from_lang,
        const std::string& to_lang,
        const std::string& text) const override;
    std::string getKeyVerificationURL(
        const LLSD& key) const override;
    bool checkVerificationResponse(
        const LLSD& response,
        int status) const override;
    bool parseResponse(
        const LLSD& http_response,
        int& status,
        const std::string& body,
        std::string& translation,
        std::string& detected_lang,
        std::string& err_msg) const override;
    bool isConfigured() const override;

    LLTranslate::EService getCurrentService() override
    {
        return LLTranslate::EService::SERVICE_DEEPL;
    }

    void verifyKey(const LLSD& key, LLTranslate::KeyVerificationResult_fn fnc) override;

    void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent) const override;
    void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent, const LLSD& key) const override;
    LLSD sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
                               LLCore::HttpRequest::ptr_t request,
                               LLCore::HttpOptions::ptr_t options,
                               LLCore::HttpHeaders::ptr_t headers,
                               const std::string& url,
                               const std::string& msg,
                               const std::string& from_lang,
                               const std::string& to_lang) const override;

    LLSD verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
                          LLCore::HttpRequest::ptr_t request,
                          LLCore::HttpOptions::ptr_t options,
                          LLCore::HttpHeaders::ptr_t headers,
                          const std::string& url) const override;
private:
    static std::string parseErrorResponse(
        const std::string& body);
    static LLSD getAPIKey();
    static std::string getAPILanguageCode(const std::string& lang);
};

//-------------------------------------------------------------------------
// virtual
std::string LLDeepLTranslationHandler::getTranslateURL(
    const std::string& from_lang,
    const std::string& to_lang,
    const std::string& text) const
{
    std::string url;
    LLSD key = getAPIKey();
    if (key.isMap())
    {
        url = key["domain"].asString();

        if (*url.rbegin() != '/')
        {
            url += "/";
        }
        url += std::string("v2/translate");
    }
    return url;
}


// virtual
std::string LLDeepLTranslationHandler::getKeyVerificationURL(
    const LLSD& key) const
{
    std::string url;
    if (key.isMap())
    {
        url = key["domain"].asString();

        if (*url.rbegin() != '/')
        {
            url += "/";
        }
        url += std::string("v2/translate");
    }
    return url;
}

//virtual
bool LLDeepLTranslationHandler::checkVerificationResponse(
    const LLSD& response,
    int status) const
{
    // Might need to parse body to make sure we got
    // a valid response and not a message
    return status == HTTP_OK;
}

// virtual
bool LLDeepLTranslationHandler::parseResponse(
    const LLSD& http_response,
    int& status,
    const std::string& body,
    std::string& translation,
    std::string& detected_lang,
    std::string& err_msg) const
{
    if (status != HTTP_OK)
    {
        if (http_response.has("error_body"))
            err_msg = parseErrorResponse(http_response["error_body"].asString());
        return false;
    }

    //Example:
    // "{\"translations\":[{\"detected_source_language\":\"EN\",\"text\":\"test\"}]}"

    boost::system::error_code ec;
    boost::json::value root = boost::json::parse(body, ec);
    if (ec.failed())
    {
        err_msg = ec.message();
        return false;
    }

    auto detected_langp = root.find_pointer("/translations/0/detected_source_language", ec);
    if (!detected_langp || ec.failed()) // empty response? should not happen
    {
        err_msg = ec.message();
        return false;
    }

    // Request succeeded, extract translation from the response.
    auto text_valp = root.find_pointer("/translations/0/text", ec);
    if (!text_valp || ec.failed())
    {
        err_msg = ec.message();
        return false;
    }

    auto lang_result = boost::json::try_value_to<std::string>(*detected_langp);
    auto text_result = boost::json::try_value_to<std::string>(*text_valp);
    if (!lang_result || !text_result)
    {
        return false;
    }

    detected_lang = lang_result.value();
    LLStringUtil::toLower(detected_lang);
    translation = text_result.value();

    return true;
}

// virtual
bool LLDeepLTranslationHandler::isConfigured() const
{
    return getAPIKey().isMap();
}

//static
std::string LLDeepLTranslationHandler::parseErrorResponse(
    const std::string& body)
{
    // Example: "{\"message\":\"One of the request inputs is not valid.\"}"
    boost::system::error_code ec;
    boost::json::value root = boost::json::parse(body, ec);
    if (ec.failed())
    {
        return {};
    }

    auto message_ptr = root.find_pointer("/message", ec);
    if (!message_ptr || ec.failed())
    {
        return {};
    }

    auto message_val = boost::json::try_value_to<std::string>(*message_ptr);
    if (!message_val)
        return {};

    return message_val.value();
}

// static
LLSD LLDeepLTranslationHandler::getAPIKey()
{
    return WolfSecretStore::getDeepLTranslateKey();
}

// static
std::string LLDeepLTranslationHandler::getAPILanguageCode(const std::string& lang)
{
    return lang == "zh" ? "zh-CHT" : lang; // treat Chinese as Traditional Chinese
}

/*virtual*/
void LLDeepLTranslationHandler::verifyKey(const LLSD& key, LLTranslate::KeyVerificationResult_fn fnc)
{
    LLCoros::instance().launch("DeepL /Verify Key", boost::bind(&LLTranslationAPIHandler::verifyKeyCoro,
                                                                this, LLTranslate::SERVICE_DEEPL, key, fnc));
}
/*virtual*/
void LLDeepLTranslationHandler::initHttpHeader(
    LLCore::HttpHeaders::ptr_t headers,
    const std::string& user_agent) const
{
    initHttpHeader(headers, user_agent, getAPIKey());
}

/*virtual*/
void LLDeepLTranslationHandler::initHttpHeader(
    LLCore::HttpHeaders::ptr_t headers,
    const std::string& user_agent,
    const LLSD& key) const
{
    headers->append(HTTP_OUT_HEADER_CONTENT_TYPE, "application/x-www-form-urlencoded");
    headers->append(HTTP_OUT_HEADER_USER_AGENT, user_agent);

    if (key.has("id"))
    {
        std::string authkey = "DeepL-Auth-Key " + key["id"].asString();
        headers->append(HTTP_OUT_HEADER_AUTHORIZATION, authkey);
    }
}

LLSD LLDeepLTranslationHandler::sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
                                                      LLCore::HttpRequest::ptr_t request,
                                                      LLCore::HttpOptions::ptr_t options,
                                                      LLCore::HttpHeaders::ptr_t headers,
                                                      const std::string& url,
                                                      const std::string& msg,
                                                      const std::string& from_lang,
                                                      const std::string& to_lang) const
{
    LLCore::BufferArray::ptr_t rawbody(new LLCore::BufferArray);
    LLCore::BufferArrayStream outs(rawbody.get());
    outs << "text=";
    std::string escaped_string = LLURI::escape(msg);
    outs << escaped_string;
    outs << "&target_lang=";
    std::string lang = to_lang;
    LLStringUtil::toUpper(lang);
    outs << lang;

    return adapter->postRawAndSuspend(request, url, rawbody, options, headers);
}

LLSD LLDeepLTranslationHandler::verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
                                                 LLCore::HttpRequest::ptr_t request,
                                                 LLCore::HttpOptions::ptr_t options,
                                                 LLCore::HttpHeaders::ptr_t headers,
                                                 const std::string& url) const
{
    LLCore::BufferArray::ptr_t rawbody(new LLCore::BufferArray);
    LLCore::BufferArrayStream outs(rawbody.get());
    outs << "text=&target_lang=EN";

    return adapter->postRawAndSuspend(request, url, rawbody, options, headers);
}

//=========================================================================
// <FS:WolfViewer> LibreTranslate handler — the Wolf Territories self-hosted
// translator, no API key required. Wire format ported from WolfStorm:
// Source: wolfstorm/js/chat/chat_translator.js:21-22 — endpoints are
//   POST <base>/translate and GET <base>/languages
// Source: chat_translator.js:129 — request body {"q":text,"source":from|"auto","target":to}
// Source: chat_translator.js:16-17 (citing libretranslate app.py:866-869) — reply is
//   {"translatedText":..., "detectedLanguage":{"confidence":..,"language":..}},
//   errors are {"error": "..."} with a non-200 HTTP status (app.py:422-428).
class LLLibreTranslationHandler : public LLTranslationAPIHandler
{
    LOG_CLASS(LLLibreTranslationHandler);

public:
    std::string getTranslateURL(
        const std::string &from_lang,
        const std::string &to_lang,
        const std::string &text) const override;
    std::string getKeyVerificationURL(
        const LLSD &key) const override;
    bool checkVerificationResponse(
        const LLSD &response,
        int status) const override;
    bool parseResponse(
        const LLSD& http_response,
        int& status,
        const std::string& body,
        std::string& translation,
        std::string& detected_lang,
        std::string& err_msg) const override;
    bool isConfigured() const override;

    LLTranslate::EService getCurrentService() override { return LLTranslate::EService::SERVICE_LIBRE; }

    void verifyKey(const LLSD &key, LLTranslate::KeyVerificationResult_fn fnc) override;

    void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent) const override;
    void initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent, const LLSD &key) const override;
    LLSD sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
        LLCore::HttpRequest::ptr_t request,
        LLCore::HttpOptions::ptr_t options,
        LLCore::HttpHeaders::ptr_t headers,
        const std::string & url,
        const std::string & msg,
        const std::string& from_lang,
        const std::string& to_lang) const override;

    LLSD verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
        LLCore::HttpRequest::ptr_t request,
        LLCore::HttpOptions::ptr_t options,
        LLCore::HttpHeaders::ptr_t headers,
        const std::string & url) const override;

private:
    static std::string getBaseURL();
};

// static
std::string LLLibreTranslationHandler::getBaseURL()
{
    // Source: chat_translator.js:21 — 'https://' + location.hostname + ':8080'; the
    // native viewer has no page host, so the grid's translator host is the default
    // and the setting lets another LibreTranslate instance be pointed at instead.
    static LLCachedControl<std::string> base_url(gSavedSettings, "WolfTranslateBaseURL");
    std::string url = base_url;
    while (!url.empty() && url.back() == '/')
    {
        url.pop_back();
    }
    if (LLGridManager::instanceExists()
        && LLGridManager::getInstance()->isInSecondLife()
        && wolfIsWolfManagedHost(url))
    {
        return std::string();
    }
    return url;
}

// virtual
std::string LLLibreTranslationHandler::getTranslateURL(
    const std::string &from_lang,
    const std::string &to_lang,
    const std::string &text) const
{
    std::string base = getBaseURL();
    if (base.empty())
    {
        return base;
    }
    // Source: chat_translator.js:21 — TRANSLATE_URL is <base>/translate
    return base + "/translate";
}

// virtual
std::string LLLibreTranslationHandler::getKeyVerificationURL(
    const LLSD& key) const
{
    std::string base = getBaseURL();
    if (base.empty())
    {
        return base;
    }
    // Source: chat_translator.js:22 — LANGUAGES_URL is <base>/languages; a 200 from
    // it proves the sidecar is reachable, which is all "verification" means here.
    return base + "/languages";
}

// virtual
bool LLLibreTranslationHandler::checkVerificationResponse(
    const LLSD &response,
    int status) const
{
    return status == HTTP_OK;
}

// virtual
bool LLLibreTranslationHandler::parseResponse(
    const LLSD& http_response,
    int& status,
    const std::string& body,
    std::string& translation,
    std::string& detected_lang,
    std::string& err_msg) const
{
    // Source: chat_translator.js:17 — errors are {error} with an HTTP status.
    const std::string& text = !body.empty() ? body : http_response["error_body"].asStringRef();

    boost::system::error_code ec;
    boost::json::value root = boost::json::parse(text, ec);
    if (ec.failed())
    {
        err_msg = ec.what();
        return false;
    }

    if (status != HTTP_OK)
    {
        auto error_ptr = root.find_pointer("/error", ec);
        if (error_ptr)
        {
            auto error_val = boost::json::try_value_to<std::string>(*error_ptr);
            if (error_val)
            {
                err_msg = error_val.value();
            }
        }
        return false;
    }

    // Source: chat_translator.js:133 — translatedText is required; anything else
    // is treated as a failed translation.
    auto translated_text = root.find_pointer("/translatedText", ec);
    if (!translated_text)
    {
        return false;
    }
    auto text_val = boost::json::try_value_to<std::string>(*translated_text);
    if (!text_val)
    {
        LL_WARNS() << "Failed to parse translation " << text_val.error() << LL_ENDL;
        return false;
    }
    translation = text_val.value();

    // Source: chat_translator.js:136-138 — detectedLanguage is {confidence, language}
    // when the source was "auto", absent otherwise.
    auto language = root.find_pointer("/detectedLanguage/language", ec);
    if (language)
    {
        auto lang_val = boost::json::try_value_to<std::string>(*language);
        detected_lang = lang_val ? lang_val.value() : "";
    }

    return true;
}

// virtual
bool LLLibreTranslationHandler::isConfigured() const
{
    return !getBaseURL().empty();
}

/*virtual*/
void LLLibreTranslationHandler::verifyKey(const LLSD &key, LLTranslate::KeyVerificationResult_fn fnc)
{
    LLCoros::instance().launch("Libre /Verify", boost::bind(&LLTranslationAPIHandler::verifyKeyCoro,
        this, LLTranslate::SERVICE_LIBRE, key, fnc));
}

/*virtual*/
void LLLibreTranslationHandler::initHttpHeader(LLCore::HttpHeaders::ptr_t headers, const std::string& user_agent) const
{
    // Source: chat_translator.js:128 — the request is JSON.
    headers->append(HTTP_OUT_HEADER_CONTENT_TYPE, HTTP_CONTENT_JSON);
    headers->append(HTTP_OUT_HEADER_USER_AGENT, user_agent);
}

/*virtual*/
void LLLibreTranslationHandler::initHttpHeader(
    LLCore::HttpHeaders::ptr_t headers,
    const std::string& user_agent,
    const LLSD &key) const
{
    // No API key exists for this service.
    initHttpHeader(headers, user_agent);
}

LLSD LLLibreTranslationHandler::sendMessageAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
    LLCore::HttpRequest::ptr_t request,
    LLCore::HttpOptions::ptr_t options,
    LLCore::HttpHeaders::ptr_t headers,
    const std::string & url,
    const std::string & msg,
    const std::string& from_lang,
    const std::string& to_lang) const
{
    // Source: chat_translator.js:129 — {q, source ('auto' when unknown), target}.
    // boost::json handles the string escaping.
    boost::json::object req;
    req["q"] = msg;
    req["source"] = from_lang.empty() ? "auto" : from_lang;
    req["target"] = to_lang;

    LLCore::BufferArray::ptr_t rawbody(new LLCore::BufferArray);
    LLCore::BufferArrayStream outs(rawbody.get());
    outs << boost::json::serialize(req);

    return adapter->postRawAndSuspend(request, url, rawbody, options, headers);
}

LLSD LLLibreTranslationHandler::verifyAndSuspend(LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter,
    LLCore::HttpRequest::ptr_t request,
    LLCore::HttpOptions::ptr_t options,
    LLCore::HttpHeaders::ptr_t headers,
    const std::string & url)  const
{
    // GET /languages — 200 means the translator answers (chat_translator.js:85-87).
    return adapter->getAndSuspend(request, url, options, headers);
}
// </FS:WolfViewer>

//=========================================================================
LLTranslate::LLTranslate():
    mCharsSeen(0),
    mCharsSent(0),
    mFailureCount(0),
    mSuccessCount(0)
{
}

LLTranslate::~LLTranslate()
{
}

/*static*/
void LLTranslate::translateMessage(const std::string &from_lang, const std::string &to_lang,
    const std::string &mesg, TranslationSuccess_fn success, TranslationFailure_fn failure)
{
    LLTranslationAPIHandler& handler = getPreferredHandler();

    handler.translateMessage(LLTranslationAPIHandler::LanguagePair_t(from_lang, to_lang), addNoTranslateTags(mesg), success, failure);
}

std::string LLTranslate::addNoTranslateTags(std::string mesg)
{
    if (getPreferredHandler().getCurrentService() == SERVICE_GOOGLE)
    {
        return mesg;
    }

    if (getPreferredHandler().getCurrentService() == SERVICE_DEEPL)
    {
        return mesg;
    }

    if (getPreferredHandler().getCurrentService() == SERVICE_AZURE)
    {
        // https://learn.microsoft.com/en-us/azure/cognitive-services/translator/prevent-translation
        std::string upd_msg(mesg);
        LLUrlMatch match;
        S32 dif = 0;
        //surround all links (including SLURLs) with 'no-translate' tags to prevent unnecessary translation
        while (LLUrlRegistry::instance().findUrl(mesg, match))
        {
            upd_msg.insert(dif + match.getStart(), AZURE_NOTRANSLATE_OPENING_TAG);
            upd_msg.insert(dif + AZURE_NOTRANSLATE_OPENING_TAG.size() + match.getEnd() + 1, AZURE_NOTRANSLATE_CLOSING_TAG);
            mesg.erase(match.getStart(), match.getEnd() - match.getStart());
            dif += match.getEnd() - match.getStart() + static_cast<S32>(AZURE_NOTRANSLATE_OPENING_TAG.size() + AZURE_NOTRANSLATE_CLOSING_TAG.size());
        }
        return upd_msg;
    }
    return mesg;
}

std::string LLTranslate::removeNoTranslateTags(std::string mesg)
{
    if (getPreferredHandler().getCurrentService() == SERVICE_GOOGLE)
    {
        return mesg;
    }
    if (getPreferredHandler().getCurrentService() == SERVICE_DEEPL)
    {
        return mesg;
    }

    if (getPreferredHandler().getCurrentService() == SERVICE_AZURE)
    {
        std::string upd_msg(mesg);
        LLUrlMatch match;
        auto opening_tag_size = AZURE_NOTRANSLATE_OPENING_TAG.size();
        auto closing_tag_size = AZURE_NOTRANSLATE_CLOSING_TAG.size();
        size_t dif = 0;
        //remove 'no-translate' tags we added to the links before
        while (LLUrlRegistry::instance().findUrl(mesg, match))
        {
            if (upd_msg.substr(dif + match.getStart() - opening_tag_size, opening_tag_size) == AZURE_NOTRANSLATE_OPENING_TAG)
            {
                upd_msg.erase(dif + match.getStart() - opening_tag_size, opening_tag_size);
                dif -= opening_tag_size;

                if (upd_msg.substr(dif + match.getEnd() + 1, closing_tag_size) == AZURE_NOTRANSLATE_CLOSING_TAG)
                {
                    upd_msg.replace(dif + match.getEnd() + 1, closing_tag_size, " ");
                    dif -= closing_tag_size - 1;
                }
            }
            mesg.erase(match.getStart(), match.getUrl().size());
            dif += match.getUrl().size();
        }
        return upd_msg;
    }

    return mesg;
}

/*static*/
void LLTranslate::verifyKey(EService service, const LLSD &key, KeyVerificationResult_fn fnc)
{
    LLTranslationAPIHandler& handler = getHandler(service);

    handler.verifyKey(key, fnc);
}


//static
std::string LLTranslate::getTranslateLanguage()
{
    std::string language = gSavedSettings.getString("TranslateLanguage");
    if (language.empty() || language == "default")
    {
        language = LLUI::getLanguage();
    }
    language = language.substr(0,2);
    return language;
}

// static
bool LLTranslate::isTranslationConfigured()
{
    return getPreferredHandler().isConfigured();
}

void LLTranslate::logCharsSeen(size_t count)
{
    mCharsSeen += count;
}

void LLTranslate::logCharsSent(size_t count)
{
    mCharsSent += count;
}

void LLTranslate::logSuccess(S32 count)
{
    mSuccessCount += count;
}

void LLTranslate::logFailure(S32 count)
{
    mFailureCount += count;
}

LLSD LLTranslate::asLLSD() const
{
    LLSD res;
    bool on = gSavedSettings.getBOOL("TranslateChat");
    res["on"] = on;
    res["chars_seen"] = (S32) mCharsSeen;
    if (on)
    {
        res["chars_sent"] = (S32) mCharsSent;
        res["success_count"] = mSuccessCount;
        res["failure_count"] = mFailureCount;
        res["language"] = getTranslateLanguage();
        res["service"] = gSavedSettings.getString("TranslationService");
    }
    return res;
}

// static
LLTranslationAPIHandler& LLTranslate::getPreferredHandler()
{
    // <FS:WolfViewer> The keyless LibreTranslate service is WolfViewer's default
    // (settings.xml TranslationService = "libre"), so it is the fallback too.
    EService service = SERVICE_LIBRE;

    std::string service_str = gSavedSettings.getString("TranslationService");
    if (service_str == "google")
    {
        service = SERVICE_GOOGLE;
    }
    if (service_str == "azure")
    {
        service = SERVICE_AZURE;
    }
    if (service_str == "deepl")
    {
        service = SERVICE_DEEPL;
    }
    // <FS:WolfViewer>
    if (service_str == "libre")
    {
        service = SERVICE_LIBRE;
    }
    // </FS:WolfViewer>

    return getHandler(service);
}

// static
LLTranslationAPIHandler& LLTranslate::getHandler(EService service)
{
    static LLGoogleTranslationHandler google;
    static LLAzureTranslationHandler azure;
    static LLDeepLTranslationHandler deepl;
    static LLLibreTranslationHandler libre;    // <FS:WolfViewer>

    switch (service)
    {
        case SERVICE_AZURE:
            return azure;
        case SERVICE_GOOGLE:
            return google;
        case SERVICE_DEEPL:
            return deepl;
        // <FS:WolfViewer>
        case SERVICE_LIBRE:
            return libre;
        // </FS:WolfViewer>
    }

    return azure;
}

// <FS:WolfViewer> Outgoing chat translation, ported from WolfStorm.

// static
bool LLTranslate::isOutgoingTranslationActive()
{
    // Source: chat_translator.js:75-79 outgoingActive() — enabled AND outgoing opted
    // in AND a concrete target language that differs from the user's own language.
    static LLCachedControl<bool> translate_chat(gSavedSettings, "TranslateChat");
    static LLCachedControl<bool> outgoing(gSavedSettings, "WolfTranslateOutgoing");
    if (!translate_chat || !outgoing)
    {
        return false;
    }
    // [TRANSLATE MULTI 2026-09-29] "auto" (everyone here) is a valid target now; which
    // languages that means is decided per message (getOutgoingTargets).
    return isTranslationConfigured();
}

// static
std::string LLTranslate::getOutgoingLanguage()
{
    return gSavedSettings.getString("WolfTranslateTheirLang");
}

// [TRANSLATE MULTI 2026-09-29] Source: wolfstorm/js/chat/chat_translator.js noteSpeaker /
// audienceLanguages / outgoingTargets / prepareOutgoing — the same rules in both viewers.
static constexpr F64 AUDIENCE_WINDOW_SECONDS = 15.0 * 60.0;

// static
void LLTranslate::noteSpeakerLanguage(const LLUUID& session_id, const LLUUID& speaker_id, const std::string& lang)
{
    if (speaker_id.isNull() || speaker_id == gAgentID || lang.empty())
    {
        return;
    }
    SpokenLanguage& spoken = instance().mSpeakerLanguages[session_id][speaker_id];
    spoken.mLang = lang;
    spoken.mAt = LLTimer::getTotalSeconds();
}

// static
std::vector<std::string> LLTranslate::getAudienceLanguages(const LLUUID& session_id)
{
    std::vector<std::string> out;
    auto& sessions = instance().mSpeakerLanguages;
    auto it = sessions.find(session_id);
    if (it == sessions.end())
    {
        return out;
    }
    const F64 since = F64(LLTimer::getTotalSeconds()) - AUDIENCE_WINDOW_SECONDS;
    std::vector<SpokenLanguage> recent;
    for (auto speaker = it->second.begin(); speaker != it->second.end(); )
    {
        if (speaker->second.mAt < since)
        {
            speaker = it->second.erase(speaker);   // gone quiet: forget them
            continue;
        }
        recent.push_back(speaker->second);
        ++speaker;
    }
    std::sort(recent.begin(), recent.end(),
        [](const SpokenLanguage& a, const SpokenLanguage& b) { return a.mAt > b.mAt; });
    const std::string mine = getTranslateLanguage();
    for (const SpokenLanguage& spoken : recent)
    {
        if (spoken.mLang != mine && std::find(out.begin(), out.end(), spoken.mLang) == out.end())
        {
            out.push_back(spoken.mLang);
        }
    }
    return out;
}

// [IM TRANSLATOR 2026-11-10] Per-conversation translation (lltranslate.h). The per-account setting WolfIMTranslate is an
// LLSD map: session id -> {on, lang, t (when last changed, Unix seconds)}; at most IM_TRANSLATE_MAX_SESSIONS, the oldest
// dropped first, so it cannot grow for ever.
static constexpr size_t IM_TRANSLATE_MAX_SESSIONS = 200;

// static
bool LLTranslate::isSessionTranslated(const LLUUID& session_id)
{
    if (session_id.isNull() || !gSavedPerAccountSettings.controlExists("WolfIMTranslate"))
    {
        return false;
    }
    const LLSD all = gSavedPerAccountSettings.getLLSD("WolfIMTranslate");
    const std::string key = session_id.asString();
    return all.isMap() && all.has(key) && all[key]["on"].asBoolean() && isTranslationConfigured();
}

// static
std::string LLTranslate::getSessionLanguage(const LLUUID& session_id)
{
    if (session_id.isNull() || !gSavedPerAccountSettings.controlExists("WolfIMTranslate"))
    {
        return "auto";
    }
    const LLSD all = gSavedPerAccountSettings.getLLSD("WolfIMTranslate");
    const std::string key = session_id.asString();
    const std::string lang = all.isMap() && all.has(key) ? all[key]["lang"].asString() : std::string();
    return lang.empty() ? std::string("auto") : lang;
}

// static
void LLTranslate::setSessionTranslation(const LLUUID& session_id, bool on, const std::string& their_lang)
{
    if (session_id.isNull() || !gSavedPerAccountSettings.controlExists("WolfIMTranslate"))
    {
        return;
    }
    LLSD all = gSavedPerAccountSettings.getLLSD("WolfIMTranslate");
    if (!all.isMap())
    {
        all = LLSD::emptyMap();
    }
    LLSD entry;
    entry["on"] = on;
    entry["lang"] = their_lang.empty() ? std::string("auto") : their_lang;
    entry["t"] = LLDate::now().secondsSinceEpoch();
    all[session_id.asString()] = entry;
    while (all.size() > IM_TRANSLATE_MAX_SESSIONS)
    {
        std::string oldest;
        F64 oldest_t = 0.0;
        for (auto it = all.beginMap(); it != all.endMap(); ++it)
        {
            const F64 t = it->second["t"].asReal();
            if (oldest.empty() || t < oldest_t)
            {
                oldest = it->first;
                oldest_t = t;
            }
        }
        all.erase(oldest);
    }
    gSavedPerAccountSettings.setLLSD("WolfIMTranslate", all);
}

// static
std::vector<std::string> LLTranslate::getOutgoingTargets(const LLUUID& session_id)
{
    // [IM TRANSLATOR 2026-11-10] a conversation translated on its own uses the language chosen for it
    const std::string their_lang = isSessionTranslated(session_id) ? getSessionLanguage(session_id) : getOutgoingLanguage();
    if (their_lang.empty() || their_lang == "auto")
    {
        return getAudienceLanguages(session_id);
    }
    if (their_lang == getTranslateLanguage())
    {
        return {};
    }
    return { their_lang };
}

// static
std::vector<std::string> LLTranslate::buildOutgoingLines(
    const std::vector<std::pair<std::string, std::string>>& results, const std::string& original)
{
    // Source: chat_translator.js prepareOutgoing. One language: "translation (original)" as
    // before. Several: one line "[es] ... · [de] ... (original)"; over the wire budget,
    // one line per language then the original on its own - never cut off mid-translation.
    // Budget: MAX_MSG_BUF_SIZE = 1024 including the terminator (lldbstrings.h:77).
    std::string orig_trimmed = original;
    LLStringUtil::trim(orig_trimmed);
    std::vector<std::pair<std::string, std::string>> done;
    for (const auto& result : results)
    {
        std::string text = result.second;
        LLStringUtil::trim(text);
        if (!text.empty() && text != orig_trimmed)
        {
            done.emplace_back(result.first, text);
        }
    }
    if (done.empty())
    {
        return { original };
    }
    if (done.size() == 1)
    {
        return { combineWithOriginal(done[0].second, original) };
    }
    static LLCachedControl<bool> show_original(gSavedSettings, "WolfTranslateShowOriginal");
    std::vector<std::string> tagged;
    std::string combined;
    for (const auto& d : done)
    {
        tagged.push_back("[" + d.first + "] " + d.second);
        combined += (combined.empty() ? "" : " \xC2\xB7 ") + tagged.back();   // U+00B7 middle dot
    }
    if (show_original)
    {
        combined += " (" + orig_trimmed + ")";
    }
    if (combined.size() <= (size_t)(MAX_MSG_BUF_SIZE - 1))
    {
        return { combined };
    }
    if (show_original)
    {
        tagged.push_back(original);
    }
    return tagged;
}

// static
void LLTranslate::translateOutgoing(const LLUUID& session_id, const std::string& text, OutgoingLines_fn send)
{
    const std::vector<std::string> targets = getOutgoingTargets(session_id);
    if (targets.empty())
    {
        send({ text });   // nobody here writes in another language (yet): send as typed
        return;
    }
    // Every target is asked at once; the send happens INSIDE the last callback, after all the
    // translations return. The callbacks run on the main coroutine, so no locking.
    struct Gather
    {
        size_t mRemaining = 0;
        std::vector<std::pair<std::string, std::string>> mResults;
    };
    auto gather = std::make_shared<Gather>();
    gather->mRemaining = targets.size();
    gather->mResults.resize(targets.size());
    const std::string from_lang = getTranslateLanguage();
    for (size_t i = 0; i < targets.size(); ++i)
    {
        const std::string to_lang = targets[i];
        gather->mResults[i].first = to_lang;
        instance().logCharsSent(text.size());
        translateMessage(from_lang, to_lang, text,
            [gather, i, text, send](std::string translation, std::string detected_lang)
            {
                gather->mResults[i].second = removeNoTranslateTags(translation);
                if (--gather->mRemaining == 0)
                {
                    send(buildOutgoingLines(gather->mResults, text));
                }
            },
            [gather, to_lang, text, send](int status, std::string err_msg)
            {
                // That language is sent without a translation rather than losing the line.
                LL_WARNS("Translate") << "Outgoing translation into " << to_lang << " failed ("
                    << status << "): " << err_msg << LL_ENDL;
                if (--gather->mRemaining == 0)
                {
                    send(buildOutgoingLines(gather->mResults, text));
                }
            });
    }
}

// static
std::string LLTranslate::combineWithOriginal(const std::string& translation, const std::string& original)
{
    // Source: chat_translator.js:181-186 prepareOutgoing — an unchanged or empty
    // translation sends the original; otherwise "translation (original)" when the
    // show-original preference is on. The WolfStorm 1023-byte wire budget is not
    // enforced here because both send paths already split long messages
    // (llimview.cpp / fsnearbychathub.cpp FIRE-787 splitters, MAX_MSG_BUF_SIZE
    // = 1024, lldbstrings.h:77).
    std::string trimmed = translation;
    LLStringUtil::trim(trimmed);
    std::string orig_trimmed = original;
    LLStringUtil::trim(orig_trimmed);
    if (trimmed.empty() || trimmed == orig_trimmed)
    {
        return original;
    }
    static LLCachedControl<bool> show_original(gSavedSettings, "WolfTranslateShowOriginal");
    if (show_original)
    {
        return trimmed + " (" + orig_trimmed + ")";
    }
    return trimmed;
}

// static
bool LLTranslate::worthTranslating(const std::string& mesg)
{
    // Source: chat_translator.js:100-106 worthTranslating — strip URLs (the JS
    // /https?:\/\/\S+/g pattern: scheme up to the next whitespace), then require
    // at least two letters in what is left.
    static const LLWString HTTP_PREFIX = utf8str_to_wstring("http://");
    static const LLWString HTTPS_PREFIX = utf8str_to_wstring("https://");

    LLWString wtext = utf8str_to_wstring(mesg);
    const size_t len = wtext.size();
    S32 letters = 0;
    size_t i = 0;
    while (i < len)
    {
        if (wtext.compare(i, HTTP_PREFIX.size(), HTTP_PREFIX) == 0
            || wtext.compare(i, HTTPS_PREFIX.size(), HTTPS_PREFIX) == 0)
        {
            while (i < len && !LLStringOps::isSpace(wtext[i]))
            {
                ++i;
            }
            continue;
        }
        const llwchar c = wtext[i++];
        // DECLARED DEVIATION from the JS \p{L} test: the viewer runs in the "C"
        // locale, where iswalpha() answers only for ASCII, so counting on it would
        // silently reject Cyrillic/CJK/Arabic chat. Instead every non-ASCII code
        // point counts as a letter. Over-inclusive for symbol-only lines — those
        // cost one translate request that the unchanged-translation guard in
        // combineWithOriginal() absorbs — and never under-inclusive for real text.
        if (c >= 0x80 || LLStringOps::isAlpha((char)c))
        {
            if (++letters >= 2)
            {
                return true;
            }
        }
    }
    return false;
}
// </FS:WolfViewer>
