#!/bin/bash

exportMutliArchDRIPath() {
	MULTIARCH="$(dpkg-architecture -a$1 -qDEB_HOST_MULTIARCH 2>/dev/null)"
	MULTIARCH_ERR=$?
	if [ $MULTIARCH_ERR -eq 0 ]; then
		echo "Multi-arch support detected for $1."
		MULTIARCH_GL_DRIVERS="/usr/lib/${MULTIARCH}/dri"
		if [ -z ${LIBGL_DRIVERS_PATH}  ]
		then
			export LIBGL_DRIVERS_PATH="${MULTIARCH_GL_DRIVERS}"
		else
			export LIBGL_DRIVERS_PATH="${LIBGL_DRIVERS_PATH}:${MULTIARCH_GL_DRIVERS}"
		fi
	fi
}


## Here are some configuration options for Linux Client Testers.
## These options are for self-assisted troubleshooting during this beta
## testing phase; you should not usually need to touch them.

## - Avoids using any FMOD STUDIO audio driver.
#export LL_BAD_FMODSTUDIO_DRIVER=x
## - Avoids using any OpenAL audio driver.
#export LL_BAD_OPENAL_DRIVER=x

## - Avoids using the FMOD Studio PulseAudio audio driver.
#export LL_BAD_FMOD_PULSEAUDIO=x
## - Avoids using the FMOD Studio ALSA audio driver.
#export LL_BAD_FMOD_ALSA=x

## - Avoids the optional OpenGL extensions which have proven most problematic
##   on some hardware.  Disabling this option may cause BETTER PERFORMANCE but
##   may also cause CRASHES and hangs on some unstable combinations of drivers
##   and hardware.
## NOTE: This is now disabled by default.
#export LL_GL_BASICEXT=x

## - Avoids *all* optional OpenGL extensions.  This is the safest and least-
##   exciting option.  Enable this if you experience stability issues, and
##   report whether it helps in the Linux Client Testers forum.
#export LL_GL_NOEXT=x

## - For advanced troubleshooters, this lets you disable specific GL
##   extensions, each of which is represented by a letter a-o.  If you can
##   narrow down a stability problem on your system to just one or two
##   extensions then please post details of your hardware (and drivers) to
##   the Linux Client Testers forum along with the minimal
##   LL_GL_BLACKLIST which solves your problems.
#export LL_GL_BLACKLIST=abcdefghijklmno

## - Some ATI/Radeon users report random X server crashes when the mouse
##   cursor changes shape.  If you suspect that you are a victim of this
##   driver bug, try enabling this option and report whether it helps:
#export LL_ATI_MOUSE_CURSOR_BUG=x

## Help fontconfig find its default configuration file, otherwise the viewer will stall
## with Fontconfig error: Cannot load default config file
# export FONTCONFIG_PATH=/etc/fonts

## - Enable NVidia's threaded optimization by default. If you see odd
##   behaviour that goes away with it off, comment out the next line.
## <WolfViewer 2026-10-29> [W86 CRASH, ticket 343] a value already set when the viewer is started is kept, so it can be
##   switched off for one run without editing this file: __GL_THREADED_OPTIMIZATIONS=0 ./wolfviewer
## <WolfViewer 2026-11-01> [NVIDIA DRIVER CRASHES, tickets 343/370/373] otherwise off while the viewer's setting
##   WolfNvidiaThreadedOptimization is off (Preferences > Graphics > Hardware Settings; the viewer turns it off by
##   itself after a crash on the NVIDIA driver's own thread). The viewer keeps the file below in step with that
##   setting (wolfcrashreport.cpp sync_linux_flag). Its folder is the viewer's user folder as lldir_linux.cpp
##   initAppDirs names it: $WOLFVIEWER_X64_USER_DIR, else ".wolfviewer_x64" in the home folder from the password
##   database (getpwuid, as getCurrentUserHome), else $HOME.
WOLF_USER_DIR="${WOLFVIEWER_X64_USER_DIR:-}"
if [ -z "${WOLF_USER_DIR}" ]; then
    WOLF_HOME="$(getent passwd "$(id -u)" 2>/dev/null | cut -d: -f6)"
    WOLF_USER_DIR="${WOLF_HOME:-$HOME}/.wolfviewer_x64"
