/**
* @file media_plugin_cef.cpp
* @brief CEF (Chromium Embedding Framework) plugin for LLMedia API plugin system
*
* @cond
* $LicenseInfo:firstyear=2008&license=viewerlgpl$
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
* @endcond
*/

#include "linden_common.h"
#include "indra_constants.h" // for indra keyboard codes

#include "llglheaders.h" // for GL_* constants
#include "llsdutil.h"
#include "llplugininstance.h"
#include "llpluginmessage.h"
#include "llpluginmessageclasses.h"
#include "llstring.h"
#if LL_VOLUME_CATCHER
#include "volume_catcher.h"
#endif
#include "media_plugin_base.h"

#include <chrono>   // [SEARCH RESIZE 2026-11-14]

// _getpid()/getpid()
#if LL_WINDOWS
#include <process.h>
#else
#include <unistd.h>
#endif

#include "dullahan.h"
#include "dullahan_version.h"

#if LL_LINUX
#include <dlfcn.h>
#include <fcntl.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <fstream>
#include <iostream>

// [NATIVE VULKAN / LINUX CEF 2026-11-26] CEF 152 (dullahan) on Linux validates HTTPS certificates via NSS
// (~/.pki/nssdb) inside its network utility subprocess without Chrome Root Store. On fresh Linux installations
// where ~/.pki/nssdb lacks libnssckbi.so / p11-kit-trust.so, CDN and grid HTTPS requests fail with
// ERR_CERT_AUTHORITY_INVALID (-202), leaving the login page unstyled. Ensure the user's NSS database loads
// the OS root CA module before CefInitialize spawns the network service (locked across concurrent SLPlugins).
static void wolfEnsureLinuxNssRootCerts()
{
    const char* home = nullptr;
    struct passwd* pw = getpwuid(getuid());
    if (pw && pw->pw_dir && pw->pw_dir[0])
    {
        home = pw->pw_dir;
    }
    if (!home)
    {
        home = getenv("HOME");
    }
    if (!home || !home[0]) return;

    static const char* const kCandidateModules[] = {
        "/usr/lib/libnssckbi.so",
        "/usr/lib64/libnssckbi.so",
        "/usr/lib/x86_64-linux-gnu/nss/libnssckbi.so",
        "/usr/lib/p11-kit-trust.so",
        "/usr/lib64/pkcs11/p11-kit-trust.so",
        "/usr/lib/x86_64-linux-gnu/pkcs11/p11-kit-trust.so"
    };
    const char* root_module = nullptr;
    for (const char* cand : kCandidateModules)
    {
        if (access(cand, R_OK) == 0)
        {
            root_module = cand;
            break;
        }
    }
    if (!root_module) return;

    const std::string pki_dir = std::string(home) + "/.pki";
    const std::string nss_dir = pki_dir + "/nssdb";
    mkdir(pki_dir.c_str(), 0700);
    mkdir(nss_dir.c_str(), 0700);

    const std::string lock_path = nss_dir + "/.wolf_nss_init.lock";
    int lock_fd = open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
    if (lock_fd >= 0)
    {
        flock(lock_fd, LOCK_EX);
    }

    const std::string cert9_path = nss_dir + "/cert9.db";
    if (access(cert9_path.c_str(), F_OK) != 0)
    {
        if (void* nss = dlopen("libnss3.so", RTLD_LAZY | RTLD_LOCAL))
        {
            using NssInitFn = int (*)(const char*);
            using NssShutdownFn = int (*)();
            auto init_fn = reinterpret_cast<NssInitFn>(dlsym(nss, "NSS_InitReadWrite"));
            auto shut_fn = reinterpret_cast<NssShutdownFn>(dlsym(nss, "NSS_Shutdown"));
            if (init_fn)
            {
                const std::string sql_spec = "sql:" + nss_dir;
                if (init_fn(sql_spec.c_str()) == 0 && shut_fn)
                {
                    shut_fn();
                }
            }
            dlclose(nss);
        }
    }

    const std::string pkcs11_path = nss_dir + "/pkcs11.txt";
    std::string existing;
    {
        std::ifstream in(pkcs11_path, std::ios::in | std::ios::binary);
        if (in)
        {
            existing.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }
    }
    if (existing.find("libnssckbi.so") == std::string::npos &&
        existing.find("p11-kit-trust.so") == std::string::npos)
    {
        std::ofstream out(pkcs11_path, std::ios::out | std::ios::app | std::ios::binary);
        if (out)
        {
            if (!existing.empty() && existing.back() != '\n')
            {
                out << "\n";
            }
            out << "\nlibrary=" << root_module << "\nname=Root Certs\nNSS=trustOrder=100\n";
        }
    }

    if (lock_fd >= 0)
    {
        flock(lock_fd, LOCK_UN);
        close(lock_fd);
    }
}

// [T982 2026-11-21] Copy from a web page reached nothing on Linux: the browser's X connection was never read.
// Source: dullahan v1.50.0 src/dullahan_impl.cpp:303,306 - external_message_pump = true, multi_threaded_message_loop = false;
//         this plugin drives CEF with CefDoMessageLoopWork() on each "idle" (dullahan_impl.cpp:549-556 update()).
// Source: CEF 7977 libcef/browser/browser_message_loop.cc:23-50 MessagePumpExternal - derives from
//         base::MessagePumpForUI (MessagePumpGlib on Linux, base/message_loop/message_pump_for_ui.h:44-45) but its
//         Run() only calls DoWork()/DoIdleWork(); it never iterates the glib main context.
// Source: Chromium 152.0.7977.83 ui/events/platform/x11/x11_event_watcher_glib.cc:87-114 StartWatching() - the X11
//         connection is read and dispatched ONLY by a GSource on g_main_context_default(). With nobody iterating that
//         context the X selection requests other programs send (paste) go unanswered: CEF owns CLIPBOARD and PRIMARY
//         but never hands the text over (rig, 21 Nov: owner present, no reply in 20 s).
// Source: CEF 7977 tests/shared/browser/main_message_loop_external_pump_linux.cc:160,209,219 - CEF's own external pump
//         on Linux runs g_main_context_iteration() on g_main_context_default() next to CefDoMessageLoopWork(); this does
//         the same. Chromium's own work source does nothing when iterated outside its Run(): HandlePrepare/HandleCheck
//         return 0/FALSE while state_ is null (message_pump_glib.cc:661-665, 680-683), as do the observer source's
//         (626-629, 642-645).
// glib is looked up in the copy libcef.so already loaded (RTLD_NOLOAD), never linked here: the prebuilt glib package
// is a static libglib-2.0.a (cmake/GLIB.cmake:8), and a second glib would have its own, different default context.
static const int WOLF_GLIB_MAX_DISPATCH_PER_IDLE = 32;

static void wolfPumpGlibMainContext()
{
    typedef int (*glib_iteration_fn)(void* context, int may_block);   // gboolean g_main_context_iteration(GMainContext*, gboolean)
    static glib_iteration_fn iterate = nullptr;
    static bool looked_up = false;
    if (!looked_up)
    {
        looked_up = true;
        void* glib = dlopen("libglib-2.0.so.0", RTLD_NOW | RTLD_NOLOAD);
        if (glib)
        {
            iterate = reinterpret_cast<glib_iteration_fn>(dlsym(glib, "g_main_context_iteration"));
        }
        if (!iterate)
        {
            std::cerr << "media_plugin_cef: glib main context not found - copying from web pages will not reach other programs" << std::endl;
        }
    }
    if (!iterate)
    {
        return;
    }
    // non-blocking (may_block 0) on the default context (nullptr); TRUE = something was dispatched, so look again
    for (int i = 0; i < WOLF_GLIB_MAX_DISPATCH_PER_IDLE && iterate(nullptr, 0); ++i)
    {
    }
}

