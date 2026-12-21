<p align="center">
  <img alt="WolfViewer Logo" src="doc/wolfviewer_icon.png" width="144">
</p>

<h1 align="center">WolfViewer</h1>

<p align="center">
  <strong>The official 3D &amp; VR desktop engine for <a href="https://wolf-grid.com">Wolf Territories Grid</a> — a living, free 3D &amp; VR online virtual world.</strong><br>
  Built by <a href="https://wolf.uk.com">IntelligentWolf Ltd</a> for Windows, macOS, and Linux.
</p>

<p align="center">
  <a href="https://wolf-grid.com/viewers.php"><strong>Download WolfViewer</strong></a> ·
  <a href="https://wolf-grid.com/index.php?f=newuser"><strong>Join Wolf Territories Free</strong></a> ·
  <a href="https://wolf-grid.com/linux.php"><strong>Linux Repositories</strong></a> ·
  <a href="https://wolf-grid.com/blog/"><strong>Release Blog</strong></a> ·
  <a href="https://discord.gg/S3wj882aQH"><strong>Discord</strong></a>
</p>

---

## About WolfViewer

**WolfViewer** is a fast, modern 3D & VR desktop client engineered specifically to bring **[Wolf Territories Grid](https://wolf-grid.com)** to life — from real-world Earth weather, dynamic oceans, and giant `12 × 12` (`3,072 m`) regions to playable 3D multiplayer games, transport networks, and live in-world streaming.

While flagship world systems are exclusive to **Wolf Territories Grid**, WolfViewer also connects seamlessly to other compatible 3D virtual worlds and Second Life.

## Download

Ready-to-run installers for all desktop platforms are available on the official **[Download WolfViewer](https://wolf-grid.com/viewers.php)** page:

- **Windows (64-bit & AVX2)** — Authenticode-signed installers with automatic signed updates
- **macOS (64-bit)** — Ready-to-run `.dmg` bundle
- **Linux (`x86_64` & `AVX2`)** — Portable `.tar.xz` bundle plus signed native **`apt`**, **`dnf` / `zypper` (`rpm`)**, and **`pacman`** package repositories at **[wolf-grid.com/linux.php](https://wolf-grid.com/linux.php)**

WolfViewer includes a built-in cryptographically signed updater so new releases arrive automatically.

## Flagship Features on Wolf Territories Grid

- **Live Planetary & Orbital 3D World Map** — Spin the 3D globe with real-time terrain hillshade, shallow coastal bathymetry, live weather fronts and hurricanes, moving trains, airports, elevated orbital space stations, and glowing wormhole corridors — double-click any destination to jump straight there.
- **Live Earth Weather & Settling Snow** — Real-time regional weather, rain puddles, aurora skies, mountain snow-lines, and roof-sheltered settling snow that persists across teleports and relogs.
- **Dynamic Oceans, Ships & Kraken Encounters** — Physically driven ocean waves, breaking shoreline surf, undersea marine life, sailing & naval vessels, and open-water Kraken encounters.
- **Railways, Aviation, Space & Route Builders** — Drivable trains, aircraft, orbital spaceflight, and interactive in-world route tools for **Roads, Bridges, Mountain Tunnels, and luminous elevated Space Roads** across full `12 × 12` regions.
- **12 Playable 3D Arcade & Parlour Games** — Jump straight into 12 playable 3D multiplayer games in-world, alongside the **Wolf Coins** virtual economy and resident services.
- **Modern PBR Graphics, VR & WolfDJ Audio** — Physically Based Rendering (PBR) materials and terrain, smooth long-range rendering across large regions, VR headset support, spatial voice chat, and **WolfDJ** live music & voice streaming.

## Get Started & Support

- **[Create a Free Wolf Territories Account](https://wolf-grid.com/index.php?f=newuser)** — Pick your avatar and step straight in-world
- **[Resident Testimonials](https://wolf-grid.com/testimonials)** — See what residents are building and experiencing
- **[Help & FAQ](https://wolf-grid.com/blog/faq.php)** — Press `F1` inside WolfViewer at any time
- **[Voice Setup & FAQ](https://wolf-grid.com/index.php?f=voicefaq)** — Spatial voice and streaming help
- **[Scripting Reference](https://wolf-grid.com/index.php?f=lsl)** — In-world scripting functions and Wolf extensions
- **[Wolf Territories Discord](https://discord.gg/S3wj882aQH)** — Live help and community chat
- **[Release Notes](https://github.com/intelligentwolf/wolfviewer/releases)** & **[Issue Tracker](https://github.com/intelligentwolf/wolfviewer/issues)** — Version history, bug reports, and feature requests

## Copyright, Proprietary WolfCore & DMCA Enforcement

Only the upstream Second Life / Firestorm derived host viewer code in this repository (and thin LGPL-2.1 host integration bridges under `indra/`) is open-source software released under the **[GNU Lesser General Public License, version 2.1](LICENSE)**. The C ABI interface header `indra/llrender/vk/wolfcore_api.h` is dual-licensed under MIT or LGPL-2.1 so open-source builds compile cleanly without proprietary binaries.

The following components are **proprietary, closed-source works owned exclusively by [IntelligentWolf Ltd](https://wolf.uk.com) — Copyright © 2026 IntelligentWolf Ltd, All Rights Reserved**, and are **not** licensed under LGPL-2.1:

- **`WolfCore`** (`libwolfcore.so`, `wolfcore.dll`, `libwolfcore.dylib`) — native Vulkan RHI, protected shader vault, 12 arcade & parlour game engines, ocean/surf physics solvers, Planetary 3D Relief, Bathymetry, Weather Front & Orbital Space Map Engine, Smart Terraforming & Terrain Cap Batching Engine, Roads, Bridges, Mountain Tunnels & Elevated Space Roads Generator Engine, House & Building Floor Plan Studio v2 Architectural Engine & Starter Templates, Railway Track & Cable Car / Ski Lift Transit Route Solvers, and Procedural World Mesh, Ribbon Stream & Pond Water, 3D Woodland/Tree, Wildflower/Grass & Modular Orbital Starbase / Space Engines.
- **`WolfStorm`** web client and backend modules.
- **Wolf Territories Grid** online APIs, live planetary map telemetry feeds, and databases hosted on `wolf-grid.com`, `wolfterritories.org`, and `wolfstorm.app`.
- **IntelligentWolf, WolfViewer, WolfStorm, and Wolf Territories** trademarks, logos, and standalone original artwork (`doc/wolfviewer_icon.png`, `skins/default/textures/wolfmap/*`, installer/splash art).

> [!CAUTION]
> **DMCA Takedown & Copyright Enforcement Warning:** IntelligentWolf Ltd actively monitors third-party viewers, forks, and repositories. Any unauthorised copying, extraction, redistribution, bundling, linking, porting, translation (manual or automated/AI-assisted), decompilation, or use of **anything** in `WolfCore` without prior written permission from IntelligentWolf Ltd **will immediately result in formal DMCA takedown notices (17 U.S.C. § 512)**, **UK Copyright, Designs and Patents Act 1988** enforcement notices, repository and hosting takedowns, and civil legal action.

See **[COPYRIGHT.md](COPYRIGHT.md)** and **[NOTICE.md](NOTICE.md)** for full terms.