fi
if [ -z "${__GL_THREADED_OPTIMIZATIONS}" ] && [ -f "${WOLF_USER_DIR}/nvidia_threaded_optimisation_off" ]; then
    echo "NVIDIA Threaded Optimisation is off (WolfViewer Preferences > Graphics > Hardware Settings)."
    export __GL_THREADED_OPTIMIZATIONS=0
fi
export __GL_THREADED_OPTIMIZATIONS="${__GL_THREADED_OPTIMIZATIONS:-1}"

if [ "`uname -m`" = "x86_64" ]; then
    echo '64-bit Linux detected.'
fi


## Everything below this line is just for advanced troubleshooters.
##-------------------------------------------------------------------

## - For advanced debugging cases, you can run the viewer under the
##   control of another program, such as strace, gdb, or valgrind.  If
##   you're building your own viewer, bear in mind that the executable
##   in the bin directory will be stripped: you should replace it with
##   an unstripped binary before you run.
#export LL_WRAPPER='gdb --args'
#export LL_WRAPPER='valgrind --smc-check=all --error-limit=no --log-file=secondlife.vg --leak-check=full --suppressions=/usr/lib/valgrind/glibc-2.5.supp --suppressions=secondlife-i686.supp'

## - Avoids an often-buggy X feature that doesn't really benefit us anyway.
export SDL_VIDEO_X11_DGAMOUSE=0

## - Works around a problem with misconfigured 64-bit systems not finding GL
exportMutliArchDRIPath "amd64"

if [ -z ${LIBGL_DRIVERS_PATH} ]
then
	export LIBGL_DRIVERS_PATH="/usr/lib64/dri:/usr/lib/dri:/usr/lib/x86_64-linux-gnu/dri"
else
	export LIBGL_DRIVERS_PATH="${LIBGL_DRIVERS_PATH}:/usr/lib64/dri:/usr/lib/dri:/usr/lib/x86_64-linux-gnu/dri"
fi

export LIBGL_DRIVERS_PATH="${LIBGL_DRIVERS_PATH}:/usr/lib64/xorg/modules/dri"

echo "LIBGL_DRIVERS_PATH is ${LIBGL_DRIVERS_PATH}"

## - The 'scim' GTK IM module widely crashes the viewer.  Avoid it.
if [ "$GTK_IM_MODULE" = "scim" ]; then
    export GTK_IM_MODULE=xim
fi
if [ "$XMODIFIERS" = "" ]; then
    ## IME is valid only for fcitx, not when using ibus
    export XMODIFIERS="@im=fcitx"
fi

## - Automatically work around the ATI mouse cursor crash bug:
## (this workaround is disabled as most fglrx users do not see the bug)
#if lsmod | grep fglrx &>/dev/null ; then
#	export LL_ATI_MOUSE_CURSOR_BUG=x
#fi


## Nothing worth editing below this line.
##-------------------------------------------------------------------

SCRIPTSRC=`readlink -f "$0" || echo "$0"`
RUN_PATH=`dirname "${SCRIPTSRC}" || echo .`
echo "Running from ${RUN_PATH}"
cd "${RUN_PATH}"

# Export the bundled Chromium SUID sandbox when properly installed (root:root, mode 4755, not symlink/group/world-writable).
SANDBOX_HELPER="${RUN_PATH}/bin/chrome-sandbox"
unset CHROME_DEVEL_SANDBOX
if [ ! -L "${SANDBOX_HELPER}" ] && [ -f "${SANDBOX_HELPER}" ] && [ -u "${SANDBOX_HELPER}" ]; then
    SANDBOX_OWNER="$(stat -c '%u:%g' "${SANDBOX_HELPER}" 2>/dev/null || true)"
    SANDBOX_MODE="$(stat -c '%A' "${SANDBOX_HELPER}" 2>/dev/null || true)"
    if [ "${SANDBOX_OWNER}" = "0:0" ] && [ "${SANDBOX_MODE:5:1}" != "w" ] && [ "${SANDBOX_MODE:8:1}" != "w" ]; then
        export CHROME_DEVEL_SANDBOX="${SANDBOX_HELPER}"
    fi
fi

# Re-register hop:// and secondlife:// protocol handler every launch, for now.
test -x ./etc/register_hopprotocol.sh && ./etc/register_hopprotocol.sh
test -x ./etc/register_secondlifeprotocol.sh && ./etc/register_secondlifeprotocol.sh

