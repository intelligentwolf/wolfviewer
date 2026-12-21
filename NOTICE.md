WolfViewer — Copyright & Intellectual Property Notice
Copyright (C) 2026 IntelligentWolf Ltd. All rights reserved.

ONLY the upstream Second Life / Firestorm derived host viewer code in this
repository (and thin LGPL-2.1 host integration bridges under indra/) is released
under the GNU Lesser General Public License, version 2.1 only (see LICENSE).
The C ABI header indra/llrender/vk/wolfcore_api.h is dual-licensed under MIT
or LGPL-2.1 so open-source builds compile cleanly without proprietary binaries.

The following components are PROPRIETARY to IntelligentWolf Ltd (All Rights
Reserved) and are NOT open source:
  - WolfCore (libwolfcore.so / wolfcore.dll / libwolfcore.dylib): native
    Vulkan RHI, protected shader vault, 12 game engines, ocean/surf physics
    solvers, and the Planetary 3D Relief, Bathymetry, Weather Front & Orbital
    Space Map Engine.
  - WolfStorm web client and backend modules.
  - Wolf Territories Grid online APIs, live map telemetry feeds
    (map_live.php, map_extent.php, map_overlays.php), and databases hosted on
    wolf-grid.com, wolfterritories.org, and wolfstorm.app.
  - IntelligentWolf, WolfViewer, WolfStorm, and Wolf Territories trademarks,
    logos, and standalone original artwork (doc/wolfviewer_icon.png,
    skins/default/textures/wolfmap/*, installer/splash art).

Binary inclusion of WolfCore in official WolfViewer installers grants only a
limited runtime licence for unmodified use within official WolfViewer builds.
Extracting, redistributing, rebranding, porting, translating (by human or AI),
or bundling WolfCore, proprietary artwork, or live Wolf Territories telemetry
feeds into competing third-party software is strictly prohibited.

See COPYRIGHT.md (COPYRIGHT.txt in binary packages) for full terms and
third-party asset attributions (Poly Haven, ambientCG, MET Norway).
Contact: https://wolf.uk.com