// Check the bundled Chromium chrome-sandbox helper on Linux (WV-F008).
// - Root-owned SUID (4755, not group/world-writable, not a symlink): enable CHROME_DEVEL_SANDBOX.
// - Malformed SUID helper (setuid bit set, but not root:root or group/world-writable): fail closed
//   unless WOLFVIEWER_ALLOW_UNSANDBOXED_CEF=1 overrides it.
// - Missing or non-SUID helper (normal non-root tarball / home-dir / auto-updater installs):
//   clear CHROME_DEVEL_SANDBOX and let Dullahan use its non-SUID fallback so login and web media
//   keep working. WOLFVIEWER_REQUIRE_CEF_SUID_SANDBOX=1 restores strict fail-closed behavior.
static bool wolfCheckLinuxCefSandbox(std::string& out_error)
{
    char exe_buf[4096];
    const ssize_t len = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    std::string sandbox_path = "chrome-sandbox";
    if (len > 0)
    {
        exe_buf[len] = '\0';
        std::string exe_path(exe_buf, static_cast<size_t>(len));
        const size_t slash = exe_path.find_last_of('/');
        if (slash != std::string::npos)
        {
            sandbox_path = exe_path.substr(0, slash + 1) + "chrome-sandbox";
        }
    }

    struct stat st;
    const bool have_reg = (lstat(sandbox_path.c_str(), &st) == 0 && S_ISREG(st.st_mode));
    const bool has_suid = have_reg && ((st.st_mode & S_ISUID) == S_ISUID);
    const bool valid_suid =
        has_suid
        && st.st_uid == 0
        && st.st_gid == 0
        && (st.st_mode & (S_IWGRP | S_IWOTH)) == 0;

    if (valid_suid)
    {
        // Under a setuid-root chrome-sandbox helper the dynamic loader clears LD_LIBRARY_PATH
        // (AT_SECURE=1). If dullahan_host's ELF RUNPATH does not contain $ORIGIN (e.g. an older
        // prebuilt helper whose $ORIGIN was stripped at link time), spawning it through
        // chrome-sandbox fails with "libcef.so => not found" and takes SLPlugin down with it.
        // Detect that cleanly here and fall back to non-SUID mode rather than crashing login.
        std::string bin_dir = ".";
        const size_t slash = sandbox_path.find_last_of('/');
        if (slash != std::string::npos)
        {
            bin_dir = sandbox_path.substr(0, slash);
        }
        const std::string host_bin = bin_dir + "/dullahan_host";
        bool host_rpath_ok = false;
        if (FILE* hf = fopen(host_bin.c_str(), "rb"))
        {
            fseek(hf, 0, SEEK_END);
            const long fsz = ftell(hf);
            if (fsz > 0 && fsz < 64L * 1024L * 1024L)
            {
                std::string buf(static_cast<size_t>(fsz), '\0');
                fseek(hf, 0, SEEK_SET);
                if (fread(&buf[0], 1, buf.size(), hf) == buf.size())
                {
                    host_rpath_ok = (buf.find("$ORIGIN/../lib") != std::string::npos);
                }
            }
            fclose(hf);
        }
        if (host_rpath_ok)
        {
            setenv("CHROME_DEVEL_SANDBOX", sandbox_path.c_str(), 1);
            return true;
        }
        std::cerr << "media_plugin_cef: WARNING: '" << host_bin
                  << "' lacks $ORIGIN/../lib RUNPATH; skipping SUID chrome-sandbox so LD_LIBRARY_PATH stays intact."
                  << std::endl;
    }

    unsetenv("CHROME_DEVEL_SANDBOX");

    const char* allow = getenv("WOLFVIEWER_ALLOW_UNSANDBOXED_CEF");
    const bool allow_override = (allow && std::string(allow) == "1");

    if (has_suid)
    {
        if (allow_override)
        {
            std::cerr << "media_plugin_cef: WARNING: WOLFVIEWER_ALLOW_UNSANDBOXED_CEF=1 overrides unsafe SUID sandbox ("
                      << sandbox_path << "); embedded web media is running WITHOUT Chromium's sandbox." << std::endl;
            return true;
        }
        out_error = "Embedded web media disabled: Chromium SUID sandbox helper '" + sandbox_path
                  + "' has the setuid bit set but is not root:root or is group/world-writable. "
                  + "Run: sudo chown root:root '" + sandbox_path + "' && sudo chmod 4755 '" + sandbox_path + "'";
        std::cerr << "media_plugin_cef: ERROR: " << out_error << std::endl;
        return false;
    }

    const char* require_suid = getenv("WOLFVIEWER_REQUIRE_CEF_SUID_SANDBOX");
    if (require_suid && std::string(require_suid) == "1" && !allow_override)
    {
        out_error = "Embedded web media disabled: WOLFVIEWER_REQUIRE_CEF_SUID_SANDBOX=1 and SUID sandbox helper '"
                  + sandbox_path + "' is missing or not root-owned setuid (4755). Run: sudo chown root:root '"
                  + sandbox_path + "' && sudo chmod 4755 '" + sandbox_path + "'";
        std::cerr << "media_plugin_cef: ERROR: " << out_error << std::endl;
        return false;
    }

    std::cerr << "media_plugin_cef: INFO: SUID sandbox helper '" << sandbox_path
              << "' is not root-owned setuid (4755); continuing with Dullahan non-SUID fallback." << std::endl;
    return true;
}
#endif

////////////////////////////////////////////////////////////////////////////////
//
// [SEARCH RESIZE 2026-11-14] how long a resize waits for CEF's frame at the new size before nudging CEF (see
// onPageChangedCallback). SLPlugin sends the plugin "idle" at up to 100 Hz (llpluginprocesschild.cpp:38
// PLUGIN_IDLE_SECONDS, :178), so the check runs many times within this interval.
static const int WOLF_RESIZE_NUDGE_MS = 250;
// The nudge: the page zoom moved by this factor for one "idle", then put back. Tested on Xvfb 14 Nov: the browser drew
// its next frame, at the new size, straight after the zoom change in every one of 9 stalls.
static const F32 WOLF_RESIZE_NUDGE_ZOOM = 1.001f;

class MediaPluginCEF :
    public MediaPluginBase
{
public:
    MediaPluginCEF(LLPluginInstance::sendMessageFunction host_send_func, void *host_user_data);
    ~MediaPluginCEF();

    /*virtual*/
    void receiveMessage(const char* message_string);

private:
    bool init();

    void onPageChangedCallback(const unsigned char* pixels, int x, int y, const int width, const int height);
    void onCustomSchemeURLCallback(std::string url, bool user_gesture, bool is_redirect);
    void onConsoleMessageCallback(std::string message, std::string source, int line);
    void onStatusMessageCallback(std::string value);
    void onTitleChangeCallback(std::string title);
    void onTooltipCallback(std::string text);
    void onLoadStartCallback();
    void onRequestExitCallback();
    void onLoadEndCallback(int httpStatusCode, std::string url);
    void onLoadError(int status, const std::string error_text, const std::string error_url);
    void onAddressChangeCallback(std::string url);
    void onOpenPopupCallback(std::string url, std::string target);
    bool onHTTPAuthCallback(const std::string host, const std::string realm, std::string& username, std::string& password);
    void onCursorChangedCallback(dullahan::ECursorType type);
    const std::vector<std::string> onFileDialog(dullahan::EFileDialogType dialog_type, const std::string dialog_title, const std::string default_file, const std::string dialog_accept_filter, bool& use_default);
    bool onJSDialogCallback(const std::string origin_url, const std::string message_text, const std::string default_prompt_text);
    bool onJSBeforeUnloadCallback();

    // [W111 VIDEO 2026-11-24] web media sound handed to the viewer (dullahan's audio_to_host) - see receiveMessage "init"
    void onWolfAudioStreamStarted(int channels, int sample_rate, int frames_per_buffer);
    void onWolfAudioStreamPacket(const float** data, int channels, int frames, int64_t pts_ms);
    void onWolfAudioStreamStopped();
    void onWolfAudioStreamError(const std::string message);

    void postDebugMessage(const std::string& msg);
    void authResponse(LLPluginMessage &message);

    void keyEvent(dullahan::EKeyEvent key_event, LLSD native_key_data);
    void unicodeInput(std::string event, LLSD native_key_data);

    void checkEditState();
    void setVolume();

    bool mEnableMediaPluginDebugging;
    std::string mHostLanguage;
    bool mCookiesEnabled;
    bool mPluginsEnabled;
    bool mJavascriptEnabled;
    bool mProxyEnabled;
    std::string mProxyHost;
    int mProxyPort;
    bool mDisableGPU;
    bool mDisableNetworkService;
    bool mUseMockKeyChain;
    bool mDisableWebSecurity;
    bool mFileAccessFromFileUrls;
    std::string mUserAgentSubtring;
    std::string mAuthUsername;
    std::string mAuthPassword;
    bool mAuthOK;
    bool mCanUndo;
    bool mCanRedo;
    bool mCanCut;
    bool mCanCopy;
    bool mCanPaste;
    bool mCanDelete;
    bool mCanSelectAll;
    std::string mRootCachePath;
    std::string mCefLogFile;
    bool mCefLogVerbose;
    std::vector<std::string> mPickedFiles;
#if LL_VOLUME_CATCHER
    VolumeCatcher mVolumeCatcher;
#endif
    F32 mCurVolume;
    dullahan* mCEFLib;
    bool mCefInitBlocked = false;

    // [SEARCH RESIZE 2026-11-14] a resize waits for CEF's first frame at the new size (see onPageChangedCallback)
    bool mWolfAwaitingSizedPaint = false;
    std::chrono::steady_clock::time_point mWolfSizeAskedAt;
    bool mWolfZoomNudged = false;   // the page zoom is WOLF_RESIZE_NUDGE_ZOOM off mWolfPageZoom until the next "idle"
    F32 mWolfPageZoom = 1.f;        // the zoom last given to mCEFLib->setPageZoom from a viewer message

    // [W111 VIDEO 2026-11-24] packets interleaved for wolfAudioPush. Only touched in onWolfAudioStreamPacket, which
    // CEF calls on its one audio stream thread (cef_audio_handler.h OnAudioStreamPacket), so it needs no lock; it only
    // grows, so after the first packets of a stream no allocation happens on that thread.
    std::vector<float> mWolfAudioInterleaved;
};

