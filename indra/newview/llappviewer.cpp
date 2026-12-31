/**
 * @file llappviewer.cpp
 * @brief The LLAppViewer class definitions
 *
 * $LicenseInfo:firstyear=2007&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2012, Linden Research, Inc.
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

#include "wolfcrashreport.h"   // [CRASH REPORTS 2026-10-28/]
#include <atomic>              // [T943 2026-11-20] wolfExitProgramFilesMissing
#include <chrono>
#include <thread>              // [/T943]
#include <cstdio>              // [T1063 QUIT WATCHDOG 2026-11-25] fileno/_fileno, snprintf
#include <cstdlib>             // [T1063] _exit (MSVC declares it in stdlib.h; unistd.h elsewhere)
#include <cstring>             // [T1063] strlen
#if LL_WINDOWS
#include <io.h>                // [T1063] _write
#else
#include <unistd.h>            // [T1063] write
#endif
#include "wolfmemorylog.h"     // [W106 MEMLOG 2026-11-13/] WolfMemoryLog::anotherCopyStillOpen, defined here
#include "wolfsuitcase.h"   // [SUITCASE 2026-10-10/] landmarks into My Suitcase on a hypergrid trip
#include "wolfinvisible.h"  // <WolfViewer 2026-10-11/> Invisible Mode: tell each Wolf region
#include "wolfviewerkey.h"  // [COPYBOT EXEMPT 2026-10-19/] the per-login key for the regions' copybot guard
#include "wolfrecordprivacy.h"  // [RECORDING PRIVACY 2026-11-25/] ticket 1060: people who asked not to be in videos
#include "wolfimsync.h"         // [WOLF IM SYNC 2026-12-14/] V26.5 encrypted 14-day IM history sync across devices
#include "wolffloaterdob.h"  // [DOB IN THE VIEWER 2026-10-26/] ask for a date of birth after login when the account has none
#include "wolffloatergreedy.h"  // [GREEDY WINDOW 2026-11-10/] the Greedy table link
#include "wolffloaterexperiences.h"  // [WolfViewer 2026-10-14/] Experiences: auto-open after a new account's login, arrival notice
#include "llappviewer.h"
#include "wolfsplash.h"   // [WOLF SPLASH 2026-10-21/]

// Viewer includes
#include "llversioninfo.h"
#include "llfeaturemanager.h"
#include "lluictrlfactory.h"
#include "lltexteditor.h"
#include "llenvironment.h"
#include "llerrorcontrol.h"
#include "lleventtimer.h"
#include "llfile.h"
#include "llviewertexturelist.h"
#include "llgroupmgr.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "llagentlanguage.h"
#include "llagentui.h"
#include "llagentwearables.h"
#include "llimage.h" // <FS:Beq/> [FIRE-36494] Image allocation failure telemetry
#include "lldirpicker.h"
#include "llfloaterimcontainer.h"
#include "llimprocessing.h"
#include "llwindow.h"
#include "llviewerstats.h"
#include "llviewerstatsrecorder.h"
#include "llkeyconflict.h" // for legacy keybinding support, remove later
#include "llmarketplacefunctions.h"
#include "llmarketplacenotifications.h"
#include "llmd5.h"
#include "llmeshrepository.h"
#include "llpumpio.h"
#include "llmimetypes.h"
#include "llslurl.h"
#include "llstartup.h"
#include "llfocusmgr.h"
#include "llurlfloaterdispatchhandler.h"
#include "llviewerjoystick.h"
#include "llcalc.h"
#include "llconversationlog.h"
#if LL_WINDOWS
#include "lldxhardware.h"
#endif
#include "lltexturestats.h"
#include "lltrace.h"
#include "lltracethreadrecorder.h"
#include "llviewerwindow.h"
#include "fswolfwater.h" // <FS:WolfViewer> wolfwater prim surfaces
#include "wolfdryvolumes.h"   // [WOLF SEA TUNNEL 2026-10-28/] wolfdry prims: air under the sea
#include "wolfterraingrass.h"
#include "wolfterraintrees.h"
#include "wolfterrainpaint.h"
#include "wolfupdate.h"         // <WolfViewer 2026-10-02/> WolfUpdate::shutdown
#include "wolfvrstream.h"       // [VR PIPE 2026-11-03/] WolfVRStream::shutdown, [VR STAGES 2026-11-04/] headsetInVR
#include "wolfvrscreen.h"       // [VR STEREO 2026-11-04/] WolfVRScreen::displayFrame
#include "wolfvkbridge.h"       // [VULKAN BACKEND 2026-11-08/] WolfRenderBackend decision, About lines, report fields
#include "wolfaimode.h"         // [AI MODE 2026-11-05/]
#include "wolfvraudio.h"        // [VR AUDIO 2026-11-04/] WolfVRAudio::shutdown
#include "wolfrecorder.h"       // [W111 VIDEO 2026-11-24/] WolfRecorder::shutdown
#include "wolfmachinima.h"      // WolfMachinima::shutdown, camera switcher & Auto-Director
#include "wolfdjaudio.h"        // [WOLF DJ 2026-10-04/] WolfDJMixer::shutdown
#include "wolffloaterdj.h"      // [WOLF DJ 2026-10-04/] wolfdj_on_app_quit
#include "wolfdjplayer.h"       // [WOLF DJ 2026-10-04/] WolfDJPlayer::shutdown
#include "wolfai.h"   // [AI CREDITS 2026-09-11] availability + balance   // [TERRAIN PAINT 2026-09-10]
#include "wolfnaturalwater.h" // <WolfViewer> streams and pools from the heightmap
#include "wolfobjectsweep.h" // [FAR DRAW PERF 2026-11-14/] the shared object pass
#include "wolfwaterfield.h" // <WolfViewer> water depth / exposure fields for the water shader
#include "wolfsunterrain.h" // [T871 SUN BEHIND TERRAIN 2026-11-15/] the sun's glint behind hills
#include "wolfboatrock.h" // <WolfViewer> client-side buoyancy for boats
#include "wolfflight.h"   // <WolfViewer 2026-10-06/> Flight Mode
#include "wolfgame.h"     // [WOLF GAME 2026-10-09/] Wolf Roleplay
#include "wolfspeed.h"    // [WOLFSPEED 2026-10-17/] Xenon's WolfSpeed
#include "wolfnpc.h"      // [WOLFNPC 2026-10-24/] the region link for the WolfNPC window and its credits pushes
#include "wolfdrive.h"    // <WolfViewer 2026-10-09/> driving: wheel / pedals, dashboard
#include "wolfhelm.h"     // <WolfViewer 2026-10-28/> the Captain's Helm (sailing ships)
#include "wolftraincab.h" // [TRAIN CAB 2026-11-13] the Train Cab (Wolf Rail)
#include "wolfskis.h"     // [SKIS 2026-11-06/] skis and snowboards
#include "wolfair.h"      // <WolfViewer 2026-11-01/> Wolf Air (warplanes: the dogfight band, the kill feed)
#include "wolffarground.h"   // <WolfViewer 2026-10-07/> map tiles for regions not connected
#include "wolffarproxy.h"    // [W107 FAR HLOD 2026-11-14/] the regions' far proxy models
#include "wolfbirds.h"       // [BIRDS 2026-11-02/] ticket 445
#include "wolfsealife.h"     // [SEA LIFE 2026-11-03/] ticket 499
#include "wolfkraken.h"      // [KRAKEN 2026-11-17/] ticket 823
#include "wolfplanesound.h"  // [PLANE SOUND 2026-11-15/] ticket 865
#include "wolfundersea.h"   // [UNDERSEA 2026-11-09/] ticket 652
#include "wolfswimbubbles.h" // [SWIM BUBBLES 2026-11-02/] ticket 346
#include "wolfleaves.h"      // [FALLING LEAVES 2026-11-10/] ticket 718
#include "wolfweatherprops.h" // [WEATHER PROPS 2026-11-13/] ticket 847
#include "wolfregiongroups.h" // [REGION GROUPS 2026-12-16/] ticket 1384
#include "wolfnaturesounds.h" // [NATURE SOUNDS 2026-11-03/] ticket 475
#include "wolffarterrain.h"   // <WolfViewer 2026-10-08/> elevation tiles beyond the terrain received
#include "wolfobjectprops.h" // <WolfViewer> shared object name/description harvester
#include "wolfbuilder.h"     // [WOLF BUILDER 2026-10-13/] floating object names
#include "wolfspeech.h" // <WolfViewer> dictation + read aloud (Wolf Territories only)
#include "wolfvoicemessage.h"   // [VOICE MESSAGES 2026-11-10/]
#include "wolfscreenshare.h"
#include "wolfweather.h" // <WolfViewer> rain and snow // <WolfViewer> share focus/zoom follow-up
#include "wolffx.h"   // <WolfViewer 2026-10-10/>
#include "wolfspanscreens.h"   // <WolfViewer 2026-10-10/>
#include "wolfaurora.h"
#include "wolfstarfold.h"   // [STARFOLD 2026-11-24/] WolfStarfold::idle   // <WolfViewer 2026-10-15/> WolfForceAurora: WolfAurora::idle
#include "wolfswim.h"    // [WOLF SWIM 2026-10-20/] WolfSwim::beforeAgentUpdate
#include "wolfadaptivedrawdistance.h"   // [ADAPTIVE DRAW DISTANCE 2026-11-18/] idle, userDrawDistance
#include "llviewerdisplay.h"
#include "llviewermedia.h"
#include "llviewerparcelaskplay.h"
#include "llviewerparcelmedia.h"
#include "llviewershadermgr.h"
#include "llviewermediafocus.h"
#include "llviewermessage.h"
#include "llviewerobjectlist.h"
#include "llworldmap.h"
#include "llmutelist.h"
#include "llviewerhelp.h"
#include "lluicolortable.h"
#include "llurldispatcher.h"
#include "llurlhistory.h"
#include "llrender.h"
#include "llteleporthistory.h"
#include "lltoast.h"
#include "llsdutil_math.h"
#include "lllocationhistory.h"
#include "llfasttimerview.h"
#include "llvector4a.h"
#include "llviewermenufile.h"
#include "llvoicechannel.h"
#include "llvoavatarself.h"
#include "llurlmatch.h"
#include "lltextutil.h"
#include "lllogininstance.h"
#include "llvvmquery.h"

#if LL_VELOPACK
#include "llvelopack.h"
#endif
#include "llprogressview.h"
#include "llvocache.h"
#include "lldiskcache.h"
#include "llvopartgroup.h"
// [SL:KB] - Patch: Appearance-Misc | Checked: 2013-02-12 (Catznip-3.4)
#include "llappearancemgr.h"
// [/SL:KB]
// [RLVa:KB] - Checked: 2010-05-03 (RLVa-1.2.0g)
#include "rlvactions.h"
#include "rlvhandler.h"
// [/RLVa:KB]

#include "llweb.h"
// <FS:Ansariel> [FS communication UI]
#include "fsfloatervoicecontrols.h"
// </FS:Ansariel> [FS communication UI]
// [SL:KB] - Patch: Build-ScriptRecover | Checked: 2011-11-24 (Catznip-3.2.0)
#include "llfloaterscriptrecover.h"
// [/SL:KB]

#include "llfloaternotificationstabbed.h"   // <FS:SimonLsAlt/> FIRE-35118 - Add idle() processing to delete notifications

#include "llspellcheck.h"
#include "llscenemonitor.h"
#include "llavatarrenderinfoaccountant.h"
#include "lllocalbitmaps.h"
#include "llperfstats.h"
#include "llgltfmateriallist.h"

// Linden library includes
#include "llavatarnamecache.h"
#include "lldiriterator.h"
#include "llexperiencecache.h"
#include "llimagej2c.h"
#include "llmemory.h"
#include "llprimitive.h"
#include "llurlaction.h"
#include "llurlentry.h"
#include "llvolumemgr.h"
#include "llxfermanager.h"
#include "llphysicsextensions.h"

#include "llnotificationmanager.h"
#include "llnotifications.h"
#include "llnotificationsutil.h"

#include "sanitycheck.h"
#include "llleap.h"
#include "stringize.h"
#include "llcoros.h"
#include "llexception.h"
#include "cef/dullahan_version.h"
#if !LL_LINUX
#include "vlc/libvlc_version.h"
#endif // LL_LINUX

#if LL_DARWIN
#include "llwindowmacosx.h"
#endif

// Third party library includes
#include <boost/bind.hpp>
#include <boost/algorithm/string.hpp>
#include <boost/regex.hpp>
#include <boost/throw_exception.hpp>
#include <chrono>

#if LL_WINDOWS
#   include <share.h> // For _SH_DENYWR in processMarkerFiles
#else
#   include <sys/file.h> // For processMarkerFiles
#endif

#include "llapr.h"
#include <boost/lexical_cast.hpp>

#include "llviewerinput.h"
#include "lllfsthread.h"
#include "llworkerthread.h"
#include "lltexturecache.h"
#include "lltexturefetch.h"
#include "llimageworker.h"
#include "llevents.h"

// The files below handle dependencies from cleanup.
#include "llkeyframemotion.h"
#include "llworldmap.h"
#include "llhudmanager.h"
#include "lltoolmgr.h"
#include "llassetstorage.h"
#include "llpolymesh.h"
#include "llproxy.h"
#include "llcachename.h"
#include "llaudioengine.h"
#include "llstreamingaudio.h"
#include "llviewermenu.h"
#include "llselectmgr.h"
#include "lltrans.h"
#include "lltransutil.h"
#include "lltracker.h"
#include "llviewerparcelmgr.h"
#include "llworldmapview.h"
#include "llpostprocess.h"

#include "lldebugview.h"
#include "llconsole.h"
#include "llcontainerview.h"
#include "lltooltip.h"

#include "llsdutil.h"
#include "llsdserialize.h"

#include "llworld.h"
#include "llhudeffecttrail.h"
#include "llslurl.h"
#include "llurlregistry.h"
#include "llwatchdog.h"

// Included so that constants/settings might be initialized
// in save_settings_to_globals()
#include "llbutton.h"
#include "llstatusbar.h"
#include "llsurface.h"
#include "llvosky.h"
#include "llvotree.h"
#include "llvoavatar.h"
#include "llfolderview.h"
#include "llagentpilot.h"
#include "llvovolume.h"
#include "llflexibleobject.h"
#include "llvosurfacepatch.h"
#include "llviewerfloaterreg.h"
#include "llcommandlineparser.h"
#include "llfloatermemleak.h"
#include "llfloaterreg.h"
#include "llfloatersimplesnapshot.h"
#include "llfloatersnapshot.h"
#include "llfloaterflickr.h"
#include "fsfloaterprimfeed.h" // <FS:Beq/> Primfeed Floater
#include "llsidepanelinventory.h"

// includes for idle() idleShutdown()
#include "llviewercontrol.h"
#include "lleventnotifier.h"
#include "llcallbacklist.h"
#include "lldeferredsounds.h"
#include "pipeline.h"
#include "llgesturemgr.h"
#include "llsky.h"
#include "llvlcomposition.h"
#include "llvlmanager.h"
#include "llviewercamera.h"
#include "lldrawpoolbump.h"
#include "llvieweraudio.h"
#include "llimview.h"
#include "llviewerthrottle.h"
#include "llparcel.h"
#include "llavatariconctrl.h"
#include "llgroupiconctrl.h"
#include "llviewerassetstats.h"
#include "gltfscenemanager.h"

#include "workqueue.h"
using namespace LL;

// Include for security api initialization
#include "llsecapi.h"
#include "wolfsecretstore.h"
#include "llmachineid.h"
#include "llcleanup.h"

#include "llcoproceduremanager.h"
#include "llviewereventrecorder.h"

#include "growlmanager.h"
#include "fsavatarrenderpersistence.h"

// *FIX: These extern globals should be cleaned up.
// The globals either represent state/config/resource-storage of either
// this app, or another 'component' of the viewer. App globals should be
// moved into the app class, where as the other globals should be
// moved out of here.
// If a global symbol reference seems valid, it will be included
// via header files above.

//----------------------------------------------------------------------------
// llviewernetwork.h
#include "llviewernetwork.h"
// define a self-registering event API object
#include "llappviewerlistener.h"

#include "nd/ndoctreelog.h" // <FS:ND/> Octree operation logging.
#include "nd/ndetw.h" // <FS:ND/> Windows Event Tracing, does nothing on OSX/Linux.
#include "nd/ndlogthrottle.h"

#include "aoengine.h"
#include "fsradar.h"
#include "fsassetblacklist.h"
#include "bugsplatattributes.h"

#if LL_LINUX && LL_GTK
#include "glib.h"
#endif // (LL_LINUX) && LL_GTK

#ifdef LL_DISCORD
#define DISCORDPP_IMPLEMENTATION
#include <discordpp.h>
static std::shared_ptr<discordpp::Client> gDiscordClient;
static uint64_t gDiscordTimestampsStart;
static std::string gDiscordActivityDetails;
static int32_t gDiscordPartyCurrentSize;
static int32_t gDiscordPartyMaxSize;
#endif

const char* const CRASH_SETTINGS_FILE = "settings_crash_behavior.xml"; // <FS:ND/> We need this filename defined here.

static LLAppViewerListener sAppViewerListener(LLAppViewer::instance);

////// Windows-specific includes to the bottom - nasty defines in these pollute the preprocessor
//
//----------------------------------------------------------------------------
// viewer.cpp - these are only used in viewer, should be easily moved.

#if LL_DARWIN
extern void init_apple_menu(const char* product);
#endif // LL_DARWIN

extern bool gRandomizeFramerate;
extern bool gPeriodicSlowFrame;
extern bool gDebugGL;

#if LL_DARWIN
extern bool gHiDPISupport;
#endif

////////////////////////////////////////////////////////////
// All from the last globals push...

F32 gSimLastTime; // Used in LLAppViewer::init and send_viewer_stats()
F32 gSimFrames;

bool gShowObjectUpdates = false;
bool gUseQuickTime = true;

eLastExecEvent gLastExecEvent = LAST_EXEC_NORMAL;
S32 gLastExecDuration = -1; // (<0 indicates unknown)
LLUUID gLastAgentSessionId;

#if LL_WINDOWS
#   define LL_PLATFORM_KEY "win"
#elif LL_DARWIN
#   define LL_PLATFORM_KEY "mac"
#elif LL_LINUX
#   define LL_PLATFORM_KEY "lnx"
#else
#   error "Unknown Platform"
#endif
const char* gPlatform = LL_PLATFORM_KEY;

LLSD gDebugInfo;

U32 gFrameCount = 0;
U32 gForegroundFrameCount = 0; // number of frames that app window was in foreground
LLPumpIO* gServicePump = NULL;

U64MicrosecondsImplicit gFrameTime = 0;
F32SecondsImplicit gFrameTimeSeconds = 0.f;
F32SecondsImplicit gFrameIntervalSeconds = 0.f;
F32 gFPSClamped = 10.f;                     // Pretend we start at target rate.
F32 gFrameDTClamped = 0.f;                  // Time between adjacent checks to network for packets
U64MicrosecondsImplicit gStartTime = 0; // gStartTime is "private", used only to calculate gFrameTimeSeconds

LLTimer gRenderStartTime;
LLFrameTimer gForegroundTime;
LLFrameTimer gLoggedInTime;
LLTimer gLogoutTimer;
static const F32 LOGOUT_REQUEST_TIME = 6.f;  // this will be cut short by the LogoutReply msg.
F32 gLogoutMaxTime = LOGOUT_REQUEST_TIME;


S32 gPendingMetricsUploads = 0;

// Used to restore texture state after a mode switch
LLFrameTimer gRestoreGLTimer;
bool gRestoreGL = false;
bool gUseWireframe = false;

U64Bytes gMemoryAllocated(0); // updated in display_stats() in llviewerdisplay.cpp

std::string gLastVersionChannel;

LLVector3 gWindVec(3.0, 3.0, 0.0);
LLVector3 gRelativeWindVec(0.0, 0.0, 0.0);

bool gRandomizeFramerate = false;
bool gPeriodicSlowFrame = false;

bool gCrashOnStartup = false;
bool gLogoutInProgress = false;

bool gSimulateMemLeak = false;
bool gDoDisconnect = false;

// We don't want anyone, especially threads working on the graphics pipeline,
// to have to block due to this WorkQueue being full.
WorkQueue gMainloopWork("mainloop", 1024*1024);

////////////////////////////////////////////////////////////
// Internal globals... that should be removed.

// Like LLLogChat::cleanFileName() and LLDir::getScrubbedFileName() but replaces spaces also.
std::string SafeFileName(std::string filename)
{
    std::string invalidChars = "\"\'\\/?*:.<>| ";
    auto position = filename.find_first_of(invalidChars);
    while (position != filename.npos)
    {
        filename[position] = '_';
        position = filename.find_first_of(invalidChars, position);
    }
    return filename;
}
// TODO: Readd SAFE_FILE_NAME_PREFIX stuff after FmodEx merge.... <FS:CR>
// contruct unique filename prefix so we only report crashes for US and not other viewers.
//const std::string SAFE_FILE_NAME_PREFIX(SafeFileName(llformat("%s %d.%d.%d.%d",
//                                                            LL_CHANNEL,
//                                                            LL_VERSION_MAJOR,
//                                                            LL_VERSION_MINOR,
//                                                            LL_VERSION_PATCH,
//                                                            LL_VERSION_BUILD )));
const std::string SAFE_FILE_NAME_PREFIX(SafeFileName(APP_NAME));
static std::string gArgs;
const int MAX_MARKER_LENGTH = 1024;
const std::string MARKER_FILE_NAME(SAFE_FILE_NAME_PREFIX + ".exec_marker"); //FS orig modified LL
const std::string START_MARKER_FILE_NAME(SAFE_FILE_NAME_PREFIX + ".start_marker"); //FS new modified LL new
const std::string ERROR_MARKER_FILE_NAME(SAFE_FILE_NAME_PREFIX + ".error_marker"); //FS orig modified LL
const std::string LOGOUT_MARKER_FILE_NAME(SAFE_FILE_NAME_PREFIX + ".logout_marker"); //FS orig modified LL
const std::string WATCHDOG_MARKER_FILE_NAME("SecondLife.watchdog_marker");
static std::string gLaunchFileOnQuit;

//----------------------------------------------------------------------------

// List of entries from strings.xml to always replace
static std::set<std::string> default_trans_args;
void init_default_trans_args()
{
    default_trans_args.insert("SECOND_LIFE"); // World
    default_trans_args.insert("APP_NAME");
    default_trans_args.insert("CAPITALIZED_APP_NAME");
    default_trans_args.insert("CURRENT_GRID"); //<FS:AW make CURRENT_GRID a default substitution>
    default_trans_args.insert("SECOND_LIFE_GRID");
    default_trans_args.insert("SUPPORT_SITE");
    // This URL shows up in a surprising number of places in various skin
    // files. We really only want to have to maintain a single copy of it.
    default_trans_args.insert("create_account_url");
    default_trans_args.insert("DOWNLOAD_URL"); //<FS:CR> Viewer download url
    default_trans_args.insert("VIEWER_GENERATION"); // <FS:Ansariel> Viewer generation (major version number)
    default_trans_args.insert("SHORT_VIEWER_GENERATION"); // <FS:Ansariel> Viewer generation (major version number)
    default_trans_args.insert("APP_NAME_ABBR"); // <FS:Ansariel> Appreviated application title
}

std::string gWindowTitle;

struct SettingsFile : public LLInitParam::Block<SettingsFile>
{
    Mandatory<std::string>  name;
    Optional<std::string>   file_name;
    Optional<bool>          required,
                            persistent;
    Optional<std::string>   file_name_setting;

    SettingsFile()
    :   name("name"),
        file_name("file_name"),
        required("required", false),
        persistent("persistent", true),
        file_name_setting("file_name_setting")
    {}
};

struct SettingsGroup : public LLInitParam::Block<SettingsGroup>
{
    Mandatory<std::string>  name;
    Mandatory<S32>          path_index;
    Multiple<SettingsFile>  files;

    SettingsGroup()
    :   name("name"),
        path_index("path_index"),
        files("file")
    {}
};

struct SettingsFiles : public LLInitParam::Block<SettingsFiles>
{
    Multiple<SettingsGroup> groups;

    SettingsFiles()
    : groups("group")
    {}
};


//----------------------------------------------------------------------------
// Metrics logging control constants
//----------------------------------------------------------------------------
static const F32 METRICS_INTERVAL_DEFAULT = 600.0;
static const F32 METRICS_INTERVAL_QA = 30.0;
static F32 app_metrics_interval = METRICS_INTERVAL_DEFAULT;
static bool app_metrics_qa_mode = false;

void idle_afk_check()
{
    // Don't check AFK status during startup states
    if (LLStartUp::getStartupState() < STATE_STARTED)
    {
        return;
    }

    // check idle timers
    F32 current_idle = gAwayTriggerTimer.getElapsedTimeF32();
    // <FS:CR> Cache frequently hit location
    static LLCachedControl<S32> sAFKTimeout(gSavedSettings, "AFKTimeout");
// [RLVa:KB] - Checked: 2010-05-03 (RLVa-1.2.0g) | Modified: RLVa-1.2.0g
    // Enforce an idle time of 30 minutes if @allowidle=n restricted
    S32 afk_timeout = (!gRlvHandler.hasBehaviour(RLV_BHVR_ALLOWIDLE)) ? sAFKTimeout : 60 * 30;
// [/RLVa:KB]
//  static LLCachedControl<S32> afk_timeout(gSavedSettings, "AFKTimeout", 300);
    // <FS:CR> Explicit conversions just cos.
    //if (afk_timeout() && (current_idle > afk_timeout()) && !gAgent.getAFK())
    if (static_cast<S32>(afk_timeout) && (current_idle > static_cast<F32>(afk_timeout)))
    {
        if (!gAgent.getAFK())
        {
            LL_INFOS("IdleAway") << "Idle more than " << afk_timeout << " seconds: automatically changing to Away status" << LL_ENDL;
            gAgent.setAFK();
        }
        else
        {
            // Refresh timer so that random one click or hover won't clear the status.
            // But expanding the window still should lift afk status
            gAwayTimer.reset();
        }
    }
}

// A callback set in LLAppViewer::init()
static void ui_audio_callback(const LLUUID& uuid)
{
    if (gAudiop)
    {
        SoundData soundData(uuid, gAgent.getID(), 1.0f, LLAudioEngine::AUDIO_TYPE_UI);
        gAudiop->triggerSound(soundData);
    }
}

// A callback set in LLAppViewer::init()
static void deferred_ui_audio_callback(const LLUUID& uuid)
{
    if (gAudiop)
    {
        SoundData soundData(uuid, gAgent.getID(), 1.0f, LLAudioEngine::AUDIO_TYPE_UI);
        LLDeferredSounds::instance().deferSound(soundData);
    }
}

bool    create_text_segment_icon_from_url_match(LLUrlMatch* match,LLTextBase* base)
{
    if (!match || match->getSkipProfileIcon() || !base || base->getPlainText())
        return false;

    LLUUID match_id = match->getID();

    LLIconCtrl* icon;

    if( match->getMenuName() == "menu_url_group.xml" // See LLUrlEntryGroup constructor
        || gAgent.isInGroup(match_id, true)) //This check seems unfiting, urls are either /agent or /group
    {
        LLGroupIconCtrl::Params icon_params;
        icon_params.group_id = match_id;
        icon_params.rect = LLRect(0, 16, 16, 0);
        icon_params.visible = true;
        icon = LLUICtrlFactory::instance().create<LLGroupIconCtrl>(icon_params);
    }
    else
    {
        LLAvatarIconCtrl::Params icon_params;
        icon_params.avatar_id = match_id;
        icon_params.rect = LLRect(0, 16, 16, 0);
        icon_params.visible = true;
        icon = LLUICtrlFactory::instance().create<LLAvatarIconCtrl>(icon_params);
    }

    LLInlineViewSegment::Params params;
    params.force_newline = false;
    params.view = icon;
    params.left_pad = 4;
    params.right_pad = 4;
    params.top_pad = -2;
    params.bottom_pad = 2;

    base->appendWidget(params," ",false);

    return true;
}


// Use these strictly for things that are constructed at startup,
// or for things that are performance critical.  JC
static void settings_to_globals()
{
    LLSurface::setTextureSize(gSavedSettings.getU32("RegionTextureSize"));

#if LL_DARWIN
    LLRender::sGLCoreProfile = true;
#else
    LLRender::sGLCoreProfile = gSavedSettings.getBOOL("RenderGLContextCoreProfile");
#endif
    LLRender::sNsightDebugSupport = gSavedSettings.getBOOL("RenderNsightDebugSupport");
    LLImageGL::sGlobalUseAnisotropic    = gSavedSettings.getBOOL("RenderAnisotropic");
    LLImageGL::sCompressTextures        = gSavedSettings.getBOOL("RenderCompressTextures");
    LLVOVolume::sLODFactor              = llclamp(gSavedSettings.getF32("RenderVolumeLODFactor"), 0.01f, MAX_LOD_FACTOR);
    LLVOVolume::sDistanceFactor         = 1.f-LLVOVolume::sLODFactor * 0.1f;
    LLVolumeImplFlexible::sUpdateFactor = gSavedSettings.getF32("RenderFlexTimeFactor");
    LLVOTree::sTreeFactor               = gSavedSettings.getF32("RenderTreeLODFactor");
    LLVOAvatar::sLODFactor              = llclamp(gSavedSettings.getF32("RenderAvatarLODFactor"), 0.f, MAX_AVATAR_LOD_FACTOR);
    LLVOAvatar::sPhysicsLODFactor       = llclamp(gSavedSettings.getF32("RenderAvatarPhysicsLODFactor"), 0.f, MAX_AVATAR_LOD_FACTOR);
    LLVOAvatar::updateImpostorRendering(gSavedSettings.getU32("RenderAvatarMaxNonImpostors"));
    LLVOAvatar::sVisibleInFirstPerson   = gSavedSettings.getBOOL("FirstPersonAvatarVisible");
    // clamp auto-open time to some minimum usable value
    LLFolderView::sAutoOpenTime         = llmax(0.25f, gSavedSettings.getF32("FolderAutoOpenDelay"));
    LLSelectMgr::sRectSelectInclusive   = gSavedSettings.getBOOL("RectangleSelectInclusive");
    LLSelectMgr::sRenderHiddenSelections = gSavedSettings.getBOOL("RenderHiddenSelections");
    LLSelectMgr::sRenderLightRadius = gSavedSettings.getBOOL("RenderLightRadius");

    gAgentPilot.setNumRuns(gSavedSettings.getS32("StatsNumRuns"));
    gAgentPilot.setQuitAfterRuns(gSavedSettings.getBOOL("StatsQuitAfterRuns"));
    gAgent.setHideGroupTitle(gSavedSettings.getBOOL("RenderHideGroupTitle"));

    gDebugWindowProc = gSavedSettings.getBOOL("DebugWindowProc");
    gShowObjectUpdates = gSavedSettings.getBOOL("ShowObjectUpdates");
    LLWorldMapView::setScaleSetting(gSavedSettings.getF32("MapScale"));

#if LL_DARWIN
    LLWindowMacOSX::sUseMultGL = gSavedSettings.getBOOL("RenderAppleUseMultGL");
    gHiDPISupport = gSavedSettings.getBOOL("RenderHiDPI");
#endif
}

static void settings_modify()
{
    LLPipeline::sRenderTransparentWater = gSavedSettings.getBOOL("RenderTransparentWater");
    LLPipeline::sRenderDeferred = true; // false is deprecated
    LLRenderTarget::sUseFBO             = LLPipeline::sRenderDeferred;
    LLVOSurfacePatch::sLODFactor        = gSavedSettings.getF32("RenderTerrainLODFactor");
    LLVOSurfacePatch::sLODFactor *= LLVOSurfacePatch::sLODFactor; //square lod factor to get exponential range of [1,4]
    gDebugGL       = gDebugGLSession || gDebugSession;
    gDebugPipeline = gSavedSettings.getBOOL("RenderDebugPipeline");
}

class LLFastTimerLogThread : public LLThread
{
public:
    std::string mFile;

    LLFastTimerLogThread(std::string& test_name) : LLThread("fast timer log")
    {
        std::string file_name = test_name + std::string(".slp");
        mFile = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, file_name);
    }

    void run()
    {
        llofstream os(mFile.c_str());

        while (!LLAppViewer::instance()->isQuitting())
        {
            LLTrace::BlockTimer::writeLog(os);
            os.flush();
            ms_sleep(32);
        }

        os.close();
    }
};

// <FS:TJ> Purge CEF cache in another thread to prevent very slow startup times
class FSCefCachePurgeThread : public LLThread
{
public:
    std::string mCefCachePath;

    FSCefCachePurgeThread(const std::string& cef_cache_path) : LLThread("cef cache purge")
    {
        mCefCachePath = cef_cache_path;
    }

    void run()
    {
        // Check if the entire cache path can be purged
        std::string cef_cache_path_old = mCefCachePath + "_old";
        if (LLFile::isdir(cef_cache_path_old))
        {
            gDirUtilp->deleteDirAndContents(cef_cache_path_old);
            return;
        }

        // Otherwise, purge individual folders that aren't in use
        std::vector<std::string> cef_caches = gDirUtilp->getDirectoriesInDir(mCefCachePath);
        for (const auto& cache_dir : cef_caches)
        {
            if (!LLAppViewer::instance()->isQuitting())
            {
                if (cache_dir.ends_with("_old"))
                {
                    std::string cef_cache_path = mCefCachePath + gDirUtilp->getDirDelimiter() + cache_dir;
                    gDirUtilp->deleteDirAndContents(cef_cache_path);
                }
            }
        }
    }
};
// </FS:TJ>

//virtual
bool LLAppViewer::initSLURLHandler()
{
    // does nothing unless subclassed
    return false;
}

//virtual
bool LLAppViewer::sendURLToOtherInstance(const std::string& url)
{
    // does nothing unless subclassed
    return false;
}

//----------------------------------------------------------------------------
// LLAppViewer definition

// Static members.
// The single viewer app.
LLAppViewer* LLAppViewer::sInstance = NULL;
LLTextureCache* LLAppViewer::sTextureCache = NULL;
LLImageDecodeThread* LLAppViewer::sImageDecodeThread = NULL;
LLTextureFetch* LLAppViewer::sTextureFetch = NULL;
LLPurgeDiskCacheThread* LLAppViewer::sPurgeDiskCacheThread = NULL;

std::string getRuntime()
{
    return llformat("%.4f", (F32)LLTimer::getElapsedSeconds().value());
}

LLAppViewer::LLAppViewer()
:   mMarkerFile(),
    mLogoutMarkerFile(),
    mReportedCrash(false),
    mNumSessions(0),
    mGeneralThreadPool(nullptr),
    mPurgeCache(false),
    mPurgeCacheOnExit(false),
    mPurgeUserDataOnExit(false),
    mSecondInstance(false),
    mSavedFinalSnapshot(false),
    mSavePerAccountSettings(false),     // don't save settings on logout unless login succeeded.
    mQuitRequested(false),
    mClosingFloaters(false),
    mLogoutRequestSent(false),
    mMainloopTimeout(NULL),
    mAgentRegionLastAlive(false),
    mRandomizeFramerate(LLCachedControl<bool>(gSavedSettings,"Randomize Framerate", false)),
    mPeriodicSlowFrame(LLCachedControl<bool>(gSavedSettings,"Periodic Slow Frame", false)),
    mFastTimerLogThread(NULL),
    mCefCachePurgeThread(NULL), // <FS:TJ/> For CEF cache purging in a background thread
    mSettingsLocationList(NULL),
    mIsFirstRun(false),
    mSaveSettingsOnExit(true),      // <FS:Zi> Backup Settings
    mPurgeTextures(false) // <FS:Ansariel> FIRE-13066
{
    if(NULL != sInstance)
    {
        LL_ERRS() << "Oh no! An instance of LLAppViewer already exists! LLAppViewer is sort of like a singleton." << LL_ENDL;
    }

    mDumpPath ="";
    // [WolfViewer 2026-11-02] SIGINT / SIGTERM are taken by doFrame and quit the normal way (llapp.h deferQuitSignals)
    LLApp::deferQuitSignals();
    // Need to do this initialization before we do anything else, since anything
    // that touches files should really go through the lldir API

    // <FS:ND> Init our custom directories, not from SecondLife
    // gDirUtilp->initAppDirs("SecondLife");
#if ADDRESS_SIZE == 64
    gDirUtilp->initAppDirs(APP_NAME + "_x64");
#else
    gDirUtilp->initAppDirs(APP_NAME);
#endif
    // </FS:ND>

    //
    // IMPORTANT! Do NOT put anything that will write
    // into the log files during normal startup until AFTER
    // we run the "program crashed last time" error handler below.
    //
    sInstance = this;

    gLoggedInTime.stop();

    processMarkerFiles();
    //
    // OK to write stuff to logs now, we've now crash reported if necessary
    //

    LLLoginInstance::instance().setPlatformInfo(gPlatform, LLOSInfo::instance().getOSVersionString(), LLOSInfo::instance().getOSStringSimple());

    // Under some circumstances we want to read the static_debug_info.log file
    // from the previous viewer run between this constructor call and the
    // init() call, which will overwrite the static_debug_info.log file for
    // THIS run. So setDebugFileNames() early.
#   ifdef LL_BUGSPLAT
    // MAINT-8917: don't create a dump directory just for the
    // static_debug_info.log file
    std::string logdir = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "");
    // <FS:Beq> Improve Bugsplat tracking by using attributes
    BugSplatAttributes::setCrashContextFileName(logdir + "CrashContext.xml");
    // </FS:Beq>
#   else // ! LL_BUGSPLAT
    // write Google Breakpad minidump files to a per-run dump directory to avoid multiple viewer issues.
    std::string logdir = gDirUtilp->getExpandedFilename(LL_PATH_DUMP, "");
#   endif // ! LL_BUGSPLAT
    mDumpPath = logdir;

    setDebugFileNames(logdir);
}

LLAppViewer::~LLAppViewer()
{
    delete mSettingsLocationList;

    destroyMainloopTimeout();

    // If we got to this destructor somehow, the app didn't hang.
    removeMarkerFiles();
}

class LLUITranslationBridge : public LLTranslationBridge
{
public:
    virtual std::string getString(const std::string &xml_desc)
    {
        return LLTrans::getString(xml_desc);
    }
};

// [T676 2026-11-08] The viewer's name and version in static_debug_info.log, which wolfcrashreport.cpp
// debug_info_text reads back as "crashed_viewer" when the crash is reported at the next login. Source: this file's
// writeSystemInfo() (the ClientInfo block, moved here unchanged), which runs only after initWindow(). A fatal
// error inside initWindow (LLViewerShaderMgr::setShaders, llviewershadermgr.cpp:1011 "Unable to load ... shaders")
// wrote static_debug_info.log from errorCallback with no ClientInfo at all, so viewercrashreport.php fell back
// to the version of the viewer SENDING the report: tickets 643 (labelled 7.2.4.97) and 667/676 (labelled
// 7.2.4.100) were W99 crashes. LLVersionInfo is ready by then: initConfiguration() already reads it
// (getShortVersion for fsdata_defaults, resetChannel for --channel).
static void wolf_write_client_info()
{
    gDebugInfo["ClientInfo"]["Name"] = LLVersionInfo::instance().getChannel();
// [SL:KB] - Patch: Viewer-CrashReporting | Checked: 2011-05-08 (Catznip-2.6.0a) | Added: Catznip-2.6.0a
    gDebugInfo["ClientInfo"]["Version"] = LLVersionInfo::instance().getVersion();
    gDebugInfo["ClientInfo"]["Platform"] = LLVersionInfo::instance().getBuildPlatform();
// [/SL:KB]
    gDebugInfo["ClientInfo"]["MajorVersion"] = LLVersionInfo::instance().getMajor();
    gDebugInfo["ClientInfo"]["MinorVersion"] = LLVersionInfo::instance().getMinor();
    gDebugInfo["ClientInfo"]["PatchVersion"] = LLVersionInfo::instance().getPatch();
    gDebugInfo["ClientInfo"]["BuildVersion"] = std::to_string(LLVersionInfo::instance().getBuild());
    gDebugInfo["ClientInfo"]["AddressSize"] = LLVersionInfo::instance().getAddressSize();

// <FS:ND> Add which flavor of FS generated an error
#ifdef OPENSIM
    gDebugInfo["ClientInfo"]["Flavor"] = "oss";
#else
    gDebugInfo["ClientInfo"]["Flavor"] = "hvk";
#endif
// </FS:ND>
    // [BETA CHANNEL 2026-11-12] "beta" / "stable" / "unknown" (wolfupdate.h channelWord), read back by
    // wolfcrashreport.cpp as "crashed_channel". The settings are loaded by now (initConfiguration).
    gDebugInfo["WolfReleaseChannel"] = WolfUpdate::channelWord();
}

bool LLAppViewer::init()
{
    LL_PROFILE_ZONE_SCOPED;

    setupErrorHandling(mSecondInstance);
    // [CRASH REPORTS 2026-10-28] Crash stack, Windows minidump and a copy of the log into this run's dump folder;
    // sent as a staff ticket on the next run (wolfcrashreport.h). No-op in a BugSplat build.
    WolfCrashReport::installHandler(mSecondInstance);

    nd::octree::debug::setOctreeLogFilename( gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "octree.log" ) ); // <FS:ND/> Filename to log octree options to.
    nd::etw::init(); // <FS:ND/> Init event tracing.


    //
    // Start of the application
    //

    // <FS:Ansariel> Move further down after translation system has been initialized
    //LLTranslationBridge::ptr_t trans = std::make_shared<LLUITranslationBridge>();
    //LLSettingsType::initClass(trans);
    // </FS:Ansariel>

    // initialize SSE options
    LLVector4a::initClass();

    //initialize particle index pool
    LLVOPartGroup::initClass();



    // set skin search path to default, will be overridden later
    // this allows simple skinned file lookups to work
// [SL:KB] - Patch: Viewer-Skins | Checked: 2012-12-26 (Catznip-3.4)
    gDirUtilp->setSkinFolder("default", "", "en");
// [/SL:KB]
//  gDirUtilp->setSkinFolder("default", "en");

//  initLoggingAndGetLastDuration();

    //
    // OK to write stuff to logs now, we've now crash reported if necessary
    //

// <FS>
    // SJ/AO:  Reset Configuration here, if our marker file exists. Configuration needs to be reset before settings files
    // are read in to avoid file locks.

    mPurgeSettings = false;
    std::string clear_settings_filename = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,"CLEAR");
    LLAPRFile clear_file ;
    if (clear_file.isExist(clear_settings_filename))
    {
        mPurgeSettings = true;
        LL_INFOS() << "Purging configuration..." << LL_ENDL;
        std::string delem = gDirUtilp->getDirDelimiter();

        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_LOGS,"CLEAR"));

        //[ADD - Clear Usersettings : SJ] - Delete directories beams, beamsColors, windlight in usersettings
        LLFile::rmdir(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "beams") );
        LLFile::rmdir(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "beamsColors") );
        LLFile::rmdir(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "windlight" + delem + "water") );
        LLFile::rmdir(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "windlight" + delem + "days") );
        LLFile::rmdir(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "windlight" + delem + "skies") );
        LLFile::rmdir(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "windlight") );

        // We don't delete the entire folder to avoid data loss of config files unrelated to the current binary. -AO
        //gDirUtilp->deleteFilesInDir(user_dir, "*.*");

        // Alphabetised
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "account_settings_phoenix.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "agents.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "bin_conf.dat"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "client_list_v2.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "colors.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "ignorable_dialogs.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "grids.remote.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "grids.user.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "password.dat"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "quick_preferences.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "releases.xml"));
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, CRASH_SETTINGS_FILE));

        std::string user_dir = gDirUtilp->getExpandedFilename( LL_PATH_USER_SETTINGS , "", "");
        gDirUtilp->deleteFilesInDir(user_dir, "feature*.txt");
        gDirUtilp->deleteFilesInDir(user_dir, "gpu*.txt");
        gDirUtilp->deleteFilesInDir(user_dir, "settings_*.xml");

        // Remove misc OS user app dirs
        std::string base_dir = gDirUtilp->getOSUserAppDir() + delem;

        LLFile::rmdir(base_dir + "browser_profile");
        LLFile::rmdir(base_dir + "data");

        // Delete per-user files below
        LLDirIterator dir_it(base_dir, "*");
        std::string dir_name;
        while (dir_it.next(dir_name))
        {
            if (LLFile::isdir(base_dir + delem + dir_name))
            {
                std::string per_user_dir_glob = base_dir + delem + dir_name + delem;

                LLFile::remove(per_user_dir_glob + "filters.xml");
                LLFile::remove(per_user_dir_glob + "medialist.xml");
                LLFile::remove(per_user_dir_glob + "plugin_cookies.xml");
                LLFile::remove(per_user_dir_glob + "screen_last*.*");
                LLFile::remove(per_user_dir_glob + "search_history.xml");
                LLFile::remove(per_user_dir_glob + "settings_friends_groups.xml");
                LLFile::remove(per_user_dir_glob + "settings_per_account.xml");
                LLFile::remove(per_user_dir_glob + "teleport_history.xml");
                LLFile::remove(per_user_dir_glob + "texture_list_last.xml");
                LLFile::remove(per_user_dir_glob + "toolbars.xml");
                LLFile::remove(per_user_dir_glob + "typed_locations.xml");
                LLFile::remove(per_user_dir_glob + "url_history.xml");
                LLFile::remove(per_user_dir_glob + "volume_settings.xml");
                LLFile::rmdir(per_user_dir_glob + "browser_profile");
            }
        }
    }
// </FS>
    init_default_trans_args();

    // inits from settings.xml and from strings.xml
    if (!initConfiguration())
    {
        LL_WARNS("InitInfo") << "initConfiguration() failed." << LL_ENDL;
        // quit immediately
        return false;
    }

    LL_INFOS("InitInfo") << "Configuration initialized." << LL_ENDL ;
    LLViewerShaderMgr::wolfRetryReflections();   // <WolfViewer 2026-10-11/> before any shader or pipeline
    WolfCrashReport::checkDriverCrash();         // <WolfViewer 2026-11-01/> NVIDIA driver-thread crash -> Threaded Optimisation off (wolfcrashreport.h)
    //set the max heap size.
    initMaxHeapSize() ;
    LLCoros::instance().setStackSize(gSavedSettings.getS32("CoroutineStackSize"));

    // Although initLoggingAndGetLastDuration() is the right place to mess with
    // setFatalFunction(), we can't query gSavedSettings until after
    // initConfiguration().
    S32 rc(gSavedSettings.getS32("QAModeTermCode"));
    if (rc >= 0)
    {
        // QAModeTermCode set, terminate with that rc on LL_ERRS. Use
        // _exit() rather than exit() because normal cleanup depends too
        // much on successful startup!
        LLError::setFatalFunction([rc](const std::string&){ _exit(rc); });
    }

    // Initialize the non-LLCurl libcurl library.  Should be called
    // before consumers (LLTextureFetch).
    mAppCoreHttp.init();

    LL_INFOS("InitInfo") << "LLCore::Http initialized." << LL_ENDL ;

    LLMachineID::init();

    if (gSavedSettings.getBOOL("QAModeMetrics"))
    {
        app_metrics_qa_mode = true;
        app_metrics_interval = METRICS_INTERVAL_QA;
    }
    LLViewerAssetStatsFF::init();

    initThreads();
    LL_INFOS("InitInfo") << "Threads initialized." << LL_ENDL ;

    // Initialize settings early so that the defaults for ignorable dialogs are
    // picked up and then correctly re-saved after launching the updater (STORM-1268).
    LLUI::settings_map_t settings_map;
    settings_map["config"] = &gSavedSettings;
    settings_map["ignores"] = &gWarningSettings;
    settings_map["floater"] = &gSavedSettings; // *TODO: New settings file
    settings_map["account"] = &gSavedPerAccountSettings;

    // <FS:Ansariel> Optional legacy notification well
    gSavedSettings.setBOOL("FSInternalLegacyNotificationWell", gSavedSettings.getBOOL("FSLegacyNotificationWell"));

    LLUI::createInstance(settings_map,
        LLUIImageList::getInstance(),
        ui_audio_callback,
        deferred_ui_audio_callback);

    if (gSavedSettings.getBOOL("SpellCheck"))
    {
        std::list<std::string> dict_list;
        std::string dict_setting = gSavedSettings.getString("SpellCheckDictionary");
        boost::split(dict_list, dict_setting, boost::is_any_of(std::string(",")));
        if (!dict_list.empty())
        {
            LLSpellChecker::setUseSpellCheck(dict_list.front());
            dict_list.pop_front();
            LLSpellChecker::instance().setSecondaryDictionaries(dict_list);
        }
    }

    LL_INFOS("InitInfo") << "UI initialized." << LL_ENDL ;

    // NOW LLUI::getLanguage() should work. gDirUtilp must know the language
    // for this session ASAP so all the file-loading commands that follow,
    // that use findSkinnedFilenames(), will include the localized files.
// [SL:KB] - Patch: Viewer-Skins | Checked: 2012-12-26 (Catznip-3.4)
    gDirUtilp->setSkinFolder(gDirUtilp->getSkinFolder(), gDirUtilp->getSkinThemeFolder(),LLUI::getLanguage());
// [/SL:KB]
//  gDirUtilp->setSkinFolder(gDirUtilp->getSkinFolder(), LLUI::getLanguage());

    // Setup LLTrans after LLUI::initClass has been called.
    initStrings();

    // <FS:Ansariel> Moved down here translation system has been initialized
    // initialize LLWearableType translation bridge.
    // Will immediately use LLTranslationBridge to init LLWearableDictionary
    LLTranslationBridge::ptr_t trans = std::make_shared<LLUITranslationBridge>();
    LLWearableType::initParamSingleton(trans);
    LLSettingsType::initParamSingleton(trans);
    // </FS:Ansariel>

    // Setup notifications after LLUI::initClass() has been called.
    LLNotifications::instance();
    LL_INFOS("InitInfo") << "Notifications initialized." << LL_ENDL ;

    //////////////////////////////////////////////////////////////////////////////
    //////////////////////////////////////////////////////////////////////////////
    //////////////////////////////////////////////////////////////////////////////
    //////////////////////////////////////////////////////////////////////////////
    // *FIX: The following code isn't grouped into functions yet.

    //
    // Various introspection concerning the libs we're using - particularly
    // the libs involved in getting to a full login screen.
    //
    LL_INFOS("InitInfo") << "J2C Engine is: " << LLImageJ2C::getEngineInfo() << LL_ENDL;
    LL_INFOS("InitInfo") << "libcurl version is: " << LLCore::LLHttp::getCURLVersion() << LL_ENDL;

    /////////////////////////////////////////////////
    // OS-specific login dialogs
    /////////////////////////////////////////////////

    //test_cached_control();

    // track number of times that app has run
    mNumSessions = gSavedSettings.getS32("NumSessions");
    mNumSessions++;
    gSavedSettings.setS32("NumSessions", mNumSessions);

    // LLKeyboard relies on LLUI to know what some accelerator keys are called.
    LLKeyboard::setStringTranslatorFunc( LLTrans::getKeyboardString );

    // Provide the text fields with callbacks for opening Urls
    LLUrlAction::setOpenURLCallback(boost::bind(&LLWeb::loadURL, _1, LLStringUtil::null, LLStringUtil::null));
    LLUrlAction::setOpenURLInternalCallback(boost::bind(&LLWeb::loadURLInternal, _1, LLStringUtil::null, LLStringUtil::null, false));
    LLUrlAction::setOpenURLExternalCallback(boost::bind(&LLWeb::loadURLExternal, _1, true, LLStringUtil::null));
    LLUrlAction::setExecuteSLURLCallback(&LLURLDispatcher::dispatchFromTextEditor);

    // Let code in llui access the viewer help floater
    LLUI::getInstance()->mHelpImpl = LLViewerHelp::getInstance();

    LL_INFOS("InitInfo") << "UI initialization is done." << LL_ENDL ;

    // Load translations for tooltips
    LLFloater::initClass();
    LLUrlFloaterDispatchHandler::registerInDispatcher();

    /////////////////////////////////////////////////

    LLToolMgr::getInstance(); // Initialize tool manager if not already instantiated

    // <FS:ND/> Contruct singleton early.
    // Otherwise it will get constructed inside the texture decode thread and this will lead to deadlocks:
    // - Let "Thread I" be the image decode threat that causes the creation of FSAssetBlack.
    // - Thread I holds a lock to a mutex the mainthread is sleeping on.
    // - Thread I will defer the singleton creation to the mainthread, which will cause Thread I to sleep on a mutex till the mainthread is done creating the object.
    // - The mainthread can never wake up and create the object due do it sleeping on something Tread I must release.
    // - Thread I can never wake up and release the mutex as the mainthread can never wake up and wake thread I again.
    FSAssetBlacklist::getInstance();

    LLViewerFloaterReg::registerFloaters();

    /////////////////////////////////////////////////
    //
    // Load settings files
    //
    //
    LLGroupMgr::parseRoleActions("role_actions.xml");

    LLAgent::parseTeleportMessages("teleport_strings.xml");

    // load MIME type -> media impl mappings
    std::string mime_types_name;
#if LL_DARWIN
    mime_types_name = "mime_types_mac.xml";
#elif LL_LINUX
    mime_types_name = "mime_types_linux.xml";
#else
    mime_types_name = "mime_types.xml";
#endif
    LLMIMETypes::parseMIMETypes( mime_types_name );

    // Copy settings to globals. *TODO: Remove or move to appropriage class initializers
    settings_to_globals();
    // Setup settings listeners
    settings_setup_listeners();
    // Modify settings based on system configuration and compile options
    settings_modify();

    // Find partition serial number (Windows) or hardware serial (Mac)
    mSerialNumber = generateSerialNumber();

    // do any necessary set-up for accepting incoming SLURLs from apps
    initSLURLHandler();

    if (!initHardwareTest())
    {
        // Early out from user choice.
        LL_WARNS("InitInfo") << "initHardwareTest() failed." << LL_ENDL;
        // quit immediately
        LL_PROFILER_FRAME_END;
        return false;
    }
    LL_INFOS("InitInfo") << "Hardware test initialization done." << LL_ENDL ;

    // Prepare for out-of-memory situations, during which we will crash on
    // purpose and save a dump.
#if LL_WINDOWS && LL_RELEASE_FOR_DOWNLOAD && LL_USE_SMARTHEAP
    MemSetErrorHandler(first_mem_error_handler);
#endif // LL_WINDOWS && LL_RELEASE_FOR_DOWNLOAD && LL_USE_SMARTHEAP

    // *Note: this is where gViewerStats used to be created.

    if (!initCache())
    {
        std::string msg = LLTrans::getString("MBUnableToAccessFile");
        OSMessageBox(msg.c_str(), LLStringUtil::null, OSMB_OK);
        LL_WARNS("InitInfo") << "Failed to init cache" << LL_ENDL;
        // quit immediately
        LL_PROFILER_FRAME_END;
        return false;
    }
    LL_INFOS("InitInfo") << "Cache initialization is done." << LL_ENDL ;

    // Initialize event recorder
    LLViewerEventRecorder::createInstance();
    LLWatchdog::createInstance();

    //
    // Initialize the window
    //
    gGLActive = true;
    wolf_write_client_info();   // [T676 2026-11-08] before initWindow: a start-up fatal in it must still name this version
    // [T805 2026-11-12] ...and on disk now: T676 covered an LLError fatal, whose errorCallback writes the file, but a
    // hard crash inside initWindow (an access violation in a graphics driver: tickets 763 and 805) writes nothing, so
    // its report came without a version. The file is this run's own (the dump folder, setDebugFileNames in the
    // constructor), holds what a fatal at this point would have written, and every later writeDebugInfo() replaces it
    // whole (writeSystemInfo after the window, the login, each region change), so a normal run ends with the same file.
    // The next start reads it back for the report (wolfcrashreport.cpp debug_info_text: ClientInfo -> crashed_viewer).
    writeDebugInfo();
    if (gSavedSettings.getS32("WolfNextGenGraphicsVersion") < 1)
    {
        gSavedSettings.setS32("WolfNextGenGraphicsVersion", 1);
        const U32 q = gSavedSettings.getU32("RenderQualityPerformance");
        if (q >= 4) // High (4), HighUltra (5), Ultra (6)
        {
            gSavedSettings.setBOOL("RenderScreenSpaceReflections", true);
            gSavedSettings.setBOOL("RenderDeferredSSAO", true);
            gSavedSettings.setBOOL("WolfVolumetricLighting", true);
            if (gSavedSettings.getS32("RenderShadowDetail") <= 0)
            {
                gSavedSettings.setS32("RenderShadowDetail", 1);
            }
        }
        if (q >= 5) // HighUltra (5), Ultra (6)
        {
            gSavedSettings.setU32("RenderFSAAType", 3); // TAA + RCAS
            gSavedSettings.setBOOL("WolfRayTracing", true);
        }
        LL_INFOS("RenderInit") << "Applied WolfNextGenGraphicsVersion=1 upgrade for quality level " << q << LL_ENDL;
    }
    if (gSavedSettings.getS32("WolfNextGenGraphicsVersion") < 2)
    {
        gSavedSettings.setS32("WolfNextGenGraphicsVersion", 2);
        const U32 q = gSavedSettings.getU32("RenderQualityPerformance");
        if (q < 2) // Low (0), LowMid (1): featuretable sets RenderScreenSpaceReflections = 0
        {
            gSavedSettings.setBOOL("RenderScreenSpaceReflections", false);
        }
    }
    initWindow();
    LL_INFOS("InitInfo") << "Window is initialized." << LL_ENDL ;
    WolfSpanScreens::startup();    // <WolfViewer 2026-10-10/> spread across all screens again if it was
    // <FS:Beq> allow detected hardware to be overridden.
    gGLManager.mVRAMDetected = gGLManager.mVRAM;
    LL_INFOS("AppInit") << "VRAM detected: " << gGLManager.mVRAMDetected << LL_ENDL;
    overrideDetectedHardware(); 
    // </FS:Beq> 


    // writeSystemInfo can be called after window is initialized (gViewerWindow non-null)
    writeSystemInfo();

    // initWindow also initializes the Feature List, so now we can initialize this global.
    LLCubeMap::sUseCubeMaps = LLFeatureManager::getInstance()->isFeatureAvailable("RenderCubeMap");

    // call all self-registered classes
    LLInitClassList::instance().fireCallbacks();

    LLFolderViewItem::initClass(); // SJB: Needs to happen after initWindow(), not sure why but related to fonts

    gGLManager.getGLInfo(gDebugInfo);
    gGLManager.printGLInfoString();

    // If we don't have the right GL requirements, exit.
    // ? AG: It seems we never set mHasRequirements to false
    if (!gGLManager.mHasRequirements)
    {
        // Already handled with a MBVideoDrvErr
        LL_WARNS("InitInfo") << "gGLManager.mHasRequirements is false." << LL_ENDL;
        // quit immediately
        LL_PROFILER_FRAME_END;
        return false;
    }

#if defined(LL_X86) || defined(LL_X86_64)
    // Without SSE2 support we will crash almost immediately, warn here.
    if (!gSysCPU.hasSSE2())
    {
        // can't use an alert here since we're exiting and
        // all hell breaks lose.
        std::string msg = LLNotifications::instance().getGlobalString("UnsupportedCPUSSE2");
        OSMessageBox(msg.c_str(), LLStringUtil::null, OSMB_OK);
        LL_WARNS("InitInfo") << "SSE2 is not supported" << LL_ENDL;
        // quit immediately
        LL_PROFILER_FRAME_END;
        return false;
    }
#endif

    // alert the user if they are using unsupported hardware
    if (gSavedSettings.getBOOL("FSUseLegacyUnsupportedHardwareChecks") && !gSavedSettings.getBOOL("AlertedUnsupportedHardware"))
    {
        bool unsupported = false;
        LLSD args;
        std::string minSpecs;

        // get cpu data from xml
        std::stringstream minCPUString(LLNotifications::instance().getGlobalString("UnsupportedCPUAmount"));
        S32 minCPU = 0;
        minCPUString >> minCPU;

        // get RAM data from XML
        std::stringstream minRAMString(LLNotifications::instance().getGlobalString("UnsupportedRAMAmount"));
        U64Bytes minRAM;
        minRAMString >> minRAM;

        if (!LLFeatureManager::getInstance()->isGPUSupported() && LLFeatureManager::getInstance()->getGPUClass() != GPU_CLASS_UNKNOWN)
        {
            minSpecs += LLNotifications::instance().getGlobalString("UnsupportedGPU");
            minSpecs += "\n";
            unsupported = true;
        }

        if (gSysCPU.getMHz() < minCPU)
        {
            minSpecs += LLNotifications::instance().getGlobalString("UnsupportedCPU");
            minSpecs += "\n";
            unsupported = true;
        }

        if (gSysMemory.getPhysicalMemoryKB() < minRAM)
        {
            minSpecs += LLNotifications::instance().getGlobalString("UnsupportedRAM");
            minSpecs += "\n";
            unsupported = true;
        }

        if (LLFeatureManager::getInstance()->getGPUClass() == GPU_CLASS_UNKNOWN)
        {
            LLNotificationsUtil::add("UnknownGPU");
        }

        if (unsupported)
        {
            if (!gSavedSettings.controlExists("WarnUnsupportedHardware")
                || gSavedSettings.getBOOL("WarnUnsupportedHardware"))
            {
                args["MINSPECS"] = minSpecs;
                LLNotificationsUtil::add("UnsupportedHardware", args );
            }
        }
    }

    // Obsolete? mExpectedGLVersion is always zero
#if LL_WINDOWS
    if (gGLManager.mGLVersion < LLFeatureManager::getInstance()->getExpectedGLVersion())
    {
        std::string url;
        if (gGLManager.mIsIntel)
        {
            url = LLTrans::getString("IntelDriverPage");
        }
        else if (gGLManager.mIsNVIDIA)
        {
            url = LLTrans::getString("NvidiaDriverPage");
        }
        else if (gGLManager.mIsAMD)
        {
            url = LLTrans::getString("AMDDriverPage");
        }

        if (!url.empty())
        {
            LLNotificationsUtil::add("OldGPUDriver", LLSD().with("URL", url));
        }
    }
#endif


    // save the graphics card
    gDebugInfo["GraphicsCard"] = LLFeatureManager::getInstance()->getGPUString();
    gDebugInfo["WolfVulkan"] = WolfVkBridge::reportFields();   // [VULKAN BACKEND 2026-11-08/] renderer + Vulkan device, for the crash report

    // Save the current version to the prefs file
    gSavedSettings.setString("LastRunVersion",
                             LLVersionInfo::instance().getChannelAndVersion());

    gSimLastTime = gRenderStartTime.getElapsedTimeF32();
    gSimFrames = (F32)gFrameCount;

    if (gSavedSettings.getBOOL("JoystickEnabled"))
    {
        LLViewerJoystick::getInstance()->init(false);
    }

    try
    {
        initializeSecHandler();
    }
    catch (LLProtectedDataException& ex)
    {
        // <FS:Ansariel> Write exception message to log
        LL_WARNS() << "Error initializing SecHandlers: " << ex.what() << LL_ENDL;
        LLNotificationsUtil::add("CorruptedProtectedDataStore");
    }

    WolfSecretStore::migrateLegacyGlobalSecretsFromFile(gSavedSettings.getString("ClientSettingsFile"));

    gGLActive = false;

    // <FS:Ansariel> Disable updater
////#if LL_RELEASE_FOR_DOWNLOAD
//    // Launch VVM update check
//    if (!gSavedSettings.getBOOL("CmdLineSkipUpdater") && !gNonInteractive)
//    {
//        initVVMUpdateCheck();
//    }
//    else
//    {
//        LL_WARNS("InitInfo") << "Skipping updater check." << LL_ENDL;
//    }
////#endif //LL_RELEASE_FOR_DOWNLOAD
    // </FS:Ansariel>

    {
        // Iterate over --leap command-line options. But this is a bit tricky: if
        // there's only one, it won't be an array at all.
        LLSD LeapCommand(gSavedSettings.getLLSD("LeapCommand"));
        LL_DEBUGS("InitInfo") << "LeapCommand: " << LeapCommand << LL_ENDL;
        if (LeapCommand.isDefined() && !LeapCommand.isArray())
        {
            // If LeapCommand is actually a scalar value, make an array of it.
            // Have to do it in two steps because LeapCommand.append(LeapCommand)
            // trashes content! :-P
            LLSD item(LeapCommand);
            LeapCommand.append(item);
        }
        for (const auto& leap : llsd::inArray(LeapCommand))
        {
            LL_INFOS("InitInfo") << "processing --leap \"" << leap << '"' << LL_ENDL;
            // We don't have any better description of this plugin than the
            // user-specified command line. Passing "" causes LLLeap to derive a
            // description from the command line itself.
            // Suppress LLLeap::Error exception: trust LLLeap's own logging. We
            // don't consider any one --leap command mission-critical, so if one
            // fails, log it, shrug and carry on.
            LLLeap::create("", leap, false); // exception=false
        }
    }

    if (gSavedSettings.getBOOL("QAMode") && gSavedSettings.getS32("QAModeEventHostPort") > 0)
    {
        LL_WARNS("InitInfo") << "QAModeEventHostPort DEPRECATED: "
                             << "lleventhost no longer supported as a dynamic library"
                             << LL_ENDL;
    }

    LLTextUtil::TextHelpers::iconCallbackCreationFunction = create_text_segment_icon_from_url_match;

    //EXT-7013 - On windows for some locale (Japanese) standard
    //datetime formatting functions didn't support some parameters such as "weekday".
    //Names for days and months localized in xml are also useful for Polish locale(STORM-107).
    std::string language = gSavedSettings.getString("Language");
    if (language == "ja" || language == "pl")
    {
        LLStringOps::setupWeekDaysNames(LLTrans::getString("dateTimeWeekdaysNames"));
        LLStringOps::setupWeekDaysShortNames(LLTrans::getString("dateTimeWeekdaysShortNames"));
        LLStringOps::setupMonthNames(LLTrans::getString("dateTimeMonthNames"));
        LLStringOps::setupMonthShortNames(LLTrans::getString("dateTimeMonthShortNames"));
        LLStringOps::setupDayFormat(LLTrans::getString("dateTimeDayFormat"));

        LLStringOps::sAM = LLTrans::getString("dateTimeAM");
        LLStringOps::sPM = LLTrans::getString("dateTimePM");
    }

    LLAgentLanguage::init();

    /// Tell the Coprocedure manager how to discover and store the pool sizes
    // what I wanted
    LLCoprocedureManager::getInstance()->setPropertyMethods(
        std::bind(&LLControlGroup::getU32, std::ref(gSavedSettings), std::placeholders::_1),
        std::bind(&LLControlGroup::declareU32, std::ref(gSavedSettings), std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, LLControlVariable::PERSIST_ALWAYS));

    // initializing the settings sanity checker
    SanityCheck::instance().init();

    // <FS:Ansariel> Init debug rects
    LLView::sDebugRects = gSavedSettings.getBOOL("DebugViews");

    // TODO: consider moving proxy initialization here or LLCopocedureManager after proxy initialization, may be implement
    // some other protection to make sure we don't use network before initializng proxy

    /*----------------------------------------------------------------------*/
    // nat 2016-06-29 moved the following here from the former mainLoop().
    mMainloopTimeout = new LLWatchdogTimeout("mainloop");

    // Create IO Pump to use for HTTP Requests.
    gServicePump = new LLPumpIO(gAPRPoolp);

    // Note: this is where gLocalSpeakerMgr and gActiveSpeakerMgr used to be instantiated.

    LLVoiceChannel::initClass();
    LLVoiceClient::initParamSingleton(gServicePump);
    // <FS:Ansariel> [FS communication UI]
    // LLVoiceChannel::setCurrentVoiceChannelChangedCallback(boost::bind(&LLFloaterIMContainer::onCurrentChannelChanged, _1), true);
    LLVoiceChannel::setCurrentVoiceChannelChangedCallback( boost::bind( &FSFloaterVoiceControls::sOnCurrentChannelChanged, _1 ), true );
    // </FS:Ansariel> [FS communication UI]

    joystick = LLViewerJoystick::getInstance();
    joystick->setNeedsReset(true);
    /*----------------------------------------------------------------------*/
    // Load User's bindings
    loadKeyBindings();

    //LLSimpleton creations
    LLEnvironment::createInstance();
    LLWorld::createInstance();
    LLViewerStatsRecorder::createInstance();
    LLSelectMgr::createInstance();
    LLViewerCamera::createInstance();
    LL::GLTFSceneManager::createInstance();

    gSavedSettings.setU32("DebugQualityPerformance", gSavedSettings.getU32("RenderQualityPerformance"));

    // [VR PAIRING 2026-11-03/] hook WolfVRStreamEnabled once the window exists. [VR OFF AT START 2026-11-04/] it is
    // always off at start (never remembered): VR starts only from Wolf World > VR in this session.
    WolfVRStream::init();

#if LL_WINDOWS
    if (!mSecondInstance)
    {
        gDirUtilp->deleteDirAndContents(gDirUtilp->getDumpLogsDirPath());
    }
#endif
    LL_PROFILER_FRAME_END;
    return true;
}

// <FS:Beq> allow detected hardware to be overridden.
void LLAppViewer::overrideDetectedHardware()
{
    // Override the VRAM Detection if FSOverrideVRAMDetection is set.
    if (gSavedSettings.getBOOL("FSOverrideVRAMDetection"))
    {
        U32 forced_video_memory = gSavedSettings.getU32("FSForcedVideoMemory");
        // Note: 0 is allowed here, some systems detect VRAM as zero so override should support emulating them.
        LL_INFOS("AppInit") << "Overriding VRAM to " << forced_video_memory * 1024U << " MB" << LL_ENDL;
        gGLManager.mVRAM = forced_video_memory * 1024U;
    }
}
// </FS:Beq>

void LLAppViewer::initMaxHeapSize()
{
    //set the max heap size.
    //here is some info regarding to the max heap size:
    //------------------------------------------------------------------------------------------
    // OS       | setting | SL address bits | max manageable memory space | max heap size
    // Win 32   | default | 32-bit          | 2GB                         | < 1.7GB
    // Win 32   | /3G     | 32-bit          | 3GB                         | < 1.7GB or 2.7GB
    //Linux 32  | default | 32-bit          | 3GB                         | < 2.7GB
    //Linux 32  |HUGEMEM  | 32-bit          | 4GB                         | < 3.7GB
    //64-bit OS |default  | 32-bit          | 4GB                         | < 3.7GB
    //64-bit OS |default  | 64-bit          | N/A (> 4GB)                 | N/A (> 4GB)
    //------------------------------------------------------------------------------------------
    //currently SL is built under 32-bit setting, we set its max heap size no more than 1.6 GB.

 #if !defined(LL_X86_64) && !defined(LL_ARM64)
    F32Gigabytes max_heap_size_gb = (F32Gigabytes)gSavedSettings.getF32("MaxHeapSize") ;
#else
    F32Gigabytes max_heap_size_gb = (F32Gigabytes)gSavedSettings.getF32("MaxHeapSize64");
#endif

    LLMemory::initMaxHeapSizeGB(max_heap_size_gb);
}


// externally visible timers
LLTrace::BlockTimerStatHandle FTM_FRAME("Frame");

bool LLAppViewer::frame()
{
    bool ret = false;

    if (gSimulateMemLeak)
    {
        try
        {
            ret = doFrame();
        }
        catch (const LLContinueError&)
        {
            LOG_UNHANDLED_EXCEPTION("");
        }
        catch (std::bad_alloc&)
        {
            LLMemory::logMemoryInfo(true);
            LLFloaterMemLeak* mem_leak_instance = LLFloaterReg::findTypedInstance<LLFloaterMemLeak>("mem_leaking");
            if (mem_leak_instance)
            {
                mem_leak_instance->stop();
            }
            LL_WARNS() << "Bad memory allocation in LLAppViewer::frame()!" << LL_ENDL;
        }
    }
    else
    {
        try
        {
            const auto start = std::chrono::steady_clock::now();
            ret = doFrame();
            const auto end = std::chrono::steady_clock::now();
            const U64 doframe_time_us = (U64)std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
            LLTrace::sample(LLStatViewer::DOFRAME_TIME_US, doframe_time_us);
        }
        catch (const LLContinueError&)
        {
            LOG_UNHANDLED_EXCEPTION("");
        }
    }

    return ret;
}

// [T1063 QUIT WATCHDOG 2026-11-25] Ticket 1063 (Ricky Fournier, macOS, W111): after Quit the window went but the process
// stayed ("Stop running in background" in the Dock ended it). Quitting runs a long chain of joins and waits that nothing
// bounds: our threads (WolfRecorder::shutdown joinWorker, the media sound feeder ~LLAudioPCMStreamsOpenAL joining
// mThread, WolfVRStream, WolfDJ*, WolfUpdate), OpenAL/CoreAudio teardown (shutdownMirrorMix, alutExit), the stock thread
// pools (LLAppViewer::cleanup), and after cleanup the C++ runtime's exit() (static destructors, atexit; on macOS AppKit
// exits after NSTerminateNow in llappdelegate-objc.mm applicationShouldTerminate). If any of them never returns, the
// window is gone but the process lives on. This is the last resort, on every platform: once the quit has begun, a
// detached thread ends the process with _exit if it is still alive WOLF_QUIT_CLEANUP_SECS later, or
// WOLF_QUIT_AFTER_CLEANUP_SECS after cleanup reached "Goodbye!" (by then the settings are saved, and ~LLAppViewer removes
// the marker files right after). It first writes the last stage reached into the viewer's log, so the next report says
// where the quit stopped. Nothing here runs unless a quit is under way, and a normal quit reaches neither deadline.
namespace
{
    constexpr S64 WOLF_QUIT_CLEANUP_SECS       = 120;  // from the start of the quit: the whole of LLAppViewer::cleanup
    constexpr S64 WOLF_QUIT_AFTER_CLEANUP_SECS = 15;   // from "Goodbye!": ~LLAppViewer, the OS's own app exit, exit()

    // Made once and never freed, and holds nothing with a destructor that matters: exit() runs static destructors while
    // the watchdog thread may still be reading it, so nothing it reads may be destroyed under it.
    struct WolfQuitWatchdog
    {
        std::atomic<S64>         mDeadlineMs{0};             // steady clock, milliseconds; 0 = not armed
        std::atomic<const char*> mStage{"quit started"};     // string literals only (static storage)
        LLFILE*                  mLog = nullptr;             // the viewer's log, opened again for appending; may be null
    };
    WolfQuitWatchdog* gWolfQuitWatchdog = nullptr;    // set once, on the main thread

    S64 wolf_quit_now_ms()
    {
        return (S64)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // Raw writes, not LLError or buffered stdio: both may be part way through being torn down by exit().
    void wolf_quit_write(LLFILE* log, const char* text)
    {
        const size_t len = strlen(text);
#if LL_WINDOWS
        // The log only: a GUI process has no valid stderr, and _write on a bad descriptor calls the CRT's
        // invalid-parameter handler.
        if (log)
        {
            _write(_fileno(log), text, (unsigned int)len);
        }
#else
        if (log && write(fileno(log), text, len) < 0) {}
        if (write(2, text, len) < 0) {}
#endif
    }

    void wolf_quit_watchdog_run(WolfQuitWatchdog* w)
    {
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            const S64 deadline = w->mDeadlineMs.load();
            if (deadline != 0 && wolf_quit_now_ms() >= deadline)
            {
                char line[512];
                snprintf(line, sizeof(line),
                         "\nWolfViewer quit watchdog (ticket 1063): the process was still running after Quit; last stage "
                         "reached: \"%s\". Ending it now with _exit(0).\n", w->mStage.load());
                wolf_quit_write(w->mLog, line);
                _exit(0);
            }
        }
    }

    // Main thread. Arms (or re-arms) the deadline `seconds` from now and records the stage (a string literal).
    void wolf_quit_watchdog_arm(S64 seconds, const char* stage)
    {
        if (!gWolfQuitWatchdog)
        {
            gWolfQuitWatchdog = new WolfQuitWatchdog;
            const std::string log_name = LLError::logFileName();
            if (!log_name.empty())
            {
                gWolfQuitWatchdog->mLog = LLFile::fopen(log_name, "a");
            }
            std::thread(wolf_quit_watchdog_run, gWolfQuitWatchdog).detach();
        }
        gWolfQuitWatchdog->mStage.store(stage);
        gWolfQuitWatchdog->mDeadlineMs.store(wolf_quit_now_ms() + seconds * 1000);
        LL_INFOS("AppInit") << "Quit watchdog (" << stage << "): the process ends itself if still running in "
                            << seconds << " s" << LL_ENDL;
    }

    // Main thread. Records how far the quit has come (a string literal); does nothing before the quit began.
    void wolf_quit_watchdog_stage(const char* stage)
    {
        if (gWolfQuitWatchdog)
        {
            gWolfQuitWatchdog->mStage.store(stage);
        }
    }
}
// [/T1063]

bool LLAppViewer::doFrame()
{
    resumeMainloopTimeout("Main:doFrameStart");
    // [WolfViewer 2026-11-02] a SIGINT / SIGTERM since the last frame (stored by llapp.cpp default_unix_signal_handler):
    // the quit the File menu's Quit ends in (requestQuit: logout request, floaters closed, settings saved), here on the
    // main thread between frames instead of inside the signal handler, where it deadlocked (llapp.h deferQuitSignals).
    // A signal while a quit is already waiting for the logout (from the menu or an earlier signal) ends it at once, as the
    // handler's setQuitting() did then (forceQuit); one after quitting has begun is ignored, as the handler ignored it.
    if (const int quit_signal = LLApp::takeQuitSignal())
    {
        if (isExiting())
        {
            LL_INFOS() << "Signal " << quit_signal << " received while quitting: ignored" << LL_ENDL;
        }
        else if (mQuitRequested)
        {
            LL_INFOS() << "Signal " << quit_signal << " received while logging out: quitting now" << LL_ENDL;
            forceQuit();
        }
        else
        {
            LL_INFOS() << "Signal " << quit_signal << " received: quitting" << LL_ENDL;
            requestQuit();
        }
    }
#ifdef LL_DISCORD
    {
        LL_PROFILE_ZONE_NAMED("discord_callbacks");
        discordpp::RunCallbacks();
    }
#endif

    LL_RECORD_BLOCK_TIME(FTM_FRAME);
    LL_PROFILE_GPU_ZONE("Frame");
    {
    // and now adjust the visuals from previous frame.
    if(LLPerfStats::tunables.userAutoTuneEnabled && LLPerfStats::tunables.tuningFlag != LLPerfStats::Tunables::Nothing)
    {
        LLPerfStats::tunables.applyUpdates();
    }

    LLPerfStats::RecordSceneTime T (LLPerfStats::StatType_t::RENDER_FRAME);
    if (!LLWorld::instanceExists())
    {
        LLWorld::createInstance();
    }

    LLEventPump& mainloop(LLEventPumps::instance().obtain("mainloop"));
    LLSD newFrame;
    LLTimer frameTimer; // <FS:Beq/> relocated - <FS:Ansariel> FIRE-22297: FPS limiter not working properly on Mac/Linux
    {
        LLPerfStats::RecordSceneTime T (LLPerfStats::StatType_t::RENDER_IDLE); // perf stats
// <FS:Beq> profiling enablement.
// This ifdef is optional but better to avoid even low overhead code in main loop where not needed.
#ifdef TRACY_ENABLE
        static bool one_time{false};
        static LLCachedControl<bool> defer_profiling(gSavedSettings, "DeferProfilingUntilConnected");
        if( !one_time && (gFrameCount % 10 == 0) )
        {

            // LL_INFOS() << "Profiler active: " <<  (LLProfiler::active?"True":"False") << LL_ENDL;
            // LL_INFOS() << "deferred_profiling: " <<  (defer_profiling?"True":"False") << LL_ENDL;
            // LL_INFOS() << "connected: " <<  (LL_PROFILE_IS_CONNECTED?"True":"False") << LL_ENDL;

            if( ( !LLProfiler::active ) && ( defer_profiling && LL_PROFILE_IS_CONNECTED ) )
            {
                LLProfiler::active = true;
                gSavedSettings.setBOOL( "ProfilingActive", LLProfiler::active );
                one_time=true; // prevent reset race if we disable manually.
                LL_INFOS() << "Profiler or collector connected" << LL_ENDL;
            }
            if( !defer_profiling )
            {
                // no point in checking if we are not waiting.
                // TODO(Beq): At the moment we have only two options
                // 1) start capturing immediately
                // 2) start capturing only when a profiler is connected
                // Ideally we could have another flag to control profiling at start
                // this would then allow a fully manual enablement.
                one_time = true;
                LL_INFOS() << "Manual profiling control selected" << LL_ENDL;
            }
        }
#endif
// </FS:Beq>
        nd::etw::logFrame(); // <FS:ND> Write the start of each frame. Even if our Provider (Firestorm) would be enabled, this has only light impact. Does nothing on OSX and Linux.
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df LLTrace");
            if (LLFloaterReg::instanceVisible("block_timers"))
            {
                LLTrace::BlockTimer::processTimes();
            }

            LLTrace::get_frame_recording().nextPeriod();
            LLTrace::BlockTimer::logStats();
        }

        LLTrace::get_thread_recorder()->pullFromChildren();

        //clear call stack records
        LL_CLEAR_CALLSTACKS();
    }
    {
        {
            LLPerfStats::RecordSceneTime T(LLPerfStats::StatType_t::RENDER_IDLE); // ensure we have the entire top scope of frame covered (input event and coro)
            WolfVkBridge::LoopTimer wolf_loop_input(WolfVkBridge::LoopStage::kInput);   // [AMD PERF 2026-11-09/] WolfLogFrameRate
            LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df processMiscNativeEvents");
            pingMainloopTimeout("Main:MiscNativeWindowEvents");

            if (gViewerWindow)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("System Messages");
                gViewerWindow->getWindow()->processMiscNativeEvents();
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df gatherInput")
                pingMainloopTimeout("Main:GatherInput");
            }

            if (gViewerWindow)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("System Messages");
                if (!restoreErrorTrap())
                {
                    LL_WARNS() << " Someone took over my signal/exception handler (post messagehandling)!" << LL_ENDL;
                }

                gViewerWindow->getWindow()->gatherInput();
            }

            //memory leaking simulation
            if (gSimulateMemLeak)
            {
                LLFloaterMemLeak* mem_leak_instance =
                    LLFloaterReg::findTypedInstance<LLFloaterMemLeak>("mem_leaking");
                if (mem_leak_instance)
                {
                    mem_leak_instance->idle();
                }
            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df mainloop");
                pingMainloopTimeout("df mainloop");
                // canonical per-frame event
                mainloop.post(newFrame);
            }
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df suspend");
                pingMainloopTimeout("df suspend");
                // give listeners a chance to run
                llcoro::suspend();
                // if one of our coroutines threw an uncaught exception, rethrow it now
                LLCoros::instance().rethrow();
            }
        }

        if (!LLApp::isExiting())
        {
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df MainLoop"); // <FS:Beq/> More appropriate name
                pingMainloopTimeout("Main:JoystickKeyboard");

                // Scan keyboard for movement keys.  Command keys and typing
                // are handled by windows callbacks.  Don't do this until we're
                // done initializing.  JC
                if (gViewerWindow
                    && (gHeadlessClient || gViewerWindow->getWindow()->getVisible())
                    && gViewerWindow->getActive()
                    && !gViewerWindow->getWindow()->getMinimized()
                    && LLStartUp::getStartupState() == STATE_STARTED
                    && (gHeadlessClient || !gViewerWindow->getShowProgress())
                    && !gFocusMgr.focusLocked())
                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df JoystickKeyboard"); // <FS:Beq/> Move this to the right place
                    LLPerfStats::RecordSceneTime T(LLPerfStats::StatType_t::RENDER_IDLE);
                    joystick->scanJoystick();
                    gKeyboard->scanKeyboard();
                    gViewerInput.scanMouse();

                    // <FS:Ansariel> Chalice Yao's crouch toggle
                    static LLCachedControl<bool> fsCrouchToggle(gSavedPerAccountSettings, "FSCrouchToggle");
                    static LLCachedControl<bool> fsCrouchToggleStatus(gSavedPerAccountSettings, "FSCrouchToggleStatus");
                    if (fsCrouchToggle && fsCrouchToggleStatus)
                    {
                        gAgent.moveUp(-1);
                    }
                    // </FS:Ansariel>
                }
            }

            // Update state based on messages, user input, object idle.
            {
                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df pauseMainloopTimeout");
                    pingMainloopTimeout("df idle"); // So that it will be aware of last state.
                    pauseMainloopTimeout(); // *TODO: Remove. Messages shouldn't be stalling for 20+ seconds!
                }

                {
                    LLPerfStats::RecordSceneTime T (LLPerfStats::StatType_t::RENDER_IDLE);
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df idle");
                    WolfVkBridge::LoopTimer wolf_loop_idle(WolfVkBridge::LoopStage::kIdle);   // [AMD PERF 2026-11-09/]
                    WolfVRScreen::framePart(WolfVRScreen::FramePart::Idle, true);   // [VR FRAME PARTS 2026-11-05/]
                    idle();
                    WolfVRScreen::framePart(WolfVRScreen::FramePart::Idle, false);
                }

                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df resumeMainloopTimeout");
                    resumeMainloopTimeout("df idle");
                }
            }

            if (gDoDisconnect && (LLStartUp::getStartupState() == STATE_STARTED))
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("Shutdown:SaveSnapshot");
                pauseMainloopTimeout();
                saveFinalSnapshot();

                WolfMachinima::shutdown();
                WolfRecorder::shutdown();  // [W111 VIDEO 2026-11-24/] a recording finishes and its taps go, before voice goes
                WolfVRAudio::shutdown();   // [VR AUDIO 2026-11-04/] before voice goes
                if (WolfAIMode::instanceExists()) WolfAIMode::instance().shutdown();   // [AI MODE 2026-11-05/] its taps too
                if (LLVoiceClient::instanceExists())
                {
                    LLVoiceClient::getInstance()->terminate();
                }

                disconnectViewer();
                resumeMainloopTimeout("df snapshot n disconnect");
            }

            // Render scene.
            // *TODO: Should we run display() even during gHeadlessClient?  DK 2011-02-18
            if (!LLApp::isExiting() && !gHeadlessClient && gViewerWindow)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df Display");
                WolfVkBridge::LoopTimer wolf_loop_display(WolfVkBridge::LoopStage::kDisplay);   // [AMD PERF 2026-11-09/] incl. probes, snapshots
                pingMainloopTimeout("Main:Display");
                gGLActive = true;

                bool ran_probes_pre_display = false;
                if (gGLManager.mIsNativeVulkan &&
                    LLStartUp::getStartupState() == STATE_STARTED &&
                    !gDisconnected &&
                    !gTeleportDisplay &&
                    !gRestoreGL &&
                    !gWindowResized &&
                    !gResizeScreenTexture &&
                    !gResizeShadowTexture &&
                    !logoutRequestSent() &&
                    gPipeline.mAuxillaryRT.deferredScreen.isComplete() &&
                    gViewerWindow->getActive() &&
                    gViewerWindow->getWindow() &&
                    gViewerWindow->getWindow()->getVisible() &&
                    !gViewerWindow->getWindow()->getMinimized())
                {
                    // Record reflection-probe cubemap updates in the same Vulkan command buffer BEFORE displayFrame()
                    // presents, so one viewer frame consumes one frame-in-flight slot instead of two.
                    LLPerfStats::RecordSceneTime T(LLPerfStats::StatType_t::RENDER_IDLE);
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df Probes PreDisplay");
                    pingMainloopTimeout("Main:Probes");
                    WolfVRScreen::framePart(WolfVRScreen::FramePart::Probes, true);
                    gPipeline.mReflectionMapManager.update();
                    WolfVRScreen::framePart(WolfVRScreen::FramePart::Probes, false);
                    ran_probes_pre_display = true;
                }

                WolfVRScreen::displayFrame();   // [VR STEREO 2026-11-04/] display(), or one display() per eye in VR 3D Mode
                WolfVkBridge::endUnshownFrame();   // [VR 3D POOL 2026-11-09/] a Vulkan frame slot not closed by a present (paused desktop)

                if (LLStartUp::getStartupState() == STATE_STARTED) // <FS:Beq/> FIRE-34590 - Bugsplat caused by updating maps before world is loaded.
                {
                    LLPerfStats::RecordSceneTime T(LLPerfStats::StatType_t::RENDER_IDLE);
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df Snapshot");
                    pingMainloopTimeout("Main:Snapshot");
                    if (!ran_probes_pre_display)
                    {
                        WolfVRScreen::framePart(WolfVRScreen::FramePart::Probes, true);   // [VR FRAME PARTS 2026-11-05/]
                        gPipeline.mReflectionMapManager.update();
                        WolfVRScreen::framePart(WolfVRScreen::FramePart::Probes, false);
                    }
                    LLFloaterSnapshot::update(); // take snapshots
                    LLFloaterSimpleSnapshot::update();
                    LLFloaterFlickr::update(); // <FS:Beq/> FIRE-35002 - Flickr preview not updating whne opened directly from tool tray icon
                    FSFloaterPrimfeed::update(); // <FS:Beq/> Primfeed support
                    WolfVkBridge::endUnshownFrame(); // [NATIVE VULKAN 2026-11-26] submit offscreen probe/snapshot work recorded after present()
                    gGLActive = false;
                }

                if (LLViewerStatsRecorder::instanceExists())
                {
                    LLViewerStatsRecorder::instance().idle();
                }
            }
        }

        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_APP( "df pauseMainloopTimeout2" );
            pingMainloopTimeout("Main:Sleep");

            pauseMainloopTimeout();
        }

        // Sleep and run background threads
        {
            //LL_RECORD_BLOCK_TIME(SLEEP2);
            LL_PROFILE_ZONE_WARN("Sleep2");
            WolfVkBridge::LoopTimer wolf_loop_sleep(WolfVkBridge::LoopStage::kSleep);   // [AMD PERF 2026-11-09/] yields, limiter, texture/mesh updates

            // yield some time to the os based on command line option
            static LLCachedControl<S32> yield_time(gSavedSettings, "YieldTime", -1);
            if(yield_time >= 0)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("Yield");
                LL_PROFILE_ZONE_NUM(yield_time);
                ms_sleep(yield_time);
            }

            if (gNonInteractive)
            {
                S32 non_interactive_ms_sleep_time = 100;
                LLAppViewer::getTextureCache()->pause();
                ms_sleep(non_interactive_ms_sleep_time);
            }

            // yield cooperatively when not running as foreground window
            // and when not quiting (causes trouble at mac's cleanup stage)
            // [VR STAGES 2026-11-04] not while a headset is in VR: then the headset IS the foreground, and this sleep
            // (BackgroundYieldTime, 40 ms a frame) was measured as half of every VR frame when the window lost focus
            // [W114 FRAME RATE 2026-11-26] nor while a video recording runs: the recorder copies each drawn frame, so a
            // 40 ms (or 15 fps) wait would cut the video's frame rate whenever the viewer is behind another window.
            // Source: wolfrecorder.h:76 isRecording() - STARTING or RECORDING (paused or not); wolfrecorder.cpp:1327
            if (!LLApp::isExiting() && !WolfVRStream::headsetInVR() && !WolfRecorder::isRecording()
                && ((gViewerWindow && !gViewerWindow->getWindow()->getVisible())
                    || !gFocusMgr.getAppHasFocus()))
            {
                // Sleep if we're not rendering, or the window is minimized.
                static LLCachedControl<S32> s_background_yield_time(gSavedSettings, "BackgroundYieldTime", 40);
                // <FS:Ansariel> FIRE-32722: Make sure to idle if actually minimized
                //S32 milliseconds_to_sleep = llclamp((S32)s_background_yield_time, 0, 1000);
                S32 milliseconds_to_sleep = llclamp((S32)s_background_yield_time, (gViewerWindow && gViewerWindow->getWindow()->getMinimized()) ? 1 : 0, 1000);
                // </FS:Ansariel>
                // [W114 FRAME RATE 2026-11-26] optional WolfBackgroundFrameLimit cap on top of BackgroundYieldTime
                // (0 = off by default so Preferences > Advanced > BackgroundYieldTime stays in charge and multi-monitor
                // users are not unexpectedly capped to 15 fps). Also stand aside when the window is visible and the user
                // explicitly set BackgroundYieldTime to 0.
                static LLCachedControl<U32> s_background_fps(gSavedSettings, "WolfBackgroundFrameLimit", 0);
                const bool allow_bg_cap = (S32)s_background_yield_time > 0
                    || (gViewerWindow && gViewerWindow->getWindow()->getMinimized());
                if (s_background_fps > 0 && allow_bg_cap && LLStartUp::getStartupState() == STATE_STARTED
                    && !gTeleportDisplay && !logoutRequestSent())
                {
                    const S32 cap_ms = llclamp((S32)((1.0 / (F64)s_background_fps - frameTimer.getElapsedTimeF64()) * 1000.0), 0, 1000);
                    milliseconds_to_sleep = llmax(milliseconds_to_sleep, cap_ms);
                }
                // don't sleep when BackgroundYieldTime set to 0, since this will still yield to other threads
                // of equal priority on Windows
                if (milliseconds_to_sleep > 0)
                {
                    LLPerfStats::RecordSceneTime T ( LLPerfStats::StatType_t::RENDER_SLEEP );
                    ms_sleep(milliseconds_to_sleep);
                    // also pause worker threads during this wait period
                    LLAppViewer::getTextureCache()->pause();
                }
            }

            if (mRandomizeFramerate)
            {
                ms_sleep(rand() % 200);
            }

            if (mPeriodicSlowFrame
                && (gFrameCount % 10 == 0))
            {
                LL_INFOS() << "Periodic slow frame - sleeping 500 ms" << LL_ENDL;
                ms_sleep(500);
            }

            S32 total_work_pending = 0;
            S32 total_io_pending = 0;
            {
                S32 work_pending = 0;
                S32 io_pending = 0;
                F32 max_time = llmin(gFrameIntervalSeconds.value() *10.f, 1.f);
                // <FS:Beq> instrument image decodes
                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("updateTextureThreads");
                work_pending += updateTextureThreads(max_time);
                }   // <FS:Beq/> instrument image decodes

                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("LFS Thread");
                    io_pending += LLLFSThread::updateClass(1);
                }

                if (io_pending > 1000)
                {
                    ms_sleep(llmin(io_pending/100,100)); // give the lfs some time to catch up
                }

                total_work_pending += work_pending ;
                total_io_pending += io_pending ;

            }

            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df gMeshRepo");
                gMeshRepo.update() ;
            }

            if(!total_work_pending) //pause texture fetching threads if nothing to process.
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df getTextureCache");
                LLAppViewer::getTextureCache()->pause();
                LLAppViewer::getTextureFetch()->pause();
            }
            if(!total_io_pending) //pause file threads if nothing to process.
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df LLVFSThread");
                LLLFSThread::sLocal->pause();
            }

            // <FS:Ansariel> FIRE-22297: FPS limiter not working properly on Mac/Linux
            static LLCachedControl<U32> max_fps(gSavedSettings, "FramePerSecondLimit");
            static LLCachedControl<bool> fsLimitFramerate(gSavedSettings, "FSLimitFramerate");
            if (fsLimitFramerate && LLStartUp::getStartupState() == STATE_STARTED && !gTeleportDisplay && !logoutRequestSent() && max_fps > F_APPROXIMATELY_ZERO)
            {
                // Sleep a while to limit frame rate.
                LLPerfStats::RecordSceneTime T ( LLPerfStats::StatType_t::RENDER_FPSLIMIT );
                F32 min_frame_time = 1.f / (F32)max_fps;
                S32 milliseconds_to_sleep = llclamp((S32)((min_frame_time - frameTimer.getElapsedTimeF64()) * 1000.f), 0, 1000);
                if (milliseconds_to_sleep > 0)
                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_APP("sleep2");
                    ms_sleep(milliseconds_to_sleep);
                }
            }
            frameTimer.reset();
            // </FS:Ansariel>
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_APP("df resumeMainloopTimeout");
                resumeMainloopTimeout();
            }
            pingMainloopTimeout("Main:End");
        }
        WolfVkBridge::loopFrameEnd();   // [AMD PERF 2026-11-09/] WolfLogFrameRate: the "main loop per frame" line once a second
    }

    if (LLApp::isExiting())
    {
        wolf_quit_watchdog_arm(WOLF_QUIT_CLEANUP_SECS, "quit started (doFrame)");   // [T1063 QUIT WATCHDOG 2026-11-25/]
        pingMainloopTimeout("Main:qSnapshot");
        // Save snapshot for next time, if we made it through initialization
        if (STATE_STARTED == LLStartUp::getStartupState())
        {
            saveFinalSnapshot();
        }

        pingMainloopTimeout("Main:TerminateVoice");
        WolfMachinima::shutdown();
        WolfRecorder::shutdown();  // [W111 VIDEO 2026-11-24/] a recording finishes and its taps go first
        WolfVRAudio::shutdown();   // [VR AUDIO 2026-11-04/] the headset's taps off the sound engine and voice first
        if (WolfAIMode::instanceExists()) WolfAIMode::instance().shutdown();   // [AI MODE 2026-11-05/] its taps too
        if (LLVoiceClient::instanceExists())
        {
            LLVoiceClient::getInstance()->terminate();
        }

        pingMainloopTimeout("Main:TerminatePump");
        delete gServicePump;
        gServicePump = NULL;

        destroyMainloopTimeout();

        LL_INFOS() << "Exiting main_loop" << LL_ENDL;
    }
    }LLPerfStats::StatsRecorder::endFrame();

    // Not viewer's fault if something outside frame
    // pauses viewer (ex: macOS doesn't call oneFrame),
    // so stop tracking on exit.
    pauseMainloopTimeout();
    LL_PROFILER_FRAME_END;

    return ! LLApp::isRunning();
}

S32 LLAppViewer::updateTextureThreads(F32 max_time)
{
    size_t work_pending = 0;
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_APP("Texture Cache");
        work_pending += LLAppViewer::getTextureCache()->update(max_time); // unpauses the texture cache thread
    }
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_APP("Image Decode");
        work_pending += LLAppViewer::getImageDecodeThread()->update(max_time); // unpauses the image thread
    }
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_APP("Image Fetch");
        work_pending += LLAppViewer::getTextureFetch()->update(max_time); // unpauses the texture fetch thread
    }
    return static_cast<S32>(work_pending);
}

void LLAppViewer::flushLFSIO()
{
    S32 pending = LLLFSThread::updateClass(0);
    if (pending > 0)
    {
        LL_INFOS() << "Waiting for pending IO to finish: " << pending << LL_ENDL;
        while (1)
        {
            pending = LLLFSThread::updateClass(0);
            if (!pending)
            {
                break;
            }
            ms_sleep(100);
        }
    }
}

bool LLAppViewer::cleanup()
{
    // [W104 FEATFIX review 2 2026-11-11] the Greedy session (a singleton, which outlives gTextureList.shutdown() and
    // LLUIImageList::cleanUp() below) lets go of its dice textures first
    if (WolfGreedyGame::instanceExists()) WolfGreedyGame::instance().releaseImages();
#if LL_VELOPACK
    // Apply any pending Velopack update before shutdown
    if (velopack_is_update_pending())
    {
        LL_INFOS("AppInit") << "Applying pending Velopack update on shutdown..." << LL_ENDL;
        velopack_apply_pending_update(velopack_should_restart_after_update());
    }
    velopack_cleanup();
#endif

    // <WolfViewer 2026-10-02/> stop and join an update download before the HTTP stack goes away
    wolf_quit_watchdog_stage("cleanup started");   // [T1063 QUIT WATCHDOG 2026-11-25/]
    WolfUpdate::shutdown();

    // [VR PIPE 2026-11-03/] close the headset connection and join the headset server threads
    WolfVRStream::shutdown();

    // [WOLF DJ 2026-10-04/] capture streams, the voice tap and the mixer/sender threads, before
    // the voice engine and the audio engine go away
    WolfDJMixer::instance().shutdown();
    WolfDJPlayer::instance().shutdown();
    WolfDJJingles::instance().shutdown();   // [WOLF DJ 2026-10-05] jingle pads

    //ditch LLVOAvatarSelf instance
    gAgentAvatarp = NULL;

    LLNotifications::instance().clear();

    // workaround for DEV-35406 crash on shutdown
    LLEventPumps::instance().reset(true);

    GrowlManager::destroyManager(); // <FS> Growl support

    //dump scene loading monitor results
    if (LLSceneMonitor::instanceExists())
    {
        if (!isSecondInstance())
        {
            std::string dump_path = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "scene_monitor_results.csv");
            LLSceneMonitor::instance().dumpToFile(dump_path);
        }
        LLSceneMonitor::deleteSingleton();
    }

    // There used to be an 'if (LLFastTimerView::sAnalyzePerformance)' block
    // here, completely redundant with the one that occurs later in this same
    // function. Presumably the duplication was due to an automated merge gone
    // bad. Not knowing which instance to prefer, we chose to retain the later
    // one because it happens just after mFastTimerLogThread is deleted. This
    // comment is in case we guessed wrong, so we can move it here instead.

#if LL_LINUX
    // remove any old breakpad minidump files from the log directory
    if (! isError())
    {
        std::string logdir = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "");
        gDirUtilp->deleteFilesInDir(logdir, "*-*-*-*-*.dmp");
    }
#endif

    // Kill off LLLeap objects. We can find them all because LLLeap is derived
    // from LLInstanceTracker.
    LLLeap::instance_snapshot().deleteAll();

    //flag all elements as needing to be destroyed immediately
    // to ensure shutdown order
    LLMortician::setZealous(true);

    // Give any remaining SLPlugin instances a chance to exit cleanly.
    wolf_quit_watchdog_stage("cleanup: media plugins told to exit");   // [T1063 QUIT WATCHDOG 2026-11-25/]
    LLPluginProcessParent::shutdown();

    disconnectViewer();
    LLViewerCamera::deleteSingleton();

    LL_INFOS() << "Viewer disconnected" << LL_ENDL;

    if (gKeyboard)
    {
        gKeyboard->resetKeys();
    }

    display_cleanup();

    release_start_screen(); // just in case

    LLError::logToFixedBuffer(NULL); // stop the fixed buffer recorder

    LL_INFOS() << "Cleaning Up" << LL_ENDL;

    // <FS:Zi> Backup Settings
    if(mSaveSettingsOnExit)
    {
    // </FS:Zi>
    // FIRE-4871: Save per-account settings earlier -- TS
    std::string per_account_settings_file = gSavedSettings.getString("PerAccountSettingsFile");
    if (per_account_settings_file.empty())
    {
        LL_INFOS() << "Not saving per-account settings; don't know the account name yet." << LL_ENDL;
    }
    // Only save per account settings if the previous login succeeded, otherwise
    // we might end up with a cleared out settings file in case a previous login
    // failed after loading per account settings. -Zi
    else if (!mSavePerAccountSettings)
    {
        LL_INFOS() << "Not saving per-account settings; last login was not successful." << LL_ENDL;
    }
    else
    {
        gSavedPerAccountSettings.saveToFile(per_account_settings_file, true);
        LL_INFOS() << "First time: Saved per-account settings to " <<
                per_account_settings_file << LL_ENDL;
    }
    gSavedSettings.saveToFile(gSavedSettings.getString("ClientSettingsFile"), true);
    // /FIRE-4871
    // <FS:Zi> Backup Settings
    }
    else
    {
        LL_INFOS() << "Not saving settings, to prevent settings restore failure." << LL_ENDL;
    }
    // </FS:Zi>

    // shut down mesh streamer
    gMeshRepo.shutdown();

    // <FS:ND> FIRE-8385 Crash on exit in Havok. It is hard to say why it happens, as we only have the binary Havok blob. This is a hack around it.
    // Due to the fact the process is going to die anyway, the OS will clean up any reources left by not calling quitSystem.
    // The OpenSim version does not use Havok, it is okay to call shutdown then.
#ifndef HAVOK_TPV
    // shut down Havok
    LLPhysicsExtensions::quitSystem();
#endif // </FS:ND>

    // <FS:ND> FIRE-20152; save avatar render settings during cleanup, not in the dtor of the static instance.
    // Otherwise the save will happen during crt termination when most of the viewers infrastructure is in a non deterministic state
    if( FSAvatarRenderPersistence::instanceExists() )
        FSAvatarRenderPersistence::getInstance()->deleteSingleton();
    // </FS:ND>

    // [WOLF GAME 2026-10-09] The roleplay tags hold LLHUDText pointers; drop them first.
    if (WolfGame::instanceExists())
    {
        WolfGame::instance().releaseTags();
    }
    // Must clean up texture references before viewer window is destroyed.
    if(LLHUDManager::instanceExists())
    {
        LLHUDManager::getInstance()->updateEffects();
        LLHUDObject::updateAll();
        LLHUDManager::getInstance()->cleanupEffects();
        LLHUDObject::cleanupHUDObjects();
        LL_INFOS() << "HUD Objects cleaned up" << LL_ENDL;
    }

    LLKeyframeDataCache::clear();

    // End TransferManager before deleting systems it depends on (Audio, AssetStorage)
#if 0 // this seems to get us stuck in an infinite loop...
    gTransferManager.cleanup();
#endif

    // Note: this is where gWorldMap used to be deleted.

    // Note: this is where gHUDManager used to be deleted.
    if(LLHUDManager::instanceExists())
    {
        LLHUDManager::getInstance()->shutdownClass();
    }

    delete gAssetStorage;
    gAssetStorage = NULL;

    LLPolyMesh::freeAllMeshes();

    LLStartUp::cleanupNameCache();

    // Note: this is where gLocalSpeakerMgr and gActiveSpeakerMgr used to be deleted.

    if (LLWorldMap::instanceExists())
    {
        LLWorldMap::getInstance()->reset(); // release any images
    }

    LLCalc::cleanUp();

    LL_INFOS() << "Global stuff deleted" << LL_ENDL;

    if (gAudiop)
    {
        LL_INFOS() << "Shutting down audio" << LL_ENDL;
        wolf_quit_watchdog_stage("cleanup: audio engine shutting down");   // [T1063 QUIT WATCHDOG 2026-11-25/]

        // be sure to stop the internet stream cleanly BEFORE destroying the interface to stop it.
        gAudiop->stopInternetStream();
        // shut down the streaming audio sub-subsystem first, in case it relies on not outliving the general audio subsystem.
        // <FS> FMOD fixes
        // LLStreamingAudioInterface *sai = gAudiop->getStreamingAudioImpl();
        // delete sai;
        // gAudiop->setStreamingAudioImpl(NULL);

        // shut down the audio subsystem
        gAudiop->shutdown();

        delete gAudiop;
        gAudiop = NULL;
    }

    // Note: this is where LLFeatureManager::getInstance()-> used to be deleted.

    // Patch up settings for next time
    // Must do this before we delete the viewer window,
    // such that we can suck rectangle information out of
    // it.
    cleanupSavedSettings();
    LL_INFOS() << "Settings patched up" << LL_ENDL;
    wolf_quit_watchdog_stage("cleanup: settings saved");   // [T1063 QUIT WATCHDOG 2026-11-25/]

    // delete some of the files left around in the cache.
    removeCacheFiles("*.wav");
    removeCacheFiles("*.tmp");
    removeCacheFiles("*.lso");
    removeCacheFiles("*.out");
    // <FS:Ansariel> Sound cache
    //removeCacheFiles("*.dsf");
    if (!gSavedSettings.getBOOL("FSKeepUnpackedCacheFiles"))
    {
        gDirUtilp->deleteFilesInDir(gDirUtilp->getExpandedFilename(LL_PATH_FS_SOUND_CACHE, ""), "*.dsf");
    }
    // </FS:Ansariel>
    removeCacheFiles("*.bodypart");
    removeCacheFiles("*.clothing");

    LL_INFOS() << "Cache files removed" << LL_ENDL;

    LL_INFOS() << "Shutting down Views" << LL_ENDL;

    // Destroy the UI
    if( gViewerWindow)
        gViewerWindow->shutdownViews();

    LL_INFOS() << "Cleaning up Inventory" << LL_ENDL;

    // Cleanup Inventory after the UI since it will delete any remaining observers
    // (Deleted observers should have already removed themselves)
    gInventory.cleanupInventory();

    LLCoros::getInstance()->printActiveCoroutines();

    LL_INFOS() << "Cleaning up Selections" << LL_ENDL;

    // Clean up selection managers after UI is destroyed, as UI may be observing them.
    // Clean up before GL is shut down because we might be holding on to objects with texture references
    LLSelectMgr::cleanupGlobals();

    LL_INFOS() << "Cleaning up Objects" << LL_ENDL;

    LLViewerObject::cleanupVOClasses();

    SUBSYSTEM_CLEANUP(LLAvatarAppearance);

    SUBSYSTEM_CLEANUP(LLPostProcess);

    LLTracker::cleanupInstance();

    // *FIX: This is handled in LLAppViewerWin32::cleanup().
    // I'm keeping the comment to remember its order in cleanup,
    // in case of unforseen dependency.
    //#if LL_WINDOWS
    //  gDXHardware.cleanup();
    //#endif // LL_WINDOWS

    LLVolumeMgr* volume_manager = LLPrimitive::getVolumeManager();
    if (!volume_manager->cleanup())
    {
        LL_WARNS() << "Remaining references in the volume manager!" << LL_ENDL;
    }
    LLPrimitive::cleanupVolumeManager();

    LL_INFOS() << "Additional Cleanup..." << LL_ENDL;

    LLViewerParcelMgr::cleanupGlobals();

    // *Note: this is where gViewerStats used to be deleted.

    //end_messaging_system();

    LLPrimitive::cleanupVolumeManager();
    SUBSYSTEM_CLEANUP(LLWorldMapView);
    SUBSYSTEM_CLEANUP(LLFolderViewItem);

    LL_INFOS() << "Saving Data" << LL_ENDL;

    // Store the time of our current logoff
    gSavedPerAccountSettings.setU32("LastLogoff", (U32)time_corrected());

    if (LLEnvironment::instanceExists())
    {
        //Store environment settings if necessary
        LLEnvironment::getInstance()->saveToSettings();
    }

    AOEngine::deleteSingleton();

    // Must do this after all panels have been deleted because panels that have persistent rects
    // save their rects on delete.
    if(mSaveSettingsOnExit)     // <FS:Zi> Backup Settings
    {
        gSavedSettings.saveToFile(gSavedSettings.getString("ClientSettingsFile"), true);

    LLUIColorTable::instance().saveUserSettings();

//<Firestorm Skin Cleanup>
    std::string skinSaved = gSavedSettings.getString("SkinCurrent");
    std::string themeSaved = gSavedSettings.getString("SkinCurrentTheme");
    if ((skinSaved != mCurrentSkin) || (themeSaved != mCurrentSkinTheme))
    {
        LL_INFOS() << "Clearing skin colors." << LL_ENDL;
        // Implementation to only purge skin colors
        LLUIColorTable::instance().saveUserSettingsPaletteOnly();

    }
//</Firestorm Skip Cleanup>
    }   // <FS:Zi> Backup Settings


    // <FS:Zi> Backup Settings
    if(mSaveSettingsOnExit)
    {
    std::string per_account_settings_file = gSavedSettings.getString("PerAccountSettingsFile");
    // </FS:Zi>
    // PerAccountSettingsFile should be empty if no user has been logged on.
    // *FIX:Mani This should get really saved in a "logoff" mode.
    // FIRE-4871: use the same file we picked out earlier -- TS
    if (per_account_settings_file.empty())
    {
        LL_INFOS() << "Not saving per-account settings; don't know the account name yet." << LL_ENDL;
    }
    // Only save per account settings if the previous login succeeded, otherwise
    // we might end up with a cleared out settings file in case a previous login
    // failed after loading per account settings.
    else if (!mSavePerAccountSettings)
    {
        LL_INFOS() << "Not saving per-account settings; last login was not successful." << LL_ENDL;
    }
    else
    {
        gSavedPerAccountSettings.saveToFile(per_account_settings_file, true);
        LL_INFOS() << "Second time: Saved per-account settings to " <<
                per_account_settings_file << LL_ENDL;

        if (LLViewerParcelAskPlay::instanceExists())
        {
            LLViewerParcelAskPlay::getInstance()->saveSettings();
        }
    }
    // <FS:Zi> Backup Settings
    }
    else
    {
        LL_INFOS() << "Not saving settings, to prevent settings restore failure." << LL_ENDL;
    }
    // </FS:Zi>

    // We need to save all crash settings, even if they're defaults [see LLCrashLogger::loadCrashBehaviorSetting()]
    gCrashSettings.saveToFile(gSavedSettings.getString("CrashSettingsFile"), false);

    //std::string warnings_settings_filename = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, getSettingsFilename("Default", "Warnings"));
    std::string warnings_settings_filename = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, getSettingsFilename("User", "Warnings"));
    if(mSaveSettingsOnExit)     // <FS:Zi> Backup Settings
    gWarningSettings.saveToFile(warnings_settings_filename, true);

    // Save URL history file
    if(mSaveSettingsOnExit)     // <FS:Zi> Backup Settings
    LLURLHistory::saveFile("url_history.xml");

    // save mute list. gMuteList used to also be deleted here too.
    if (gAgent.isInitialized() && LLMuteList::instanceExists())
    {
        LLMuteList::getInstance()->cache(gAgent.getID());
    }

    //save call log list
    if (LLConversationLog::instanceExists())
    {
        LLConversationLog::instance().cache();
    }

    clearSecHandler();

    if (mPurgeCacheOnExit)
    {
        LL_INFOS() << "Purging all cache files on exit" << LL_ENDL;
        gDirUtilp->deleteFilesInDir(gDirUtilp->getExpandedFilename(LL_PATH_CACHE,""), "*.*");
        // <FS:Ansariel> Sound cache
        gDirUtilp->deleteFilesInDir(gDirUtilp->getExpandedFilename(LL_PATH_FS_SOUND_CACHE, ""), "*.*");
    }

    writeDebugInfo();

    LLLocationHistory::getInstance()->save();

    LLAvatarIconIDCache::getInstance()->save();

    // Stop the plugin read thread if it's running.
    LLPluginProcessParent::setUseReadThread(false);

    LL_INFOS() << "Shutting down Threads" << LL_ENDL;

    // Let threads finish
    LLTimer idleTimer;
    idleTimer.reset();
    const F64 max_idle_time = 5.f; // 5 seconds
    while(1)
    {
        S32 pending = 0;
        pending += static_cast<S32>(LLAppViewer::getTextureCache()->update(1)); // unpauses the worker thread
        pending += static_cast<S32>(LLAppViewer::getImageDecodeThread()->update(1)); // unpauses the image thread
        pending += static_cast<S32>(LLAppViewer::getTextureFetch()->update(1)); // unpauses the texture fetch thread
        pending += LLLFSThread::updateClass(0);
        F64 idle_time = idleTimer.getElapsedTimeF64();
        if(!pending)
        {
            break ; //done
        }
        else if(idle_time >= max_idle_time)
        {
            LL_WARNS() << "Quitting with pending background tasks." << LL_ENDL;
            break;
        }
    }

    if (mPurgeUserDataOnExit)
    {
        // Ideally we should not save anything from this session since it is going to be purged now,
        // but this is a very 'rare' case (user deleting himself), not worth overcomplicating 'save&cleanup' code
        std::string user_path = gDirUtilp->getOSUserAppDir() + gDirUtilp->getDirDelimiter() + LLStartUp::getUserId();
        gDirUtilp->deleteDirAndContents(user_path);
    }

    // Delete workers first
    // shotdown all worker threads before deleting them in case of co-dependencies
    mAppCoreHttp.requestStop();
    sTextureFetch->shutdown();
    sTextureCache->shutdown();
    sImageDecodeThread->shutdown();
    sPurgeDiskCacheThread->shutdown();
    if (mGeneralThreadPool)
    {
        mGeneralThreadPool->close();
    }

    sTextureFetch->shutDownTextureCacheThread() ;
    LLLFSThread::sLocal->shutdown();

    LL_INFOS() << "Shutting down OpenGL" << LL_ENDL;

    // Shut down OpenGL
    if (gViewerWindow)
    {
        gViewerWindow->shutdownGL();

        // Destroy window, and make sure we're not fullscreen
        // This may generate window reshape and activation events.
        // Therefore must do this before destroying the message system.
        delete gViewerWindow;
        gViewerWindow = NULL;
        LL_INFOS() << "ViewerWindow deleted" << LL_ENDL;
        wolf_quit_watchdog_stage("cleanup: window closed");   // [T1063 QUIT WATCHDOG 2026-11-25/]
    }

    LLSplashScreen::show();
    LLSplashScreen::update(LLTrans::getString("ShuttingDown"));

    LL_INFOS() << "Cleaning up Keyboard & Joystick" << LL_ENDL;

    // viewer UI relies on keyboard so keep it aound until viewer UI isa gone
    delete gKeyboard;
    gKeyboard = NULL;

    if (LLViewerJoystick::instanceExists())
    {
        // Turn off Space Navigator and similar devices
        LLViewerJoystick::getInstance()->terminate();
    }

    LL_INFOS() << "Shutting down message system" << LL_ENDL;
    wolf_quit_watchdog_stage("cleanup: message system, HTTP and worker threads");   // [T1063 QUIT WATCHDOG 2026-11-25/]
    end_messaging_system();

    // Non-LLCurl libcurl library
    mAppCoreHttp.cleanup();

    SUBSYSTEM_CLEANUP(LLFilePickerThread);
    SUBSYSTEM_CLEANUP(LLDirPickerThread);

    //MUST happen AFTER SUBSYSTEM_CLEANUP(LLCurl)
    delete sTextureCache;
    sTextureCache = NULL;
    if (sTextureFetch)
    {
        sTextureFetch->shutdown();
        sTextureFetch->waitOnPending();
        delete sTextureFetch;
        sTextureFetch = NULL;
    }
    delete sImageDecodeThread;
    sImageDecodeThread = NULL;
    delete mFastTimerLogThread;
    mFastTimerLogThread = NULL;
    delete sPurgeDiskCacheThread;
    sPurgeDiskCacheThread = NULL;
    delete mGeneralThreadPool;
    mGeneralThreadPool = NULL;
    // <FS:TJ> For CEF cache purging in a background thread
    delete mCefCachePurgeThread;
    mCefCachePurgeThread = NULL;
    // </FS:TJ>

    if (LLFastTimerView::sAnalyzePerformance)
    {
        LL_INFOS() << "Analyzing performance" << LL_ENDL;

        std::string baseline_name = LLTrace::BlockTimer::sLogName + "_baseline.slp";
        std::string current_name  = LLTrace::BlockTimer::sLogName + ".slp";
        std::string report_name   = LLTrace::BlockTimer::sLogName + "_report.csv";

        LLFastTimerView::doAnalysis(
            gDirUtilp->getExpandedFilename(LL_PATH_LOGS, baseline_name),
            gDirUtilp->getExpandedFilename(LL_PATH_LOGS, current_name),
            gDirUtilp->getExpandedFilename(LL_PATH_LOGS, report_name));
    }

    SUBSYSTEM_CLEANUP(LLMetricPerformanceTesterBasic) ;

    LL_INFOS() << "Cleaning up Media and Textures" << LL_ENDL;
    wolf_quit_watchdog_stage("cleanup: media, textures and singletons");   // [T1063 QUIT WATCHDOG 2026-11-25/]

    //Note:
    //SUBSYSTEM_CLEANUP(LLViewerMedia) has to be put before gTextureList.shutdown()
    //because some new image might be generated during cleaning up media. --bao
    gGLTFMaterialList.flushMaterials(); // release LLFetchedGLTFMaterial textures before GL/Vulkan & sImageList teardown
    gTextureList.shutdown(); // shutdown again in case a callback added something
    LLUIImageList::getInstance()->cleanUp();

    SUBSYSTEM_CLEANUP(LLImage);
    SUBSYSTEM_CLEANUP(LLLFSThread);

    LL_INFOS() << "Misc Cleanup" << LL_ENDL;

    gSavedSettings.cleanup();
    LLUIColorTable::instance().clear();

    LLWatchdog::getInstance()->cleanup();

    LLViewerAssetStatsFF::cleanup();

    // If we're exiting to launch an URL, do that here so the screen
    // is at the right resolution before we launch IE.
    if (!gLaunchFileOnQuit.empty())
    {
        LL_INFOS() << "Launch file on quit." << LL_ENDL;
#if LL_WINDOWS
        // Indicate an application is starting.
        SetCursor(LoadCursor(NULL, IDC_WAIT));
#endif

        // HACK: Attempt to wait until the screen res. switch is complete.
        ms_sleep(1000);

        LLWeb::loadURLExternal( gLaunchFileOnQuit, false );
        LL_INFOS() << "File launched." << LL_ENDL;
    }
    // make sure nothing uses applyProxySettings by this point.
    LL_INFOS() << "Cleaning up LLProxy." << LL_ENDL;
    SUBSYSTEM_CLEANUP(LLProxy);
    LLCore::LLHttp::cleanup();

    ll_close_fail_log();

    LLError::LLCallStacks::cleanup();
    LL::GLTFSceneManager::deleteSingleton();
    LLEnvironment::deleteSingleton();
    LLSelectMgr::deleteSingleton();
    LLViewerStatsRecorder::deleteSingleton();
    LLViewerEventRecorder::deleteSingleton();
    LLWorld::deleteSingleton();
    LLVoiceClient::deleteSingleton();
    LLUI::deleteSingleton();

    // It's not at first obvious where, in this long sequence, a generic cleanup
    // call OUGHT to go. So let's say this: as we migrate cleanup from
    // explicit hand-placed calls into the generic mechanism, eventually
    // all cleanup will get subsumed into the generic call. So the calls you
    // still see above are calls that MUST happen before the generic cleanup
    // kicks in.

    // This calls every remaining LLSingleton's cleanupSingleton() and
    // deleteSingleton() methods.
    LLSingletonBase::deleteAll();

    LLUICtrlFactory::deleteSingleton();

    LLSplashScreen::hide();

    LL_INFOS() << "Goodbye!" << LL_ENDL;
    // [T1063 QUIT WATCHDOG 2026-11-25] What is left (~LLAppViewer, the platform's own exit: AppKit after NSTerminateNow on
    // macOS, returning from main elsewhere, then the runtime's exit()) takes well under a second; bound it.
    wolf_quit_watchdog_arm(WOLF_QUIT_AFTER_CLEANUP_SECS, "cleanup finished (Goodbye!) - process exit");

    removeDumpDir();

    // return 0;
    return true;
}

void LLAppViewer::initGeneralThread()
{
    if (mGeneralThreadPool)
    {
        return;
    }

    mGeneralThreadPool = new LL::ThreadPool("General", 3);
    mGeneralThreadPool->start();
}

bool LLAppViewer::initThreads()
{
    LL_PROFILE_ZONE_SCOPED;

    static const bool enable_threads = true;

    LLImage::initClass(gSavedSettings.getBOOL("TextureNewByteRange"),gSavedSettings.getS32("TextureReverseByteRange"));

    LLLFSThread::initClass(enable_threads && true); // TODO: fix crashes associated with this shutdo

    //auto configure thread count
    LLSD threadCounts = gSavedSettings.getLLSD("ThreadPoolSizes");

    // get the number of concurrent threads that can run
    S32 cores = std::thread::hardware_concurrency();
#if LL_DARWIN
    if (!gGLManager.mIsApple)
    {
        cores /= 2;
    }
#endif
    U32 max_cores = gSavedSettings.getU32("EmulateCoreCount");
    if (max_cores != 0)
    {
        cores = llmin(cores, (S32) max_cores);
    }

    // The only configurable thread count right now is ImageDecode
    // The viewer typically starts around 8 threads not including image decode,
    // so try to leave at least one core free
    // <FS:Ansariel> Override image decode thread config
    //S32 image_decode_count = llclamp(cores - 6, 2, 16);
    S32 image_decode_count = llclamp(cores - 4, 2, 8);
    if (auto max_decodes = gSavedSettings.getU32("FSImageDecodeThreads"); max_decodes > 0)
    {
        image_decode_count = llclamp((S32)max_decodes, 1, 32);
    }
    // <FS:Ansariel>
    threadCounts["ImageDecode"] = image_decode_count;
    gSavedSettings.setLLSD("ThreadPoolSizes", threadCounts);

    // Image decoding
    LLAppViewer::sImageDecodeThread = new LLImageDecodeThread(enable_threads && true);
    LLAppViewer::sTextureCache = new LLTextureCache(enable_threads && true);
    LLAppViewer::sTextureFetch = new LLTextureFetch(LLAppViewer::getTextureCache(),
                                                    enable_threads && true,
                                                    app_metrics_qa_mode);

    // general task background thread (LLPerfStats, etc)
    LLAppViewer::instance()->initGeneralThread();

    LLAppViewer::sPurgeDiskCacheThread = new LLPurgeDiskCacheThread();

    if (LLTrace::BlockTimer::sLog || LLTrace::BlockTimer::sMetricLog)
    {
        LLTrace::BlockTimer::setLogLock(new LLMutex());
        mFastTimerLogThread = new LLFastTimerLogThread(LLTrace::BlockTimer::sLogName);
        mFastTimerLogThread->start();
    }

    // Mesh streaming and caching
    gMeshRepo.init();

    LLFilePickerThread::initClass();
    LLDirPickerThread::initClass();

    // *FIX: no error handling here!
    return true;
}

// Callback for all LL_ERROR calls
void errorCallback(LLError::ELevel level, const std::string &error_string)
{
    if (level == LLError::LEVEL_ERROR)
    {
        LLStringUtil::format_map_t map;
        map["ERROR_DETAILS"]=error_string;
        std::string error_display_string=LLTrans::getString("MBApplicationErrorDetails",map);

        // <FS:Ansariel> If we crash before loading the configuration, LLTrans
        //               won't be able to find the localized string, so we
        //               fall back to the English version instead of showing
        //               a dialog saying "MissingString("<LocalizationStringId>".
        std::string caption = LLTrans::getString("MBApplicationError");

        if (error_display_string.find("MissingString(") != std::string::npos)
        {
            error_display_string = "We are sorry, but WolfViewer has crashed and needs to be closed. If you see this issue happening repeatedly, please contact our support team and submit the following message:\n\n[ERROR_DETAILS]";
            LLStringUtil::format(error_display_string, map);
        }
        if (caption.find("MissingString(") != std::string::npos)
        {
            caption = "Application Error - Don't Panic";
        }
        // </FS:Ansariel>

#if !LL_RELEASE_FOR_DOWNLOAD
        // <FS:Ansariel> Changed to fix missing string error upon early crash
        //if (OSBTN_CANCEL == OSMessageBox(error_display_string, LLTrans::getString("MBApplicationError"), OSMB_OKCANCEL))
        if (OSBTN_CANCEL == OSMessageBox(error_display_string, caption, OSMB_OKCANCEL))
            return;
#else
        // <FS:Ansariel> Changed to fix missing string error upon early crash
        //OSMessageBox(error_display_string, LLTrans::getString("MBApplicationError"), OSMB_OK);
        OSMessageBox(error_display_string, caption, OSMB_OK);
#endif // !LL_RELEASE_FOR_DOWNLOAD

        gDebugInfo["FatalMessage"] = error_string;
        // We're not already crashing -- we simply *intend* to crash. Since we
        // haven't actually trashed anything yet, we can afford to write the whole
        // static info file.
        LLAppViewer::instance()->writeDebugInfo();

        std::string error_marker_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, ERROR_MARKER_FILE_NAME);
        if (!LLAPRFile::isExist(error_marker_file, NULL, LL_APR_RB))
        {
            // If marker doesn't exist, create a marker with llerror code for next launch
            // otherwise don't override existing file
            LLAppViewer::instance()->createErrorMarker(LAST_EXEC_LLERROR_CRASH);
        }
    }
}

// [T943 2026-11-20] Lacey Nutmeg, fourth time, each the first start after an update: W107's folder had no
// skins/default/xui/en/strings.xml, so initStrings showed LLUserWarningMsg::showMissingFiles ("couldn't access some of the
// files ... reinstall"), then its LL_ERRS showed errorCallback's "We are sorry ... crashed" and crashed on purpose
// (LAST_EXEC_LLERROR_CRASH, a crash stack, a staff crash ticket). Paul: one plain, kind message and a clean exit instead.
// Declared in llappviewer.h.
// Clean exit, as LLAppViewer::fastQuit: removeMarkerFiles (the next start is not taken as a crash or a freeze), then
// _exit - not exit(), "because normal cleanup depends too much on successful startup" (the QAModeTermCode fatal function in
// LLAppViewer::init). No error marker either: the next start, after a reinstall, is an ordinary one. removeDumpDir as on
// any clean exit; a crash report is only ever made from a dump folder holding crash_stack.txt or the minidump
// (wolfcrashreport.cpp find_crashes), which only a crash handler writes, and nothing here crashes.
// The installer's marker: installer_template.nsi writes "$INSTDIR\WolfViewerInstalling.txt" with the WolfViewerInstallerRunning
// mutex and deletes it at the end of its section; the viewer's exe is in $INSTDIR (llappviewerwin32.cpp wolfInstallerState).
// wWinMain has already stopped, before this, for an installer still at work on this folder, so a marker found here was left
// by an installer that stopped part way (or has been stuck for more than WOLF_INSTALLER_STUCK_SECS). Only the Windows
// installer writes it; elsewhere the general wording is used.
void wolfExitProgramFilesMissing(const std::string& detail)
{
    // One message. A second thread that arrives here waits for the first one's _exit; the same thread arriving again (from
    // inside the message box) leaves at once.
    static std::atomic_flag s_entered = ATOMIC_FLAG_INIT;
    static std::atomic<std::thread::id> s_owner{};
    if (s_entered.test_and_set())
    {
        if (s_owner.load() == std::this_thread::get_id())
        {
            _exit(WOLF_EXIT_PROGRAM_FILES_MISSING);
        }
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }
    s_owner.store(std::this_thread::get_id());

    LLError::setAlwaysFlush(true);
    const std::string marker = gDirUtilp->getExecutableDir() + gDirUtilp->getDirDelimiter() + "WolfViewerInstalling.txt";
    const bool unfinished_install = LLFile::isfile(marker);
    LL_WARNS("InitInfo") << "WolfViewer's own program files are missing or unreadable: " << detail
                         << (unfinished_install ? " (installer marker " + marker + " left behind)" : std::string())
                         << "; telling the resident and exiting with code " << WOLF_EXIT_PROGRAM_FILES_MISSING << LL_ENDL;
    LL_WARNS("InitInfo") << LLError::LLStacktrace() << LL_ENDL;
    gDirUtilp->dumpCurrentDirectories(LLError::LEVEL_WARN);

    // Plain English, not LLTrans: strings.xml may be one of the missing files.
#if LL_WINDOWS
    const std::string reinstall = "Please download WolfViewer again from wolf-grid.com and run the installer.";
#else
    const std::string reinstall = "Please download WolfViewer again from wolf-grid.com and install it.";
#endif
    const std::string text = (unfinished_install
        ? std::string("The last WolfViewer update didn't finish installing, so some of its files are missing.")
        : std::string("Some of WolfViewer's files are missing, so it can't start. This usually means the last update "
                      "didn't finish installing."))
        + "\n\n" + reinstall + "\n\nYour account, inventory and settings are safe.";

    LLAppViewer* app = LLAppViewer::instance();
    if (app && on_main_thread())
    {
        app->pauseMainloopTimeout();   // no watchdog kill while the box is up (as errorHandler)
    }
    OSMessageBox(text, "WolfViewer", OSMB_OK);

    if (app)
    {
        app->removeMarkerFiles();
        app->removeDumpDir();
    }
    LL_INFOS("InitInfo") << "Closed: program files missing" << LL_ENDL;
    _exit(WOLF_EXIT_PROGRAM_FILES_MISSING);
}

namespace
{
    std::atomic<bool> gOutOfMemorySignaled{false};
    std::atomic<bool> gOutOfMemoryDialogShown{false};
}

bool LLAppViewer::outOfMemorySignaled()
{
    return gOutOfMemorySignaled.load(std::memory_order_acquire);
}

// Callback for LLError::LLUserWarningMsg
void errorHandler(const std::string& title_string, const std::string& message_string, S32 code)
{
    // message is going to hang viewer, create marker first
    switch (code)
    {
    case LLError::LLUserWarningMsg::ERROR_OTHER:
        LLAppViewer::instance()->createErrorMarker(LAST_EXEC_OTHER_CRASH);
        break;
    case LLError::LLUserWarningMsg::ERROR_BAD_ALLOC:
        gOutOfMemorySignaled.store(true, std::memory_order_release);
        LLAppViewer::instance()->createErrorMarker(LAST_EXEC_BAD_ALLOC);
        // When system run out of memory and errorHandler gets called from a thread,
        // main thread might keep going while OSMessageBox freezes the caller.
        // Todo: handle it better, but for now disconnect to avoid making things worse
        gDisconnected = true;
        if (gOutOfMemoryDialogShown.exchange(true, std::memory_order_acq_rel))
        {
            return;
        }
        break;
    case LLError::LLUserWarningMsg::ERROR_MISSING_FILES:
        // [T943 2026-11-20] was: createErrorMarker(LAST_EXEC_MISSING_FILES), this message box, then the caller's LL_ERRS
        // (a second "crashed" box and a deliberate crash). The callers' file names are in their LL_ERRS, which is not
        // reached now: the log gets the stack instead (wolfExitProgramFilesMissing).
        wolfExitProgramFilesMissing("reported through LLUserWarningMsg ERROR_MISSING_FILES");
    default:
        break;
    }
    if (!message_string.empty())
    {
        if (on_main_thread())
        {
            // Prevent watchdog from killing us while dialog is up.
            // Can't do pauseMainloopTimeout, since this may be called
            // from threads and we are not going to need watchdog now.
            LLAppViewer::instance()->pauseMainloopTimeout();

            // todo: might want to have non-crashing timeout for OOM cases
            // and needs a way to pause main loop.
            OSMessageBox(message_string, title_string.empty() ? LLTrans::getString("MBFatalError") : title_string, OSMB_OK);
            LLAppViewer::instance()->resumeMainloopTimeout();
        }
        else
        {
            OSMessageBox(message_string, title_string.empty() ? LLTrans::getString("MBFatalError") : title_string, OSMB_OK);
        }
    }
}

void LLAppViewer::initLoggingAndGetLastDuration()
{
    //
    // Set up logging defaults for the viewer
    //
    LLError::initForApplication( gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "")
                                ,gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "")
                                );
    LLError::addGenericRecorder(&errorCallback);
    //LLError::setTimeFunction(getRuntime);

    LLError::LLUserWarningMsg::setHandler(errorHandler);


    if (mSecondInstance)
    {
        LLFile::mkdir(gDirUtilp->getDumpLogsDirPath());

        LLUUID uid;
        uid.generate();
        LLError::logToFile(gDirUtilp->getDumpLogsDirPath(uid.asString() + ".log"));
    }
    else
    {
        // <FS:Ansariel> Remove old CEF log file (defined in dullahan.h)
        LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "cef_log.txt"));

        // Remove the last ".old" log file.
        std::string old_log_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
            APP_NAME + ".old");
        LLFile::remove(old_log_file);

        // Get name of the log file
        std::string log_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
            APP_NAME + ".log");
        /*
        * Before touching any log files, compute the duration of the last run
        * by comparing the ctime of the previous start marker file with the ctime
        * of the last log file.
        */
        std::string start_marker_file_name = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, START_MARKER_FILE_NAME);
        llstat start_marker_stat;
        llstat log_file_stat;
        std::ostringstream duration_log_stream; // can't log yet, so save any message for when we can below
        int start_stat_result = LLFile::stat(start_marker_file_name, &start_marker_stat);
        int log_stat_result = LLFile::stat(log_file, &log_file_stat);
        if (0 == start_stat_result && 0 == log_stat_result)
        {
            int elapsed_seconds = (int)(log_file_stat.st_ctime - start_marker_stat.st_ctime);
            // only report a last run time if the last viewer was the same version
            // because this stat will be counted against this version
            if (markerIsSameVersion(start_marker_file_name))
            {
                gLastExecDuration = elapsed_seconds;
            }
            else
            {
                duration_log_stream << "start marker from some other version; duration is not reported";
                gLastExecDuration = -1;
            }
        }
        else
        {
            // at least one of the LLFile::stat calls failed, so we can't compute the run time
            duration_log_stream << "duration stat failure; start: " << start_stat_result << " log: " << log_stat_result;
            gLastExecDuration = -1; // unknown
        }
        std::string duration_log_msg(duration_log_stream.str());

        // Create a new start marker file for comparison with log file time for the next run
        LLAPRFile start_marker_file;
        start_marker_file.open(start_marker_file_name, LL_APR_WB);
        if (start_marker_file.getFileHandle())
        {
            recordMarkerVersion(start_marker_file);
            start_marker_file.close();
        }

        // Rename current log file to ".old"
        LLFile::rename(log_file, old_log_file);

        // Set the log file to SecondLife.log
        LLError::logToFile(log_file);
        LL_INFOS() << "Started logging to " << log_file << LL_ENDL;
        if (!duration_log_msg.empty())
        {
            LL_WARNS("MarkerFile") << duration_log_msg << LL_ENDL;
        }

        std::string user_data_path_cef_log = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "cef.log");
        if (gDirUtilp->fileExists(user_data_path_cef_log))
        {
            std::string user_data_path_cef_old = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "cef.old");
            LLFile::rename(user_data_path_cef_log, user_data_path_cef_old);
        }
    }
}

bool LLAppViewer::loadSettingsFromDirectory(const std::string& location_key,
                        bool set_defaults)
{
    if (!mSettingsLocationList)
    {
        LL_ERRS() << "Invalid settings location list" << LL_ENDL;
    }

    for (const SettingsGroup& group : mSettingsLocationList->groups)
    {
        // skip settings groups that aren't the one we requested
        if (group.name() != location_key) continue;

        ELLPath path_index = (ELLPath)group.path_index();
        if(path_index <= LL_PATH_NONE || path_index >= LL_PATH_LAST)
        {
            LL_ERRS() << "Out of range path index in app_settings/settings_files.xml" << LL_ENDL;
            return false;
        }

        for (const SettingsFile& file : group.files)
        {
            // <FS:Ansariel> Skip quickprefs settings - we don't have a settings group
            //               for it as it's not a regular settings file
            if (file.name() == "QuickPreferences")
            {
                continue;
            }
            // </FS:Ansariel>

            LL_INFOS("Settings") << "Attempting to load settings for the group " << file.name()
                << " - from location " << location_key << LL_ENDL;

            auto settings_group = LLControlGroup::getInstance(file.name);
            if(!settings_group)
            {
                LL_WARNS("Settings") << "No matching settings group for name " << file.name() << LL_ENDL;
                continue;
            }

            std::string full_settings_path;

            if (file.file_name_setting.isProvided()
                && gSavedSettings.controlExists(file.file_name_setting()))
            {
                // try to find filename stored in file_name_setting control
                full_settings_path = gSavedSettings.getString(file.file_name_setting());
                if (full_settings_path.empty())
                {
                    continue;
                }
                else if (!gDirUtilp->fileExists(full_settings_path))
                {
                    // search in default path
                    full_settings_path = gDirUtilp->getExpandedFilename((ELLPath)path_index, full_settings_path);
                }
            }
            else
            {
                // by default, use specified file name
                full_settings_path = gDirUtilp->getExpandedFilename((ELLPath)path_index, file.file_name());
            }

            // Be softer for files in the user's folders, user can't just reinstall those
            bool error_when_no_comment = !set_defaults && location_key != "User";

            if(settings_group->loadFromFile(full_settings_path, set_defaults, file.persistent, error_when_no_comment))
            {   // success!
                LL_INFOS("Settings") << "Loaded settings file " << full_settings_path << LL_ENDL;
            }
            else
            {   // failed to load
                if(file.required)
                {
                    // [T943 2026-11-20] was showMissingFiles + LL_ERRS; required="true" is only on the program's own
                    // Default group (app_settings/settings_files.xml)
                    wolfExitProgramFilesMissing("cannot load required settings file " + full_settings_path);
                }
                else
                {
                    // only complain if we actually have a filename at this point
                    if (!full_settings_path.empty())
                    {
                        LL_INFOS("Settings") << "Cannot load " << full_settings_path << " - No settings found." << LL_ENDL;
                    }
                }
            }
        }
    }

    return true;
}

std::string LLAppViewer::getSettingsFilename(const std::string& location_key,
                                             const std::string& file)
{
    for (const SettingsGroup& group : mSettingsLocationList->groups)
    {
        if (group.name() == location_key)
        {
            for (const SettingsFile& settings_file : group.files)
            {
                if (settings_file.name() == file)
                {
                    return settings_file.file_name;
                }
            }
        }
    }

    return std::string();
}

void LLAppViewer::loadColorSettings()
{
    LLUIColorTable::instance().loadFromSettings();
}

namespace
{
    void handleCommandLineError(LLControlGroupCLP& clp)
    {
        LL_WARNS() << "Error parsing command line options. Command Line options ignored."  << LL_ENDL;

        LL_INFOS() << "Command line usage:\n" << clp << LL_ENDL;

        OSMessageBox(STRINGIZE(LLTrans::getString("MBCmdLineError") << clp.getErrorMessage()),
                     LLStringUtil::null,
                     OSMB_OK);
    }
} // anonymous namespace

// Set a named control temporarily for this session, as when set via the command line --set option.
// Name can be specified as "<control_group>.<control_name>", with default group being Global.
bool tempSetControl(const std::string& name, const std::string& value)
{
    std::string name_part;
    std::string group_part;
    LLControlVariable* control = NULL;

    // Name can be further split into ControlGroup.Name, with the default control group being Global
    size_t pos = name.find('.');
    if (pos != std::string::npos)
    {
        group_part = name.substr(0, pos);
        name_part = name.substr(pos+1);
        LL_INFOS() << "Setting " << group_part << "." << name_part << " to " << value << LL_ENDL;
        auto g = LLControlGroup::getInstance(group_part);
        if (g) control = g->getControl(name_part);
    }
    else
    {
        LL_INFOS() << "Setting Global." << name << " to " << value << LL_ENDL;
        control = gSavedSettings.getControl(name);
    }

    if (control)
    {
        control->setValue(value, false);
        return true;
    }
    return false;
}

bool LLAppViewer::initConfiguration()
{
    // Load settings files list
    std::string settings_file_list = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "settings_files.xml");
    LLXMLNodePtr root;
    bool success = LLXMLNode::parseFile(settings_file_list, root, NULL);
    if (!success)
    {
        LL_WARNS() << "Cannot load default configuration file " << settings_file_list << LL_ENDL;
        // [T943 2026-11-20] was showMissingFiles + LL_ERRS ("... not found" / "Cannot load ...", Firestorm's reinstall links)
        wolfExitProgramFilesMissing(gDirUtilp->fileExists(settings_file_list)
                                    ? "cannot load default configuration file " + settings_file_list
                                    : "default configuration file " + settings_file_list + " not found");
    }

    mSettingsLocationList = new SettingsFiles();

    LLXUIParser parser;
    parser.readXUI(root, *mSettingsLocationList, settings_file_list);

    if (!mSettingsLocationList->validateBlock())
    {
        wolfExitProgramFilesMissing("invalid settings file list " + settings_file_list);   // [T943 2026-11-20] was showMissingFiles + LL_ERRS
    }

    // The settings and command line parsing have a fragile
    // order-of-operation:
    // - load defaults from app_settings
    // - set procedural settings values
    // - read command line settings
    // - selectively apply settings needed to load user settings.
    // - load overrides from user_settings
    // - apply command line settings (to override the overrides)
    // - load per account settings (happens in llstartup

    // - load defaults
    bool set_defaults = true;
    if (!loadSettingsFromDirectory("Default", set_defaults))
    {
        // [T943 2026-11-20] was OSMessageBox("Unable to load default settings file. The installation may be corrupted."),
        // createErrorMarker(LAST_EXEC_MISSING_FILES), return false (wWinMain / main: "Application init failed")
        wolfExitProgramFilesMissing("unable to load the Default settings group from " + settings_file_list);
    }

    //<FS:Techwolf Lupindo>
    // load defaults overide here. Can not use settings_files.xml as path is different then above loading of defaults.
    std::string fsdata_defaults = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, llformat("fsdata_defaults.%s.xml", LLVersionInfo::getInstance()->getShortVersion().c_str()));
    std::string fsdata_global = "Global";
    std::shared_ptr<LLControlGroup> settings_group = LLControlGroup::getInstance(fsdata_global);
    if(settings_group && settings_group->loadFromFile(fsdata_defaults, set_defaults))
    {
        LL_INFOS() << "Loaded settings file " << fsdata_defaults << LL_ENDL;
    }
    //</FS:Techwolf Lupindo>

    initStrings(); // setup paths for LLTrans based on settings files only
    // - set procedural settings
    // Note: can't use LL_PATH_PER_SL_ACCOUNT for any of these since we haven't logged in yet
        //gSavedSettings.setString("ClientSettingsFile", gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, getSettingsFilename("Default", "Global")));
        gSavedSettings.setString("ClientSettingsFile", gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, getSettingsFilename("User", "Global")));
        gSavedSettings.setString("CrashSettingsFile", gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, getSettingsFilename("User", "CrashSettings")));

#ifndef LL_RELEASE_FOR_DOWNLOAD
    // provide developer build only overrides for these control variables that are not
    // persisted to settings.xml
    if (LLControlVariable* c = gSavedSettings.getControl("AllowMultipleViewers"))
    {
        c->setValue(true, false);
    }

    if (LLControlVariable* c = gSavedSettings.getControl("QAMode"))
    {
        c->setValue(true, false);
    }

    if (LLControlVariable* c = gSavedSettings.getControl("WatchdogEnabled"))
    {
        c->setValue(0, false);
    }
#endif

    // These are warnings that appear on the first experience of that condition.
    // They are already set in the settings_default.xml file, but still need to be added to LLFirstUse
    // for disable/reset ability
//  LLFirstUse::addConfigVariable("FirstBalanceIncrease");
//  LLFirstUse::addConfigVariable("FirstBalanceDecrease");
//  LLFirstUse::addConfigVariable("FirstSit");
//  LLFirstUse::addConfigVariable("FirstMap");
//  LLFirstUse::addConfigVariable("FirstGoTo");
//  LLFirstUse::addConfigVariable("FirstBuild");
//  LLFirstUse::addConfigVariable("FirstLeftClickNoHit");
//  LLFirstUse::addConfigVariable("FirstTeleport");
//  LLFirstUse::addConfigVariable("FirstOverrideKeys");
//  LLFirstUse::addConfigVariable("FirstAttach");
//  LLFirstUse::addConfigVariable("FirstAppearance");
//  LLFirstUse::addConfigVariable("FirstInventory");
//  LLFirstUse::addConfigVariable("FirstSandbox");
//  LLFirstUse::addConfigVariable("FirstFlexible");
//  LLFirstUse::addConfigVariable("FirstDebugMenus");
//  LLFirstUse::addConfigVariable("FirstSculptedPrim");
//  LLFirstUse::addConfigVariable("FirstVoice");
//  LLFirstUse::addConfigVariable("FirstMedia");

    // - read command line settings.
    LLControlGroupCLP clp;
    std::string cmd_line_config = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS,
                                                          "cmd_line.xml");

    clp.configure(cmd_line_config, &gSavedSettings);

    if (!initParseCommandLine(clp))
    {
        handleCommandLineError(clp);
        return false;
    }

    // - selectively apply settings

    // If the user has specified a alternate settings file name.
    // Load it now before loading the user_settings/settings.xml
    if (clp.hasOption("settings"))
    {
        std::string user_settings_filename =
            gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS,
                                           clp.getOption("settings")[0]);
        gSavedSettings.setString("ClientSettingsFile", user_settings_filename);
        // SJ: if asked to purge configuration, remove custom user-settings file before it will be read
        if (mPurgeSettings)
        {
            LLFile::remove(user_settings_filename);
        }

        LL_INFOS("Settings")    << "Using command line specified settings filename: "
            << user_settings_filename << LL_ENDL;
    }
    else
    {
        // SJ: if asked to purge configuration, remove default user-settings file before it will be read
        if (mPurgeSettings)
        {
            LLFile::remove(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, getSettingsFilename("User", "Global")));
        }

    }


    // - load overrides from user_settings
    loadSettingsFromDirectory("User");

    if (gSavedSettings.getBOOL("FirstRunThisInstall"))
    {
        // Set firstrun flag to indicate that some further init actiona should be taken
        // like determining screen DPI value and so on
        mIsFirstRun = true;

        // <FS>
        if (gSavedSettings.getString("SessionSettingsFile").empty())
        {
            gSavedSettings.setString("SessionSettingsFile", "settings_firestorm.xml");
        }
        // </FS>


        gSavedSettings.setBOOL("FirstRunThisInstall", false);
    }

// <FS:Beq> FIRE-29819 Set ForceShowGrid to true always, unless expressly disabled
// FSOpenSimAlwaysForcesShowGrid is added to allow closed grids to soft disable the default behaviour
#if OPENSIM && !SINGLEGRID
    if (!gSavedSettings.getBOOL("ForceShowGrid") && gSavedSettings.getBOOL("FSOpenSimAlwaysForceShowGrid"))
    {
        gSavedSettings.setBOOL("ForceShowGrid", true);
    }
#endif
// </FS:Beq>
    // <FS:CR> Compatibility with old backups
    // Put gSavedSettings here, gSavedPerAccountSettings in llstartup.cpp
    // *TODO: Should we keep these around forever or just three release cycles?
    if (gSavedSettings.getBOOL("FSFirstRunAfterSettingsRestore"))
    {
        // Nothing happened...
    }
    // </FS:CR>

    //WS: Set the usersessionsettingsfile to the account_SessionSettingsFile file. This allows settings_per_accounts to be per session.
    if(!gSavedSettings.getString("SessionSettingsFile").empty())
    {
        if(gSavedSettings.getString("UserSessionSettingsFile").empty())
            gSavedSettings.setString("UserSessionSettingsFile","account_" + gSavedSettings.getString("SessionSettingsFile"));
    }
    else
    {
        gSavedSettings.setString("UserSessionSettingsFile","");
    }

    if (clp.hasOption("sessionsettings"))
    {
        std::string session_settings_filename = clp.getOption("sessionsettings")[0];
        gSavedSettings.setString("SessionSettingsFile", session_settings_filename);
        LL_INFOS("Settings")    << "Using session settings filename: "
            << session_settings_filename << LL_ENDL;
    }
    loadSettingsFromDirectory("Session",true); // AO The session file turns into the new defaults

    if (clp.hasOption("usersessionsettings"))
    {
        std::string user_session_settings_filename = clp.getOption("usersessionsettings")[0];
        gSavedSettings.setString("UserSessionSettingsFile", user_session_settings_filename);
        LL_INFOS("Settings") << "Using user session settings filename: "
            << user_session_settings_filename << LL_ENDL;

    }


    loadSettingsFromDirectory("UserSession");

    // <FS:AO> Re-read user settings again. This is a Firestorm hack to get user settings to override modes
    //Todo, find a cleaner way of doing this via the various set_default arguments.
    loadSettingsFromDirectory("User");

#ifdef LL_RELEASE_FOR_DOWNLOAD
    // Production builds always run with internal Wolf diagnostic, tracing, profiling,
    // and test switches forced off and non-persistent, even if an older settings or
    // session file had them enabled.
    static constexpr const char* kWolfProdDisabledDebugControls[] = {
        "WolfLogFrameRate",
        "WolfLogFrameRateOnly",
        "WolfEnvironmentTrace",
        "WolfOverlayWatch",
        "WolfVulkanValidation",
        "WolfVulkanShowSceneOnly",
        "WolfVulkanOverlayFullbright",
        "WolfVulkanPresentMode",
        "WolfDebugGLDepth32F",
        "WolfVRDebugStats",
        "WolfVRStereoCheck",
        "WolfVulkanDebugNoDepth",
        "WolfVulkanDebugNoScenePass",
        "WolfVulkanDebugNoShare",
        "WolfVulkanDebugNoGBuffer",
        "WolfVulkanDebugGLSimple",
        "WolfVulkanDebugGLBump",
        "WolfVulkanDebugGLMaterials",
        "WolfVulkanDebugGLAvatar",
        "WolfVulkanDebugGLShadow",
        "WolfVulkanDebugGLRigged",
        "WolfVulkanDebugNoShadowMaps",
        "WolfVulkanDebugGLPBR",
        "WolfVulkanDebugGBufferGLOnly",
        "WolfVulkanDebugSharedWindow",
        "WolfVulkanDebugWaylandAnyDriver",
        "WolfVulkanDebugFallBack",
        "WolfVulkanDebugCompressionQuery",
        "WolfVulkanDebugPoseCheck",
        "WolfVulkanDebugNoCull",
        "WolfVulkanDebugProbe",
        "WolfVulkanDebugTint",
        "WolfEnvironmentDebugCapture",
        "WolfPipelineSelfTest",
        "WolfStaticShadowBatchSelfTest",
        "WolfVulkanDebugDumpGBuffer",
        "WolfVulkanDebugSkyTablesDump",
        "WolfVulkanDebugBlackLogin",
        "WolfVulkanDebugFailRebuild",
        "WolfVulkanDebugHangNow",
        "WolfVulkanDebugHangAtStart",
        "WolfVulkanDebugStoreFailAfterFrames",
        "WolfVRDebugUIAlphaOff",
        "WolfVRDebugEyeDump",
        "WolfViewerKrakenForce",
        "WolfViewerMeteorShowerForce",
        "WolfViewerFallingLeavesTestDay",
        "WolfGreedyDebugDelaySecs",
        "WolfAirPreviewFile",
    };
    for (const char* control_name : kWolfProdDisabledDebugControls)
    {
        if (LLControlVariable* c = gSavedSettings.getControl(control_name))
        {
            c->setPersist(LLControlVariable::PERSIST_NO);
            c->setBackupable(false);
            c->resetToDefault(false);
        }
    }
#endif

    // <FS:Ansariel> Debug setting to disable log throttle
    nd::logging::setThrottleEnabled(gSavedSettings.getBOOL("FSEnableLogThrottle"));

    // - apply command line settings
    if (!clp.notify())
    {
        handleCommandLineError(clp);
        return false;
    }

    // Register the core crash option as soon as we can
    // if we want gdb post-mortem on cores we need to be up and running
    // ASAP or we might miss init issue etc.
    if (gSavedSettings.getBOOL("DisableCrashLogger"))
    {
        LL_WARNS() << "Crashes will be handled by system, stack trace logs and crash logger are both disabled" << LL_ENDL;
        disableCrashlogger();
    }

    gNonInteractive = gSavedSettings.getBOOL("NonInteractive");
    // Handle initialization from settings.
    // Start up the debugging console before handling other options.
    if (gSavedSettings.getBOOL("ShowConsoleWindow") && !gNonInteractive)
    {
        initConsole();
    }

    if (clp.hasOption("help"))
    {
        std::ostringstream msg;
        msg << LLTrans::getString("MBCmdLineUsg") << "\n" << clp;
        LL_INFOS()  << msg.str() << LL_ENDL;

        OSMessageBox(
            msg.str(),
            LLStringUtil::null,
            OSMB_OK);

        return false;
    }

    if (clp.hasOption("set"))
    {
        const LLCommandLineParser::token_vector_t& set_values = clp.getOption("set");
        if (0x1 & set_values.size())
        {
            LL_WARNS() << "Invalid '--set' parameter count." << LL_ENDL;
        }
        else
        {
            LLCommandLineParser::token_vector_t::const_iterator itr = set_values.begin();
            for (; itr != set_values.end(); ++itr)
            {
                const std::string& name = *itr;
                const std::string& value = *(++itr);
                if (!tempSetControl(name,value))
                {
                    LL_WARNS() << "Failed --set " << name << ": setting name unknown." << LL_ENDL;
                }
            }
        }
    }

    if (clp.hasOption("logevents"))
    {
        LLViewerEventRecorder::instance().setEventLoggingOn();
    }

    std::string CmdLineChannel(gSavedSettings.getString("CmdLineChannel"));
    if (!CmdLineChannel.empty())
    {
        LLVersionInfo::instance().resetChannel(CmdLineChannel);
    }

    // If we have specified crash on startup, set the global so we'll trigger the crash at the right time
    gCrashOnStartup = gSavedSettings.getBOOL("CrashOnStartup");

    if (gSavedSettings.getBOOL("LogPerformance"))
    {
        LLTrace::BlockTimer::sLog = true;
        LLTrace::BlockTimer::sLogName = std::string("performance");
    }

    std::string test_name(gSavedSettings.getString("LogMetrics"));
    if (!test_name.empty())
    {
        LLTrace::BlockTimer::sMetricLog = true;
        // '--logmetrics' is specified with a named test metric argument so the data gathering is done only on that test
        // In the absence of argument, every metric would be gathered (makes for a rather slow run and hard to decipher report...)
        LL_INFOS() << "'--logmetrics' argument : " << test_name << LL_ENDL;
        LLTrace::BlockTimer::sLogName = test_name;
    }

    if (clp.hasOption("graphicslevel"))
    {
        // User explicitly requested --graphicslevel on the command line. We
        // expect this switch has already set RenderQualityPerformance. Check
        // that value for validity later.
        // Capture the requested value separately from the settings variable
        // because, if this is the first run, LLViewerWindow's constructor
        // will call LLFeatureManager::applyRecommendedSettings(), which
        // overwrites this settings variable!
        mForceGraphicsLevel = gSavedSettings.getU32("RenderQualityPerformance");
    }

    // <FS:Beq> Start profiling immediately unless deferred.
#ifdef TRACE_ENABLE
    if(!gSavedSettings.getBOOL("DeferProfilingUntilConnected"))
    {
        gSavedSettings.setBOOL( "ProfilingActive", true );
        LLProfiling::active = true;
    }
#endif
    // </FS:Beq>

    LLFastTimerView::sAnalyzePerformance = gSavedSettings.getBOOL("AnalyzePerformance");
    gAgentPilot.setReplaySession(gSavedSettings.getBOOL("ReplaySession"));

    if (gSavedSettings.getBOOL("DebugSession"))
    {
        gDebugSession = true;
        gDebugGL = true;

        ll_init_fail_log(gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "test_failures.log"));
    }

    if (gSavedSettings.getBOOL("RenderDebugGLSession"))
    {
        gDebugGLSession = true;
        gDebugGL = true;
        // gDebugGL can cause excessive logging
        // so it's limited to a single session
        gSavedSettings.setBOOL("RenderDebugGLSession", false);
    }

    // <FS:TT> Hacking to save the skin and theme for future use.
    mCurrentSkin = gSavedSettings.getString("SkinCurrent");
    mCurrentSkinTheme = gSavedSettings.getString("SkinCurrentTheme");
    // </FS:TT>

    const LLControlVariable* skinfolder = gSavedSettings.getControl("SkinCurrent");
    if (skinfolder && LLStringUtil::null != skinfolder->getValue().asString())
    {
        // Examining "Language" may not suffice -- see LLUI::getLanguage()
        // logic. Unfortunately LLUI::getLanguage() doesn't yet do us much
        // good because we haven't yet called LLUI::initClass().
// [SL:KB] - Patch: Viewer-Skins | Checked: 2012-12-26 (Catznip-3.4)
        gDirUtilp->setSkinFolder(skinfolder->getValue().asString(),
                                 gSavedSettings.getString("SkinCurrentTheme"),
                                 gSavedSettings.getString("Language"));
        loadSettingsFromDirectory("CurrentSkin");
// [/SL:KB]
//      gDirUtilp->setSkinFolder(skinfolder->getValue().asString(),
//                               gSavedSettings.getString("Language"));
    }

    if (gNonInteractive)
    {
        tempSetControl("AllowMultipleViewers", "true");
        tempSetControl("SLURLPassToOtherInstance", "false");
        tempSetControl("RenderWater", "false");
        tempSetControl("FlyingAtExit", "false");
        tempSetControl("WindowWidth", "1024");
        tempSetControl("WindowHeight", "200");
        LLError::setEnabledLogTypesMask(0);
        llassert_always(!gSavedSettings.getBOOL("SLURLPassToOtherInstance"));
    }

    // Handle slurl use. NOTE: Don't let SL-55321 reappear.
    // This initial-SLURL logic, up through the call to
    // sendURLToOtherInstance(), must precede LLSplashScreen::show() --
    // because if sendURLToOtherInstance() succeeds, we take a fast exit,
    // SKIPPING the splash screen and everything else.

    // *FIX: This init code should be made more robust to prevent
    // the issue SL-55321 from returning. One thought is to allow
    // only select options to be set from command line when a slurl
    // is specified. More work on the settings system is needed to
    // achieve this. For now...

    // *NOTE:Mani The command line parser parses tokens and is
    // setup to bail after parsing the '--url' option or the
    // first option specified without a '--option' flag (or
    // any other option that uses the 'last_option' setting -
    // see LLControlGroupCLP::configure())

    // What can happen is that someone can use IE (or potentially
    // other browsers) and do the rough equivalent of command
    // injection and steal passwords. Phoenix. SL-55321

    std::string starting_location;

    std::string cmd_line_login_location(gSavedSettings.getString("CmdLineLoginLocation"));
    if (!cmd_line_login_location.empty())
    {
        starting_location = cmd_line_login_location;
    }
    else
    {
        std::string default_login_location(gSavedSettings.getString("DefaultLoginLocation"));
        if (!default_login_location.empty())
        {
            starting_location = default_login_location;
        }
    }

    // <FS>The gridmanager doesn't know the grids yet, only prepare
    // parsing the slurls, actually done when the grids are fetched
    // (currently at the top of startup STATE_AUDIO_INIT,
    // but rather it belongs into the gridmanager)
    LLSLURL start_slurl;
    if (!starting_location.empty())
    {
        start_slurl = starting_location;
        // <FS:Ansariel> FIRE-11586: Restore grid manager workaround (grid is still empty here!)
        //LLStartUp::setStartSLURL(start_slurl);
        //if(start_slurl.getType() == LLSLURL::LOCATION)
        //{
        //  LLGridManager::getInstance()->setGridChoice(start_slurl.getGrid());
        //}
        LLStartUp::setStartSLURLString(starting_location);
        // </FS:Ansariel>

    }

    // NextLoginLocation is set as a side effect of LLStartUp::setStartSLURL()
    std::string nextLoginLocation = gSavedSettings.getString( "NextLoginLocation" );
    if (!nextLoginLocation.empty())
    {
        LL_DEBUGS("AppInit")<<"set start from NextLoginLocation: "<<nextLoginLocation<<LL_ENDL;
        LLStartUp::setStartSLURL(LLSLURL(nextLoginLocation));
    }
    else if ((clp.hasOption("login") || clp.hasOption("autologin"))
             && gSavedSettings.getString("CmdLineLoginLocation").empty())
    {
        // If automatic login from command line with --login switch
        // init StartSLURL location.
        std::string start_slurl_setting = gSavedSettings.getString("LoginLocation");
        LL_DEBUGS("AppInit") << "start slurl setting '" << start_slurl_setting << "'" << LL_ENDL;
        // <FS:AW crash on startup>
        // also here LLSLURLs are not available at this point of startup
        //LLStartUp::setStartSLURL(LLSLURL(start_slurl_setting));
        LLStartUp::setStartSLURLString(start_slurl_setting);
        // </FS:AW crash on startup>
    }
    else
    {
        // the login location will be set by the login panel (see LLPanelLogin)
    }

    // <FS:Ansariel> Option to not save password if using login cmdline switch
    if (clp.hasOption("logindontsavepassword") && clp.hasOption("login"))
    {
        gSavedSettings.setBOOL("FSLoginDontSavePassword", true);
    }
    // </FS:Ansariel>

    //RN: if we received a URL, hand it off to the existing instance.
    // don't call anotherInstanceRunning() when doing URL handoff, as
    // it relies on checking a marker file which will not work when running
    // out of different directories

    if (start_slurl.isValid() &&
        (gSavedSettings.getBOOL("SLURLPassToOtherInstance")))
    {
        // <FS:Ansariel> FIRE-11586: Temporary fix until grid manager has been reworked
        //if (sendURLToOtherInstance(start_slurl.getSLURLString()))
        if (sendURLToOtherInstance(starting_location))
        // </FS:Ansariel>
        {
            // successfully handed off URL to existing instance, exit
            // <FS:PP> FIRE-36191: Mark this helper process for clean shutdown so platform startup code can exit without treating this path as a launch failure
            forceQuit();
            // </FS:PP>
            return false;
        }
    }

    // Display splash screen.  Must be after above check for previous
    // crash as this dialog is always frontmost.
    std::string splash_msg;
    LLStringUtil::format_map_t args;
    //<FS:AW set the APP_NAME to Firestorm instead of the grid connected to>
    // //args["[APP_NAME]"] = LLTrans::getString("SECOND_LIFE");
    args["[APP_NAME]"] =  LLTrans::getString("APP_NAME");
    //<FS:AW set the APP_NAME to Firestorm instead of the grid connected to>
    splash_msg = LLTrans::getString("StartupLoading", args);
    // [WOLF SPLASH 2026-10-21] Paul: "i'd rather just display a really posh splash screen" - what the splash shows
    // (llwindow/wolfsplash.h): the game screens' howling wolf, the viewer's own fonts, the release name and version,
    // on the monitor the viewer's window was last on
    {
        WolfSplashConfig cfg;
        const std::string ro = gDirUtilp->getAppRODataDir();
        cfg.art_path = gDirUtilp->add(ro, "skins", "default", "textures", "wolfgame", "wolfgame_background.jpg");
        const std::string fonts = gDirUtilp->add(ro, "fonts");
        cfg.title_font = gDirUtilp->add(fonts, "Cinzel-Bold.ttf");
        cfg.italic_font = gDirUtilp->add(fonts, "DroidSerif-Italic.ttf");
        cfg.ui_font = gDirUtilp->add(fonts, "DejaVuSans.ttf");
        cfg.title = "WOLFVIEWER";
        cfg.subtitle = LLVersionInfo::getInstance()->getReleaseName();
        cfg.version = "Version " + LLVersionInfo::getInstance()->getVersion();
        cfg.status = splash_msg;
        cfg.hint_x = gSavedSettings.getS32("WindowX") + 40;
        cfg.hint_y = gSavedSettings.getS32("WindowY") + 40;
        cfg.has_hint = true;
        WolfSplash::setConfig(cfg);
    }
    LLSplashScreen::show();
    LLSplashScreen::update(splash_msg);

    //LLVolumeMgr::initClass();
    LLVolumeMgr* volume_manager = new LLVolumeMgr();
    volume_manager->useMutex(); // LLApp and LLMutex magic must be manually enabled
    LLPrimitive::setVolumeManager(volume_manager);

    // Note: this is where we used to initialize gFeatureManagerp.

    gStartTime = totalTime();

    //
    // Set the name of the window
    //
    // <WolfViewer 2026-09-26> Paul: "get rid of the firestorm version in the top bar and just use
    // our version name". A build with no name (local or untagged) keeps the channel and
    // version rather than pretending to be a release. (llpanellogin.cpp is #if 0 in Firestorm —
    // the login screen is FSPanelLogin — so its viewer_version_text is never shown.)
    {
        const std::string release_name = LLVersionInfo::getInstance()->getReleaseName();
        gWindowTitle = release_name.empty() ? LLVersionInfo::getInstance()->getChannelAndVersion()    // <FS:CR>
                                            : std::string("WolfViewer \xE2\x80\x94 ") + release_name;   // U+2014 em dash
        // [BETA CHANNEL 2026-11-12] "WolfViewer — <name> (Beta)" for a beta (wolfupdate.h isBetaBuild; corrected by the
        // update check if its answer differs: wolfupdate.cpp refresh_channel_labels).
        gWindowTitle += WolfUpdate::betaSuffix();
#ifdef USE_AVX2_OPTIMIZATION
        // <WolfViewer 2026-09-28> Say so when this is the AVX2 build: the Linux launcher picks it
        // from /proc/cpuinfo and the Windows installer from the CPU, so nobody chose it knowingly.
        // Same compiled-in flag as Help > About's SIMD field.
        gWindowTitle += " \xC2\xB7 AVX2";   // U+00B7 middle dot
#endif
    }
    // </WolfViewer>
#if LL_DEBUG
    gWindowTitle += std::string(" [DEBUG]");
#endif
    if (!gArgs.empty())
    {
        gWindowTitle += std::string(" ") + gArgs;
    }
    LLStringUtil::truncate(gWindowTitle, 255);

    //
    // Check for another instance of the app running
    // This happens AFTER LLSplashScreen::show(). That may or may not be
    // important.
    //
    if (mSecondInstance && !gSavedSettings.getBOOL("AllowMultipleViewers"))
    {
        OSMessageBox(
            LLTrans::getString("MBAlreadyRunning"),
            LLStringUtil::null,
            OSMB_OK);
        return false;
    }

    // <FS:Ansariel> Voice in multiple instances
    //if (mSecondInstance)
    //{
    //    // This is the second concurrent instance of SL.
    //    // Disable voice for this session only, user should
    //    // be able to enable voice manually, after that it
    //    // works the same way as on primary instance.
    //    LLControlVariable* enable_voice = gSavedSettings.getControl("EnableVoiceChat");
    //    if (enable_voice && enable_voice->getValue().asBoolean())
    //    {
    //        LL_DEBUGS("AppInit") << "Disabling voice for this session only" << LL_ENDL;
    //        // Will be saved as mValues[2] which does not get written to the file.
    //        // This feels like a hack, but otherwise way too many controls have to
    //        // be tracked manually instead of using xmls' control_name.
    //        const bool DO_NOT_PERSIST = false;
    //        LLSD::Boolean new_value = false;
    //        enable_voice->setValue(new_value, DO_NOT_PERSIST);
    //    }
    //}
    // </FS:Ansariel>

    gLastRunVersion = gSavedSettings.getString("LastRunVersion");

    loadColorSettings();

    // Let anyone else who cares know that we've populated our settings
    // variables.
    for (const auto& key : LLControlGroup::key_snapshot())
    {
        // For each named instance of LLControlGroup, send an event saying
        // we've initialized an LLControlGroup instance by that name.
        LLEventPumps::instance().obtain("LLControlGroup").post(LLSDMap("init", key));
    }

    LLError::LLUserWarningMsg::setOutOfMemoryStrings(LLTrans::getString("MBOutOfMemoryTitle"), LLTrans::getString("MBOutOfMemoryErr"));

// [RLVa:KB] - Patch: RLVa-2.1.0
    if (LLControlVariable* pControl = gSavedSettings.getControl(RlvSettingNames::Main))
    {
        if ( (pControl->getValue().asBoolean()) && (pControl->hasUnsavedValue()) )
        {
            pControl->resetToDefault();
            pControl->setValue(false);

            std::ostringstream msg;
            msg << LLTrans::getString("RLVaToggleMessageLogin", LLSD().with("[STATE]", LLTrans::getString("RLVaToggleDisabled")));
            OSMessageBox(msg.str(), LLStringUtil::null, OSMB_OK);
        }
    }
// [/RLVa:KB]

    // [VULKAN BACKEND 2026-11-08] WolfRenderBackend read once, with the first-run check (wolfvkbridge.h)
    WolfVkBridge::decideBackend();

    return true; // Config was successful.
}

// The following logic is replicated in initConfiguration() (to be able to get
// some initial strings before we've finished initializing enough to know the
// current language) and also in init() (to initialize for real). Somehow it
// keeps growing, necessitating a method all its own.
void LLAppViewer::initStrings()
{
    LL_PROFILE_ZONE_SCOPED;

    std::string strings_file = "strings.xml";
    std::string strings_path_full = gDirUtilp->findSkinnedFilenameBaseLang(LLDir::XUI, strings_file);
    if (strings_path_full.empty() || !LLFile::isfile(strings_path_full))
    {
        std::string crash_reason;
        if (strings_path_full.empty())
        {
            crash_reason = "The file '" + strings_file + "' is not found";
        }
        else
        {
            llstat st;
            int rc = LLFile::stat(strings_path_full, &st);
            if (rc != 0)
            {
                crash_reason = "The file '" + strings_path_full + "' failed to get status. Error code: " + std::to_string(rc);
            }
            else if (S_ISDIR(st.st_mode))
            {
                crash_reason = "The filename '" + strings_path_full + "' is a directory name";
            }
            else
            {
                crash_reason = "The filename '" + strings_path_full + "' doesn't seem to be a regular file name";
            }
        }

        // initial check to make sure files are there failed
        // [T943 2026-11-20] was dumpCurrentDirectories + showMissingFiles + LL_ERRS (ticket 943: W107 left no strings.xml)
        wolfExitProgramFilesMissing("viewer failed to open some of localization and UI files. " + crash_reason);
    }
    LLTransUtil::parseStrings(strings_file, default_trans_args);
    LLTransUtil::parseLanguageStrings("language_settings.xml");

    // parseStrings() sets up the LLTrans substitution table. Add this one item.
    LLTrans::setDefaultArg("[sourceid]", gSavedSettings.getString("sourceid"));

    // Now that we've set "[sourceid]", have to go back through
    // default_trans_args and reinitialize all those other keys because some
    // of them, in turn, reference "[sourceid]".
    for (const std::string& key : default_trans_args)
    {
        std::string brackets(key), nobrackets(key);
        // Invalid to inspect key[0] if key is empty(). But then, the entire
        // body of this loop is pointless if key is empty().
        if (key.empty())
            continue;

        if (key[0] != '[')
        {
            // key was passed without brackets. That means that 'nobrackets'
            // is correct but 'brackets' is not.
            brackets = STRINGIZE('[' << brackets << ']');
        }
        else
        {
            // key was passed with brackets. That means that 'brackets' is
            // correct but 'nobrackets' is not. Erase the left bracket.
            nobrackets.erase(0, 1);
            std::string::size_type length(nobrackets.length());
            if (length && nobrackets[length - 1] == ']')
            {
                nobrackets.erase(length - 1);
            }
        }
        // Calling LLTrans::getString() is what embeds the other default
        // translation strings into this one.
        LLTrans::setDefaultArg(brackets, LLTrans::getString(nobrackets));
    }

    // <FS:Ansariel> Set version number in VIEWER_GENERATION default substitute automatically
    LLStringUtil:: format_map_t gen_args;
    gen_args["[VERSION]"] = llformat("%d", LLVersionInfo::getInstance()->getMajor());
    LLTrans::setDefaultArg("[VIEWER_GENERATION]", LLTrans::getString("VIEWER_GENERATION", gen_args));
    LLTrans::setDefaultArg("[SHORT_VIEWER_GENERATION]", LLTrans::getString("SHORT_VIEWER_GENERATION", gen_args));
    // </FS:Ansariel>
}

bool LLAppViewer::meetsRequirementsForMaximizedStart()
{
    bool maximizedOk = (gSysMemory.getPhysicalMemoryKB() >= U32Gigabytes(1));

    return maximizedOk;
}

// virtual
void LLAppViewer::sendOutOfDiskSpaceNotification()
{
    LL_WARNS() << "Out of disk space notification requested" << LL_ENDL;
    LLNotificationsUtil::add("OutOfDiskSpace");
}

bool LLAppViewer::initWindow()
{
    LL_PROFILE_ZONE_SCOPED;
    LL_INFOS("AppInit") << "Initializing window..." << LL_ENDL;

    // store setting in a global for easy access and modification
    gHeadlessClient = gSavedSettings.getBOOL("HeadlessClient");

    // always start windowed
    bool ignorePixelDepth = gSavedSettings.getBOOL("IgnorePixelDepth");

    LLViewerWindow::Params window_params;
    window_params
        .title(gWindowTitle)
        .name(sWindowClass)
        .x(gSavedSettings.getS32("WindowX"))
        .y(gSavedSettings.getS32("WindowY"))
        .width(gSavedSettings.getU32("WindowWidth"))
        .height(gSavedSettings.getU32("WindowHeight"))
        .min_width(gSavedSettings.getU32("MinWindowWidth"))
        .min_height(gSavedSettings.getU32("MinWindowHeight"))
#ifdef LL_DARWIN
        // Setting it to true causes black screen with no UI displayed.
        // Given that it's a DEBUG settings and application goes fullscreen
        // on mac simply by expanding it, it was decided to not support/use
        // this setting on mac.
        .fullscreen(false)
#else // LL_DARWIN
        .fullscreen(gSavedSettings.getBOOL("FullScreen"))
#endif
        .ignore_pixel_depth(ignorePixelDepth)
        .first_run(mIsFirstRun);

    gViewerWindow = new LLViewerWindow(window_params);

    LL_INFOS("AppInit") << "gViewerwindow created." << LL_ENDL;

    // Need to load feature table before cheking to start watchdog.
    bool use_watchdog = false;
    S32 watchdog_enabled_setting = gSavedSettings.getS32("WatchdogEnabled");
    if (watchdog_enabled_setting == -1)
    {
        use_watchdog = !LLFeatureManager::getInstance()->isFeatureAvailable("WatchdogDisabled");
    }
    else
    {
        // The user has explicitly set this setting; always use that value.
        use_watchdog = bool(watchdog_enabled_setting);
    }

    LL_INFOS("AppInit") << "watchdog"
                        << (use_watchdog ? " " : " NOT ")
                        << "enabled"
                        << " (setting = " << watchdog_enabled_setting << ")"
                        << LL_ENDL;

    // Watchdog reports to statistics via marker files, that is
    // pointless without ability to write (!mSecondInstance) those files.
    // If use_watchdog is set, watchdog also reports to bugspat.
    if (use_watchdog || !mSecondInstance)
    {
        LLWatchdog::getInstance()->init(
            [](bool final_marker)
            {
                LLAppViewer* app = LLAppViewer::instance();
                // Without watchdog everything will be counted as
                // either 'unknown' (no crash marker) or based of present crash marker
                if (final_marker)
                {
                    // watchdog is going to crash viewer, so crate a 'crash' marker
                    if (app->logoutRequestSent())
                    {
                        app->createErrorMarker(LAST_EXEC_LOGOUT_FROZE);
                    }
                    else
                    {
                        app->createErrorMarker(LAST_EXEC_FROZE);
                    }
                }
                else
                {
                    // not going to crash, just create a 'watchdog' marker
                    app->createWatchdogMarker();
                }
            },
            []()
            {
                LLAppViewer* app = LLAppViewer::instance();
                // in case process recovered from freeze, remove watchdog marker.
                app->removeWatchdogMarker();
            },
            [](std::string &desc)
            {
#if LL_WINDOWS && LL_BUGSPLAT
                LLAppViewer* app = LLAppViewer::instance();
                app->writeDebugInfo();
                return app->reportCustomToBugsplat(desc);
#else
                return false;
#endif
            },
            []()
            {
                LLAppViewer* app = LLAppViewer::instance();
                app->sendLogoutRequest();
                // Might be better to ask user if user wants to terminate the app or wait.
                OSMessageBox(LLTrans::getString("MBFreezeDetected"), LLTrans::getString("MBFatalError"), OSMB_OK);
            },
            use_watchdog);

    }

    // <FS:Ansariel> Init group notices, IMs and chiclets position before the
    //               screenchannel gets created
    gSavedSettings.setBOOL("InternalShowGroupNoticesTopRight", gSavedSettings.getBOOL("ShowGroupNoticesTopRight"));

    LLNotificationsUI::LLNotificationManager::getInstance();

    if (gSavedSettings.getBOOL("WindowMaximized"))
    {
        gViewerWindow->getWindow()->maximize();
    }

    //
    // Initialize GL stuff
    //

    if (mForceGraphicsLevel && (LLFeatureManager::instance().isValidGraphicsLevel(*mForceGraphicsLevel)))
    {
        LLFeatureManager::getInstance()->setGraphicsLevel(*mForceGraphicsLevel, false);
        gSavedSettings.setU32("RenderQualityPerformance", *mForceGraphicsLevel);
    }

    // Set this flag in case we crash while initializing GL
    gSavedSettings.setBOOL("RenderInitError", true);
    gSavedSettings.saveToFile( gSavedSettings.getString("ClientSettingsFile"), true );

    gPipeline.init();
    LL_INFOS("AppInit") << "gPipeline Initialized" << LL_ENDL;

    stop_glerror();
    gViewerWindow->initGLDefaults();

    gSavedSettings.setBOOL("RenderInitError", false);
    gSavedSettings.saveToFile( gSavedSettings.getString("ClientSettingsFile"), true );

    // If we have a startup crash, it's usually near GL initialization, so simulate that.
    if (gCrashOnStartup)
    {
        LLAppViewer::instance()->forceErrorLLError();
    }

    //
    // Determine if the window should start maximized on initial run based
    // on graphics capability
    //
    if (gSavedSettings.getBOOL("FirstLoginThisInstall") && meetsRequirementsForMaximizedStart())
    {
        LL_INFOS("AppInit") << "This client met the requirements for a maximized initial screen." << LL_ENDL;
        gSavedSettings.setBOOL("WindowMaximized", true);
    }

    if (gSavedSettings.getBOOL("WindowMaximized"))
    {
        gViewerWindow->getWindow()->maximize();
    }

    LLUI::getInstance()->mWindow = gViewerWindow->getWindow();

    // Show watch cursor
    gViewerWindow->setCursor(UI_CURSOR_WAIT);

    // Finish view initialization
    gViewerWindow->initBase();

    // show viewer window
    //gViewerWindow->getWindow()->show();

    LL_INFOS("AppInit") << "Window initialization done." << LL_ENDL;

    return true;
}

void LLAppViewer::writeDebugInfo(bool isStatic)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_LOGGING; // <FS:Beq/> improve instrumentation 
#if LL_WINDOWS && LL_BUGSPLAT
    // <FS:Beq> Improve Bugsplat tracking by using attributes for certain static data items.
    const LLSD& info = getViewerInfo();
    bugsplatAddStaticAttributes(info);
    // </FS:Beq>
    // bugsplat does not create dump folder and debug logs are written directly
    // to logs folder, so it conflicts with main instance
    if (mSecondInstance)
    {
        return;
    }
#endif

    //Try to do the minimum when writing data during a crash.
    std::string* debug_filename;
    debug_filename = ( isStatic
        ? getStaticDebugFile()
        : getDynamicDebugFile() );

    LL_INFOS() << "Writing debug file " << *debug_filename << LL_ENDL;
    llofstream out_file(debug_filename->c_str());

    isStatic ?  LLSDSerialize::toPrettyXML(gDebugInfo, out_file)
             :  LLSDSerialize::toPrettyXML(gDebugInfo["Dynamic"], out_file);
}

LLSD LLAppViewer::getViewerInfo() const
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_LOGGING; // <FS:Beq/> improve instrumentation
    // The point of having one method build an LLSD info block and the other
    // construct the user-visible About string is to ensure that the same info
    // is available to a getInfo() caller as to the user opening
    // LLFloaterAbout.
    LLSD info;
    auto& versionInfo(LLVersionInfo::instance());
    // With GitHub builds, the build number is too big to fit in a 32-bit int,
    // and LLSD doesn't deal with integers wider than int. Use string.
    info["VIEWER_VERSION"] = llsd::array(versionInfo.getMajor(), versionInfo.getMinor(),
                                         versionInfo.getPatch(), stringize(versionInfo.getBuild()));
    info["VIEWER_VERSION_STR"] = versionInfo.getVersion();
    // <WolfViewer 2026-09-26> What About shows instead of Firestorm's numbers (AboutHeader); a build
    // with no release name (local or untagged) shows its version, as the login screen does.
    {
        const std::string release_name = versionInfo.getReleaseName();
        info["RELEASE_NAME"] = (release_name.empty() ? versionInfo.getVersion() : release_name) + WolfUpdate::betaSuffix();   // [BETA CHANNEL 2026-11-12/]
    }
    info["VIEWER_VERSION_LL"] = versionInfo.getLLViewerVersion(); // <FS:PP>
    info["BUILD_DATE"] = __DATE__;
    info["BUILD_TIME"] = __TIME__;
    info["CHANNEL"] = versionInfo.getChannel();
    info["ADDRESS_SIZE"] = ADDRESS_SIZE;
#if LL_ARM64
    info["ARCHITECTURE"] = "ARM";
#else
    info["ARCHITECTURE"] = "x86";
#endif
    //std::string build_config = versionInfo.getBuildConfig();
    //if (build_config != "Release")
    //{
    //  info["BUILD_CONFIG"] = build_config;
    //}
#ifdef USE_AVX2_OPTIMIZATION
    info["SIMD"] = "AVX2";
#elif USE_AVX_OPTIMIZATION
    info["SIMD"] = "AVX";
#else
    info["SIMD"] = "SSE2";
#endif

// <FS:PP> LTO indicator
#ifdef USE_LTO
    info["SIMD"] = info["SIMD"].asString() + "-LTO";
#endif
// </FS:PP>

// <FS:CR> FIRE-8273: Add Open-sim indicator to About floater
#if defined OPENSIM
    info["BUILD_TYPE"] = LLTrans::getString("FSWithOpensim");
#elif defined HAVOK_TPV
    info["BUILD_TYPE"] = LLTrans::getString("FSWithHavok");
#else
    info["BUILD_TYPE"] = std::string();
#endif // OPENSIM
// </FS:CR>
    info["SKIN"] = gSavedSettings.getString("FSInternalSkinCurrent");
    info["THEME"] = gSavedSettings.getString("FSInternalSkinCurrentTheme");

    //[FIRE 3113 : SJ] Added Font and fontsize to info
    std::string font_name;
    std::string fsInternalFontSettingsFile = gSavedSettings.getString("FSInternalFontSettingsFile");
    if (LLTrans::findString(font_name, "font_" + fsInternalFontSettingsFile))
    {
        info["FONT"] = font_name;
    }
    else
    {
        info["FONT"] = LLTrans::getString("font_unknown");
    }
    info["FONT_SIZE"] = gSavedSettings.getF32("FSFontSizeAdjustment");
    info["FONT_SCREEN_DPI"] = gSavedSettings.getF32("FontScreenDPI");

    // <FS:PP> FIRE-15714: UI Scaling in SysInfo
    info["UI_SCALE_FACTOR"] = gSavedSettings.getF32("UIScaleFactor");

    //[FIRE-3923 : SJ] Added Drawdistance, bandwidth and LOD to info
    info["DRAW_DISTANCE"] = gSavedSettings.getF32("RenderFarClip");
    info["BANDWIDTH"] = LLViewerThrottle::getMaxBandwidthKbps();
    info["LOD"] = gSavedSettings.getF32("RenderVolumeLODFactor");

    //[FIRE 3113 : SJ] Added Settingsfile to info
    std::string mode_name;
    std::string sessionSettingsFile = gSavedSettings.getString("SessionSettingsFile");
    if (LLTrans::findString(mode_name, "mode_" + sessionSettingsFile))
    {
        info["MODE"] = mode_name;
    }
    else
    {
        info["MODE"] = LLTrans::getString("mode_unknown");
    }

    // return a URL to the release notes for this viewer, such as:
    // https://releasenotes.secondlife.com/viewer/2.1.0.123456.html
    // <FS:Ansariel> FIRE-13993: Create URL in the form of https://wiki.firestormviewer.org/firestorm_change_log_x.y.z.rev
    //std::string url = versionInfo.getReleaseNotes(); // VVM supplied
    //if (url.empty())
    //{
    //    url = LLTrans::getString("RELEASE_NOTES_BASE_URL");
    //    if (!LLStringUtil::endsWith(url, "/"))
    //        url += "/";
    //    url += LLURI::escape(versionInfo.getVersion()) + ".html";
    //}
    //info["VIEWER_RELEASE_NOTES_URL"] = url;
    std::string url = LLTrans::getString("RELEASE_NOTES_BASE_URL") + LLURI::escape(versionInfo.getVersion());
    info["VIEWER_RELEASE_NOTES_URL"] = url;
    // </FS:Ansariel>

#if LL_MSVC
    info["COMPILER"] = "MSVC";
    info["COMPILER_VERSION"] = _MSC_VER;
#elif LL_CLANG  // <FS:CR> Clang identification
    info["COMPILER"] = "Clang";
    info["COMPILER_VERSION"] = CLANG_VERSION_STRING;
#elif LL_GNUC
    info["COMPILER"] = "GCC";
    info["COMPILER_VERSION"] = GCC_VERSION;
#endif

    // Position
    LLViewerRegion* region = gAgent.getRegion();
    if (region)
    {
// [RLVa:KB] - Checked: 2014-02-24 (RLVa-1.4.10)
        if (RlvActions::canShowLocation())
        {
// [/RLVa:KB]
            LLVector3d pos = gAgent.getPositionGlobal();
            info["POSITION"] = ll_sd_from_vector3d(pos);
            info["POSITION_LOCAL"] = ll_sd_from_vector3(region->getPosRegionFromGlobal(pos));   // <WolfViewer> shown as "You are at ... in [REGION]"; agent frame may be rebased
            info["REGION"] = region->getName();
            boost::regex regex("\\.(secondlife|lindenlab)\\..*");
            info["HOSTNAME"] = boost::regex_replace(region->getSimHostName(), regex, "");
            LLSLURL slurl;
            LLAgentUI::buildSLURL(slurl);
            info["SLURL"] = slurl.getSLURLString();
// [RLVa:KB] - Checked: 2014-02-24 (RLVa-1.4.10)
        }
        else
        {
            info["REGION"] = RlvStrings::getString(RlvStringKeys::Hidden::Region);
        }
        info["SERVER_VERSION"] = gLastVersionChannel;
// [/RLVa:KB]
    }

    // CPU
    LLMemory::updateMemoryInfo();
    info["CPU"] = gSysCPU.getCPUString();
    info["MEMORY_MB"] = LLSD::Integer(gSysMemory.getPhysicalMemoryKB().valueInUnits<LLUnits::Megabytes>());
    info["USED_RAM"] = LLSD::Real(LLMemory::getAllocatedMemKB().valueInUnits<LLUnits::Megabytes>());
    info["CONCURRENCY"] = LLSD::Integer(std::thread::hardware_concurrency());    // <FS:Beq> Add hardware concurrency to info
    // Moved hack adjustment to Windows memory size into llsys.cpp
    info["OS_VERSION"] = LLOSInfo::instance().getOSString();
    info["GRAPHICS_CARD_VENDOR"] = gGLManager.mIsNativeVulkan ? gGLManager.mGLVendor : ll_safe_string((const char*)(glGetString(GL_VENDOR)));
    info["GRAPHICS_CARD"] = gGLManager.mIsNativeVulkan ? gGLManager.mGLRenderer : ll_safe_string((const char*)(glGetString(GL_RENDERER)));
    info["GRAPHICS_CARD_MEMORY"] = LLSD::Integer(gGLManager.mVRAM);
    info["GRAPHICS_CARD_MEMORY_DETECTED"] = gGLManager.mVRAMDetected; // <FS:Beq/> allow detected hardware to be overridden.

#if LL_WINDOWS
    std::string drvinfo;

    if (gGLManager.mIsIntel)
    {
        drvinfo = gDXHardware.getDriverVersionWMI(LLDXHardware::GPU_INTEL);
    }
    else if (gGLManager.mIsNVIDIA)
    {
        drvinfo = gDXHardware.getDriverVersionWMI(LLDXHardware::GPU_NVIDIA);
    }
    else if (gGLManager.mIsAMD)
    {
        drvinfo = gDXHardware.getDriverVersionWMI(LLDXHardware::GPU_AMD);
    }

    if (drvinfo.empty())
    {
        // Generic/substitute windows driver? Unknown vendor?
        LL_WARNS("DriverVersion") << "Vendor based driver search failed, searching for any driver" << LL_ENDL;
        drvinfo = gDXHardware.getDriverVersionWMI(LLDXHardware::GPU_ANY);
    }

    if (!drvinfo.empty())
    {
        info["GRAPHICS_DRIVER_VERSION"] = drvinfo;
    }
    else
    {
        LL_WARNS("DriverVersion")<< "Cannot get driver version from getDriverVersionWMI" << LL_ENDL;
        LLSD driver_info = gDXHardware.getDisplayInfo();
        if (driver_info.has("DriverVersion"))
        {
            info["GRAPHICS_DRIVER_VERSION"] = driver_info["DriverVersion"];
        }
    }
#endif

// [RLVa:KB] - Checked: 2010-04-18 (RLVa-1.2.0)
    info["RLV_VERSION"] = (rlv_handler_t::isEnabled()) ? RlvStrings::getVersionAbout() : LLTrans::getString("RLVaStatusDisabled");
// [/RLVa:KB]
    info["OPENGL_VERSION"] = gGLManager.mIsNativeVulkan ? gGLManager.mGLVersionString : ll_safe_string((const char*)(glGetString(GL_VERSION)));
    // [VULKAN BACKEND 2026-11-08] strings.xml AboutRenderer; the same fields the hardware statistics and crash reports carry
    info["RENDERER"] = WolfVkBridge::rendererLine();
    info["VULKAN_INFO"] = WolfVkBridge::vulkanLine();
    info["WolfVulkan"] = WolfVkBridge::reportFields();
    info["LIBCURL_VERSION"] = LLCore::LLHttp::getCURLVersion();
    // Settings
    // <FS:Beq> gViewerWindow can be null on shutdown. Crashes if bugsplatt uses the info
    // LLRect window_rect = gViewerWindow->getWindowRectRaw();
    // info["WINDOW_WIDTH"] = window_rect.getWidth();
    // info["WINDOW_HEIGHT"] = window_rect.getHeight();
    if(gViewerWindow)
    {
        LLRect window_rect = gViewerWindow->getWindowRectRaw();
        info["WINDOW_WIDTH"] = window_rect.getWidth();
        info["WINDOW_HEIGHT"] = window_rect.getHeight();
    }
    // </FS:Beq>

    // <FS> Custom sysinfo
    //info["FONT_SIZE_ADJUSTMENT"] = gSavedSettings.getF32("FontScreenDPI");
    //info["UI_SCALE"] = gSavedSettings.getF32("UIScaleFactor");
    //info["DRAW_DISTANCE"] = gSavedSettings.getF32("RenderFarClip");
    //info["NET_BANDWITH"] = LLViewerThrottle::getMaxBandwidthKbps();
    //info["LOD_FACTOR"] = gSavedSettings.getF32("RenderVolumeLODFactor");
    //info["RENDER_QUALITY"] = (F32)gSavedSettings.getU32("RenderQualityPerformance");
    //info["TEXTURE_MEMORY"] = gGLManager.mVRAM;
    // </FS>

#if LL_DARWIN
    info["HIDPI"] = gHiDPISupport;
#endif

    // Libraries

    info["J2C_VERSION"] = LLImageJ2C::getEngineInfo();
    bool want_fullname = true;
    info["AUDIO_DRIVER_VERSION"] = gAudiop ? LLSD(gAudiop->getDriverName(want_fullname)) : "Undefined";
    if(LLStartUp::getStartupState() == STATE_STARTED && LLVoiceClient::getInstance()->voiceEnabled()) // <FS:Beq/> Calling this too earli leads to a nasty crash loop
    {
        LLVoiceVersionInfo version = LLVoiceClient::getInstance()->getVersion();
        const std::string build_version = version.mBuildVersion;
        std::ostringstream version_string;
        if (std::equal(version.mBuildVersion.begin(), version.mBuildVersion.begin() + version.serverVersion.size(),
                       version.serverVersion.begin()))
        {  // Normal case: Show type and build version.
            version_string << version.voiceServerType << " " << version.mBuildVersion << std::endl;
        }
        else
        {  // Mismatch: Show both versions.
            version_string << version.voiceServerType << " " << version.serverVersion << "/" << version.mBuildVersion << std::endl;
        }
        info["VOICE_VERSION"] = version_string.str();
    }
    else
    {
        info["VOICE_VERSION"] = LLTrans::getString("NotConnected");
    }

//#if !LL_LINUX
    std::ostringstream cef_ver_codec;
    cef_ver_codec << "Dullahan: ";
    cef_ver_codec << DULLAHAN_VERSION_MAJOR;
    cef_ver_codec << ".";
    cef_ver_codec << DULLAHAN_VERSION_MINOR;
    cef_ver_codec << ".";
    cef_ver_codec << DULLAHAN_VERSION_POINT;
    cef_ver_codec << ".";
    cef_ver_codec << DULLAHAN_VERSION_BUILD;

    cef_ver_codec << std::endl;
    cef_ver_codec << "  CEF: ";
    cef_ver_codec << CEF_VERSION;

    cef_ver_codec << std::endl;
    cef_ver_codec << "  Chromium: ";
    cef_ver_codec << CHROME_VERSION_MAJOR;
    cef_ver_codec << ".";
    cef_ver_codec << CHROME_VERSION_MINOR;
    cef_ver_codec << ".";
    cef_ver_codec << CHROME_VERSION_BUILD;
    cef_ver_codec << ".";
    cef_ver_codec << CHROME_VERSION_PATCH;

    info["LIBCEF_VERSION"] = cef_ver_codec.str();
//#else
//  info["LIBCEF_VERSION"] = "Undefined";
//#endif

#if !LL_LINUX
    std::ostringstream vlc_ver_codec;
    vlc_ver_codec << LIBVLC_VERSION_MAJOR;
    vlc_ver_codec << ".";
    vlc_ver_codec << LIBVLC_VERSION_MINOR;
    vlc_ver_codec << ".";
    vlc_ver_codec << LIBVLC_VERSION_REVISION;
    info["LIBVLC_VERSION"] = vlc_ver_codec.str();
#else
    info["LIBVLC_VERSION"] = "Using gstreamer 1.0";
#endif

    S32 packets_in = (S32)LLViewerStats::instance().getRecording().getSum(LLStatViewer::PACKETS_IN);
    if (packets_in > 0)
    {
        info["PACKETS_LOST"] = LLViewerStats::instance().getRecording().getSum(LLStatViewer::PACKETS_LOST);
        info["PACKETS_IN"] = packets_in;
        info["PACKETS_PCT"] = 100.f*info["PACKETS_LOST"].asReal() / info["PACKETS_IN"].asReal();
    }

    if (mServerReleaseNotesURL.empty())
    {
        if (gAgent.getRegion())
        {
            info["SERVER_RELEASE_NOTES_URL"] = LLTrans::getString("RetrievingData");
        }
        else
        {
            info["SERVER_RELEASE_NOTES_URL"] = LLTrans::getString("NotConnected");
        }
    }
    else if (LLStringUtil::startsWith(mServerReleaseNotesURL, "http")) // it's an URL
    {
        info["SERVER_RELEASE_NOTES_URL"] = "[" + LLWeb::escapeURL(mServerReleaseNotesURL) + " " + LLTrans::getString("ReleaseNotes") + "]";
    }
    else
    {
        info["SERVER_RELEASE_NOTES_URL"] = mServerReleaseNotesURL;
    }

    // populate field for new local disk cache with some details
    // <FS:Beq> only populate if the cache is available
    // info["DISK_CACHE_INFO"] = LLDiskCache::getInstance()->getCacheInfo();
    if (auto cache = LLDiskCache::getInstance(); cache)
    {
        LL_PROFILE_ZONE_NAMED("gvi-getCacheInfo"); // <FS:Beq/> improve instrumentation
        info["DISK_CACHE_INFO"] = cache->getCacheInfo();
    }
    // </FS:Beq>

    // <FS:PP> FIRE-4785: Current render quality setting in sysinfo / about floater
    switch (gSavedSettings.getU32("RenderQualityPerformance"))
    {
        case 0:
            info["RENDERQUALITY"] = LLTrans::getString("render_quality_low");
            info["RENDERQUALITY_FSDATA_ENGLISH"] = "Low (1/7)";
            break;
        case 1:
            info["RENDERQUALITY"] = LLTrans::getString("render_quality_mediumlow");
            info["RENDERQUALITY_FSDATA_ENGLISH"] = "Medium-Low (2/7)";
            break;
        case 2:
            info["RENDERQUALITY"] = LLTrans::getString("render_quality_medium");
            info["RENDERQUALITY_FSDATA_ENGLISH"] = "Medium (3/7)";
            break;
        case 3:
            info["RENDERQUALITY"] = LLTrans::getString("render_quality_mediumhigh");
            info["RENDERQUALITY_FSDATA_ENGLISH"] = "Medium-High (4/7)";
            break;
        case 4:
            info["RENDERQUALITY"] = LLTrans::getString("render_quality_high");
            info["RENDERQUALITY_FSDATA_ENGLISH"] = "High (5/7)";
            break;
        case 5:
            info["RENDERQUALITY"] = LLTrans::getString("render_quality_highultra");
            info["RENDERQUALITY_FSDATA_ENGLISH"] = "High-Ultra (6/7)";
            break;
        case 6:
            info["RENDERQUALITY"] = LLTrans::getString("render_quality_ultra");
            info["RENDERQUALITY_FSDATA_ENGLISH"] = "Ultra (7/7)";
            break;
        default:
            info["RENDERQUALITY"] = LLTrans::getString("render_quality_unknown");
            info["RENDERQUALITY_FSDATA_ENGLISH"] = "Unknown, user has RenderQualityPerformance debug setting beyond the normal range (0-6)";
            break;
    }
    // </FS:PP>

    // <FS:Ansariel> Include VRAM budget
    if (gSavedSettings.getBOOL("FSLimitTextureVRAMUsage"))
    {
        auto budget = gSavedSettings.getU32("RenderMaxVRAMBudget");
        info["VRAM_BUDGET"] = std::to_string(budget) + " MB";
        info["VRAM_BUDGET_ENGLISH"] = std::to_string(budget) + " MB";
    }
    else
    {
        info["VRAM_BUDGET"] = LLTrans::getString("Unlimited");
        info["VRAM_BUDGET_ENGLISH"] = "Unlimited";
    }
    // </FS:Ansariel>

    return info;
}

std::string LLAppViewer::getViewerInfoString(bool default_string) const
{
    std::ostringstream support;

    LLSD info(getViewerInfo());

    // Render the LLSD from getInfo() as a format_map_t
    LLStringUtil::format_map_t args;

    // allow the "Release Notes" URL label to be localized
    args["ReleaseNotes"] = LLTrans::getString("ReleaseNotes", default_string);

    for (LLSD::map_const_iterator ii(info.beginMap()), iend(info.endMap());
        ii != iend; ++ii)
    {
        if (! ii->second.isArray())
        {
            // Scalar value
            if (ii->second.isUndefined())
            {
                args[ii->first] = LLTrans::getString("none_text", default_string);
            }
            else
            {
                // don't forget to render value asString()
                args[ii->first] = ii->second.asString();
            }
        }
        else
        {
            // array value: build KEY_0, KEY_1 etc. entries
            for (LLSD::Integer n(0), size(static_cast<LLSD::Integer>(ii->second.size())); n < size; ++n)
            {
                args[STRINGIZE(ii->first << '_' << n)] = ii->second[n].asString();
            }
        }
    }

    // Now build the various pieces
    support << LLTrans::getString("AboutHeader", args, default_string);
    //if (info.has("BUILD_CONFIG"))
    //{
    //  support << "\n" << LLTrans::getString("BuildConfig", args, default_string);
    //}
    if (info.has("REGION"))
    {
// [RLVa:KB] - Checked: 2014-02-24 (RLVa-1.4.10)
        support << "\n\n" << LLTrans::getString( (RlvActions::canShowLocation()) ? "AboutPosition" : "AboutPositionRLVShowLoc", args, default_string);
// [/RLVa:KB]
//      support << "\n\n" << LLTrans::getString("AboutPosition", args, default_string);
    }
    support << "\n\n" << LLTrans::getString("AboutSystem", args, default_string);
    support << "\n";
    if (info.has("GRAPHICS_DRIVER_VERSION"))
    {
        support << "\n" << LLTrans::getString("AboutDriver", args, default_string);
    }
    support << "\n" << LLTrans::getString("AboutOGL", args, default_string);
    support << "\n" << LLTrans::getString("AboutRenderer", args, default_string);   // [VULKAN BACKEND 2026-11-08/]
    //support << "\n\n" << LLTrans::getString("AboutSettings", args, default_string); // <FS> Custom sysinfo
#if LL_DARWIN
    support << "\n" << LLTrans::getString("AboutOSXHiDPI", args, default_string);
#endif
    support << "\n\n" << LLTrans::getString("AboutLibs", args, default_string);
    // <FS> Custom sysinfo
    if (info.has("BANDWIDTH")) //For added info in help floater
    {
        support << "\n" << LLTrans::getString("AboutSettings", args, default_string);
    }
    if (info.has("DISK_CACHE_INFO"))
    {
        support << "\n" << LLTrans::getString("AboutCache", args, default_string);
    }
    // </FS>
    if (info.has("COMPILER"))
    {
        support << "\n" << LLTrans::getString("AboutCompiler", args, default_string);
    }
    if (info.has("PACKETS_IN"))
    {
        support << '\n' << LLTrans::getString("AboutTraffic", args, default_string);
    }

    // SLT timestamp
    LLSD substitution;
    substitution["datetime"] = (S32)time(NULL);//(S32)time_corrected();
    support << "\n" << LLTrans::getString("AboutTime", substitution, default_string);

    return support.str();
}

void LLAppViewer::cleanupSavedSettings()
{
    gSavedSettings.setBOOL("MouseSun", false);

    gSavedSettings.setBOOL("UseEnergy", true);              // force toggle to turn off, since sends message to simulator

    gSavedSettings.setBOOL("DebugWindowProc", gDebugWindowProc);

    gSavedSettings.setBOOL("ShowObjectUpdates", gShowObjectUpdates);

    if (gDebugView)
    {
        gSavedSettings.setBOOL("ShowDebugConsole", gDebugView->mDebugConsolep->getVisible());
    }

    // save window position if not maximized
    // as we don't track it in callbacks
    if(NULL != gViewerWindow)
    {
        bool maximized = gViewerWindow->getWindow()->getMaximized();
        // <WolfViewer 2026-10-10/> spread across all screens is not the place to come back to
        if (!maximized && !WolfSpanScreens::active())
        {
            LLCoordScreen window_pos;

            if (gViewerWindow->getWindow()->getPosition(&window_pos))
            {
                gSavedSettings.setS32("WindowX", window_pos.mX);
                gSavedSettings.setS32("WindowY", window_pos.mY);
            }
        }
    }

    gSavedSettings.setF32("MapScale", LLWorldMapView::getScaleSetting());

    // Some things are cached in LLAgent.
    if (gAgent.isInitialized())
    {
        // [ADAPTIVE DRAW DISTANCE 2026-11-18] the resident's own draw distance, never the lowered one in use
        gSavedSettings.setF32("RenderFarClip", WolfAdaptiveDrawDistance::userDrawDistance());
    }
}

void LLAppViewer::removeCacheFiles(const std::string& file_mask)
{
    gDirUtilp->deleteFilesInDir(gDirUtilp->getExpandedFilename(LL_PATH_CACHE, ""), file_mask);
}

void LLAppViewer::writeSystemInfo()
{

    if (! gDebugInfo.has("Dynamic") )
        gDebugInfo["Dynamic"] = LLSD::emptyMap();

    // <FS:ND> we don't want this (otherwise set filename to Firestorm.old/log)
//#if LL_DARWIN
//    // crash processing in CrashMetadataSingleton reads SLLog
//    gDebugInfo["SLLog"] = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,"SecondLife.crash");
//#elif LL_WINDOWS && !LL_BUGSPLAT
//    gDebugInfo["SLLog"] = gDirUtilp->getExpandedFilename(LL_PATH_DUMP,"SecondLife.log");
//#else
//    // Far from ideal, especially when multiple instances get involved.
//    // Note that attachmentsForBugSplat expects .old extendion.
//    // Todo: improve.
//    gDebugInfo["SLLog"] = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,"SecondLife.old");  //LLError::logFileName();
//#endif
    // </FS:ND>

    wolf_write_client_info();   // [T676 2026-11-08] the ClientInfo block, now shared with init() (see above it)

    //  gDebugInfo["CAFilename"] = gDirUtilp->getCAFile();

    gDebugInfo["CPUInfo"]["CPUString"] = gSysCPU.getCPUString();
    gDebugInfo["CPUInfo"]["CPUFamily"] = gSysCPU.getFamily();
    gDebugInfo["CPUInfo"]["CPUMhz"] = (S32)gSysCPU.getMHz();
    gDebugInfo["CPUInfo"]["CPUAltivec"] = gSysCPU.hasAltivec();
    gDebugInfo["CPUInfo"]["CPUSSE"] = gSysCPU.hasSSE();
    gDebugInfo["CPUInfo"]["CPUSSE2"] = gSysCPU.hasSSE2();

    gDebugInfo["RAMInfo"]["Physical"] = LLSD::Integer(gSysMemory.getPhysicalMemoryKB().value());
    gDebugInfo["RAMInfo"]["Allocated"] = LLSD::Integer(gMemoryAllocated.valueInUnits<LLUnits::Kilobytes>());
    gDebugInfo["OSInfo"] = LLOSInfo::instance().getOSStringSimple();

    // The user is not logged on yet, but record the current grid choice login url
    // which may have been the intended grid.
    gDebugInfo["GridName"] = LLGridManager::getInstance()->getGridId();

    // *FIX:Mani - move this down in llappviewerwin32
#ifdef LL_WINDOWS
    DWORD thread_id = GetCurrentThreadId();
    gDebugInfo["MainloopThreadID"] = (S32)thread_id;
#endif

#ifndef LL_BUGSPLAT
    // "CrashNotHandled" is set here, while things are running well,
    // in case of a freeze. If there is a freeze, the crash logger will be launched
    // and can read this value from the debug_info.log.
    gDebugInfo["CrashNotHandled"] = LLSD::Boolean(true);
#else // LL_BUGSPLAT
    // "CrashNotHandled" is obsolete; it used (not very successsfully)
    // to try to distinguish crashes from freezes - the intent here to to avoid calling it a freeze
    gDebugInfo["CrashNotHandled"] = LLSD::Boolean(false);
#endif // ! LL_BUGSPLAT

    // Insert crash host url (url to post crash log to) if configured. This insures
    // that the crash report will go to the proper location in the case of a
    // prior freeze.
    std::string crashHostUrl = gSavedSettings.get<std::string>("CrashHostUrl");
    if(crashHostUrl != "")
    {
        gDebugInfo["CrashHostUrl"] = crashHostUrl;
    }

    // Dump some debugging info
    LL_INFOS("SystemInfo") << "Application: " << LLTrans::getString("APP_NAME") << LL_ENDL;

    // <FS:ND> Print into about git sha hash this build is based on.
    // LL_INFOS("SystemInfo") << "Version: " << LLVersionInfo::getChannelAndVersion() << LL_ENDL;
    LL_INFOS("SystemInfo") << "Version: " <<  LLVersionInfo::instance().getChannelAndVersion() << " [" <<  LLVersionInfo::instance().getGitHash() << "]" << LL_ENDL;
    // </FS:ND>

    // Dump the local time and time zone
    time_t now;
    time(&now);
    char tbuffer[256];      /* Flawfinder: ignore */
    strftime(tbuffer, 256, "%Y-%m-%dT%H:%M:%S %Z", localtime(&now));
    LL_INFOS("SystemInfo") << "Local time: " << tbuffer << LL_ENDL;

    // query some system information
    LL_INFOS("SystemInfo") << "CPU info:\n" << gSysCPU << LL_ENDL;
    LL_INFOS("SystemInfo") << "Memory info:\n" << gSysMemory << LL_ENDL;
    LL_INFOS("SystemInfo") << "OS: " << LLOSInfo::instance().getOSStringSimple() << LL_ENDL;
    LL_INFOS("SystemInfo") << "OS info: " << LLOSInfo::instance() << LL_ENDL;

    // <FS:ND> Breakpad merge. Only include SettingsFile if the user selected this in prefs. Patch from Catznip
    // gDebugInfo["SettingsFilename"] = gSavedSettings.getString("ClientSettingsFile");
    if (gCrashSettings.getBOOL("CrashSubmitSettings"))
        gDebugInfo["SettingsFilename"] = gSavedSettings.getString("ClientSettingsFile");
    // </FS:ND>

    gDebugInfo["ViewerExePath"] = gDirUtilp->getExecutablePathAndName();
    gDebugInfo["CurrentPath"] = gDirUtilp->getCurPath();
    gDebugInfo["FirstLogin"] = LLSD::Boolean(gAgent.isFirstLogin());
    gDebugInfo["FirstRunThisInstall"] = gSavedSettings.getBOOL("FirstRunThisInstall");
    gDebugInfo["StartupState"] = LLStartUp::getStartupStateString();

    if (gViewerWindow)
    {
        std::vector<std::string> resolutions = gViewerWindow->getWindow()->getDisplaysResolutionList();
        for (auto res_iter : resolutions)
        {
            gDebugInfo["DisplayInfo"].append(res_iter);
        }
    }

    writeDebugInfo(); // Save out debug_info.log early, in case of crash.
}

#ifdef LL_WINDOWS
//For whatever reason, in Windows when using OOP server for breakpad, the callback to get the
//name of the dump file is not getting triggered by the breakpad library.   Unfortunately they
//also didn't see fit to provide a simple query request across the pipe to get this name either.
//Since we are putting our output in a runtime generated directory and we know the header data in
//the dump format, we can however use the following hack to identify our file.
// TODO make this a member function.
void getFileList()
{
    std::stringstream filenames;

    typedef std::vector<std::string> vec;
    std::string pathname = gDirUtilp->getExpandedFilename(LL_PATH_DUMP,"");
    vec file_vec = gDirUtilp->getFilesInDir(pathname);
    for(vec::const_iterator iter=file_vec.begin(); iter!=file_vec.end(); ++iter)
    {
        filenames << *iter << " ";
        if ( ( iter->length() > 30 ) && (iter->rfind(".dmp") == (iter->length()-4) ) )
        {
            std::string fullname = pathname + *iter;
            llifstream fdat( fullname.c_str(), std::ifstream::binary);
            if (fdat)
            {
                char buf[5];
                fdat.read(buf,4);
                fdat.close();
                if (!strncmp(buf,"MDMP",4))
                {
                    gDebugInfo["Dynamic"]["MinidumpPath"] = fullname;
                    break;
                }
            }
        }
    }
    filenames << std::endl;
    gDebugInfo["Dynamic"]["DumpDirContents"] = filenames.str();
}
#endif

// static
void LLAppViewer::recordMarkerVersion(LLAPRFile& marker_file)
{
    std::string marker_version(LLVersionInfo::instance().getChannelAndVersion());
    if ( marker_version.length() > MAX_MARKER_LENGTH )
    {
        LL_WARNS_ONCE("MarkerFile") << "Version length ("<< marker_version.length()<< ")"
                                    << " greater than maximum (" << MAX_MARKER_LENGTH << ")"
                                    << ": marker matching may be incorrect"
                                    << LL_ENDL;
    }

    // record the viewer version in the marker file
    marker_file.write(marker_version.data(), static_cast<S32>(marker_version.length()));
    marker_file.flush(); // <FS:ND/> Make sure filesystem reflects what we wrote.
}

bool LLAppViewer::markerIsSameVersion(const std::string& marker_name) const
{
    bool sameVersion = false;

    std::string my_version(LLVersionInfo::instance().getChannelAndVersion());
    char marker_data[MAX_MARKER_LENGTH];
    S32  marker_version_length;

    LLAPRFile marker_file;
    marker_file.open(marker_name, LL_APR_RB);
    if (marker_file.getFileHandle())
    {
        marker_version_length = marker_file.read(marker_data, sizeof(marker_data));
        std::string marker_string(marker_data, marker_version_length);
        size_t pos = marker_string.find('\n');
        if (pos != std::string::npos)
        {
            marker_string = marker_string.substr(0, pos);
        }
        if ( 0 == my_version.compare( 0, my_version.length(), marker_string, 0, marker_string.length()) )
        {
            sameVersion = true;
        }
        LL_DEBUGS("MarkerFile") << "Compare markers for '" << marker_name << "': "
                                << "\n   mine '" << my_version    << "'"
                                << "\n marker '" << marker_string << "'"
                                << "\n " << ( sameVersion ? "same" : "different" ) << " version"
                                << LL_ENDL;
        marker_file.close();
    }
    return sameVersion;
}

void LLAppViewer::recordSessionToMarker()
{
    std::string marker_version(LLVersionInfo::instance().getChannelAndVersion());
    std::string uuid_str = "\n" + gAgentSessionID.asString();
    if (marker_version.length() + uuid_str.length() > MAX_MARKER_LENGTH)
    {
        LL_WARNS_ONCE("MarkerFile") << "Version length (" << marker_version.length() << ")"
            << " greater than maximum (" << MAX_MARKER_LENGTH << ")"
            << ": marker matching may be incorrect"
            << LL_ENDL;
    }

    mMarkerFile.seek(APR_SET, (S32)marker_version.length());
    mMarkerFile.write(uuid_str.data(), (S32)uuid_str.length());
}

LLUUID LLAppViewer::getMarkerSessionId(const std::string& marker_name) const
{
    std::string data;
    if (getMarkerData(marker_name, data))
    {
        return LLUUID(data);
    }
    return LLUUID();
}

S32 LLAppViewer::getMarkerErrorCode(const std::string& marker_name) const
{
    std::string data;
    if (getMarkerData(marker_name, data))
    {
        if (data.empty())
        {
            return 0;
        }
        else
        {
            return std::stoi(data);
        }
    }
    return -1;
}

bool LLAppViewer::getMarkerData(const std::string& marker_name, std::string& data) const
{
    bool sameVersion = false;

    std::string my_version(LLVersionInfo::instance().getChannelAndVersion());
    char marker_data[MAX_MARKER_LENGTH];
    S32  marker_version_length;

    LLAPRFile marker_file;
    marker_file.open(marker_name, LL_APR_RB);
    if (marker_file.getFileHandle())
    {
        marker_version_length = marker_file.read(marker_data, sizeof(marker_data));
        marker_file.close();
        std::string marker_string(marker_data, marker_version_length);
        size_t pos = marker_string.find('\n');
        if (pos != std::string::npos)
        {
            data = marker_string.substr(pos + 1, marker_version_length - pos - 1);
            marker_string = marker_string.substr(0, pos);
        }
        if (0 == my_version.compare(0, my_version.length(), marker_string, 0, marker_string.length()))
        {
            sameVersion = true;
        }
        else
        {
            return false;
        }
        LL_DEBUGS("MarkerFile") << "Compare markers for '" << marker_name << "': "
            << "\n   mine '" << my_version << "'"
            << "\n marker '" << marker_string << "'"
            << "\n " << (sameVersion ? "same" : "different") << " version"
            << LL_ENDL;
        return true;
    }
    return false;
}

void LLAppViewer::processMarkerFiles()
{
    //We've got 4 things to test for here
    // - Other Process Running (SecondLife.exec_marker present, locked)
    // - Freeze (SecondLife.exec_marker present, not locked)
    // - LLError Crash (SecondLife.llerror_marker present)
    // - Other Crash (SecondLife.error_marker present)
    // These checks should also remove these files for the last 2 cases if they currently exist

    std::ostringstream marker_log_stream;
    bool marker_is_same_version = true;
    // first, look for the marker created at startup and deleted on a clean exit
    mMarkerFileName = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,MARKER_FILE_NAME);
    if (LLAPRFile::isExist(mMarkerFileName, NULL, LL_APR_RB))
    {
        // File exists...
        // first, read it to see if it was created by the same version (we need this later)
        marker_is_same_version = markerIsSameVersion(mMarkerFileName);
        if (marker_is_same_version)
        {
            gLastAgentSessionId = getMarkerSessionId(mMarkerFileName);
        }

        // now test to see if this file is locked by a running process (try to open for write)
        marker_log_stream << "Checking exec marker file for lock...";
        mMarkerFile.open(mMarkerFileName, LL_APR_WB);
        apr_file_t* fMarker = mMarkerFile.getFileHandle();
        if (!fMarker)
        {
            marker_log_stream << "Exec marker file open failed - assume it is locked.";
            mSecondInstance = true; // lock means that instance is running.
        }
        else
        {
            // We were able to open it, now try to lock it ourselves...
            if (apr_file_lock(fMarker, APR_FLOCK_NONBLOCK | APR_FLOCK_EXCLUSIVE) != APR_SUCCESS)
            {
                marker_log_stream << "Locking exec marker failed.";
                mSecondInstance = true; // lost a race? be conservative
                mMarkerFile.close(); // <FS:ND/> Cannot lock the file and take ownership. Don't keep it open
            }
            else
            {
                // No other instances; we've locked this file now, so record our version; delete on quit.
                recordMarkerVersion(mMarkerFile);
                marker_log_stream << "Exec marker file existed but was not locked; rewritten.";
            }
        }
        initLoggingAndGetLastDuration();

        std::string marker_log_msg(marker_log_stream.str());
        LL_INFOS("MarkerFile") << marker_log_msg << LL_ENDL;

        if (mSecondInstance)
        {
            LL_INFOS("MarkerFile") << "Exec marker '"<< mMarkerFileName << "' owned by another instance" << LL_ENDL;
        }
        else if (marker_is_same_version)
        {
            // the file existed, is ours, and matched our version, so we can report on what it says
            LL_INFOS("MarkerFile") << "Exec marker '"<< mMarkerFileName << "' found; last exec crashed or froze" << LL_ENDL;
            // App terminated unexpectedly or froze, we don't know the cause yet.
            gLastExecEvent = LAST_EXEC_UNKNOWN;

        }
        else
        {
            LL_INFOS("MarkerFile") << "Exec marker '"<< mMarkerFileName << "' found, but versions did not match" << LL_ENDL;
        }
    }
    else // marker did not exist... last exec (if any) did not freeze
    {
        initLoggingAndGetLastDuration();
        // Create the marker file for this execution & lock it; it will be deleted on a clean exit
        apr_status_t s;
        s = mMarkerFile.open(mMarkerFileName, LL_APR_WB, true);

        if (s == APR_SUCCESS && mMarkerFile.getFileHandle())
        {
            LL_DEBUGS("MarkerFile") << "Exec marker file '"<< mMarkerFileName << "' created." << LL_ENDL;
            if (APR_SUCCESS == apr_file_lock(mMarkerFile.getFileHandle(), APR_FLOCK_NONBLOCK | APR_FLOCK_EXCLUSIVE))
            {
                recordMarkerVersion(mMarkerFile);
                LL_DEBUGS("MarkerFile") << "Exec marker file locked." << LL_ENDL;
            }
            else
            {
                LL_WARNS("MarkerFile") << "Exec marker file cannot be locked." << LL_ENDL;
            }
        }
        else
        {
            LL_WARNS("MarkerFile") << "Failed to create exec marker file '"<< mMarkerFileName << "'." << LL_ENDL;
        }
    }

    // now check for cases in which the exec marker may have been cleaned up by crash handlers

    // check for any last exec event report based on whether or not it happened during logout
    // (the logout marker is created when logout begins)
    std::string logout_marker_file =  gDirUtilp->getExpandedFilename(LL_PATH_LOGS, LOGOUT_MARKER_FILE_NAME);
    if(LLAPRFile::isExist(logout_marker_file, NULL, LL_APR_RB))
    {
        if (markerIsSameVersion(logout_marker_file))
        {
            // Either froze, got killed or somehow crash was not caught
            gLastExecEvent = LAST_EXEC_LOGOUT_UNKNOWN;
            LL_INFOS("MarkerFile") << "Logout crash marker '"<< logout_marker_file << "', changing LastExecEvent to LOGOUT_FROZE" << LL_ENDL;
        }
        else
        {
            LL_INFOS("MarkerFile") << "Logout crash marker '"<< logout_marker_file << "' found, but versions did not match" << LL_ENDL;
        }
        LLAPRFile::remove(logout_marker_file);
    }
    // Refine based on whether or not a marker created during
    // a crash is found or if wathdog caught a freeze.
    // Bugsplat will set correct state in bugsplatSendLog.
    std::string error_marker_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, ERROR_MARKER_FILE_NAME);
    std::string watchdog_marker_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, WATCHDOG_MARKER_FILE_NAME);
    if(LLAPRFile::isExist(error_marker_file, NULL, LL_APR_RB))
    {
        S32 marker_code = getMarkerErrorCode(error_marker_file);
        if (marker_code >= 0)
        {
            if (marker_code > 0 && marker_code < (S32)LAST_EXEC_COUNT)
            {
                // If we have a code, it takes precendence
                gLastExecEvent = (eLastExecEvent)marker_code;
                LL_INFOS("MarkerFile") << "Error marker '"<< error_marker_file << "' crashed, setting LastExecEvent to " << gLastExecEvent << LL_ENDL;
            }
            // if we have the marker, even without a code, it's a crash.
            else if (gLastExecEvent == LAST_EXEC_LOGOUT_UNKNOWN
                    || gLastExecEvent == LAST_EXEC_LOGOUT_FROZE)
            {
                gLastExecEvent = LAST_EXEC_LOGOUT_CRASH;
                LL_INFOS("MarkerFile") << "Error marker '" << error_marker_file << "' crashed, setting LastExecEvent to LOGOUT_CRASH" << LL_ENDL;
            }
            else
            {
                gLastExecEvent = LAST_EXEC_OTHER_CRASH;
                LL_INFOS("MarkerFile") << "Error marker '" << error_marker_file << "' crashed, setting LastExecEvent to " << gLastExecEvent << LL_ENDL;
            }
        }
        else
        {
            LL_INFOS("MarkerFile") << "Error marker '"<< error_marker_file << "' marker found, but versions did not match" << LL_ENDL;
        }
        LLAPRFile::remove(error_marker_file);
        if (LLAPRFile::isExist(watchdog_marker_file, NULL, LL_APR_RB))
        {
            // If viewer crashed after a freeze was detected,
            // crash still takes precendence. Just clear watchdog.
            removeWatchdogMarker();
        }
    }
    else
    {
        // so only check watchdog marker if there is no error marker.
        if (LLAPRFile::isExist(watchdog_marker_file, NULL, LL_APR_RB))
        {
            if (LAST_EXEC_UNKNOWN == gLastExecEvent
                || LAST_EXEC_LOGOUT_UNKNOWN == gLastExecEvent)
            {
                // watchdog marker gets created if we detect a freeze,
                // so if viwer did not stop gracefully, and we know it wasn't a crash,
                // we have no other info, check watchdog.
                if (markerIsSameVersion(watchdog_marker_file))
                {
                    gLastExecEvent = LAST_EXEC_UNKNOWN == gLastExecEvent ? LAST_EXEC_FROZE : LAST_EXEC_LOGOUT_FROZE;
                    LL_INFOS("MarkerFile") << "Watchdog marker '" << watchdog_marker_file << "' found, setting LastExecEvent to FROZE"
                        << LL_ENDL;
                }
            }
            removeWatchdogMarker();
        }
    }

    // <FS:Ansariel> Looks like we are not using this at all!?
//#if LL_DARWIN
//    if (!mSecondInstance && gLastExecEvent != LAST_EXEC_NORMAL)
//    {
//        // While windows reports crashes immediately, mac reports next run and
//        // may take a while to trigger crash report so it has a special file.
//        // Remove .crash file if exists
//        std::string old_log_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
//            "SecondLife.old");
//        std::string crash_log_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
//            "SecondLife.crash");
//        LLFile::remove(crash_log_file);
//        // Rename ".old" log file to ".crash"
//        LLFile::rename(old_log_file, crash_log_file);
//    }
//#endif
    // </FS:Ansariel>
}

// [W106 MEMLOG 2026-11-13] processMarkerFiles' test again, for wolfmemorylog.cpp's second-copy notice: the copy that
// owns the exec marker holds an exclusive lock on it while it runs and deletes it on a clean quit (removeMarkerFiles).
// No file = it has gone. Otherwise try the same lock (APR_FLOCK_NONBLOCK | APR_FLOCK_EXCLUSIVE): taken = nobody holds
// it (the other copy has gone, or crashed), so it is let go at once; refused, or the file cannot be opened, = still
// running, as processMarkerFiles assumes. Opened read/write WITHOUT truncating (LL_APR_RPB, not processMarkerFiles'
// LL_APR_WB), so a running copy's marker keeps its version line.
bool WolfMemoryLog::anotherCopyStillOpen()
{
    const std::string marker = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, MARKER_FILE_NAME);
    if (!LLAPRFile::isExist(marker, NULL, LL_APR_RB))
    {
        return false;
    }
    LLAPRFile file;
    file.open(marker, LL_APR_RPB);
    apr_file_t* handle = file.getFileHandle();
    if (!handle)
    {
        return true;
    }
    if (apr_file_lock(handle, APR_FLOCK_NONBLOCK | APR_FLOCK_EXCLUSIVE) != APR_SUCCESS)
    {
        file.close();
        return true;
    }
    apr_file_unlock(handle);
    file.close();
    return false;
}

void LLAppViewer::removeMarkerFiles()
{
    if (!mSecondInstance)
    {
        if (mMarkerFile.getFileHandle())
        {
            mMarkerFile.close() ;
            LLAPRFile::remove( mMarkerFileName );
            LL_DEBUGS("MarkerFile") << "removed exec marker '"<<mMarkerFileName<<"'"<< LL_ENDL;
        }
        else
        {
            LL_DEBUGS("MarkerFile") << "marker '"<<mMarkerFileName<<"' not open"<< LL_ENDL;
        }

        if (mLogoutMarkerFile.getFileHandle())
        {
            mLogoutMarkerFile.close();
            LLAPRFile::remove( mLogoutMarkerFileName );
            LL_DEBUGS("MarkerFile") << "removed logout marker '"<<mLogoutMarkerFileName<<"'"<< LL_ENDL;
        }
        else
        {
            LL_DEBUGS("MarkerFile") << "logout marker '"<<mLogoutMarkerFileName<<"' not open"<< LL_ENDL;
        }
        removeWatchdogMarker();
    }
    else
    {
        LL_WARNS("MarkerFile") << "leaving markers because this is a second instance" << LL_ENDL;
    }
}

void LLAppViewer::removeDumpDir()
{
    //Call this routine only on clean exit.  Crash reporter will clean up
    //its locking table for us.
    if (gDirUtilp->dumpDirExists()) // Check if dump dir was created this run
    {
        std::string dump_dir = gDirUtilp->getExpandedFilename(LL_PATH_DUMP, "");
        gDirUtilp->deleteDirAndContents(dump_dir);
    }

    if (mSecondInstance && !isError())
    {
        std::string log_filename = LLError::logFileName();
        LLError::logToFile("");
        LLFile::remove(log_filename);
    }
}

void LLAppViewer::forceQuit()
{
    LLApp::setQuitting();
}

void LLAppViewer::fastQuit(S32 error_code)
{
    // finish pending transfers
    flushLFSIO();
    // let sim know we're logging out
    sendLogoutRequest();
    // flush network buffers by shutting down messaging system
    end_messaging_system();
    // figure out the error code
    S32 final_error_code = error_code ? error_code : (S32)isError();
    // this isn't a crash
    removeMarkerFiles();
    // get outta here
    _exit(final_error_code);
}

void LLAppViewer::requestQuit()
{
    LL_INFOS() << "requestQuit" << LL_ENDL;

    wolfdj_on_app_quit();   // [WOLF DJ 2026-10-04/] off air, land music put back, while the region can still hear us

    LLViewerRegion* region = gAgent.getRegion();

    if ((LLStartUp::getStartupState() < STATE_STARTED) || !region)
    {
        // If we have a region, make some attempt to send a logout request first.
        // This prevents the halfway-logged-in avatar from hanging around inworld for a couple minutes.
        if (region)
        {
            sendLogoutRequest();
        }
        else if(LLStartUp::getStartupState() == STATE_STARTED) // LO: Fix for FIRE-2613: sidebar tabs and floaters not remembering being open/torn off
        {
            if (gFloaterView)
            {
                // application is quitting
                gFloaterView->closeAllChildren(true);
            }

        } // ~LO

        // Quit immediately
        forceQuit();
        return;
    }

    pingMainloopTimeout("Main:qMetrics");
    // Try to send metrics back to the grid
    metricsSend(!gDisconnected);

    // Try to send last batch of avatar rez metrics.
    if (!gDisconnected && isAgentAvatarValid())
    {
        gAgentAvatarp->updateAvatarRezMetrics(true); // force a last packet to be sent.
    }

    LLHUDEffectSpiral *effectp = (LLHUDEffectSpiral*)LLHUDManager::getInstance()->createViewerEffect(LLHUDObject::LL_HUD_EFFECT_POINT, true);
    effectp->setPositionGlobal(gAgent.getPositionGlobal());
    effectp->setColor(LLColor4U(gAgent.getEffectColor()));
    LLHUDManager::getInstance()->sendEffects();
    effectp->markDead() ;//remove it.

    pingMainloopTimeout("Main:qFloaters");
    // Attempt to close all floaters that might be
    // editing things.
    if (gFloaterView)
    {
        // application is quitting
        gFloaterView->closeAllChildren(true);
        mClosingFloaters = true;
    }
    pingMainloopTimeout("Main:qStats");

    // Send preferences once, when exiting
    // <FS:Ansariel> Don't send all non-default settings which might result in a violation of GDPR
    //bool include_preferences = true;
    bool include_preferences = false;
    send_viewer_stats(include_preferences);

    gLogoutTimer.reset();
    mQuitRequested = true;
    pingMainloopTimeout("Main:LoggingOut");
}

static bool finish_quit(const LLSD& notification, const LLSD& response)
{
    S32 option = LLNotificationsUtil::getSelectedOption(notification, response);

    if (option == 0)
    {
        LLAppViewer::instance()->requestQuit();
    }
    return false;
}
static LLNotificationFunctorRegistration finish_quit_reg("ConfirmQuit", finish_quit);

void LLAppViewer::userQuit()
{
    LL_INFOS() << "User requested quit" << LL_ENDL;
    if (gDisconnected
        || !gViewerWindow
        || !gViewerWindow->getProgressView()
        || gViewerWindow->getProgressView()->getVisible())
    {
        requestQuit();
    }
    else
    {
        // [WolfViewer 2026-09-11] Unsaved ground paint dies with the session — WolfTerrainPaint
        // keeps the working copy in memory only (wolfterrainpaint.cpp hasUnsavedPaint). Ask
        // about that instead of the plain quit confirmation; "Quit" in either goes through
        // finish_quit. Source: this function's own ConfirmQuit flow above.
        std::string paint_region;
        if (WolfTerrainPaint::instance().hasUnsavedPaint(paint_region))
        {
            LLSD args;
            args["REGION"] = paint_region;
            LLNotificationsUtil::add("WolfConfirmQuitUnsavedPaint", args, LLSD(), finish_quit);
            return;
        }
        LLNotificationsUtil::add("ConfirmQuit");
    }
}

static bool finish_early_exit(const LLSD& notification, const LLSD& response)
{
    LLAppViewer::instance()->forceQuit();
    return false;
}

void LLAppViewer::earlyExit(const std::string& name, const LLSD& substitutions)
{
    LL_WARNS() << "app_early_exit: " << name << LL_ENDL;
    gDoDisconnect = true;
    LLNotificationsUtil::add(name, substitutions, LLSD(), finish_early_exit);
}

// case where we need the viewer to exit without any need for notifications
void LLAppViewer::earlyExitNoNotify()
{
    LL_WARNS() << "app_early_exit with no notification." << LL_ENDL;
    gDoDisconnect = true;
    finish_early_exit( LLSD(), LLSD() );
}

void LLAppViewer::abortQuit()
{
    LL_INFOS() << "abortQuit()" << LL_ENDL;
    mQuitRequested = false;
    mClosingFloaters = false;
}

void LLAppViewer::migrateCacheDirectory()
{
#if LL_WINDOWS || LL_DARWIN
    // NOTE: (Nyx) as of 1.21, cache for mac is moving to /library/caches/SecondLife from
    // /library/application support/SecondLife/cache This should clear/delete the old dir.

    // As of 1.23 the Windows cache moved from
    //   C:\Documents and Settings\James\Application Support\SecondLife\cache
    // to
    //   C:\Documents and Settings\James\Local Settings\Application Support\SecondLife
    //
    // The Windows Vista equivalent is from
    //   C:\Users\James\AppData\Roaming\SecondLife\cache
    // to
    //   C:\Users\James\AppData\Local\SecondLife
    //
    // Note the absence of \cache on the second path.  James.

    // Only do this once per fresh install of this version.
    if (gSavedSettings.getBOOL("MigrateCacheDirectory"))
    {
        gSavedSettings.setBOOL("MigrateCacheDirectory", false);

        std::string old_cache_dir = gDirUtilp->add(gDirUtilp->getOSUserAppDir(), "cache");
        std::string new_cache_dir = gDirUtilp->getCacheDir(true);

        if (gDirUtilp->fileExists(old_cache_dir))
        {
            LL_INFOS() << "Migrating cache from " << old_cache_dir << " to " << new_cache_dir << LL_ENDL;

            // Migrate inventory cache to avoid pain to inventory database after mass update
            S32 file_count = 0;
            std::string file_name;
            std::string mask = "*.*";

            LLDirIterator iter(old_cache_dir, mask);
            while (iter.next(file_name))
            {
                if (file_name == "." || file_name == "..") continue;
                std::string source_path = gDirUtilp->add(old_cache_dir, file_name);
                std::string dest_path = gDirUtilp->add(new_cache_dir, file_name);
                if (!LLFile::rename(source_path, dest_path))
                {
                    file_count++;
                }
            }
            LL_INFOS() << "Moved " << file_count << " files" << LL_ENDL;

            // AO: Don't automatically purge old cache
            //// Nuke the old cache
            //gDirUtilp->setCacheDir(old_cache_dir);
            //purgeCache();
            gDirUtilp->setCacheDir(new_cache_dir);

#if LL_DARWIN
            // Clean up Mac files not deleted by removing *.*
            std::string ds_store = old_cache_dir + "/.DS_Store";
            if (gDirUtilp->fileExists(ds_store))
            {
                LLFile::remove(ds_store);
            }
#endif
            if (LLFile::rmdir(old_cache_dir) != 0)
            {
                LL_WARNS() << "could not delete old cache directory " << old_cache_dir << LL_ENDL;
            }
        }
    }
#endif // LL_WINDOWS || LL_DARWIN
}

//static
U32 LLAppViewer::getTextureCacheVersion()
{
    // Viewer texture cache version, change if the texture cache format changes.
    // 2021-03-10 Bumping up by one to help obviate texture cache issues with
    //            Simple Cache Viewer - see SL-14985 for more information
    //const U32 TEXTURE_CACHE_VERSION = 8;
    const U32 TEXTURE_CACHE_VERSION = 9;

    return TEXTURE_CACHE_VERSION ;
}

//static
U32 LLAppViewer::getDiskCacheVersion()
{
    // Viewer disk cache version intorduced in Simple Cache Viewer, change if the cache format changes.
    const U32 DISK_CACHE_VERSION = 3;

    return DISK_CACHE_VERSION ;
}

//static
U32 LLAppViewer::getObjectCacheVersion()
{
    // Viewer object cache version, change if object update
    // format changes. JC
    const U32 INDRA_OBJECT_CACHE_VERSION = 17;

    return INDRA_OBJECT_CACHE_VERSION;
}

bool LLAppViewer::initCache()
{
    LL_PROFILE_ZONE_SCOPED;
    mPurgeCache = false;
    bool read_only = mSecondInstance;
    LLAppViewer::getTextureCache()->setReadOnly(read_only) ;
    LLVOCache::initParamSingleton(read_only);

    // initialize the new disk cache using saved settings
    const std::string cache_dir_name = gSavedSettings.getString("DiskCacheDirName");

    const U32 MB = 1024 * 1024;
    constexpr U32 GB = 1024 * MB; // <FS:Beq/> Readability constant
    const uintmax_t MIN_CACHE_SIZE = 256 * MB;
    const uintmax_t MAX_CACHE_SIZE = 100ULL * GB; // <FS:Beq/> raise the cap to 100GB, UI will limit to a more sensible level of 20GB.
    const uintmax_t setting_cache_total_size = uintmax_t(gSavedSettings.getU32("CacheSize")) * MB;
    const uintmax_t cache_total_size = llclamp(setting_cache_total_size, MIN_CACHE_SIZE, MAX_CACHE_SIZE);
    // <FS:Ansariel> Better cache size control
    //const F64 disk_cache_percent = gSavedSettings.getF32("DiskCachePercentOfTotal");
    //const F6432 texture_cache_percent = 100.0 - disk_cache_percent;
    // </FS:Ansariel>

    // note that the maximum size of this cache is defined as a percentage of the
    // total cache size - the 'CacheSize' pref - for all caches.
    // <FS:Ansariel> Better cache size control
    //const uintmax_t disk_cache_size = uintmax_t(cache_total_size * disk_cache_percent / 100);
    const unsigned int disk_cache_mb = gSavedSettings.getU32("FSDiskCacheSize");
    const uintmax_t disk_cache_size = disk_cache_mb * 1024ULL * 1024ULL;
    // </FS:Ansariel>
    const bool enable_cache_debug_info = gSavedSettings.getBOOL("EnableDiskCacheDebugInfo");
    std::string cache_purge_path; // <FS:TJ/> Background cache purge the correct path

    bool texture_cache_mismatch = false;
    bool remove_vfs_files = false;
    if (gSavedSettings.getS32("LocalCacheVersion") != LLAppViewer::getTextureCacheVersion())
    {
        texture_cache_mismatch = true;
        if (!read_only)
        {
            gSavedSettings.setS32("LocalCacheVersion", LLAppViewer::getTextureCacheVersion());

            //texture cache version was bumped up in Simple Cache Viewer, and at this point old vfs files are not needed
            remove_vfs_files = true;
        }
    }

    if (!read_only)
    {
        // <FS:Zi> Purge inventory cache is done in LLInventoryModel::loadSkeleton()

        // Purge cache if user requested it
        if (gSavedSettings.getBOOL("PurgeCacheOnStartup") ||
            gSavedSettings.getBOOL("PurgeCacheOnNextStartup"))
        {
            LL_INFOS("AppCache") << "Startup cache purge requested: " << (gSavedSettings.getBOOL("PurgeCacheOnStartup") ? "ALWAYS" : "ONCE") << LL_ENDL;
            gSavedSettings.setBOOL("PurgeCacheOnNextStartup", false);
            LL_INFOS("AppCache") << "Scheduling texture purge, based on PurgeCache* settings." << LL_ENDL;
            mPurgeCache = true;
            // <FS:Beq> No longer needed
            // // STORM-1141 force purgeAllTextures to get called to prevent a crash here. -brad
            // texture_cache_mismatch = true;
            // </FS:Beq>
        }

        // <FS> If the J2C has changed since the last run, clear the cache
        const std::string j2c_info = LLImageJ2C::getEngineInfo();
        const std::string j2c_last = gSavedSettings.getString("LastJ2CVersion");
        if (j2c_info != j2c_last && !j2c_last.empty())
        {
            LL_INFOS("AppCache") << "Scheduling texture purge, based on LastJ2CVersion mismatch." << LL_ENDL;
            mPurgeTextures = true;
        }
        gSavedSettings.setString("LastJ2CVersion", j2c_info);
        // </FS>

        // We have moved the location of the cache directory over time.
        migrateCacheDirectory();

        // Setup and verify the cache location
        std::string cache_location = gSavedSettings.getString("CacheLocation");
        std::string new_cache_location = gSavedSettings.getString("NewCacheLocation");
        if (new_cache_location != cache_location)
        {
            LL_INFOS("AppCache") << "Cache location changed, cache needs purging" << LL_ENDL;
            gDirUtilp->setCacheDir(gSavedSettings.getString("CacheLocation"));
            cache_purge_path = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, ""); // <FS:TJ/> Background cache purge the correct path
            purgeCache(); // purge old cache
            gDirUtilp->deleteDirAndContents(gDirUtilp->getExpandedFilename(LL_PATH_CACHE, cache_dir_name));
            gSavedSettings.setString("CacheLocation", new_cache_location);
            gSavedSettings.setString("CacheLocationTopFolder", gDirUtilp->getBaseFileName(new_cache_location));
        }
    }

    if (!gDirUtilp->setCacheDir(gSavedSettings.getString("CacheLocation")))
    {
        LL_WARNS("AppCache") << "Unable to set cache location" << LL_ENDL;
        gSavedSettings.setString("CacheLocation", "");
        gSavedSettings.setString("CacheLocationTopFolder", "");
        gSavedSettings.setString("NewCacheLocation", "");
        gSavedSettings.setString("NewCacheLocationTopFolder", "");
    }

    // <FS:TJ> Background cache purge the correct path
    if (cache_purge_path.empty())
    {
        cache_purge_path = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "");
    }
    // </FS:TJ>

    // <FS:Ansariel> Sound cache
    if (!gDirUtilp->setSoundCacheDir(gSavedSettings.getString("FSSoundCacheLocation")))
    {
        LL_WARNS("AppCache") << "Unable to set sound cache location" << LL_ENDL;
        gSavedSettings.setString("FSSoundCacheLocation", "");
    }
    // </FS:Ansariel>

    const std::string cache_dir = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, cache_dir_name);
    // <FS:Beq> Improve cache purge triggering
    // LLDiskCache::initParamSingleton(cache_dir, disk_cache_size, enable_cache_debug_info);
    LLDiskCache::initParamSingleton(cache_dir, disk_cache_size, enable_cache_debug_info, gSavedSettings.getF32("FSDiskCacheHighWaterPercent"), gSavedSettings.getF32("FSDiskCacheLowWaterPercent"));
    // </FS:Beq>

    if (!read_only)
    {
        if (gSavedSettings.getS32("DiskCacheVersion") != LLAppViewer::getDiskCacheVersion())
        {
            LLDiskCache::getInstance()->clearCache();
            remove_vfs_files = true;
            gSavedSettings.setS32("DiskCacheVersion", LLAppViewer::getDiskCacheVersion());
        }

        if (remove_vfs_files)
        {
            LLDiskCache::getInstance()->removeOldVFSFiles();
        }

        if (mPurgeCache)
        {
            LLSplashScreen::update(LLTrans::getString("StartupClearingCache"));
            purgeCache();

            // clear the new C++ file system based cache
            LLDiskCache::getInstance()->clearCache();
        }
        else if (gSavedSettings.getBOOL("PurgeDiskCacheOnStartup"))
        {
            // purge excessive files from the new file system based cache
            LLDiskCache::getInstance()->purge();
        }

        // Start disk cache purge thread to
        // purge excessive files from the file system based cache
        LLAppViewer::getPurgeDiskCacheThread()->start();
    }

    // <FS:Ansariel> FIRE-13066
    if (!mPurgeCache && mPurgeTextures && !read_only) // <FS:Beq> no need to purge textures if we already purged the cache above
    {
        LL_INFOS("AppCache") << "Purging Texture Cache..." << LL_ENDL;
        LLSplashScreen::update(LLTrans::getString("StartupClearingTextureCache"));
        LLAppViewer::getTextureCache()->purgeCache(LL_PATH_CACHE);
    }
    // </FS:Ansariel>

    // <FS:Ansariel> Purge web browser cache
    if (!read_only && gSavedSettings.getBOOL("FSStartupClearBrowserCache"))
    {
        std::string browser_cache = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "cef_cache");
        if (LLFile::isdir(browser_cache))
        {
            gDirUtilp->deleteDirAndContents(browser_cache);
        }
        gSavedSettings.setBOOL("FSStartupClearBrowserCache", false);
    }
    // </FS:Ansariel>

    // <FS:ND> For Windows, purging the cache can take an extraordinary amount of time. Rename the cache dir and purge it using another thread.
    startCachePurge(cache_purge_path);
    // </FS:ND>

    LLSplashScreen::update(LLTrans::getString("StartupInitializingTextureCache"));

    // Init the texture cache
    // Allocate the remaining percent which is not allocated to the disk cache
    // <FS:Ansariel> Better cache size control
    //const S64 texture_cache_size = S64(cache_total_size * texture_cache_percent / 100);
    const S64 texture_cache_size = (S64)cache_total_size;
    // </FS:Ansariel>

    LLAppViewer::getTextureCache()->initCache(LL_PATH_CACHE, texture_cache_size, texture_cache_mismatch);

    const U32 CACHE_NUMBER_OF_REGIONS_FOR_OBJECTS = 128;
    LLVOCache::getInstance()->initCache(LL_PATH_CACHE, CACHE_NUMBER_OF_REGIONS_FOR_OBJECTS, getObjectCacheVersion());

    // Remove old, stale CEF cache folders (first instance only: never touch shared caches while another viewer runs)
    if (!read_only)
    {
        // <FS:TJ> Purge CEF cache in another thread to prevent very slow startup times
        //purgeCefStaleCaches();
        startCefCachePurge();
        // </FS:TJ>
    }

    return true;
}

void LLAppViewer::addOnIdleCallback(const std::function<void()>& cb)
{
    gMainloopWork.post(cb);
}

void LLAppViewer::loadKeyBindings()
{
    std::string key_bindings_file = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "key_bindings.xml");
    if (!gDirUtilp->fileExists(key_bindings_file) || !gViewerInput.loadBindingsXML(key_bindings_file))
    {
        // Failed to load custom bindings, try default ones
        key_bindings_file = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "key_bindings.xml");
        if (!gViewerInput.loadBindingsXML(key_bindings_file))
        {
            // [T943 2026-11-20] was showMissingFiles + LL_ERRS
            wolfExitProgramFilesMissing("unable to open default key bindings from " + key_bindings_file);
        }
    }
    LLUrlRegistry::instance().setKeybindingHandler(&gViewerInput);
}

// As per GHI #4498, remove old, stale CEF cache folders from previous sessions
void LLAppViewer::purgeCefStaleCaches()
{
    LL_PROFILE_ZONE_SCOPED;
    if (mSecondInstance)
    {
        return;
    }
    // TODO: we really shouldn't use a hard coded name for the cache folder here...
    const std::string browser_parent_cache = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "cef_cache");
    if (!LLFile::isdir(browser_parent_cache))
    {
        return;
    }
    // We are using a fixed name to not leave stale folders
    // around in case something goes wrong on startup.
    const std::string holder_cache_name = browser_parent_cache + "_rename";

    // Try to rename the entire directory first
    if (LLFile::rename(browser_parent_cache, holder_cache_name) == 0)
    {
        LL_DEBUGS("AppInit") << "Successfully renamed CEF cache folder for deletion" << LL_ENDL;
    }
    else
    {
        // Rename failed (likely another instance has files open in the cache)
        // Create holder folder and move individual subfolders instead
        LL_DEBUGS("AppInit") << "Could not rename CEF cache folder (may be in use), moving individual folders" << LL_ENDL;

        if (!LLFile::isdir(holder_cache_name) && LLFile::mkdir(holder_cache_name) != 0)
        {
            LL_WARNS() << "Failed to create holder folder: " << holder_cache_name << LL_ENDL;
            // Attept normal cleanup
            gDirUtilp->deleteDirAndContents(browser_parent_cache);
            return;
        }

        // Iterate through subdirectories in the cache folder
        LLDirIterator dir_iter(browser_parent_cache, "*");
        std::string subfolder_name;
        while (dir_iter.next(subfolder_name))
        {
            if (subfolder_name == "." || subfolder_name == "..")
            {
                continue;
            }

            std::string source_path = browser_parent_cache + gDirUtilp->getDirDelimiter() + subfolder_name;
            std::string dest_path = holder_cache_name + gDirUtilp->getDirDelimiter() + subfolder_name;

            // If folder is in use, move will fail, don't delete it.
            LLFile::rename(source_path, dest_path);
        }
    }

    // Post deletion task to the General work queue to avoid blocking the main thread
    if (auto queue = LL::WorkQueue::getInstance("General"))
    {
        // Alternatively throw it at LLPurgeDiskCacheThread to clean
        // it during periodic purges.
        queue->post([holder_cache_name]()
        {
            LL_PROFILE_ZONE_NAMED("cef_cache_cleanup");
            gDirUtilp->deleteDirAndContents(holder_cache_name);
        });
    }
    else
    {
        LL_WARNS() << "Failed to get General work queue, deleting CEF cache synchronously" << LL_ENDL;
        gDirUtilp->deleteDirAndContents(holder_cache_name);
    }
}

// <FS:TJ> Purge CEF cache in another thread to prevent very slow startup times
void LLAppViewer::startCefCachePurge()
{
    if (mSecondInstance)
    {
        return;
    }
    const std::string browser_parent_cache = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "cef_cache");
    if (LLFile::isdir(browser_parent_cache))
    {
        // Try rename the entire cef cache folder to be purged in the background thread
        if (LLFile::rename(browser_parent_cache, browser_parent_cache + "_old", -1) == -1)
        {
            // Otherwise rename the individual cache folders to be purged in the background thread
            std::vector<std::string> cef_caches = gDirUtilp->getDirectoriesInDir(browser_parent_cache);
            for (const auto& cache_dir : cef_caches)
            {
                if (!cache_dir.ends_with("_old"))
                {
                    std::string cef_cache_path = browser_parent_cache + gDirUtilp->getDirDelimiter() + cache_dir;
                    LLFile::rename(cef_cache_path, cef_cache_path + "_old", -1);
                }
            }
        }

        mCefCachePurgeThread = new FSCefCachePurgeThread(browser_parent_cache);
        mCefCachePurgeThread->start();
    }
}
// </FS:TJ>

void LLAppViewer::purgeCache()
{
    LL_INFOS("AppCache") << "Purging Cache and Texture Cache..." << LL_ENDL;
    LLAppViewer::getTextureCache()->purgeCache(LL_PATH_CACHE);
    LLVOCache::getInstance()->removeCache(LL_PATH_CACHE);
    LLViewerShaderMgr::instance()->clearShaderCache();
    purgeCefStaleCaches();
    gDirUtilp->deleteFilesInDir(gDirUtilp->getExpandedFilename(LL_PATH_CACHE, ""), "*");
}

//purge cache immediately, do not wait until the next login.
void LLAppViewer::purgeCacheImmediate()
{
    LL_INFOS("AppCache") << "Purging Object Cache and Texture Cache immediately..." << LL_ENDL;
    LLAppViewer::getTextureCache()->purgeCache(LL_PATH_CACHE, false);
    if (LLVOCache::instanceExists())
    {
        LLVOCache::getInstance()->removeCache(LL_PATH_CACHE, true);
    }
    else if (!mSecondInstance)
    {
        // LLVOCache requires parameters to be initialized, if it's not there, try manually
        std::string mask = "*";
        std::string cache_dir = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "objectcache");
        LL_INFOS() << "Removing cache at " << cache_dir << LL_ENDL;
        gDirUtilp->deleteFilesInDir(cache_dir, mask); //delete all files
        LLFile::rmdir(cache_dir);
    }
}

std::string LLAppViewer::getSecondLifeTitle() const
{
#if ADDRESS_SIZE == 64
    return LLTrans::getString( "APP_NAME" ) + "_x64";
#else
    return LLTrans::getString("APP_NAME");
#endif
}

std::string LLAppViewer::getWindowTitle() const
{
    return gWindowTitle;
}

// Callback from a dialog indicating user was logged out.
bool finish_disconnect(const LLSD& notification, const LLSD& response)
{
    S32 option = LLNotificationsUtil::getSelectedOption(notification, response);

    if (1 == option)
    {
        if (gFloaterView)
        {
            // application is quitting
            gFloaterView->closeAllChildren(true);
        }

        LLAppViewer::instance()->forceQuit();
    }
    return false;
}

// Callback from an early disconnect dialog, force an exit
bool finish_forced_disconnect(const LLSD& notification, const LLSD& response)
{
    if (gFloaterView)
    {
        // application is quitting
        gFloaterView->closeAllChildren(true);
    }

    LLAppViewer::instance()->forceQuit();
    return false;
}


void LLAppViewer::forceDisconnect(const std::string& mesg)
{
    if (gDoDisconnect)
    {
        // Already popped up one of these dialogs, don't
        // do this again.
        return;
    }

    // *TODO: Translate the message if possible
    std::string big_reason = LLAgent::sTeleportErrorMessages[mesg];
    if ( big_reason.size() == 0 )
    {
        big_reason = mesg;
    }

    LLSD args;
    gDoDisconnect = true;

    if (LLStartUp::getStartupState() < STATE_STARTED)
    {
        // Tell users what happened
        args["ERROR_MESSAGE"] = big_reason;
        LLNotificationsUtil::add("ErrorMessage", args, LLSD(), &finish_forced_disconnect);
    }
    else
    {
        sendSimpleLogoutRequest();
        args["MESSAGE"] = big_reason;
        LLNotificationsUtil::add("YouHaveBeenLoggedOut", args, LLSD(), &finish_disconnect );
    }
}

void LLAppViewer::badNetworkHandler()
{
    // Dump the packet
    gMessageSystem->dumpPacketToLog();

    // Flush all of our caches on exit in the case of disconnect due to
    // invalid packets.

    mPurgeCacheOnExit = true;

    std::ostringstream message;
    message <<
        "The viewer has detected mangled network data indicative\n"
        "of a bad upstream network connection or an incomplete\n"
        "local installation of " << LLAppViewer::instance()->getSecondLifeTitle() << ". \n"
        " \n"
        "Try uninstalling and reinstalling to see if this resolves \n"
        "the issue. \n"
        " \n"
        "If the problem continues, see the Tech Support FAQ at: \n"
        "https://www.wolf-grid.com/blog/faq.php";
    forceDisconnect(message.str());

    LLApp::instance()->writeMiniDump();
}

// This routine may get called more than once during the shutdown process.
// This can happen because we need to get the screenshot before the window
// is destroyed.
void LLAppViewer::saveFinalSnapshot()
{
    if (!mSavedFinalSnapshot)
    {
        gSavedSettings.setVector3d("FocusPosOnLogout", gAgentCamera.calcFocusPositionTargetGlobal());
        gSavedSettings.setVector3d("CameraPosOnLogout", gAgentCamera.calcCameraPositionTargetGlobal());
        gViewerWindow->setCursor(UI_CURSOR_WAIT);
        gAgentCamera.changeCameraToThirdPerson( false );    // don't animate, need immediate switch
        gSavedSettings.setBOOL("ShowParcelOwners", false);
        idle();

        std::string snap_filename = gDirUtilp->getLindenUserDir();
        snap_filename += gDirUtilp->getDirDelimiter();
        snap_filename += LLStartUp::getScreenLastFilename();
        // use full pixel dimensions of viewer window (not post-scale dimensions)
        gViewerWindow->saveSnapshot(snap_filename,
                                    gViewerWindow->getWindowWidthRaw(),
                                    gViewerWindow->getWindowHeightRaw(),
                                    false,
                                    gSavedSettings.getBOOL("RenderHUDInSnapshot"),
                                    true,
                                    false,
                                    LLSnapshotModel::SNAPSHOT_TYPE_COLOR,
                                    LLSnapshotModel::SNAPSHOT_FORMAT_PNG);
        mSavedFinalSnapshot = true;

        if (gAgent.isInHomeRegion())
        {
            LLVector3d home;
            if (gAgent.getHomePosGlobal(&home) && dist_vec(home, gAgent.getPositionGlobal()) < 10)
            {
                // We are at home position or close to it, see if we need to create home screenshot
                // Notes:
                // 1. It might be beneficial to also replace home if file is too old
                // 2. This is far from best way/place to update screenshot since location might be not fully loaded,
                // but we don't have many options
                std::string snap_home = gDirUtilp->getLindenUserDir();
                snap_home += gDirUtilp->getDirDelimiter();
                snap_home += LLStartUp::getScreenHomeFilename();
                if (!gDirUtilp->fileExists(snap_home))
                {
                    // We are at home position yet no home image exist, fix it
                    LLFile::copy(snap_filename, snap_home);
                }
            }
        }
    }
}

static const char PRODUCTION_CACHE_FORMAT_STRING[] = "%s.%s";
static const char GRID_CACHE_FORMAT_STRING[] = "%s.%s.%s";
std::string get_name_cache_filename(const std::string &base_file, const std::string& extention)
{
    std::string filename;
    std::string path(gDirUtilp->getExpandedFilename(LL_PATH_CACHE, base_file));
    // <FS:Ansariel> OpenSim compatibility
    //if (LLGridManager::getInstance()->isInProductionGrid())
    if (LLGridManager::getInstance()->isInSLMain())
    // </FS:Ansariel>
    {
        filename = llformat(PRODUCTION_CACHE_FORMAT_STRING, path.c_str(), extention.c_str());
    }
    else
    {
        // NOTE: The inventory cache filenames now include the grid name.
        // Add controls against directory traversal or problematic pathname lengths
        // if your viewer uses grid names from an untrusted source.
        const std::string& grid_id_str   = LLGridManager::getInstance()->getGridId();
        const std::string& grid_id_lower = utf8str_tolower(grid_id_str);
        filename                         = llformat(GRID_CACHE_FORMAT_STRING, path.c_str(), grid_id_lower.c_str(), extention.c_str());
    }
    return filename;
}

void LLAppViewer::loadNameCache()
{
    LL_PROFILE_ZONE_SCOPED;

    // display names cache
    std::string filename = get_name_cache_filename("avatar_name_cache", "xml");
    LL_INFOS("AvNameCache") << filename << LL_ENDL;
    llifstream name_cache_stream(filename.c_str());
    if(name_cache_stream.is_open())
    {
        if ( ! LLAvatarNameCache::getInstance()->importFile(name_cache_stream))
        {
            LL_WARNS("AppInit") << "removing invalid '" << filename << "'" << LL_ENDL;
            name_cache_stream.close();
            LLFile::remove(filename);
        }
    }

    if (!gCacheName) return;

    // is there a reason for the "cache" extention?
    std::string name_cache = get_name_cache_filename("name", "cache");
    llifstream cache_file(name_cache.c_str());
    if(cache_file.is_open())
    {
        if(gCacheName->importFile(cache_file)) return;
    }
}

void LLAppViewer::saveNameCache()
{
    // display names cache
    std::string filename = get_name_cache_filename("avatar_name_cache", "xml");
    llofstream name_cache_stream(filename.c_str());
    if(name_cache_stream.is_open())
    {
        LLAvatarNameCache::getInstance()->exportFile(name_cache_stream);
    }

    // real names cache
    if (gCacheName)
    {
        std::string name_cache = get_name_cache_filename("name", "cache");
        llofstream cache_file(name_cache.c_str());
        if(cache_file.is_open())
        {
            gCacheName->exportFile(cache_file);
        }
    }
}


/*! @brief      This class is an LLFrameTimer that can be created with
                an elapsed time that starts counting up from the given value
                rather than 0.0.

                Otherwise it behaves the same way as LLFrameTimer.
*/
class LLFrameStatsTimer : public LLFrameTimer
{
public:
    LLFrameStatsTimer(F64 elapsed_already = 0.0)
        : LLFrameTimer()
        {
            mStartTime -= elapsed_already;
        }
};

static LLTrace::BlockTimerStatHandle FTM_AUDIO_UPDATE("Update Audio");
static LLTrace::BlockTimerStatHandle FTM_CLEANUP("Cleanup");
static LLTrace::BlockTimerStatHandle FTM_CLEANUP_DRAWABLES("Drawables");
static LLTrace::BlockTimerStatHandle FTM_IDLE_CB("Idle Callbacks");
static LLTrace::BlockTimerStatHandle FTM_LOD_UPDATE("Update LOD");
static LLTrace::BlockTimerStatHandle FTM_OBJECTLIST_UPDATE("Update Objectlist");
static LLTrace::BlockTimerStatHandle FTM_REGION_UPDATE("Update Region");
static LLTrace::BlockTimerStatHandle FTM_WORLD_UPDATE("Update World");
static LLTrace::BlockTimerStatHandle FTM_NETWORK("Network");
static LLTrace::BlockTimerStatHandle FTM_AGENT_NETWORK("Agent Network");
static LLTrace::BlockTimerStatHandle FTM_VLMANAGER("VL Manager");
static LLTrace::BlockTimerStatHandle FTM_AGENT_POSITION("Agent Position");
static LLTrace::BlockTimerStatHandle FTM_HUD_EFFECTS("HUD Effects");

///////////////////////////////////////////////////////
// idle()
//
// Called every time the window is not doing anything.
// Receive packets, update statistics, and schedule a redisplay.
///////////////////////////////////////////////////////
void LLAppViewer::idle()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_APP;
    pingMainloopTimeout("Main:Idle");

    // [WolfViewer 2026-10-15] one shader reload for any number of graphics setting changes (llviewercontrol.cpp
    // handleSetShaderChanged), after one frame drawn with a "Compiling shaders" note - the main thread is busy for the
    // whole compile, so the note stays up until it is done (Paul: "display a message somewhere ... so the user knows")
    {
        extern S32 gWolfShaderReloadStage;
        static bool s_shown = false;
        if (gWolfShaderReloadStage > 0 && gFocusMgr.getMouseCapture() == nullptr)
        {
            if (gWolfShaderReloadStage == 2)
            {
                gWolfShaderReloadStage = 1;
                if (gViewerWindow && LLStartUp::getStartupState() >= STATE_STARTED
                    && gAgent.getTeleportState() == LLAgent::TELEPORT_NONE && !gViewerWindow->getShowProgress())
                {
                    gViewerWindow->setProgressString("Compiling shaders... this can take a minute on some graphics cards");
                    gViewerWindow->setShowProgress(true, false);
                    s_shown = true;
                }
            }
            else if (gWolfShaderReloadStage == 1)
            {
                gWolfShaderReloadStage = 0;
                LLViewerShaderMgr::instance()->setShaders();
                if (s_shown && gViewerWindow && gAgent.getTeleportState() == LLAgent::TELEPORT_NONE)
                {
                    gViewerWindow->setShowProgress(false, false);
                }
                s_shown = false;
            }
        }
    }

    // Update frame timers
    static LLTimer idle_timer;

    LLFrameTimer::updateFrameTime();
    LLFrameTimer::updateFrameCount();
    { WolfVRScreen::SubPart wsp_("LLEventTimer"); LLEventTimer::updateClass(); }
    LLPerfStats::updateClass();

    // LLApp::stepFrame() performs the above three calls plus mRunner.run().
    // Not sure why we don't call stepFrame() here, except that LLRunner seems
    // completely redundant with LLEventTimer.
    LLNotificationsUI::LLToast::updateClass();
    LLSmoothInterpolation::updateInterpolants();
    { WolfVRScreen::SubPart wsp_("LLMortician"); LLMortician::updateClass(); }
    LLFilePickerThread::clearDead();  //calls LLFilePickerThread::notify()
    LLDirPickerThread::clearDead();
    F32 dt_raw = idle_timer.getElapsedTimeAndResetF32();

    LLGLTFMaterialList::flushUpdates();

    static LLCachedControl<U32> downscale_method(gSavedSettings, "RenderDownScaleMethod");
    gGLManager.mDownScaleMethod = downscale_method;
    { WolfVRScreen::SubPart wsp_("LLImageGL"); LLImageGL::updateClass(); }

    // Service the WorkQueue we use for replies from worker threads.
    // Use function statics for the timeslice setting so we only have to fetch
    // and convert MainWorkTime once.
    static F32 MainWorkTimeRaw = gSavedSettings.getF32("MainWorkTime");
    static F32Milliseconds MainWorkTimeMs(MainWorkTimeRaw);
    // MainWorkTime is specified in fractional milliseconds, but std::chrono
    // uses integer representations. What if we want less than a microsecond?
    // Use nanoseconds. We're very sure we will never need to specify a
    // MainWorkTime that would be larger than we could express in
    // std::chrono::nanoseconds.
    static std::chrono::nanoseconds MainWorkTimeNanoSec{
        std::chrono::nanoseconds::rep(MainWorkTimeMs.value() * 1000000)};
    gMainloopWork.runFor(MainWorkTimeNanoSec);

    // Cap out-of-control frame times
    // Too low because in menus, swapping, debugger, etc.
    // Too high because idle called with no objects in view, etc.
    const F32 MIN_FRAME_RATE = 1.f;
    const F32 MAX_FRAME_RATE = 200.f;

    F32 frame_rate_clamped = 1.f / dt_raw;
    frame_rate_clamped = llclamp(frame_rate_clamped, MIN_FRAME_RATE, MAX_FRAME_RATE);
    gFrameDTClamped = 1.f / frame_rate_clamped;

    // Global frame timer
    // Smoothly weight toward current frame
    gFPSClamped = (frame_rate_clamped + (4.f * gFPSClamped)) / 5.f;

    static LLCachedControl<F32> quitAfterSeconds(gSavedSettings, "QuitAfterSeconds");
    F32 qas = (F32)quitAfterSeconds;
    if (qas > 0.f)
    {
        if (gRenderStartTime.getElapsedTimeF32() > qas)
        {
            LL_INFOS() << "Quitting after " << qas << " seconds. See setting \"QuitAfterSeconds\"." << LL_ENDL;
            LLAppViewer::instance()->forceQuit();
        }
    }

    // <FS:AO> setting to quit after N seconds of being AFK. Note: Server will time us out after 30m regardless
    static LLCachedControl<F32> quitAfterSecondsOfAFK(gSavedSettings, "QuitAfterSecondsOfAFK");
    F32 qas_afk = (F32)quitAfterSecondsOfAFK;
    if (!mQuitRequested && qas_afk > 0.f && gAgent.getAFK() && gAwayTimer.getElapsedTimeF32() > qas_afk)
    {
        // go ahead and just quit gracefully
        LL_INFOS() << "Logout, QuitAfterSecondsAFK expired." << LL_ENDL;
        LLAppViewer::instance()->requestQuit();
    }
    // </FS:AO>

    // Must wait until both have avatar object and mute list, so poll
    // here.
    LLIMProcessing::requestOfflineMessages();

    ///////////////////////////////////
    //
    // Special case idle if still starting up
    //
    if (LLStartUp::getStartupState() < STATE_STARTED)
    {
        // Skip rest if idle startup returns false (essentially, no world yet)
        gGLActive = true;
        if (!idle_startup())
        {
            gGLActive = false;
            return;
        }
        gGLActive = false;
    }


    F32 yaw = 0.f;              // radians

    if (!gDisconnected)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_NETWORK("network"); //LL_RECORD_BLOCK_TIME(FTM_NETWORK);
        // Update spaceserver timeinfo
        LLWorld::getInstance()->setSpaceTimeUSec(LLWorld::getInstance()->getSpaceTimeUSec() + LLUnits::Seconds::fromValue(dt_raw));


        //////////////////////////////////////
        //
        // Update simulator agent state
        //

        static LLCachedControl<bool> rotateRight(gSavedSettings, "RotateRight");
        if (rotateRight)
        {
            gAgent.moveYaw(-1.f);
        }

        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_APP("Autopilot");
            // Handle automatic walking towards points
            gAgentPilot.updateTarget();
            gAgent.autoPilot(&yaw);
        }

        // [WOLF SWIM 2026-10-20] swimming: its fly state, the slow STOP flag and the keys it takes away (no swimming up out
        // of the water, no landing on the bottom) must be in place before this frame's AgentUpdate, after the key handlers
        // set theirs (wolfswim.h)
        WolfSwim::beforeAgentUpdate();
        // [/WOLF SWIM]
        // [STARFOLD 2026-11-25] the movement this frame asks for, as it is sent: resetControlFlags below clears it before
        // WolfStarfold::idle, whose hangar view ends on the user's movement (wolfstarfold.h noteAgentControls)
        WolfStarfold::instance().noteAgentControls();
        send_agent_update(false);

        // After calling send_agent_update() in the mainloop we always clear
        // the agent's ephemeral ControlFlags (whether an AgentUpdate was
        // actually sent or not) because these will be recomputed based on
        // real-time key/controller input and resubmitted next frame.
        gAgent.resetControlFlags();
    }

    //////////////////////////////////////
    //
    // Manage statistics
    //
    //
    {
        // Initialize the viewer_stats_timer with an already elapsed time
        // of SEND_STATS_PERIOD so that the initial stats report will
        // be sent immediately.
        static LLFrameStatsTimer viewer_stats_timer(SEND_STATS_PERIOD);

        // Update session stats every large chunk of time
        // *FIX: (?) SAMANTHA
        if (viewer_stats_timer.getElapsedTimeF32() >= SEND_STATS_PERIOD && !gDisconnected)
        {
            LL_INFOS() << "Transmitting sessions stats" << LL_ENDL;
            bool include_preferences = false;
            send_viewer_stats(include_preferences);
            viewer_stats_timer.reset();
        }

        // Print the object debugging stats
        // ...well, reset the stats, anyway. What good are the spammy
        //  messages if we can't do anything about them? Bah. -- TS
        static LLFrameTimer object_debug_timer;
        if (object_debug_timer.getElapsedTimeF32() > 5.f)
        {
            object_debug_timer.reset();
            if (gObjectList.mNumDeadObjectUpdates)
            {
                //LL_INFOS() << "Dead object updates: " << gObjectList.mNumDeadObjectUpdates << LL_ENDL;
                gObjectList.mNumDeadObjectUpdates = 0;
            }
            if (gObjectList.mNumUnknownUpdates)
            {
                //LL_INFOS() << "Unknown object updates: " << gObjectList.mNumUnknownUpdates << LL_ENDL;
                gObjectList.mNumUnknownUpdates = 0;
            }

        }
    }

    if (!gDisconnected)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DISPLAY("Network");

        ////////////////////////////////////////////////
        //
        // Network processing
        //
        // NOTE: Starting at this point, we may still have pointers to "dead" objects
        // floating throughout the various object lists.
        //
        idleNameCache();
        { WolfVRScreen::SubPart wsp_("idleNetwork"); idleNetwork(); }


        // Check for away from keyboard, kick idle agents.
        // be sane and only check for afk 1nce
        idle_afk_check();

        //  Update statistics for this frame
        update_statistics();
    }

    ////////////////////////////////////////
    //
    // Handle the regular UI idle callbacks as well as
    // hover callbacks
    //

#ifdef LL_DARWIN
    if (!mQuitRequested)  //MAINT-4243
#endif
    {
//      LL_RECORD_BLOCK_TIME(FTM_IDLE_CB);

        // Do event notifications if necessary.  Yes, we may want to move this elsewhere.
        gEventNotifier.update();

        gIdleCallbacks.callFunctions();
        gInventory.idleNotifyObservers();
        LLAvatarTracker::instance().idleNotifyObservers();
    }

    // Metrics logging (LLViewerAssetStats, etc.)
    {
        static LLTimer report_interval;

        // *TODO:  Add configuration controls for this
        F32 seconds = report_interval.getElapsedTimeF32();
        if (seconds >= app_metrics_interval)
        {
            metricsSend(! gDisconnected);
            report_interval.reset();
        }
    }

    // <FS:SimonLsAlt> Handle deferred notice deletions
    if (auto* notificationsTabbed = LLFloaterReg::findTypedInstance<LLFloaterNotificationsTabbed>("notification_well_window"))
    {
        { WolfVRScreen::SubPart wsp_("notificationsTabbed"); notificationsTabbed->idle(); }
    }
    // </FS:SimonLsAlt/>

    // Update layonts, handle mouse events, tooltips, e t c
    // updateUI() needs to be called even in case viewer disconected
    // since related notification still needs handling and allows
    // opening chat.
    { WolfVRScreen::SubPart wsp_("updateUI"); gViewerWindow->updateUI(); }

    if (gDisconnected)
    {
        // <FS:CR> Inworldz hang in disconnecting fix by McCabe Maxstead
        // make sure to quit here if we need to, we can get caught in an infinite loop otherwise -- MC
        if (mQuitRequested && logoutRequestSent() && (gLogoutTimer.getElapsedTimeF32() > gLogoutMaxTime))
        {
            forceQuit();
        }
        // </FS:CR>
        return;
    }

    if (gTeleportDisplay)
    {
        if (gAgent.getTeleportState() == LLAgent::TELEPORT_ARRIVING)
        {
            // Teleported, but waiting for things to load, start processing surface data
            {
                LL_RECORD_BLOCK_TIME(FTM_NETWORK);
                gVLManager.unpackData();
            }
            {
                LL_RECORD_BLOCK_TIME(FTM_REGION_UPDATE);
                const F32 max_region_update_time = .001f; // 1ms
                LLWorld::getInstance()->updateRegions(max_region_update_time);
            }
        }

        return;
    }

    ///////////////////////////////////////
    // Agent and camera movement
    //
    LLCoordGL current_mouse = gViewerWindow->getCurrentMouse();

    {
        // After agent and camera moved, figure out if we need to
        // deselect objects.
        LLSelectMgr::getInstance()->deselectAllIfTooFar();

    }

    {
        // Handle pending gesture processing
        LL_RECORD_BLOCK_TIME(FTM_AGENT_POSITION);
        LLGestureMgr::instance().update();

        // <WolfViewer> Huge regions: keep the agent-space origin within 2048 m of the camera
        // (LLAgent::updateHugeRegionOrigin). Same phase as a region crossing's shift.
        gAgent.updateHugeRegionOrigin();
        // </WolfViewer>

        gAgent.updateAgentPosition(gFrameDTClamped, yaw, current_mouse.mX, current_mouse.mY);
    }

    {
        LL_RECORD_BLOCK_TIME(FTM_OBJECTLIST_UPDATE);

        if (!(logoutRequestSent() && hasSavedFinalSnapshot()))
        {
            LLPerfStats::tunedAvatars=0; // <FS:Beq> reset the number of avatars that have been tweaked.
            { WolfVRScreen::SubPart wsp_("gObjectList.update"); gObjectList.update(gAgent); }
            LL::GLTFSceneManager::instance().update();
        }
    }

    //////////////////////////////////////
    //
    // Deletes objects...
    // Has to be done after doing idleUpdates (which can kill objects)
    //

    {
        LL_RECORD_BLOCK_TIME(FTM_CLEANUP);
        {
            gObjectList.cleanDeadObjects();
        }
        {
            LL_RECORD_BLOCK_TIME(FTM_CLEANUP_DRAWABLES);
            LLDrawable::cleanupDeadDrawables();
        }
    }

    //
    // After this point, in theory we should never see a dead object
    // in the various object/drawable lists.
    //

    //////////////////////////////////////
    //
    // Update/send HUD effects
    //
    // At this point, HUD effects may clean up some references to
    // dead objects.
    //

    {
        LL_RECORD_BLOCK_TIME(FTM_HUD_EFFECTS);
        { WolfVRScreen::SubPart wsp_("selectEffects"); LLSelectMgr::getInstance()->updateEffects(); }
        LLHUDManager::getInstance()->cleanupEffects();
        LLHUDManager::getInstance()->sendEffects();
    }

    ////////////////////////////////////////
    //
    // Unpack layer data that we've received
    //

    {
        LL_RECORD_BLOCK_TIME(FTM_NETWORK);
        gVLManager.unpackData();
    }

    /////////////////////////
    //
    // Update surfaces, and surface textures as well.
    //

    { WolfVRScreen::SubPart wsp_("updateVisibilities"); LLWorld::getInstance()->updateVisibilities(); }
    {
        const F32 max_region_update_time = .001f; // 1ms
        LL_RECORD_BLOCK_TIME(FTM_REGION_UPDATE);
        LLWorld::getInstance()->updateRegions(max_region_update_time);
    }

    /////////////////////////
    //
    // Update weather effects
    //

    // Update wind vector
    LLVector3 wind_position_region;
    static LLVector3 average_wind;

    LLViewerRegion *regionp;
    regionp = LLWorld::getInstance()->resolveRegionGlobal(wind_position_region, gAgent.getPositionGlobal());    // puts agent's local coords into wind_position
    if (regionp)
    {
        gWindVec = regionp->mWind.getVelocity(wind_position_region);

        // Compute average wind and use to drive motion of water

        average_wind = regionp->mWind.getAverage();
        gSky.setWind(average_wind);
        //LLVOWater::setWind(average_wind);
    }
    else
    {
        gWindVec.setVec(0.0f, 0.0f, 0.0f);
    }

    //////////////////////////////////////
    //
    // Sort and cull in the new renderer are moved to pipeline.cpp
    // Here, particles are updated and drawables are moved.
    //

    // <WolfViewer> Boats ride the water. Runs BEFORE gPipeline.updateMove() because it marks
    // the rocking hulls' drawables moved for this frame, and after gObjectList.update()
    // above so a sailing hull's interpolated position is the base it rides on.
    { WolfVRScreen::SubPart wsp_("WolfBoatRock"); WolfBoatRock::instance().idle(); }
    // </WolfViewer>
    // <WolfViewer 2026-10-06> Flight Mode: flight data and the autopilot. After this frame's
    // AgentUpdate went out and the control flags were reset, so the keys it holds go out with
    // the next one, exactly like the dashboard's pedals (wolfdrive.cpp applyControlFlags).
    { WolfVRScreen::SubPart wsp_("WolfFlight"); WolfFlight::instance().idle(); }
    // </WolfViewer>
    // <WolfViewer 2026-10-09> Driving: the dashboard's controls, the analogue link to WolfSim and
    // the dashboard's data; after WolfFlight, so Flight Mode coming on takes the panel's place.
    { WolfVRScreen::SubPart wsp_("WolfDrive"); WolfDrive::instance().idle(); }
    // </WolfViewer>
    // <WolfViewer 2026-10-28> the Captain's Helm: the ship's hello, the HUD's commands, one bottom panel (wolfhelm.cpp);
    // after WolfDrive and WolfFlight so a dashboard or deck that came on this frame takes the bottom from it.
    { WolfVRScreen::SubPart wsp_("WolfHelm"); WolfHelm::instance().idle(); }
    // [TRAIN CAB 2026-11-13] the Train Cab: open / close with the region's word, one bottom panel (wolftraincab.cpp); after
    // WolfHelm so a panel opened this frame takes the bottom from it.
    { WolfVRScreen::SubPart wsp_("WolfTrain"); WolfTrain::instance().idle(); }
    // [SKIS 2026-11-06] skis and snowboards: the hello, the run's numbers (wolfskis.h); after WolfDrive / WolfFlight / WolfHelm
    // so one of their panels opened by hand this frame takes the bottom from the Ski HUD. Returns at once when not sitting.
    { WolfVRScreen::SubPart wsp_("WolfSkis"); WolfSkis::instance().idle(); }
    { WolfVRScreen::SubPart wsp_("WolfGreedy"); WolfGreedy::instance().idle(); }   // [GREEDY WINDOW 2026-11-10/] a Greedy table we sit at
    // </WolfViewer>
    // <WolfViewer 2026-11-01> Wolf Air: a warplane's hello, the dogfight band's orders and fire key, the kill feed
    // (wolfair.cpp); after WolfFlight so the deck it may switch on is there next frame. </WolfViewer>
    { WolfVRScreen::SubPart wsp_("WolfAir"); WolfAir::instance().idle(); }
    { WolfVRScreen::SubPart wsp_("WolfStarfold"); WolfStarfold::instance().idle(); }   // [STARFOLD 2026-11-24/] the space game (wolfstarfold.h)
    { WolfVRScreen::SubPart wsp_("WolfFarTerrain"); WolfFarTerrain::instance().idle(); }  // <WolfViewer 2026-10-08/> the ground beyond the terrain received (before the flat tiles: they skip its cells)
    { WolfVRScreen::SubPart wsp_("WolfFarGround"); WolfFarGround::instance().idle(); }   // <WolfViewer 2026-10-07/> map tiles for the regions not connected
    { WolfVRScreen::SubPart wsp_("WolfBirds"); WolfBirds::instance().idle(); }       // [BIRDS 2026-11-02/] ticket 445: the wild birds (wolfbirds.h)
    { WolfVRScreen::SubPart wsp_("WolfSeaLife"); WolfSeaLife::instance().idle(); }     // [SEA LIFE 2026-11-03/] ticket 499: dolphins and whales in the open sea (wolfsealife.h)
    { WolfVRScreen::SubPart wsp_("WolfKraken"); WolfKraken::instance().idle(); }       // [KRAKEN 2026-11-17/] ticket 823: now and then a Kraken in the open sea (wolfkraken.h)
    { WolfVRScreen::SubPart wsp_("WolfPlaneSound"); WolfPlaneSound::instance().idle(); }   // [PLANE SOUND 2026-11-15/] ticket 865: the passing planes' distant engines (wolfplanesound.h)
    { WolfVRScreen::SubPart wsp_("WolfUnderSea"); WolfUnderSea::instance().idle(); }   // [UNDERSEA 2026-11-09/] ticket 652: sea plants, fish and sharks (wolfundersea.h)
    { WolfVRScreen::SubPart wsp_("WolfSwimBubbles"); WolfSwimBubbles::instance().idle(); } // [SWIM BUBBLES 2026-11-02/] ticket 346: bubbles from mouths under the water
    { WolfVRScreen::SubPart wsp_("WolfLeaves"); WolfLeaves::instance().idle(); }   // [FALLING LEAVES 2026-11-10/] ticket 718: leaves falling from wolftree trees (wolfleaves.h)
    { WolfVRScreen::SubPart wsp_("WolfWeatherProps"); WolfWeatherProps::instance().idle(); }   // [WEATHER PROPS 2026-11-13/] ticket 847: an umbrella in the rain... (wolfweatherprops.h)
    { WolfVRScreen::SubPart wsp_("WolfRegionGroups"); WolfRegionGroups::instance().idle(); }   // [REGION GROUPS 2026-12-16/] ticket 1384: per-region active group switcher (wolfregiongroups.h)
    { WolfVRScreen::SubPart wsp_("WolfNatureSounds"); WolfNatureSounds::instance().idle(); } // [NATURE SOUNDS 2026-11-03/] ticket 475: insects, lapping and surf (wolfnaturesounds.h)
    // [WOLF GAME 2026-10-09] Wolf Roleplay: timers, markers, effects, and the tags under the name
    // tags - after gObjectList.update() above has placed this frame's name tags.
    { WolfVRScreen::SubPart wsp_("WolfGame"); WolfGame::instance().idle(); }
    // [WOLFSPEED 2026-10-17] Xenon's WolfSpeed: the Wolf gate, the region's hello, picks waiting to go (wolfspeed.cpp)
    { WolfVRScreen::SubPart wsp_("WolfSpeed"); WolfSpeed::instance().idle(); }
    // [WOLFNPC 2026-10-24] the WolfNPC region link: registers its "WolfNPC" handler (credits pushes reach WolfAI with the
    // window closed), sends what waits for the region's rate, and fails requests that got no answer (wolfnpc.cpp)
    { WolfVRScreen::SubPart wsp_("WolfNPC"); WolfNPC::instance().idle(); }
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_APP("world update"); //LL_RECORD_BLOCK_TIME(FTM_WORLD_UPDATE);
        { WolfVRScreen::SubPart wsp_("updateMove"); gPipeline.updateMove(); }
    }
    // [W107 FAR HLOD 2026-11-14] the regions' far proxy models: fetches, building, each cell's hand-over. AFTER
    // updateMove (review, 17 Nov): that is where an object that starts to move gets its spatial bridge and where every
    // bridge's box is brought up to date, and the keep-real mask made here must hold this frame's boxes before the
    // frame is culled - made before it, the mask was a frame old and a mover's first frame was hidden.
    { WolfVRScreen::SubPart wsp_("WolfFarProxy"); WolfFarProxy::instance().idle(); }
    { WolfVRScreen::SubPart wsp_("WolfAdaptiveDD"); WolfAdaptiveDrawDistance::idle(); }   // [ADAPTIVE DRAW DISTANCE 2026-11-18/] before display_update_camera reads mDrawDistance

    { WolfVRScreen::SubPart wsp_("updateParticles"); LLWorld::getInstance()->updateParticles(); }

    // <FS:WolfViewer> Prims described "wolfwater" get a real water surface. Runs here, in
    // the world-update phase, because it creates and moves LLVOWater objects and must do
    // so before the frame is drawn. Rate-limits itself to a sweep every 1.5s.
    { WolfVRScreen::SubPart wsp_("FSWolfWater"); FSWolfWater::instance().idle(); }
    // [WOLF SEA TUNNEL 2026-10-28] prims described "wolfdry" hold air, not sea (wolfdryvolumes.h). Sweeps every 1.5 s.
    { WolfVRScreen::SubPart wsp_("WolfDryVolumes"); WolfDryVolumes::instance().idle(); }
    // [TERRAIN PAINT 2026-09-10] Painted roads and drawn water: fetch, bake a slice, and
    // create/kill the water planes. HERE, not in a draw pool's prerender(): creating or
    // killing a viewer object inside the render pass left a freed spatial group in the
    // frame's cull result and crashed in LLOcclusionCullingGroup::checkOcclusion (Paul
    // 09-10, "i drew water and it crashed wolfviewer" — core dump read with gdb).
    { WolfVRScreen::SubPart wsp_("WolfTerrainPaint"); WolfTerrainPaint::instance().idle(); }
    { WolfVRScreen::SubPart wsp_("WolfTerrainGrass"); WolfTerrainGrass::instance().idle(); }   // [MESH GRASS 2026-12-10]
    { WolfVRScreen::SubPart wsp_("WolfTerrainTrees"); WolfTerrainTrees::instance().idle(); }   // [PAINTED TREES 2026-12-21]
    // [AI CREDITS 2026-09-11] Ask the service what this account may do and what it holds.
    //
    // WHY HERE. The Build > Create a Model with AI menu item is gated on WolfAI::meshReady(),
    // which reads the cached answer — and nothing else fetched it at startup. The only callers
    // were the script editor's draw and the AI panel itself, and the panel can only be opened
    // from the very menu item that was waiting on the answer. So on a fresh session the item
    // stayed hidden until the user happened to open a script. refresh() caches for two minutes
    // and returns immediately when not logged in, so this costs a bool test per frame.
    WolfAI::instance().refresh();
    // </FS:WolfViewer>
    // <WolfViewer> natural water (LLVOWater planes from the heightmap); same phase, same reason.
    { WolfVRScreen::SubPart wsp_("WolfNaturalWater"); WolfNaturalWater::instance().idle(); }
    // Depth + exposure fields the water shader samples (shore calming, breakers, swash);
    // bakes at most one region per 2 s check.
    { WolfVRScreen::SubPart wsp_("WolfWaterField"); WolfWaterField::instance().idle(); }
    // [T871 SUN BEHIND TERRAIN 2026-11-15] the terrain round the camera, for the sun's and moon's glint on the water behind
    // hills (wolfsunterrain.h); on every grid, as the water it serves
    { WolfVRScreen::SubPart wsp_("WolfSunTerrain"); WolfSunTerrain::instance().idle(); }
    // The shared name/description harvester drains AFTER its consumers (FSWolfWater above,
    // WolfBoatRock before updateMove) have declared this frame's interest.
    { WolfVRScreen::SubPart wsp_("WolfObjectProps"); WolfObjectProps::instance().idle(); }
    // [WOLF BUILDER 2026-10-13] floating object names over nearby prims; declares its interest to
    // WolfObjectProps (above drains this frame's, so a new tag's name arrives on the next sweep).
    { WolfVRScreen::SubPart wsp_("WolfBuilder"); WolfBuilder::instance().idle(); }
    // Dictation capture polling and the read-aloud queue (wolfspeech.cpp).
    { WolfVRScreen::SubPart wsp_("WolfSpeech"); WolfSpeech::instance().idle(); }
    // [VOICE MESSAGES 2026-11-10] recording (the microphone polled every frame) and played clips' cleanup
    if (WolfVoiceMessage::instanceExists()) WolfVoiceMessage::instance().idle();
    { WolfVRScreen::SubPart wsp_("WolfAIMode"); WolfAIMode::instance().idle(); }   // [AI MODE 2026-11-05/] hearing, the brain, speaking (wolfaimode.cpp)
    // Focus + zoom the shared face once its media exists (wolfscreenshare.cpp).
    { WolfVRScreen::SubPart wsp_("WolfScreenShare"); WolfScreenShare::instance().idle(); }
    { WolfVRScreen::SubPart wsp_("WolfWeather"); WolfWeather::instance().idle(); }   // <WolfViewer 2026-09-10> rain / snow, menu or parcel prims
    // [FAR DRAW PERF 2026-11-14] The ONE shared pass over the object list (wolfobjectsweep.h): a slice a frame, at most 1 ms,
    // for every feature above that asked for one (FSWolfWater, WolfDryVolumes, WolfWeather, WolfBoatRock, WolfLeaves,
    // WolfNaturalWater, WolfWaterClearance) and WolfCloudClearance (asked from the clouds' frame). After all their idle()s, so
    // this frame's switches, resets and requests are in; still in the world-update phase (FSWolfWater makes LLVOWater planes
    // in its visits, as its sweep did here before the frame is drawn).
    { WolfVRScreen::SubPart wsp_("WolfObjectSweep"); WolfObjectSweep::instance().step(); }
    { WolfVRScreen::SubPart wsp_("WolfFX"); WolfFX::instance().idle(); }
    { WolfVRScreen::SubPart wsp_("WolfInvisible"); WolfInvisible::idle(); }            // <WolfViewer 2026-10-11/> Invisible Mode: the region arrived in, or the switch changed
    { WolfVRScreen::SubPart wsp_("WolfViewerKey"); WolfViewerKey::idle(); }            // [COPYBOT EXEMPT 2026-10-19/] fetch / renew the key, hand it to each Wolf region
    { WolfVRScreen::SubPart wsp_("WolfRecordPrivacy"); WolfRecordPrivacy::idle(); }   // [RECORDING PRIVACY 2026-11-25/] lookups only while the Video Recorder needs them
    { WolfVRScreen::SubPart wsp_("WolfImSync"); WolfImSync::idle(); }   // [WOLF IM SYNC 2026-12-14/] V26.5 encrypted IM history sync & privacy state
    { WolfVRScreen::SubPart wsp_("WolfDob"); WolfDob::idle(); }                  // [DOB IN THE VIEWER 2026-10-26/] once per Wolf login: no date of birth -> the Date of Birth window
    { WolfVRScreen::SubPart wsp_("WolfAurora"); WolfAurora::idle(); }               // [WolfViewer 2026-10-15/] WolfForceAurora: this viewer's sky to Midnight while it is on
    { WolfVRScreen::SubPart wsp_("WolfExperiences"); WolfExperiences::idle(); }          // [WolfViewer 2026-10-14/] Experiences: open after a new account's login; the arrive notice after Go
    { WolfVRScreen::SubPart wsp_("WolfSuitcase"); WolfSuitcase::idle(); }             // [SUITCASE 2026-10-10/] hypergrid trips: what arrived in My Suitcase comes home        // <WolfViewer 2026-10-10/> wolfEffect explosions, fire, smoke (wolffx.h)
    // </WolfViewer>

    // [WOLF GAME 2026-10-09] wolfGameEffect "shake": last frame's jitter off before the camera is
    // placed (updateCamera can return early and keep the old origin), this frame's on after.
    WolfGame::instance().unshakeCamera();
    if (gAgentPilot.isPlaying() && gAgentPilot.getOverrideCamera())
    {
        gAgentPilot.moveCamera();
    }
    else if (LLViewerJoystick::getInstance()->getOverrideCamera())
    {
        LLViewerJoystick::getInstance()->moveFlycam();
    }
    else
    {
        if (LLToolMgr::getInstance()->inBuildMode())
        {
            LLViewerJoystick::getInstance()->moveObjects();
        }

        { WolfVRScreen::SubPart wsp_("updateCamera"); gAgentCamera.updateCamera(); }
    }
    WolfGame::instance().shakeCamera();   // [WOLF GAME 2026-10-09/]
    WolfMachinima::instance().capturePendingThumbnailsIdle();
    WolfMachinima::instance().updateAndApplyCamera();

    // update media focus
    LLViewerMediaFocus::getInstance()->update();

    // Update marketplace
    LLMarketplaceInventoryImporter::update();
    LLMarketplaceInventoryNotifications::update();

    // objects and camera should be in sync, do LOD calculations now
    {
        LL_RECORD_BLOCK_TIME(FTM_LOD_UPDATE);
        { WolfVRScreen::SubPart wsp_("updateApparentAngles"); gObjectList.updateApparentAngles(gAgent); }
    }

    // Update AV render info
    { WolfVRScreen::SubPart wsp_("avatarRenderInfo"); LLAvatarRenderInfoAccountant::getInstance()->idle(); }

    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_APP("audio update"); //LL_RECORD_BLOCK_TIME(FTM_AUDIO_UPDATE);

        if (gAudiop)
        {
            audio_update_volume(false);
            audio_update_listener();
            audio_update_wind(false);

            // this line actually commits the changes we've made to source positions, etc.
            gAudiop->idle();
        }
    }

    // Handle shutdown process, for example,
    // wait for floaters to close, send quit message,
    // forcibly quit if it has taken too long
    if (mQuitRequested)
    {
        gGLActive = true;
        idleShutdown();
    }
}

void LLAppViewer::idleShutdown()
{
    // Wait for all modal alerts to get resolved
    if (LLModalDialog::activeCount() > 0)
    {
        return;
    }

    // close IM interface
    if(gIMMgr)
    {
        gIMMgr->disconnectAllSessions();
    }

    // Wait for all floaters to get resolved
    if (gFloaterView)
    {
        if (!mClosingFloaters)
        {
            // application is quitting
            gFloaterView->closeAllChildren(true);
            mClosingFloaters = true;
            return;
        }
        if (!gFloaterView->allChildrenClosed())
        {
            return;
        }
    }

    // ProductEngine: Try moving this code to where we shut down sTextureCache in cleanup()
    // *TODO: ugly
    static bool saved_teleport_history = false;
    if (!saved_teleport_history)
    {
        saved_teleport_history = true;
        LLTeleportHistory::getInstance()->dump();
        LLLocationHistory::getInstance()->save(); // *TODO: find a better place for doing this
        return;
    }

    static bool saved_snapshot = false;
    if (!saved_snapshot)
    {
        saved_snapshot = true;
        saveFinalSnapshot();
        return;
    }

    const F32 SHUTDOWN_UPLOAD_SAVE_TIME = 5.f;

    S32 pending_uploads = gAssetStorage->getNumPendingUploads();
    if (pending_uploads > 0
        && gLogoutTimer.getElapsedTimeF32() < SHUTDOWN_UPLOAD_SAVE_TIME
        && !logoutRequestSent())
    {
        static S32 total_uploads = 0;
        // Sometimes total upload count can change during logout.
        total_uploads = llmax(total_uploads, pending_uploads);
        gViewerWindow->setShowProgress(true,!gSavedSettings.getBOOL("FSDisableLogoutScreens"));
        S32 finished_uploads = total_uploads - pending_uploads;
        F32 percent = 100.f * finished_uploads / total_uploads;
        gViewerWindow->setProgressPercent(percent);
        gViewerWindow->setProgressString(LLTrans::getString("SavingSettings"));
        return;
    }

    if (gPendingMetricsUploads > 0
        && gLogoutTimer.getElapsedTimeF32() < SHUTDOWN_UPLOAD_SAVE_TIME
        && !logoutRequestSent())
    {
        gViewerWindow->setShowProgress(true, !gSavedSettings.getBOOL("FSDisableLogoutScreens"));
        gViewerWindow->setProgressPercent(100.f);
        gViewerWindow->setProgressString(LLTrans::getString("LoggingOut"));
        return;
    }

    // All floaters are closed.  Tell server we want to quit.
    if (!logoutRequestSent())
    {
        sendLogoutRequest();

        // Wait for a LogoutReply message
        gViewerWindow->setShowProgress(true,!gSavedSettings.getBOOL("FSDisableLogoutScreens"));
        gViewerWindow->setProgressPercent(100.f);
        gViewerWindow->setProgressString(LLTrans::getString("LoggingOut"));
        return;
    }

    // Make sure that we quit if we haven't received a reply from the server.
    if (logoutRequestSent()
        && gLogoutTimer.getElapsedTimeF32() > gLogoutMaxTime)
    {
        forceQuit();
        return;
    }
}

void LLAppViewer::sendLogoutRequest()
{
    if(!mLogoutRequestSent && gMessageSystem)
    {
        //Set internal status variables and marker files before actually starting the logout process
        gLogoutInProgress = true;
        if (!mSecondInstance)
        {
            mLogoutMarkerFileName = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, LOGOUT_MARKER_FILE_NAME);
            try
            {
                if (!mLogoutMarkerFile.getFileHandle())
                {
                    mLogoutMarkerFile.open(mLogoutMarkerFileName, LL_APR_WB);
                    if (mLogoutMarkerFile.getFileHandle())
                    {
                        LL_INFOS("MarkerFile") << "Created logout marker file '" << mLogoutMarkerFileName << "' " << LL_ENDL;
                        recordMarkerVersion(mLogoutMarkerFile);
                    }
                    else
                    {
                        LL_WARNS("MarkerFile") << "Cannot create logout marker file " << mLogoutMarkerFileName << LL_ENDL;
                    }
                }
                else
                {
                    LL_WARNS("MarkerFile") << "Atempted to reopen file '" << mLogoutMarkerFileName << "' " << LL_ENDL;
                }
            }
            catch (...)
            {
                LL_WARNS("MarkerFile") << "Cannot create logout marker file " << mLogoutMarkerFileName << LL_ENDL;
            }
        }
        else
        {
            LL_INFOS("MarkerFile") << "Did not logout marker file because this is a second instance" << LL_ENDL;
        }

        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_LogoutRequest);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID() );
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        gAgent.sendReliableMessage();

        LL_INFOS("Agent") << "Logging out as agent: " << gAgent.getID() << " Session: " << gAgent.getSessionID() << LL_ENDL;

        gLogoutTimer.reset();
        gLogoutMaxTime = LOGOUT_REQUEST_TIME;
        mLogoutRequestSent = true;

        LLVoiceClient::setVoiceEnabled(false);
    }
}

void LLAppViewer::sendSimpleLogoutRequest()
{
    if (!mLogoutRequestSent && gMessageSystem)
    {
        gLogoutInProgress = true;

        LLMessageSystem* msg = gMessageSystem;
        msg->newMessageFast(_PREHASH_LogoutRequest);
        msg->nextBlockFast(_PREHASH_AgentData);
        msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
        msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
        gAgent.sendReliableMessage();

        LL_INFOS("Agent") << "Logging out as agent: " << gAgent.getID() << " Session: " << gAgent.getSessionID() << LL_ENDL;

        gLogoutTimer.reset();
        gLogoutMaxTime = LOGOUT_REQUEST_TIME;
        mLogoutRequestSent = true;
    }
}

void LLAppViewer::updateNameLookupUrl(const LLViewerRegion * regionp)
{
    if (!regionp || !regionp->capabilitiesReceived())
    {
        return;
    }

    LLAvatarNameCache *name_cache = LLAvatarNameCache::getInstance();
    bool had_capability = name_cache->hasNameLookupURL();
    std::string name_lookup_url;
    name_lookup_url.reserve(128); // avoid a memory allocation below
    name_lookup_url = regionp->getCapability("GetDisplayNames");
    bool have_capability = !name_lookup_url.empty();
    if (have_capability)
    {
        // we have support for display names, use it
        auto url_size = name_lookup_url.size();
        // capabilities require URLs with slashes before query params:
        // https://<host>:<port>/cap/<uuid>/?ids=<blah>
        // but the caps are granted like:
        // https://<host>:<port>/cap/<uuid>
        if (url_size > 0 && name_lookup_url[url_size - 1] != '/')
        {
            name_lookup_url += '/';
        }
        name_cache->setNameLookupURL(name_lookup_url);
    }
    else
    {
        // Display names not available on this region
        name_cache->setNameLookupURL(std::string());
    }

    // Error recovery - did we change state?
    if (had_capability != have_capability)
    {
        // name tags are persistant on screen, so make sure they refresh
        LLVOAvatar::invalidateNameTags();
    }
}

void LLAppViewer::postToMainCoro(const LL::WorkQueue::Work& work)
{
    gMainloopWork.post(work);
}

void LLAppViewer::createErrorMarker(eLastExecEvent error_code) const
{
    if (!mSecondInstance)
    {
        std::string error_marker = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, ERROR_MARKER_FILE_NAME);

        LLAPRFile file;
        file.open(error_marker, LL_APR_WB);
        if (file.getFileHandle())
        {
            recordMarkerVersion(file);
            std::string data = "\n" + std::to_string((S32)error_code);
            file.write(data.data(), static_cast<S32>(data.length()));
            file.close();
        }
    }
}

bool LLAppViewer::errorMarkerExists() const
{
    std::string error_marker_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, ERROR_MARKER_FILE_NAME);
    return LLAPRFile::isExist(error_marker_file, NULL, LL_APR_RB);
}

void LLAppViewer::createWatchdogMarker() const
{
    if (!mSecondInstance)
    {
        std::string error_marker = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, WATCHDOG_MARKER_FILE_NAME);

        LLAPRFile file;
        file.open(error_marker, LL_APR_WB);
        if (file.getFileHandle())
        {
            recordMarkerVersion(file);
            file.close();
        }
    }
}
void LLAppViewer::removeWatchdogMarker() const
{
    if (!mSecondInstance)
    {
        std::string error_marker_file = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, WATCHDOG_MARKER_FILE_NAME);
        LLFile::remove(error_marker_file);
    }
}

void LLAppViewer::outOfMemorySoftQuit()
{
    if (!mQuitRequested)
    {
        // Todo:
        // Find a way to free at least some memory to make it safer
        // Pause decoding and mesh repositorie
        getTextureCache()->pause();
        getTextureFetch()->pause();
        LLLFSThread::sLocal->pause();
        gLogoutTimer.reset();
        mQuitRequested = true;
        destroyMainloopTimeout();

        LLError::LLUserWarningMsg::showOutOfMemory();
    }
}

void LLAppViewer::idleNameCache()
{
    // Neither old nor new name cache can function before agent has a region
    LLViewerRegion* region = gAgent.getRegion();
    if (!region)
    {
        return;
    }

    // deal with any queued name requests and replies.
    gCacheName->processPending();

    // Can't run the new cache until we have the list of capabilities
    // for the agent region, and can therefore decide whether to use
    // display names or fall back to the old name system.
    if (!region->capabilitiesReceived())
    {
        return;
    }

    LLAvatarNameCache::getInstance()->idle();
}

//
// Handle messages, and all message related stuff
//


constexpr F32 CHECK_MESSAGES_DEFAULT_MAX_TIME = 0.020f; // 50 ms = 50 fps (just for messages!)
#define CHECK_MESSAGES_MAX_TIME_LIMIT 1.0f // 1 second, a long time but still able to stay connected
static F32 CheckMessagesMaxTime = CHECK_MESSAGES_DEFAULT_MAX_TIME;

static LLTrace::BlockTimerStatHandle FTM_IDLE_NETWORK("Idle Network");
static LLTrace::BlockTimerStatHandle FTM_MESSAGE_ACKS("Message Acks");
static LLTrace::BlockTimerStatHandle FTM_RETRANSMIT("Retransmit");
static LLTrace::BlockTimerStatHandle FTM_TIMEOUT_CHECK("Timeout Check");
static LLTrace::BlockTimerStatHandle FTM_DYNAMIC_THROTTLE("Dynamic Throttle");
static LLTrace::BlockTimerStatHandle FTM_CHECK_REGION_CIRCUIT("Check Region Circuit");

void LLAppViewer::idleNetwork()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_NETWORK;
    pingMainloopTimeout("idleNetwork");

    gObjectList.mNumNewObjects = 0;
    S32 total_decoded = 0;

    static LLCachedControl<bool> speed_test(gSavedSettings, "SpeedTest", false);
    if (!speed_test())
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_NETWORK("idle network"); //LL_RECORD_BLOCK_TIME(FTM_IDLE_NETWORK); // decode

        LLTimer check_message_timer;
        //  Read all available packets from network
        const S64 frame_count = gFrameCount;  // U32->S64
        F32 total_time = 0.0f;

        {
            bool needs_drain = false;
            LockMessageChecker lmc(gMessageSystem);
            while (lmc.checkAllMessages(frame_count, gServicePump))
            {
                if (gDoDisconnect)
                {
                    // We're disconnecting, don't process any more messages from the server
                    // We're usually disconnecting due to either network corruption or a
                    // server going down, so this is OK.
                    break;
                }

                total_decoded++;

                if (total_decoded > MESSAGE_MAX_PER_FRAME)
                {
                    needs_drain = true;
                    break;
                }

                // Prevent slow packets from completely destroying the frame rate.
                // This usually happens due to clumps of avatars taking huge amount
                // of network processing time (which needs to be fixed, but this is
                // a good limit anyway).
                total_time = check_message_timer.getElapsedTimeF32();
                if (total_time >= CheckMessagesMaxTime)
                {
                    needs_drain = true;
                    break;
                }
            }
            if (needs_drain || gMessageSystem->mPacketRing.getNumBufferedPackets() > 0)
            {
                // Rather than allow packets to silently backup on the socket
                // we drain them into our own buffer so we know how many exist.
                S32 num_buffered_packets = gMessageSystem->drainUdpSocket();
                if (num_buffered_packets > 0)
                {
                    // Increase CheckMessagesMaxTime so that we will eventually catch up
                    CheckMessagesMaxTime *= 1.035f; // 3.5% ~= 2x in 20 frames, ~8x in 60 frames
                }
            }
            else
            {
                // Reset CheckMessagesMaxTime to default value
                CheckMessagesMaxTime = CHECK_MESSAGES_DEFAULT_MAX_TIME;
            }

            // Handle per-frame message system processing.

            static LLCachedControl<F32> ack_collection_time(gSavedSettings, "AckCollectTime", 0.1f);
            lmc.processAcks(ack_collection_time());
        }
    }
    add(LLStatViewer::NUM_NEW_OBJECTS, gObjectList.mNumNewObjects);

    // Retransmit unacknowledged packets.
    if (gXferManager)
    {
        gXferManager->retransmitUnackedPackets();
    }
    gAssetStorage->checkForTimeouts();
    gViewerThrottle.setBufferLoadRate(gMessageSystem->getBufferLoadRate());
    gViewerThrottle.updateDynamicThrottle();

    // Check that the circuit between the viewer and the agent's current
    // region is still alive
    LLViewerRegion *agent_region = gAgent.getRegion();
    if (agent_region && (LLStartUp::getStartupState()==STATE_STARTED))
    {
        LLUUID this_region_id = agent_region->getRegionID();
        bool this_region_alive = agent_region->isAlive();
        if ((mAgentRegionLastAlive && !this_region_alive) // newly dead
            && (mAgentRegionLastID == this_region_id)) // same region
        {
            forceDisconnect(LLTrans::getString("AgentLostConnection"));
        }
        mAgentRegionLastID = this_region_id;
        mAgentRegionLastAlive = this_region_alive;
    }
}

void LLAppViewer::disconnectViewer()
{
    if (gDisconnected)
    {
        return;
    }
    //
    // Cleanup after quitting.
    //
    // Save snapshot for next time, if we made it through initialization

    LL_INFOS() << "Disconnecting viewer!" << LL_ENDL;

    // Dump our frame statistics

    // Remember if we were flying
    gSavedSettings.setBOOL("FlyingAtExit", gAgent.getFlying() );

    // Un-minimize all windows so they don't get saved minimized
    if (gFloaterView)
    {
        gFloaterView->restoreAll();
    }

    // <FS:Ansariel> Firestorm radar: Shutdown radar
    if (FSRadar::instanceExists())
    {
        FSRadar::deleteSingleton();
    }
    // <FS:Ansariel>

    if (LLSelectMgr::instanceExists())
    {
        LLSelectMgr::getInstance()->deselectAll();
    }

    // save inventory if appropriate
    if (gInventory.isInventoryUsable()
        && gAgent.getID().notNull()) // Shouldn't be null at this stage
    {
        gInventory.cache(gInventory.getRootFolderID(), gAgent.getID());
        if (gInventory.getLibraryRootFolderID().notNull()
            && gInventory.getLibraryOwnerID().notNull()
            && !mSecondInstance) // agent is unique, library isn't
        {
            gInventory.cache(
                gInventory.getLibraryRootFolderID(),
                gInventory.getLibraryOwnerID());
        }
    }

    LLAvatarNameCache::instance().setCustomNameCheckCallback(LLAvatarNameCache::custom_name_check_callback_t()); // <FS:Ansariel> Contact sets
    saveNameCache();
    if (LLExperienceCache::instanceExists())
    {
        // TODO: LLExperienceCache::cleanup() logic should be moved to
        // cleanupSingleton().
        LLExperienceCache::instance().cleanup();
    }

    // close inventory interface, close all windows
    LLSidepanelInventory::cleanup();

// [SL:KB] - Patch: Appearance-Misc | Checked: 2013-02-12 (Catznip-3.4)
    // Destroying all objects below will trigger attachment detaching code and attempt to remove the COF links for them
    LLAppearanceMgr::instance().setAttachmentInvLinkEnable(false);
// [/SL:KB]

// [RLVa:KB] - Checked: RLVa-2.3 (Housekeeping)
    SUBSYSTEM_CLEANUP(RlvHandler);
// [/RLVa:KB]

    gAgentWearables.cleanup();
    gAgentCamera.cleanup();
    // Also writes cached agent settings to gSavedSettings
    gAgent.cleanup();

    // This is where we used to call gObjectList.destroy() and then delete gWorldp.
    // Now we just ask the LLWorld singleton to cleanly shut down.
    if(LLWorld::instanceExists())
    {
        LLWorld::getInstance()->resetClass();
    }
    LLVOCache::deleteSingleton();

    // call all self-registered classes
    LLDestroyClassList::instance().fireCallbacks();

    cleanup_xfer_manager();
    gDisconnected = true;

    // Pass the connection state to LLUrlEntryParcel not to attempt
    // parcel info requests while disconnected.
    LLUrlEntryParcel::setDisconnected(gDisconnected);
}

void LLAppViewer::forceErrorLLError()
{
    LL_ERRS() << "This is a deliberate llerror" << LL_ENDL;
}

void LLAppViewer::forceErrorLLErrorMsg()
{
    LLError::LLUserWarningMsg::show("Deliberate error");
    // Note: under debug this will show a message as well,
    // but release won't show anything and will quit silently
    LL_ERRS() << "This is a deliberate llerror with a message" << LL_ENDL;
}

void LLAppViewer::forceErrorBreakpoint()
{
    LL_WARNS() << "Forcing a deliberate breakpoint" << LL_ENDL;
#ifdef LL_WINDOWS
    DebugBreak();
#else
#if defined(LL_X86) || defined(LL_X86_64)
    asm ("int $3");
#else
    __builtin_trap();
#endif
#endif
    return;
}

void LLAppViewer::forceErrorBadMemoryAccess()
{
    LL_WARNS() << "Forcing a deliberate bad memory access" << LL_ENDL;
    S32* crash = NULL;
    *crash = 0xDEADBEEF;
    return;
}

// <FS:Beq> [FIRE-36494] Force a deliberate LLImageBase allocation failure
void LLAppViewer::forceErrorImageAllocationFailure()
{
    LL_WARNS() << "Forcing a deliberate LLImageBase allocation failure" << LL_ENDL;
    LLImageBase::forceNextAllocationFailureForTesting();
    LLPointer<LLImageRaw> image_raw = new LLImageRaw(127, 127, 4);
    llassert(!image_raw->getData());
}
// </FS:Beq>

void LLAppViewer::forceErrorInfiniteLoop()
{
    LL_WARNS() << "Forcing a deliberate infinite loop" << LL_ENDL;
    // Loop is intentionally complicated to fool basic loop detection
    LLTimer timer_total;
    LLTimer timer_expiry;
    const S32 report_frequency = 10;
    timer_expiry.setTimerExpirySec(report_frequency);
    while(true)
    {
        if (timer_expiry.hasExpired())
        {
            LL_INFOS() << "Infinite loop time : " << timer_total.getElapsedSeconds() << LL_ENDL;
            timer_expiry.setTimerExpirySec(report_frequency);
        }
    }
    return;
}

void LLAppViewer::forceErrorSoftwareException()
{
    LL_WARNS() << "Forcing a deliberate exception" << LL_ENDL;
    LLTHROW(LLException("User selected Force Software Exception"));
}

void LLAppViewer::forceErrorOSSpecificException()
{
    // Virtual, MacOS only
    const std::string exception_text = "User selected Force OS Exception, Not implemented on this OS";
    throw std::runtime_error(exception_text);
}

void LLAppViewer::forceErrorDriverCrash()
{
    LL_WARNS() << "Forcing a deliberate driver crash" << LL_ENDL;
    glDeleteTextures(1, NULL);
}

// <FS:Ansariel> Wrongly merged back in by LL
//void LLAppViewer::forceErrorCoroutineCrash()
//{
//    LL_WARNS() << "Forcing a crash in LLCoros" << LL_ENDL;
//    LLCoros::instance().launch("LLAppViewer::crashyCoro", [] {throw LLException("A deliberate crash from LLCoros"); });
//}
// </FS:Ansariel>

void LLAppViewer::forceErrorCoroprocedureCrash()
{
    LL_WARNS() << "Forcing a crash in LLCoprocedureManager" << LL_ENDL;
    LLCoprocedureManager::instance().enqueueCoprocedure("Upload", "DeliberateCrash",
        [](LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t&, const LLUUID&)
    {
        LL_WARNS() << "Forcing a deliberate bad memory access from LLCoprocedureManager" << LL_ENDL;
        S32* crash = NULL;
        *crash = 0xDEADBEEF;
    });
}

void LLAppViewer::forceErrorWorkQueueCrash()
{
    LL::WorkQueue::ptr_t workqueue = LL::WorkQueue::getInstance("General");
    if (workqueue)
    {
        workqueue->post([]() { throw LLException("This is a deliberate crash from General Queue"); });
    }
}

void LLAppViewer::forceErrorThreadCrash()
{
    class LLCrashTestThread : public LLThread
    {
    public:

        LLCrashTestThread() : LLThread("Crash logging test thread")
        {
        }

        void run()
        {
            LL_ERRS() << "This is a deliberate llerror in thread" << LL_ENDL;
        }
    };

    LL_WARNS() << "This is a deliberate crash in a thread" << LL_ENDL;
    LLCrashTestThread *thread = new LLCrashTestThread();
    thread->start();
}

void LLAppViewer::forceExceptionThreadCrash()
{
    class LLCrashTestThread : public LLThread
    {
    public:

        LLCrashTestThread() : LLThread("Crash logging test thread")
        {
        }

        void run()
        {
            const std::string exception_text = "This is a deliberate exception in a thread";
            throw std::runtime_error(exception_text);
        }
    };

    LL_WARNS() << "This is a deliberate exception in a thread" << LL_ENDL;
    LLCrashTestThread* thread = new LLCrashTestThread();
    thread->start();
}

void LLAppViewer::initMainloopTimeout(std::string_view state)
{
    if (!mMainloopTimeout)
    {
        mMainloopTimeout = new LLWatchdogTimeout("mainloop");
        resumeMainloopTimeout(state);
    }
}

void LLAppViewer::destroyMainloopTimeout()
{
    if (mMainloopTimeout)
    {
        delete mMainloopTimeout;
        mMainloopTimeout = nullptr;
    }
}

void LLAppViewer::resumeMainloopTimeout(std::string_view state)
{
    if (mMainloopTimeout)
    {
        mMainloopTimeout->setTimeout(getMainloopTimeoutSec());
        mMainloopTimeout->start(state);
    }
}

void LLAppViewer::pauseMainloopTimeout()
{
    if (mMainloopTimeout)
    {
        mMainloopTimeout->stop();
    }
}

void LLAppViewer::pingMainloopTimeout(std::string_view state)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_APP;

    if (mMainloopTimeout)
    {
        mMainloopTimeout->setTimeout(getMainloopTimeoutSec());
        mMainloopTimeout->ping(state);
    }
}


F32 LLAppViewer::getMainloopTimeoutSec() const
{
    if (isQuitting() || mQuitRequested)
    {
        constexpr F32 QUITTING_SECONDS = 240.f;
        return QUITTING_SECONDS;
    }
    if (LLStartUp::getStartupState() == STATE_STARTED
        && gAgent.getTeleportState() == LLAgent::TELEPORT_NONE)
    {
        // consider making this value match 'disconnected' timout.
        static LLCachedControl<F32> mainloop_started(gSavedSettings, "MainloopTimeoutStarted", 60.f);
        return mainloop_started();
    }
    else
    {
        static LLCachedControl<F32> mainloop_default(gSavedSettings, "MainloopTimeoutDefault", 120.f);
        return mainloop_default();
    }
}

void LLAppViewer::handleLoginComplete()
{
    gLoggedInTime.start();
    initMainloopTimeout("Mainloop Init");
    LLWindow* viewer_window = gViewerWindow->getWindow();
    if (viewer_window) // in case of a headless client
    {
        viewer_window->initWatchdog();
    }

    // Store some data to DebugInfo in case of a freeze.
    gDebugInfo["ClientInfo"]["Name"] = LLVersionInfo::instance().getChannel();
// [SL:KB] - Patch: Viewer-CrashReporting | Checked: 2011-05-08 (Catznip-2.6.0a) | Added: Catznip-2.6.0a
    gDebugInfo["ClientInfo"]["Version"] = LLVersionInfo::getInstance()->getVersion();
    gDebugInfo["ClientInfo"]["Platform"] = LLVersionInfo::getInstance()->getBuildPlatform();
// [/SL:KB]
    gDebugInfo["ClientInfo"]["MajorVersion"] = LLVersionInfo::instance().getMajor();
    gDebugInfo["ClientInfo"]["MinorVersion"] = LLVersionInfo::instance().getMinor();
    gDebugInfo["ClientInfo"]["PatchVersion"] = LLVersionInfo::instance().getPatch();
    gDebugInfo["ClientInfo"]["BuildVersion"] = std::to_string(LLVersionInfo::instance().getBuild());

// <FS:ND> Add which flavor of FS generated an error
#ifdef OPENSIM
    gDebugInfo["ClientInfo"]["Flavor"] = "oss";
#else
    gDebugInfo["ClientInfo"]["Flavor"] = "hvk";
#endif
// </FS:ND>

    LLParcel* parcel = LLViewerParcelMgr::getInstance()->getAgentParcel();
    if ( parcel && parcel->getMusicURL()[0])
    {
        gDebugInfo["ParcelMusicURL"] = parcel->getMusicURL();
    }
    if ( parcel && parcel->getMediaURL()[0])
    {
        gDebugInfo["ParcelMediaURL"] = parcel->getMediaURL();
    }

//  gDebugInfo["SettingsFilename"] = gSavedSettings.getString("ClientSettingsFile");
// [SL:KB] - Patch: Viewer-CrashReporting | Checked: 2010-11-16 (Catznip-2.6.0a) | Added: Catznip-2.4.0b
    if (gCrashSettings.getBOOL("CrashSubmitSettings"))
    {
        // Only include settings.xml if the user consented
        gDebugInfo["SettingsFilename"] = gSavedSettings.getString("ClientSettingsFile");
    }
// [/SL:KB]
//  gDebugInfo["CAFilename"] = gDirUtilp->getCAFile();
//  gDebugInfo["ViewerExePath"] = gDirUtilp->getExecutablePathAndName();
//  gDebugInfo["CurrentPath"] = gDirUtilp->getCurPath();

// [SL:KB] - Patch: Viewer-CrashReporting | Checked: 2010-11-14 (Catznip-2.6.0a) | Added: Catznip-2.4.0a
    // Current host and region would expose too much information, but do track the last server version
    gDebugInfo["LastVersionChannel"] = gLastVersionChannel;
// [/SL:KB]
/*
    if(gAgent.getRegion())
    {
        gDebugInfo["CurrentSimHost"] = gAgent.getRegion()->getSimHostName();
        gDebugInfo["CurrentRegion"] = gAgent.getRegion()->getName();
    }
*/

    if(LLAppViewer::instance()->mMainloopTimeout)
    {
        gDebugInfo["MainloopTimeoutState"] = LLAppViewer::instance()->mMainloopTimeout->getState();
    }

    mOnLoginCompleted();

    // <FS:TT> Window Title Access
    std::string full_name;
    const LLSD login_response = LLLoginInstance::getInstance()->getResponse();
    if (login_response.has("first_name"))
    {
        full_name = login_response["first_name"].asString();
        LLStringUtil::replaceChar(full_name, '"', ' ');
        LLStringUtil::trim(full_name);

        if (login_response.has("last_name"))
        {
            std::string temp_string = login_response["last_name"].asString();
            LLStringUtil::replaceChar(temp_string, '"', ' ');
            LLStringUtil::trim(temp_string);
            if (temp_string.compare("Resident") != 0)
            {
                full_name.append(" ").append(temp_string);
            }
        }
    }
    if (!full_name.empty())
    {
        gWindowTitle += std::string(" - ") + full_name;
        LLStringUtil::truncate(gWindowTitle, 255);
        gViewerWindow->getWindow()->setTitle(gWindowTitle);
    }
    // </FS:TT>

// [SL:KB] - Patch: Build-ScriptRecover | Checked: 2011-11-24 (Catznip-3.2.0) | Added: Catznip-3.2.0
    LLScriptRecoverQueue::recoverIfNeeded();
// [/SL:KB]

    writeDebugInfo();

    // <FS:AO> Warn users cache purge will affect usability
    if (mPurgeCache)
    {
        LLNotificationsUtil::add("CacheEmpty");
    }
    // </FS:AO>

    // we logged in successfully, so save settings on logout
    LL_DEBUGS() << "Login successful, per account settings will be saved on log out." << LL_ENDL;
    mSavePerAccountSettings=true;
}

//virtual
void LLAppViewer::setMasterSystemAudioMute(bool mute)
{
    gSavedSettings.setBOOL("MuteAudio", mute);
}

//virtual
bool LLAppViewer::getMasterSystemAudioMute()
{
    // <FS:Ansariel> Replace frequently called gSavedSettings
    //return gSavedSettings.getBOOL("MuteAudio");
    static LLCachedControl<bool> sMuteAudio(gSavedSettings, "MuteAudio");
    return sMuteAudio;
    // </FS:Ansariel>
}

//----------------------------------------------------------------------------
// Metrics-related methods (static and otherwise)
//----------------------------------------------------------------------------

/**
 * LLViewerAssetStats collects data on a per-region (as defined by the agent's
 * location) so we need to tell it about region changes which become a kind of
 * hidden variable/global state in the collectors.  For collectors not running
 * on the main thread, we need to send a message to move the data over safely
 * and cheaply (amortized over a run).
 */
void LLAppViewer::metricsUpdateRegion(U64 region_handle)
{
    if (0 != region_handle)
    {
        LLViewerAssetStatsFF::set_region(region_handle);
    }
}

/**
 * Attempts to start a multi-threaded metrics report to be sent back to
 * the grid for consumption.
 */
void LLAppViewer::metricsSend(bool enable_reporting)
{
    if (! gViewerAssetStats)
        return;

    if (LLAppViewer::sTextureFetch)
    {
        LLViewerRegion * regionp = gAgent.getRegion();

        if (enable_reporting && regionp)
        {
            std::string caps_url = regionp->getCapability("ViewerMetrics");

            LLSD sd = gViewerAssetStats->asLLSD(true);

            // Send a report request into 'thread1' to get the rest of the data
            // and provide some additional parameters while here.
            LLAppViewer::sTextureFetch->commandSendMetrics(caps_url,
                                                           gAgentSessionID,
                                                           gAgentID,
                                                           sd);
        }
        else
        {
            LLAppViewer::sTextureFetch->commandDataBreak();
        }
    }

    // Reset even if we can't report.  Rather than gather up a huge chunk of
    // data, we'll keep to our sampling interval and retain the data
    // resolution in time.
    gViewerAssetStats->restart();
}

#ifdef LL_DISCORD

void LLAppViewer::initDiscordSocial()
{
    gDiscordPartyCurrentSize = 1;
    gDiscordPartyMaxSize = 0;
    gDiscordTimestampsStart = time(nullptr);
    gDiscordClient = std::make_shared<discordpp::Client>();
    gDiscordClient->SetApplicationId(1394782217405862001);
    updateDiscordActivity();
}

void LLAppViewer::updateDiscordActivity()
{
    LL_PROFILE_ZONE_SCOPED;

    static LLCachedControl<bool> integration_enabled(gSavedSettings, "EnableDiscord", true);
    if (!integration_enabled)
    {
        gDiscordClient->ClearRichPresence();
        return;
    }

    discordpp::Activity activity;
    activity.SetType(discordpp::ActivityTypes::Playing);
    discordpp::ActivityTimestamps timestamps;
    timestamps.SetStart(gDiscordTimestampsStart);
    activity.SetTimestamps(timestamps);

    if (gAgent.getID() == LLUUID::null)
    {
        gDiscordClient->UpdateRichPresence(activity, [](discordpp::ClientResult) {});
        return;
    }

    static LLCachedControl<bool> show_details(gSavedSettings, "ShowDiscordActivityDetails", false);
    if (show_details)
    {
        if (gDiscordActivityDetails.empty())
        {
            LLAvatarName av_name;
            LLAvatarNameCache::get(gAgent.getID(), &av_name);
            gDiscordActivityDetails = av_name.getUserName();
            auto displayName = av_name.getDisplayName();
            if (gDiscordActivityDetails != displayName)
                gDiscordActivityDetails = displayName + " (" + gDiscordActivityDetails + ")";
        }
        activity.SetDetails(gDiscordActivityDetails);
    }

    auto agent_pos_region = gAgent.getPositionRegion();   // <WolfViewer> region coordinates; agent frame may be rebased
    S32 pos_x = S32(agent_pos_region.mV[VX] + 0.5f);
    S32 pos_y = S32(agent_pos_region.mV[VY] + 0.5f);
    S32 pos_z = S32(agent_pos_region.mV[VZ] + 0.5f);
    F32 velocity_mag_sq = gAgent.getVelocity().magVecSquared();
    const F32 FLY_CUTOFF = 6.f;
    const F32 FLY_CUTOFF_SQ = FLY_CUTOFF * FLY_CUTOFF;
    const F32 WALK_CUTOFF = 1.5f;
    const F32 WALK_CUTOFF_SQ = WALK_CUTOFF * WALK_CUTOFF;
    if (velocity_mag_sq > FLY_CUTOFF_SQ)
    {
        pos_x -= pos_x % 4;
        pos_y -= pos_y % 4;
    }
    else if (velocity_mag_sq > WALK_CUTOFF_SQ)
    {
        pos_x -= pos_x % 2;
        pos_y -= pos_y % 2;
    }

    std::string location = "Hidden Region";
    static LLCachedControl<bool> show_state(gSavedSettings, "ShowDiscordActivityState", false);
    if (show_state)
    {
        location = llformat("%s (%d, %d, %d)", gAgent.getRegion()->getName().c_str(), pos_x, pos_y, pos_z);
    }
    activity.SetState(location);

    discordpp::ActivityParty party;
    party.SetId(location);
    party.SetCurrentSize(gDiscordPartyCurrentSize);
    party.SetMaxSize(gDiscordPartyMaxSize);
    activity.SetParty(party);

    gDiscordClient->UpdateRichPresence(activity, [](discordpp::ClientResult) {});
}

void LLAppViewer::updateDiscordPartyCurrentSize(int32_t size)
{
    gDiscordPartyCurrentSize = size;
    updateDiscordActivity();
}

void LLAppViewer::updateDiscordPartyMaxSize(int32_t size)
{
    gDiscordPartyMaxSize = size;
    updateDiscordActivity();
}

#endif
