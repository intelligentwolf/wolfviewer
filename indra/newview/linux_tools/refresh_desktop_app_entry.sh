#!/bin/bash

SCRIPTSRC=`readlink -f "$0" || echo "$0"`
RUN_PATH=`dirname "${SCRIPTSRC}" || echo .`

install_prefix=${RUN_PATH}/..

function install_desktop_entry()
{
    local installation_prefix="$1"
    local desktop_entries_dir="$2"

    local desktop_entry="\
[Desktop Entry]\n\
Name=WolfViewer\n\
Comment=Client for accessing 3D virtual worlds\n\
Exec=${installation_prefix}/wolfviewer\n\
Icon=${installation_prefix}/wolfviewer_icon.png\n\
Terminal=false\n\
Type=Application\n\
Categories=Application;Internet;Network;\n\
StartupNotify=true\n\
X-Desktop-File-Install-Version=3.0\n\
StartupWMClass=do-not-directly-run-wolfviewer-bin"

    echo " - Installing menu entries in ${desktop_entries_dir}"
    mkdir -vp "${desktop_entries_dir}"
    echo -e $desktop_entry > "${desktop_entries_dir}/wolfviewer.desktop" || "Failed to install application menu!"

    # Remove legacy Firestorm-named desktop entries that actually point to WolfViewer (never touch a real Firestorm install)
    for legacy in firestorm-viewer.desktop do-not-directly-run-firestorm-bin.desktop; do
        local legacy_path="${desktop_entries_dir}/${legacy}"
        if [ -f "$legacy_path" ] && grep -Eq '(StartupWMClass=do-not-directly-run-wolfviewer-bin|/wolfviewer([[:space:]]|$))' "$legacy_path"; then
            rm -f -- "$legacy_path"
        fi
    done

    command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "${desktop_entries_dir}" >/dev/null 2>&1 || true
}

if [ "$UID" == "0" ]; then
    # system-wide
    install_desktop_entry "$install_prefix" /usr/local/share/applications
else
    # user-specific
    install_desktop_entry "$install_prefix" "$HOME/.local/share/applications"
fi