////////////////////////////////////////////////////////////////////////////////
//
MediaPluginCEF::MediaPluginCEF(LLPluginInstance::sendMessageFunction host_send_func, void *host_user_data) :
MediaPluginBase(host_send_func, host_user_data)
{
    mWidth = 0;
    mHeight = 0;
    mDepth = 4;
    mPixels = 0;
    mEnableMediaPluginDebugging = true;
    mHostLanguage = "en";
    mCookiesEnabled = true;
    mPluginsEnabled = false;
    mJavascriptEnabled = true;
    mProxyEnabled = false;
    mProxyHost = "";
    mProxyPort = 0;
    mDisableGPU = false;
    mDisableNetworkService = true;
    mUseMockKeyChain = true;
    mDisableWebSecurity = false;
    mFileAccessFromFileUrls = false;
    mUserAgentSubtring = "";
    mAuthUsername = "";
    mAuthPassword = "";
    mAuthOK = false;
    mCanUndo = false;
    mCanRedo = false;
    mCanCut = false;
    mCanCopy = false;
    mCanPaste = false;
    mCanDelete = false;
    mCanSelectAll = false;
    mCefLogFile = "";
    mCefLogVerbose = false;
    mPickedFiles.clear();
    mCurVolume = 0.0;

    mCEFLib = new dullahan();

    setVolume();
}

////////////////////////////////////////////////////////////////////////////////
//
MediaPluginCEF::~MediaPluginCEF()
{
    if (!mCefInitBlocked)
    {
        mCEFLib->shutdown();
    }
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::postDebugMessage(const std::string& msg)
{
    if (mEnableMediaPluginDebugging)
    {
        std::stringstream str;
        str << "@Media Msg> " << msg;

        LLPluginMessage debug_message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "debug_message");
        debug_message.setValue("message_text", str.str());
        debug_message.setValue("message_level", "info");
        sendMessage(debug_message);
    }
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onPageChangedCallback(const unsigned char* pixels, int x, int y, const int width, const int height)
{
    if( mPixels && pixels )
    {
        // [SEARCH RESIZE 2026-11-14] Paul (W106): "when i resize the web search window it goes blank" - and it stayed
        // blank. Traced on Xvfb with the Search hub: during a drag, CEF sometimes sends one more frame at the old size
        // after the "size_change" (size_change 1266x672, then a 1266x706 paint) and then no frame at all at the new
        // size. After that, setSize at the same size or at later sizes (1266x718, 1266x743) got no paint in the
        // following 17 s; the browser only drew again after its page zoom changed. Stock also marked the whole buffer
        // dirty for the wrong-sized frame. That buffer is the new shared memory segment, which LLPluginClassMedia::idle
        // zero-fills (llpluginclassmedia.cpp:236-240), so the viewer showed black, and with no later frame it stayed black.
        // Now a frame of the wrong size is dropped: nothing is copied or marked dirty, and setSize is not called from
        // inside CEF's paint. If no frame of the right size has come WOLF_RESIZE_NUDGE_MS after the resize, the "idle"
        // handler nudges the page zoom so that CEF draws again.
        if (mWidth == width && mHeight == height)
        {
            memcpy(mPixels, pixels, mWidth * mHeight * mDepth);
            mWolfAwaitingSizedPaint = false;
            setDirty(0, 0, mWidth, mHeight);
        }
    }
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onConsoleMessageCallback(std::string message, std::string source, int line)
{
    std::stringstream str;
    str << "Console message: " << message << " in file(" << source << ") at line " << line;
    postDebugMessage(str.str());
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onStatusMessageCallback(std::string value)
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER, "status_text");
    message.setValue("status", value);
    sendMessage(message);
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onTitleChangeCallback(std::string title)
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "name_text");
    message.setValue("name", title);
    message.setValueBoolean("history_back_available", mCEFLib->canGoBack());
    message.setValueBoolean("history_forward_available", mCEFLib->canGoForward());
    sendMessage(message);
}

void MediaPluginCEF::onTooltipCallback(std::string text)
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "tooltip_text");
    message.setValue("tooltip", text);
    sendMessage(message);
}
////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onLoadStartCallback()
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER, "navigate_begin");
    //message.setValue("uri", event.getEventUri());  // not easily available here in CEF - needed?
    message.setValueBoolean("history_back_available", mCEFLib->canGoBack());
    message.setValueBoolean("history_forward_available", mCEFLib->canGoForward());
    sendMessage(message);
}

/////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onLoadError(int status, const std::string error_text, const std::string error_url)
{
    std::stringstream msg;

    msg << "<b>Loading error</b>";
    msg << "<p>";
    msg << "Error message: " << error_text;
    msg << "<p>";
    msg << "Error URL: <tt>" << error_url << "</tt>";
    msg << "<p>";
    msg << "Error code: " << status;

    mCEFLib->showBrowserMessage(msg.str());
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onRequestExitCallback()
{
    LLPluginMessage message("base", "goodbye");
    sendMessage(message);

    // Will trigger delete on next staticReceiveMessage()
    mDeleteMe = true;
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onLoadEndCallback(int httpStatusCode, std::string url)
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER, "navigate_complete");
    //message.setValue("uri", event.getEventUri());  // not easily available here in CEF - needed?
    message.setValueS32("result_code", httpStatusCode);
    message.setValueBoolean("history_back_available", mCEFLib->canGoBack());
    message.setValueBoolean("history_forward_available", mCEFLib->canGoForward());
    message.setValue("uri", url);
    sendMessage(message);
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onAddressChangeCallback(std::string url)
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER, "location_changed");
    message.setValue("uri", url);
    sendMessage(message);
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onOpenPopupCallback(std::string url, std::string target)
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER, "click_href");
    message.setValue("uri", url);
    message.setValue("target", target);
    sendMessage(message);
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onCustomSchemeURLCallback(std::string url, bool user_gesture, bool is_redirect)
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER, "click_nofollow");
    message.setValue("uri", url);

    // indicate if this interaction was from a user click (okay on a SLAPP) or
    // via a navigation (e.g. a data URL - see SL-18151) (not okay on a SLAPP)
    const std::string nav_type = user_gesture ? "clicked" : "navigated";

    message.setValue("nav_type", nav_type);
    message.setValueBoolean("is_redirect", is_redirect);

    sendMessage(message);
}