# Re-register the application with the desktop system every launch, for now.
# AO: Disabled don't install by default
#./etc/refresh_desktop_app_entry.sh

## Before we mess with LD_LIBRARY_PATH, save the old one to restore for
##  subprocesses that care.
export SAVED_LD_LIBRARY_PATH="${LD_LIBRARY_PATH}"


if ! test -f FS_No_LD_Hacks.txt; then

export LD_LIBRARY_PATH="$PWD/lib:${LD_LIBRARY_PATH}"

# <WolfViewer> Native Wayland (opt-in) on GNOME gets its title bar from libdecor, and libdecor
# draws nothing without a plugin ("falling back on no decorations", libdecor.c libdecor_new).
# lib/ ships libdecor-0.so.0 (found first through LD_LIBRARY_PATH above) and its cairo plugin
# alone in lib/libdecor-plugins; the plugin path built into libdecor is the CI build directory.
if [ -z "${LIBDECOR_PLUGIN_DIR}" ] && [ -d "$PWD/lib/libdecor-plugins" ]; then
	export LIBDECOR_PLUGIN_DIR="$PWD/lib/libdecor-plugins"
fi
# AO: experimentally removing to allow --settings on the command line w/o error. FIRE-1031
#export SL_OPT="`cat etc/gridargs.dat` $@"

# <FS:ND> [blerg] set LD_PRELOAD so plugins will pick up the correct sll libs, otherwise they will pick up the system versions.
LLCRYPTO="`pwd`/lib/libcrypto.so.1.0.0"
LLSSL="`pwd`/lib/libssl.so.1.0.0"
if [ -f ${LLCRYPTO} ]
then
	export LD_PRELOAD="${LD_PRELOAD}:${LLCRYPTO}"
fi
if [ -f ${LLSSL} ]
then
	export LD_PRELOAD="${LD_PRELOAD}:${LLSSL}"
fi

fi

FSJEMALLOC="$(pwd)/lib/libjemalloc.so"
if [ -f ${FSJEMALLOC} ]
then
	echo "Using jemalloc"
	export LD_PRELOAD="${LD_PRELOAD}:${FSJEMALLOC}"
fi

# Copy "$@" to ARGS array specifically to delete the --skip-gridargs switch.
# The gridargs.dat file is no more, but we still want to avoid breaking
# scripts that invoke this one with --skip-gridargs.
ARGS=()
for ARG in "$@"; do
    if [ "--skip-gridargs" != "$ARG" ]; then
        ARGS[${#ARGS[*]}]="$ARG"
    fi
done

# <WolfViewer> The tarball carries two builds of the viewer: the standard one and one compiled
# with -mavx2 (00-Common.cmake). Pick here, in a shell script, because the AVX2 binary cannot
# test the CPU itself — the compiler may use AVX2 in code that runs before main(), so on an
# older CPU it would die with "Illegal instruction" before any check of its own could run.
# WOLFVIEWER_NO_AVX2=1 forces the standard build.
VIEWER_BIN=bin/do-not-directly-run-wolfviewer-bin
if [ -z "${WOLFVIEWER_NO_AVX2}" ] && [ -x "${VIEWER_BIN}-avx2" ] \
	&& grep -qw avx2 /proc/cpuinfo 2>/dev/null; then
	VIEWER_BIN="${VIEWER_BIN}-avx2"
	# SDL names the X11 WM_CLASS and the Wayland app_id after the executable
	# (SDL_x11video.c / SDL_waylandvideo.c get_classname) unless this is set. Keep the
	# standard name so the desktop entry's StartupWMClass and taskbar grouping still match.
	export SDL_VIDEO_X11_WMCLASS="${SDL_VIDEO_X11_WMCLASS:-do-not-directly-run-wolfviewer-bin}"
fi
echo "Starting ${VIEWER_BIN}"
# </WolfViewer>

# Run the program.
# Don't quote $LL_WRAPPER because, if empty, it should simply vanish from the
# command line. But DO quote "${ARGS[@]}": preserve separate args as
# individually quoted.
$LL_WRAPPER "${VIEWER_BIN}" "${ARGS[@]}"
LL_RUN_ERR=$?

# Handle any resulting errors
if [ $LL_RUN_ERR -ne 0 ]; then
	# generic error running the binary
	echo '*** Bad shutdown ($LL_RUN_ERR). ***'
fi