////////////////////////////////////////////////////////////////////////////////
//
bool MediaPluginCEF::onHTTPAuthCallback(const std::string host, const std::string realm, std::string& username, std::string& password)
{
    mAuthOK = false;

    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "auth_request");
    message.setValue("url", host);
    message.setValue("realm", realm);
    message.setValueBoolean("blocking_request", true);

    // The "blocking_request" key in the message means this sendMessage call will block until a response is received.
    sendMessage(message);

    if (mAuthOK)
    {
        username = mAuthUsername;
        password = mAuthPassword;
    }

    return mAuthOK;
}

////////////////////////////////////////////////////////////////////////////////
//
const std::vector<std::string> MediaPluginCEF::onFileDialog(dullahan::EFileDialogType dialog_type, const std::string dialog_title, const std::string default_file, std::string dialog_accept_filter, bool& use_default)
{
    // do not use the default CEF file picker
    use_default = false;

    if (dialog_type == dullahan::FD_OPEN_FILE)
    {
        mPickedFiles.clear();

        LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "pick_file");
        message.setValueBoolean("blocking_request", true);
        message.setValueBoolean("multiple_files", false);

        sendMessage(message);

        return mPickedFiles;
    }
    else if (dialog_type == dullahan::FD_OPEN_MULTIPLE_FILES)
    {
        mPickedFiles.clear();

        LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "pick_file");
        message.setValueBoolean("blocking_request", true);
        message.setValueBoolean("multiple_files", true);

        sendMessage(message);

        return mPickedFiles;
    }
    else if (dialog_type == dullahan::FD_SAVE_FILE)
    {
        mPickedFiles.clear();
        mAuthOK = false;

        LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "file_download");
        message.setValueBoolean("blocking_request", true);
        message.setValue("filename", default_file);

        sendMessage(message);

        return mPickedFiles;
    }

    return std::vector<std::string>();
}

////////////////////////////////////////////////////////////////////////////////
//
bool MediaPluginCEF::onJSDialogCallback(const std::string origin_url, const std::string message_text, const std::string default_prompt_text)
{
    // return true indicates we suppress the JavaScript alert UI entirely
    return true;
}

////////////////////////////////////////////////////////////////////////////////
//
bool MediaPluginCEF::onJSBeforeUnloadCallback()
{
    // return true indicates we suppress the JavaScript UI entirely
    return true;
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::onCursorChangedCallback(dullahan::ECursorType type)
{
    std::string name = "";

    switch (type)
    {
        case dullahan::CT_POINTER:
            name = "UI_CURSOR_ARROW";
            break;
        case dullahan::CT_CROSS:
            name = "UI_CURSOR_CROSS";
            break;
        case dullahan::CT_HAND:
            name = "UI_CURSOR_HAND";
            break;
        case dullahan::CT_IBEAM:
            name = "UI_CURSOR_IBEAM";
            break;
        case dullahan::CT_WAIT:
            name = "UI_CURSOR_WAIT";
            break;
        //case dullahan::CT_HELP:
        case dullahan::CT_ROWRESIZE:
        case dullahan::CT_NORTHRESIZE:
        case dullahan::CT_SOUTHRESIZE:
        case dullahan::CT_NORTHSOUTHRESIZE:
            name = "UI_CURSOR_SIZENS";
            break;
        case dullahan::CT_COLUMNRESIZE:
        case dullahan::CT_EASTRESIZE:
        case dullahan::CT_WESTRESIZE:
        case dullahan::CT_EASTWESTRESIZE:
            name = "UI_CURSOR_SIZEWE";
            break;
        case dullahan::CT_NORTHEASTRESIZE:
        case dullahan::CT_SOUTHWESTRESIZE:
        case dullahan::CT_NORTHEASTSOUTHWESTRESIZE:
            name = "UI_CURSOR_SIZENESW";
            break;
        case dullahan::CT_SOUTHEASTRESIZE:
        case dullahan::CT_NORTHWESTRESIZE:
        case dullahan::CT_NORTHWESTSOUTHEASTRESIZE:
            name = "UI_CURSOR_SIZENWSE";
            break;
        case dullahan::CT_MOVE:
            name = "UI_CURSOR_SIZEALL";
            break;
        //case dullahan::CT_MIDDLEPANNING:
        //case dullahan::CT_EASTPANNING:
        //case dullahan::CT_NORTHPANNING:
        //case dullahan::CT_NORTHEASTPANNING:
        //case dullahan::CT_NORTHWESTPANNING:
        //case dullahan::CT_SOUTHPANNING:
        //case dullahan::CT_SOUTHEASTPANNING:
        //case dullahan::CT_SOUTHWESTPANNING:
        //case dullahan::CT_WESTPANNING:
        //case dullahan::CT_VERTICALTEXT:
        //case dullahan::CT_CELL:
        //case dullahan::CT_CONTEXTMENU:
        case dullahan::CT_ALIAS:
            name = "UI_CURSOR_TOOLMEDIAOPEN";
            break;
        case dullahan::CT_PROGRESS:
            name = "UI_CURSOR_WORKING";
            break;
        case dullahan::CT_COPY:
            name = "UI_CURSOR_ARROWCOPY";
            break;
        case dullahan::CT_NONE:
            name = "UI_CURSOR_NO";
            break;
        case dullahan::CT_NODROP:
        case dullahan::CT_NOTALLOWED:
            name = "UI_CURSOR_NOLOCKED";
            break;
        case dullahan::CT_ZOOMIN:
            name = "UI_CURSOR_TOOLZOOMIN";
            break;
        case dullahan::CT_ZOOMOUT:
            name = "UI_CURSOR_TOOLZOOMOUT";
            break;
        case dullahan::CT_GRAB:
            name = "UI_CURSOR_TOOLGRAB";
            break;
        //case dullahan::CT_GRABING:
        //case dullahan::CT_CUSTOM:

        default:
            LL_WARNS() << "Unknown cursor ID: " << (int)type << LL_ENDL;
            break;
    }

    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "cursor_changed");
    message.setValue("name", name);
    sendMessage(message);
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::authResponse(LLPluginMessage &message)
{
    mAuthOK = message.getValueBoolean("ok");
    if (mAuthOK)
    {
        mAuthUsername = message.getValue("username");
        mAuthPassword = message.getValue("password");
    }
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::receiveMessage(const char* message_string)
{
    //  std::cerr << "MediaPluginCEF::receiveMessage: received message: \"" << message_string << "\"" << std::endl;
    LLPluginMessage message_in;

    if (message_in.parse(message_string) >= 0)
    {
        std::string message_class = message_in.getClass();
        std::string message_name = message_in.getName();
        if (message_class == LLPLUGIN_MESSAGE_CLASS_BASE)
        {
            if (message_name == "init")
            {
                LLPluginMessage message("base", "init_response");
                LLSD versions = LLSD::emptyMap();
                versions[LLPLUGIN_MESSAGE_CLASS_BASE] = LLPLUGIN_MESSAGE_CLASS_BASE_VERSION;
                versions[LLPLUGIN_MESSAGE_CLASS_MEDIA] = LLPLUGIN_MESSAGE_CLASS_MEDIA_VERSION;
                versions[LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER] = LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER_VERSION;
                message.setValueLLSD("versions", versions);

                std::string plugin_version = "CEF plugin 1.1.412";
                message.setValue("plugin_version", plugin_version);
                sendMessage(message);
            }
            else if (message_name == "idle")
            {
                if (mCefInitBlocked)
                {
                    return;
                }
                mCEFLib->update();
#if LL_LINUX
                wolfPumpGlibMainContext();   // [T982] CEF's X11 events, e.g. a paste asking for copied text
#endif

                // [SEARCH RESIZE 2026-11-14] still no frame at the size the viewer asked for: nudge the page zoom for
                // one "idle" (see onPageChangedCallback), then put it back. Repeats every WOLF_RESIZE_NUDGE_MS until
                // the frame comes.
                if (mWolfZoomNudged)
                {
                    mWolfZoomNudged = false;
                    mCEFLib->setPageZoom(mWolfPageZoom);
                }
                else if (mWolfAwaitingSizedPaint && mPixels)
                {
                    const auto now = std::chrono::steady_clock::now();
                    if (now - mWolfSizeAskedAt >= std::chrono::milliseconds(WOLF_RESIZE_NUDGE_MS))
                    {
                        mWolfSizeAskedAt = now;
                        mWolfZoomNudged = true;
                        mCEFLib->setPageZoom(mWolfPageZoom * WOLF_RESIZE_NUDGE_ZOOM);
                    }
                }

#if LL_VOLUME_CATCHER
                mVolumeCatcher.pump();
#endif

                // this seems bad but unless the state changes (it won't until we figure out
                // how to get CEF to tell us if copy/cut/paste is available) then this function
                // will return immediately
                checkEditState();
            }
            else if (message_name == "cleanup")
            {
                if (mCefInitBlocked)
                {
                    mDeleteMe = true;
                    return;
                }
                mCEFLib->requestExit();
            }
            else if (message_name == "force_exit")
            {
                mDeleteMe = true;
            }
            else if (message_name == "shm_added")
            {
                SharedSegmentInfo info;
                info.mAddress = message_in.getValuePointer("address");
                info.mSize = (size_t)message_in.getValueS32("size");
                std::string name = message_in.getValue("name");

                mSharedSegments.insert(SharedSegmentMap::value_type(name, info));

            }
            else if (message_name == "shm_remove")
            {
                std::string name = message_in.getValue("name");

                SharedSegmentMap::iterator iter = mSharedSegments.find(name);
                if (iter != mSharedSegments.end())
                {
                    if (mPixels == iter->second.mAddress)
                    {
                        mPixels = NULL;
                        mTextureSegmentName.clear();
                    }
                    mSharedSegments.erase(iter);
                }
                else
                {
                }

                LLPluginMessage message("base", "shm_remove_response");
                message.setValue("name", name);
                sendMessage(message);
            }
            else
            {
            }
        }
        else if (message_class == LLPLUGIN_MESSAGE_CLASS_MEDIA)
        {
            if (mCefInitBlocked
                && message_name != "init"
                && message_name != "set_user_data_path"
                && message_name != "size_change"
                && message_name != "set_language_code"
                && message_name != "enable_media_plugin_debugging")
            {
                return;
            }
            if (message_name == "init")
            {
                // event callbacks from Dullahan
                mCEFLib->setOnPageChangedCallback(std::bind(&MediaPluginCEF::onPageChangedCallback, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4, std::placeholders::_5));
                mCEFLib->setOnCustomSchemeURLCallback(std::bind(&MediaPluginCEF::onCustomSchemeURLCallback, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
                mCEFLib->setOnConsoleMessageCallback(std::bind(&MediaPluginCEF::onConsoleMessageCallback, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
                mCEFLib->setOnStatusMessageCallback(std::bind(&MediaPluginCEF::onStatusMessageCallback, this, std::placeholders::_1));
                mCEFLib->setOnTitleChangeCallback(std::bind(&MediaPluginCEF::onTitleChangeCallback, this, std::placeholders::_1));
                mCEFLib->setOnTooltipCallback(std::bind(&MediaPluginCEF::onTooltipCallback, this, std::placeholders::_1));
                mCEFLib->setOnLoadStartCallback(std::bind(&MediaPluginCEF::onLoadStartCallback, this));
                mCEFLib->setOnLoadEndCallback(std::bind(&MediaPluginCEF::onLoadEndCallback, this, std::placeholders::_1, std::placeholders::_2));

                // CEF 139 seems to have introduced a loading failure at the login page (only?) I haven't seen it on
                // any other page and it only happens about 1 in 8 times. Without this handler for the error page
                // (red box, error message/code/url) the page load recovers after display a brief built in error.
                // Not ideal but better than stopping altgoether. Will restore this once I discover the error.
                //mCEFLib->setOnLoadErrorCallback(std::bind(&MediaPluginCEF::onLoadError, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
                mCEFLib->setOnAddressChangeCallback(std::bind(&MediaPluginCEF::onAddressChangeCallback, this, std::placeholders::_1));
                mCEFLib->setOnOpenPopupCallback(std::bind(&MediaPluginCEF::onOpenPopupCallback, this, std::placeholders::_1, std::placeholders::_2));
                mCEFLib->setOnHTTPAuthCallback(std::bind(&MediaPluginCEF::onHTTPAuthCallback, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4));
                mCEFLib->setOnFileDialogCallback(std::bind(&MediaPluginCEF::onFileDialog, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4, std::placeholders::_5));
                mCEFLib->setOnCursorChangedCallback(std::bind(&MediaPluginCEF::onCursorChangedCallback, this, std::placeholders::_1));
                mCEFLib->setOnRequestExitCallback(std::bind(&MediaPluginCEF::onRequestExitCallback, this));
                mCEFLib->setOnJSDialogCallback(std::bind(&MediaPluginCEF::onJSDialogCallback, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
                mCEFLib->setOnJSBeforeUnloadCallback(std::bind(&MediaPluginCEF::onJSBeforeUnloadCallback, this));

                dullahan::dullahan_settings settings;
#if LL_WINDOWS
                // As of CEF version 83+, for Windows versions, we need to tell CEF
                // where the host helper process is since this DLL is not in the same
                // dir as the executable that loaded it (SLPlugin.exe). The code in
                // Dullahan that tried to figure out the location automatically uses
                // the location of the exe which isn't helpful so we tell it explicitly.
                std::vector<wchar_t> buffer(MAX_PATH + 1);
                GetCurrentDirectoryW(MAX_PATH, &buffer[0]);
                settings.host_process_path = ll_convert_wide_to_string(&buffer[0]);
#endif
                settings.accept_language_list = mHostLanguage;

                // SL-15560: Product team overruled my change to set the default
                // embedded background color to match the floater background
                // and set it to white
                settings.background_color = 0xffffffff; // white

                settings.root_cache_path = mRootCachePath;
                settings.cookies_enabled = mCookiesEnabled;

#ifndef LL_LINUX
                // configure proxy argument if enabled and valid
                if (mProxyEnabled && mProxyHost.length())
                {
                    std::ostringstream proxy_url;
                    proxy_url << mProxyHost << ":" << mProxyPort;
                    settings.proxy_host_port = proxy_url.str();
                }
#endif
                settings.disable_gpu = mDisableGPU;
#if LL_DARWIN
                settings.disable_network_service = mDisableNetworkService;
                settings.use_mock_keychain = mUseMockKeyChain;
#endif
                // these were added to facilitate loading images directly into a local
                // web page for the prototype 360 project in 2017 - something that is
                // disallowed normally by the browser security model. Now the the source
                // (cubemap) images are stores as JavaScript, we can avoid opening up
                // this security hole (it was only set for the 360 floater but still
                // a concern). Leaving them here, explicitly turn off vs removing
                // entirely from this source file so that others are aware of them
                // in the future.
                settings.disable_web_security = false;
                settings.file_access_from_file_urls = false;

                settings.flash_enabled = mPluginsEnabled;

                // This setting applies to all plugins, not just Flash
                // Regarding, SL-15559 PDF files do not load in CEF v91,
                // it turns out that on Windows, PDF support is treated
                // as a plugin on Windows only so turning all plugins
                // off, disabled built in PDF support.  (Works okay in
                // macOS surprisingly). To mitigrate this, we set the global
                // media enabled flag to whatever the consumer wants and
                // explicitly disable Flash with a different setting (below)
                settings.plugins_enabled = mPluginsEnabled;

                // SL-14897 Disable Flash support in the embedded browser
                settings.flash_enabled = false;

                settings.flip_mouse_y = false;
                settings.flip_pixels_y = true;
                settings.frame_rate = 60;
                settings.force_wave_audio = true;
                settings.initial_height = 1024;
                settings.initial_width = 1024;
                settings.java_enabled = false;
                settings.javascript_enabled = mJavascriptEnabled;
                settings.media_stream_enabled = false; // MAINT-6060 - WebRTC media removed until we can add granularity/query UI

                settings.user_agent_substring = mCEFLib->makeCompatibleUserAgentString(mUserAgentSubtring);
                settings.webgl_enabled = true;
                settings.log_file = mCefLogFile;
                settings.log_verbose = mCefLogVerbose;
                settings.autoplay_without_gesture = true;

                std::vector<std::string> custom_schemes(1, "secondlife");
                mCEFLib->setCustomSchemes(custom_schemes);

                // [W111 VIDEO 2026-11-24] the viewer plays web media sound through its own audio engine (so the video
                // recorder can record it): dullahan hands CEF's audio to us (CefAudioHandler) and CEF plays nothing out
                // itself (dullahan adds --disable-audio-output, so CEF's output streams are fake; the capture taps them
                // before their output - tested on Linux 24 Nov: no sound on the local sink, all of it here). Decided by the viewer
                // in "init" before any browser exists, as dullahan reads audio_to_host only in init(). When off, nothing
                // changes: no audio handler, CEF plays the sound itself and the volume catcher works as before.
                #if defined(WOLF_DULLAHAN_AUDIO_TO_HOST)
                if (wolfAudioThroughViewer())
                {
                    settings.audio_to_host = true;
                    mCEFLib->setOnAudioStreamStartedCallback(std::bind(&MediaPluginCEF::onWolfAudioStreamStarted, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
                    mCEFLib->setOnAudioStreamPacketCallback(std::bind(&MediaPluginCEF::onWolfAudioStreamPacket, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4));
                    mCEFLib->setOnAudioStreamStoppedCallback(std::bind(&MediaPluginCEF::onWolfAudioStreamStopped, this));
                    mCEFLib->setOnAudioStreamErrorCallback(std::bind(&MediaPluginCEF::onWolfAudioStreamError, this, std::placeholders::_1));
                }
                #endif

#if LL_LINUX
                std::string sandbox_err;
                if (!wolfCheckLinuxCefSandbox(sandbox_err))
                {
                    mCefInitBlocked = true;
                    setStatus(STATUS_ERROR);
                    onStatusMessageCallback(sandbox_err);
                    postDebugMessage(sandbox_err);
                    return;
                }
                wolfEnsureLinuxNssRootCerts();
#endif
                bool result = mCEFLib->init(settings);
                if (!result)
                {
                    // if this fails, the media system in viewer will put up a message
                }

                // now we can set page zoom factor
                F32 factor = (F32)message_in.getValueReal("factor");
#if LL_DARWIN
                //temporary fix for SL-10473: issue with displaying checkboxes on Mojave
                factor*=1.001;
#endif
                mCEFLib->setPageZoom(factor);
                mWolfPageZoom = factor;   // [SEARCH RESIZE 2026-11-14] the zoom a resize nudge returns to

                // Plugin gets to decide the texture parameters to use.
                mDepth = 4;
                LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "texture_params");
                message.setValueS32("default_width", 1024);
                message.setValueS32("default_height", 1024);
                message.setValueS32("depth", mDepth);
                message.setValueU32("internalformat", GL_RGB);
                message.setValueU32("format", GL_BGRA);
                message.setValueU32("type", GL_UNSIGNED_BYTE);
                message.setValueBoolean("coords_opengl", true);
                sendMessage(message);
            }
            else if (message_name == "set_user_data_path")
            {
                std::string user_data_path_cache = message_in.getValue("cache_path");
                std::string subfolder = message_in.getValue("username");

                // media plugin doesn't have access to gDirUtilp
                std::string path_separator;
#if LL_WINDOWS
                path_separator = "\\";
#else
                path_separator = "/";
#endif

                mRootCachePath = user_data_path_cache + "cef_cache";

                // Issue #4498 Introduce an additional sub-folder underneath the main cache
                // folder so that each CEF media instance gets its own (as per the CEF API
                // official position). These folders will be removed at startup by Viewer code
                // so that their non-trivial size does not exhaust available disk space. This
                // begs the question - why turn on the cache at all? There are 2 reasons - firstly
                // some of the instances will benefit from per Viewer session caching and will
                // use the injected SL cookie and secondly, it's not clear how having no cache
                // interacts with the multiple simultaneous paradigm we use.
                mRootCachePath += path_separator;
# if LL_WINDOWS
                mRootCachePath += std::to_string(_getpid());
# else
                mRootCachePath += std::to_string(getpid());
# endif


                mCefLogFile = message_in.getValue("cef_log_file");
                mCefLogVerbose = message_in.getValueBoolean("cef_verbose_log");
            }
            else if (message_name == "size_change")
            {
                std::string name = message_in.getValue("name");
                S32 width = message_in.getValueS32("width");
                S32 height = message_in.getValueS32("height");
                S32 texture_width = message_in.getValueS32("texture_width");
                S32 texture_height = message_in.getValueS32("texture_height");

                if (!name.empty())
                {
                    // Find the shared memory region with this name
                    SharedSegmentMap::iterator iter = mSharedSegments.find(name);
                    if (iter != mSharedSegments.end())
                    {
                        mPixels = (unsigned char*)iter->second.mAddress;
                        mWidth = width;
                        mHeight = height;

                        mTextureWidth = texture_width;
                        mTextureHeight = texture_height;

                        if (!mCefInitBlocked)
                        {
                            mCEFLib->setSize(mWidth, mHeight);
                        }

                        // [SEARCH RESIZE 2026-11-14] the new buffer is blank until CEF paints at this size
                        mWolfAwaitingSizedPaint = true;
                        mWolfSizeAskedAt = std::chrono::steady_clock::now();
                    };
                };

                LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "size_change_response");
                message.setValue("name", name);
                message.setValueS32("width", width);
                message.setValueS32("height", height);
                message.setValueS32("texture_width", texture_width);
                message.setValueS32("texture_height", texture_height);
                sendMessage(message);

            }
            else if (message_name == "set_language_code")
            {
                mHostLanguage = message_in.getValue("language");
            }
            else if (message_name == "load_uri")
            {
                std::string uri = message_in.getValue("uri");
                mCEFLib->navigate(uri);
            }
            else if (message_name == "execute_javascript")
            {
                std::string code = message_in.getValue("code");
                mCEFLib->executeJavaScript(code);
            }
            else if (message_name == "set_cookie")
            {
                std::string uri = message_in.getValue("uri");
                std::string name = message_in.getValue("name");
                std::string value = message_in.getValue("value");
                std::string domain = message_in.getValue("domain");
                std::string path = message_in.getValue("path");
                bool httponly = message_in.getValueBoolean("httponly");
                bool secure = message_in.getValueBoolean("secure");
                mCEFLib->setCookie(uri, name, value, domain, path, httponly, secure);
            }
            else if (message_name == "mouse_event")
            {
                std::string event = message_in.getValue("event");

                S32 x = message_in.getValueS32("x");
                S32 y = message_in.getValueS32("y");

                // only even send left mouse button events to the CEF library
                // (partially prompted by crash in macOS CEF when sending right button events)
                // we catch the right click in viewer and display our own context menu anyway
                S32 button = message_in.getValueS32("button");
                dullahan::EMouseButton btn = dullahan::MB_MOUSE_BUTTON_LEFT;

                if (event == "down" && button == 0)
                {
                    mCEFLib->mouseButton(btn, dullahan::ME_MOUSE_DOWN, x, y);
                    mCEFLib->setFocus();

                    std::stringstream str;
                    str << "Mouse down at = " << x << ", " << y;
                    postDebugMessage(str.str());
                }
                else if (event == "up" && button == 0)
                {
                    mCEFLib->mouseButton(btn, dullahan::ME_MOUSE_UP, x, y);

                    std::stringstream str;
                    str << "Mouse up at = " << x << ", " << y;
                    postDebugMessage(str.str());
                }
                else if (event == "double_click")
                {
                    mCEFLib->mouseButton(btn, dullahan::ME_MOUSE_DOUBLE_CLICK, x, y);
                }
                else
                {
                    mCEFLib->mouseMove(x, y);
                }
            }
            else if (message_name == "scroll_event")
            {
                // Mouse coordinates for cef to be able to scroll 'containers'
                S32 x = message_in.getValueS32("x");
                S32 y = message_in.getValueS32("y");

                // Wheel's clicks
                S32 delta_x = message_in.getValueS32("clicks_x");
                S32 delta_y = message_in.getValueS32("clicks_y");
                const int scaling_factor = 40;
                delta_x *= -scaling_factor;
                delta_y *= -scaling_factor;

                mCEFLib->mouseWheel(x, y, delta_x, delta_y);
            }
            else if (message_name == "text_event")
            {
                std::string event = message_in.getValue("event");
                LLSD native_key_data = message_in.getValueLLSD("native_key_data");
                unicodeInput(event, native_key_data);
            }
            else if (message_name == "key_event")
            {
#if LL_DARWIN
                std::string event = message_in.getValue("event");
                LLSD native_key_data = message_in.getValueLLSD("native_key_data");

                dullahan::EKeyEvent key_event = dullahan::KE_KEY_UP;
                if (event == "down")
                {
                    key_event = dullahan::KE_KEY_DOWN;
                }
                else if (event == "repeat")
                {
                    key_event = dullahan::KE_KEY_REPEAT;
                }

                keyEvent(key_event, native_key_data);

//#elif LL_WINDOWS // <FS:ND/> Windows & Linux
#else
                std::string event = message_in.getValue("event");
                LLSD native_key_data = message_in.getValueLLSD("native_key_data");

                // Treat unknown events as key-up for safety.
                dullahan::EKeyEvent key_event = dullahan::KE_KEY_UP;
                if (event == "down")
                {
                    key_event = dullahan::KE_KEY_DOWN;
                }
                else if (event == "repeat")
                {
                    key_event = dullahan::KE_KEY_REPEAT;
                }

                keyEvent(key_event, native_key_data);
#endif
            }
            else if (message_name == "enable_media_plugin_debugging")
            {
                mEnableMediaPluginDebugging = message_in.getValueBoolean("enable");
            }
            if (message_name == "pick_file_response")
            {
                LLSD file_list_llsd = message_in.getValueLLSD("file_list");

                LLSD::array_const_iterator iter = file_list_llsd.beginArray();
                LLSD::array_const_iterator end = file_list_llsd.endArray();
                for (; iter != end; ++iter)
                {
                    mPickedFiles.push_back(((*iter).asString()));
                }
            }
            if (message_name == "auth_response")
            {
                authResponse(message_in);
            }
            if (message_name == "edit_undo")
            {
                mCEFLib->editUndo();
            }
            if (message_name == "edit_redo")
            {
                mCEFLib->editRedo();
            }
            if (message_name == "edit_cut")
            {
                mCEFLib->editCut();
            }
            if (message_name == "edit_copy")
            {
                mCEFLib->editCopy();
            }
            if (message_name == "edit_paste")
            {
                mCEFLib->editPaste();
            }
            if (message_name == "edit_delete")
            {
                mCEFLib->editDelete();
            }
            if (message_name == "edit_select_all")
            {
                mCEFLib->editSelectAll();
            }
            if (message_name == "edit_show_source")
            {
                mCEFLib->viewSource();
            }
        }
        else if (message_class == LLPLUGIN_MESSAGE_CLASS_MEDIA_BROWSER)
        {
            if (mCefInitBlocked)
            {
                return;
            }
            if (message_name == "set_page_zoom_factor")
            {
                F32 factor = (F32)message_in.getValueReal("factor");
#if LL_DARWIN
                //temporary fix for SL-10473: issue with displaying checkboxes on Mojave
                factor*=1.001;
#endif
                mCEFLib->setPageZoom(factor);
                mWolfPageZoom = factor;    // [SEARCH RESIZE 2026-11-14] the zoom a resize nudge returns to
                mWolfZoomNudged = false;   // this zoom replaces a nudge in progress
            }
            if (message_name == "browse_stop")
            {
                mCEFLib->stop();
            }
            else if (message_name == "browse_reload")
            {
                bool ignore_cache = true;
                mCEFLib->reload(ignore_cache);
            }
            else if (message_name == "browse_forward")
            {
                mCEFLib->goForward();
            }
            else if (message_name == "browse_back")
            {
                mCEFLib->goBack();
            }
            else if (message_name == "cookies_enabled")
            {
                mCookiesEnabled = message_in.getValueBoolean("enable");
            }
            else if (message_name == "clear_cookies")
            {
                mCEFLib->deleteAllCookies();
            }
            else if (message_name == "set_user_agent")
            {
                mUserAgentSubtring = message_in.getValue("user_agent");
            }
            else if (message_name == "show_web_inspector")
            {
                mCEFLib->showDevTools();
            }
            else if (message_name == "plugins_enabled")
            {
                mPluginsEnabled = message_in.getValueBoolean("enable");
            }
            else if (message_name == "javascript_enabled")
            {
                mJavascriptEnabled = message_in.getValueBoolean("enable");
            }
            else if (message_name == "gpu_disabled")
            {
                mDisableGPU = message_in.getValueBoolean("disable");
            }
            else if (message_name == "proxy_setup")
            {
                mProxyEnabled = message_in.getValueBoolean("enable");
                mProxyHost = message_in.getValue("host");
                mProxyPort = message_in.getValueS32("port");
            }
            else if (message_name == "web_security_disabled")
            {
                mDisableWebSecurity = message_in.getValueBoolean("disabled");
            }
            else if (message_name == "file_access_from_file_urls")
            {
                mFileAccessFromFileUrls = message_in.getValueBoolean("enabled");
            }
        }
        else if (message_class == LLPLUGIN_MESSAGE_CLASS_MEDIA_TIME)
        {
            if (message_name == "set_volume")
            {
                F32 volume = (F32)message_in.getValueReal("volume");
                mCurVolume = volume;
                setVolume();
            }
        }
        else
        {
        };
    }
}

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::keyEvent(dullahan::EKeyEvent key_event, LLSD native_key_data = LLSD::emptyMap())
{
#if LL_DARWIN
    U32 event_modifiers = native_key_data["event_modifiers"].asInteger();
    U32 event_keycode = native_key_data["event_keycode"].asInteger();
    U32 event_chars = native_key_data["event_chars"].asInteger();
    U32 event_umodchars = native_key_data["event_umodchars"].asInteger();
    bool event_isrepeat = native_key_data["event_isrepeat"].asBoolean();

    // adding new code below in unicodeInput means we don't send ascii chars
    // here too or we get double key presses on a mac.
    bool esc_key = (event_umodchars == 27);
    bool tab_key_up = (event_umodchars == 9) && (key_event == dullahan::EKeyEvent::KE_KEY_UP);
    if ((esc_key || ((unsigned char)event_chars < 0x10 || (unsigned char)event_chars >= 0x7f )) && !tab_key_up)
    {
        mCEFLib->nativeKeyboardEventOSX(key_event, event_modifiers,
                                        event_keycode, event_chars,
                                        event_umodchars, event_isrepeat);
    }
#elif LL_WINDOWS
    U32 msg = ll_U32_from_sd(native_key_data["msg"]);
    U32 wparam = ll_U32_from_sd(native_key_data["w_param"]);
    U64 lparam = ll_U32_from_sd(native_key_data["l_param"]);

    mCEFLib->nativeKeyboardEventWin(msg, wparam, lparam);
#endif

// <FS:ND> Keyboard handling for Linux.
#if LL_LINUX

    uint32_t native_virtual_key = (uint32_t)(native_key_data["virtual_key"].asInteger());       // this is actually the SDL event.key.keysym.sym;
    uint32_t native_virtual_key_win = (uint32_t)(native_key_data["virtual_key_win"].asInteger());
    uint32_t native_modifiers = (uint32_t)(native_key_data["modifiers"].asInteger());

    // only for non-printable keysyms, the actual text input is done in unicodeInput() below
    if (native_virtual_key <= 0x1b || native_virtual_key >= 0x7f)
    {
        // set keypad flag, not sure if this even does anything
        bool keypad = false;
        if (native_virtual_key_win >= 0x60 && native_virtual_key_win <= 0x6f)
        {
            keypad = true;
        }

        mCEFLib->nativeKeyboardEventSDL2(key_event, native_virtual_key_win, native_modifiers, keypad);
    }

#endif // LL_LINUX
// </FS:ND>
};

void MediaPluginCEF::unicodeInput(std::string event, LLSD native_key_data = LLSD::emptyMap())
{
#if LL_DARWIN
    // i didn't think this code was needed for macOS but without it, the IME
    // input in japanese (and likely others too) doesn't work correctly.
    // see maint-7654
    U32 event_modifiers = native_key_data["event_modifiers"].asInteger();
    U32 event_keycode = native_key_data["event_keycode"].asInteger();
    U32 event_chars = native_key_data["event_chars"].asInteger();
    U32 event_umodchars = native_key_data["event_umodchars"].asInteger();
    bool event_isrepeat = native_key_data["event_isrepeat"].asBoolean();

    dullahan::EKeyEvent key_event = dullahan::KE_KEY_UP;
    if (event == "down")
    {
        key_event = dullahan::KE_KEY_DOWN;
    }

    mCEFLib->nativeKeyboardEventOSX(key_event, event_modifiers,
                                    event_keycode, event_chars,
                                    event_umodchars, event_isrepeat);
#elif LL_WINDOWS
    event = ""; // not needed here but prevents unused var warning as error
    U32 msg = ll_U32_from_sd(native_key_data["msg"]);
    U32 wparam = ll_U32_from_sd(native_key_data["w_param"]);
    U64 lparam = ll_U32_from_sd(native_key_data["l_param"]);
    mCEFLib->nativeKeyboardEventWin(msg, wparam, lparam);
#endif

#if LL_LINUX

    uint32_t native_scan_code = (uint32_t)(native_key_data["sdl_sym"].asInteger());
    uint32_t native_virtual_key = (uint32_t)(native_key_data["virtual_key"].asInteger());
    uint32_t native_modifiers = (uint32_t)(native_key_data["modifiers"].asInteger());

    mCEFLib->nativeKeyboardEvent(dullahan::KE_KEY_DOWN, native_scan_code, native_virtual_key, native_modifiers);

#endif // LL_LINUX
};

////////////////////////////////////////////////////////////////////////////////
//
void MediaPluginCEF::checkEditState()
{
    bool can_undo = mCEFLib->editCanUndo();
    bool can_redo = mCEFLib->editCanRedo();
    bool can_cut = mCEFLib->editCanCut();
    bool can_copy = mCEFLib->editCanCopy();
    bool can_paste = mCEFLib->editCanPaste();
    bool can_delete = mCEFLib->editCanDelete();
    bool can_select_all = mCEFLib->editCanSelectAll();

    if ((can_undo != mCanUndo) || (can_redo != mCanRedo) || (can_cut != mCanCut) || (can_copy != mCanCopy)
        || (can_paste != mCanPaste) || (can_delete != mCanDelete) || (can_select_all != mCanSelectAll))
    {
        LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "edit_state");

        if (can_undo != mCanUndo)
        {
            mCanUndo = can_undo;
            message.setValueBoolean("undo", can_undo);
        }

        if (can_redo != mCanRedo)
        {
            mCanRedo = can_redo;
            message.setValueBoolean("redo", can_redo);
        }

        if (can_cut != mCanCut)
        {
            mCanCut = can_cut;
            message.setValueBoolean("cut", can_cut);
        }

        if (can_copy != mCanCopy)
        {
            mCanCopy = can_copy;
            message.setValueBoolean("copy", can_copy);
        }

        if (can_paste != mCanPaste)
        {
            mCanPaste = can_paste;
            message.setValueBoolean("paste", can_paste);
        }

        if (can_delete != mCanDelete)
        {
            mCanDelete = can_delete;
            message.setValueBoolean("delete", can_delete);
        }

        if (can_select_all != mCanSelectAll)
        {
            mCanSelectAll = can_select_all;
            message.setValueBoolean("select_all", can_select_all);
        }

        sendMessage(message);
    }
}

////////////////////////////////////////////////////////////////////////////////
// [W111 VIDEO 2026-11-24] dullahan audio_to_host callbacks (only set when wolfAudioThroughViewer()).
// Threads (CEF's include/cef_audio_handler.h): started - a browser audio capture thread; packet - the audio stream
// thread; stopped - the UI thread (here: inside mCEFLib->update()); error - the UI or the audio stream thread.
// wolfAudioPush is non-blocking and may be called from any thread (MediaPluginBase).
void MediaPluginCEF::onWolfAudioStreamStarted(int channels, int sample_rate, int frames_per_buffer)
{
    // CEF fills the parameters before asking us (AlloyBrowserHostImpl::StartAudioCapturer: stereo, the CD sample rate,
    // 1024 frames) and dullahan keeps them (dullahan_browser_client.cpp GetAudioParameters) - pass on what was used
    wolfAudioFormat(channels, sample_rate);
}

void MediaPluginCEF::onWolfAudioStreamPacket(const float** data, int channels, int frames, int64_t pts_ms)
{
    if (!data || channels <= 0 || frames <= 0)
    {
        return;
    }

    // CEF gives one array of 32 bit floats per channel (CefAudioCapturer::Capture in CEF's
    // libcef/browser/audio_capturer.cc passes media::AudioBus::channel(c)); wolfAudioPush takes interleaved frames
    const size_t chans = (size_t)channels;
    const size_t count = (size_t)frames * chans;
    if (mWolfAudioInterleaved.size() < count)
    {
        mWolfAudioInterleaved.resize(count);
    }
    float* out = mWolfAudioInterleaved.data();
    for (size_t c = 0; c < chans; ++c)
    {
        const float* in = data[c];
        for (size_t i = 0; i < (size_t)frames; ++i)
        {
            out[i * chans + c] = in[i];
        }
    }
    wolfAudioPush(out, (size_t)frames);
}

void MediaPluginCEF::onWolfAudioStreamStopped()
{
    // CEF stops a stream 2 s after the page goes quiet (kRecentlyAudibleTimeout in CEF's
    // libcef/browser/alloy/alloy_browser_host_impl.cc) - those 2 s are still captured and pushed (silence), so dropping
    // what the viewer has queued loses no sound - or when the browser closes
    wolfAudioFlush();
}

void MediaPluginCEF::onWolfAudioStreamError(const std::string message)
{
    // CEF stops the stream after an error (cef_audio_handler.h OnAudioStreamError)
    wolfAudioFlush();
}

void MediaPluginCEF::setVolume()
{
    // [W111 VIDEO 2026-11-24] with the sound through the viewer, the viewer applies the media volume to the sound it
    // plays and the plugin must not apply "set_volume" itself (MediaPluginBase::wolfAudioThroughViewer contract). CEF
    // plays nothing locally then anyway (dullahan's audio_to_host adds --disable-audio-output), so the volume catcher
    // (Windows: waveOutSetVolume for this process) is left alone instead of scaling a silent output.
    if (wolfAudioThroughViewer())
    {
        return;
    }
#if LL_VOLUME_CATCHER
    mVolumeCatcher.setVolume(mCurVolume);
#endif
}

////////////////////////////////////////////////////////////////////////////////
//
bool MediaPluginCEF::init()
{
    LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, "name_text");
    message.setValue("name", "CEF Plugin");
    sendMessage(message);

    return true;
};

////////////////////////////////////////////////////////////////////////////////
//
int init_media_plugin(LLPluginInstance::sendMessageFunction host_send_func,
    void* host_user_data,
    LLPluginInstance::sendMessageFunction *plugin_send_func,
    void **plugin_user_data)
{
    MediaPluginCEF* self = new MediaPluginCEF(host_send_func, host_user_data);
    *plugin_send_func = MediaPluginCEF::staticReceiveMessage;
    *plugin_user_data = (void*)self;

    return 0;
}
