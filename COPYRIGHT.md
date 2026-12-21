# Copyright & Licence Boundary — WolfViewer & Wolf Territories Grid

Copyright © 2026 **IntelligentWolf Ltd**. All rights reserved except where expressly stated otherwise below.

WolfViewer connects to **[Wolf Territories Grid](https://wolf-grid.com)** — a living, free 3D & VR online virtual world — as well as compatible 3D virtual worlds and Second Life.

This document defines the exact legal boundary between the open-source host viewer base and IntelligentWolf Ltd's proprietary software, online services, trademarks, and standalone creative works.

---

## 1. Open-Source Host Viewer Code (GNU LGPL v2.1 Only)

Only the upstream Second Life / Firestorm derived viewer source code inside this repository (including files under `indra/` that link statically into the host viewer executable and thin LGPL-2.1 host integration bridges) is licensed under the **[GNU Lesser General Public License, version 2.1 only](LICENSE)**.

The C ABI interface header `indra/llrender/vk/wolfcore_api.h` is dual-licensed under the MIT License or GNU LGPL v2.1 so that open-source builds of the host viewer compile and run cleanly without requiring proprietary `WolfCore` binaries.

Third-party libraries bundled or referenced by the host viewer remain under their respective licences (see `licenses.txt` / Help → About WolfViewer → Licenses).

---

## 2. Proprietary Closed-Source Software — `WolfCore` & `WolfStorm` (All Rights Reserved)

The following software components are **proprietary, closed-source works** owned exclusively by **IntelligentWolf Ltd**, Copyright © 2026 IntelligentWolf Ltd, **All Rights Reserved**. They are **not** licensed under the GNU LGPL v2.1 or any other open-source licence:

- **`WolfCore`** (`libwolfcore.so`, `wolfcore.dll`, `libwolfcore.dylib`): dynamically loaded runtime library containing zero Linden Lab or Firestorm source code, including:
  - the native Vulkan rendering backend (RHI) and SPIR-V shader mirror;
  - the protected Wolf shader vault;
  - the 12 arcade and parlour game engines and audio synthesisers;
  - the dynamic ocean, surf, eikonal, and waterline clearance physics solvers;
  - the Planetary 3D Relief, Coastal Bathymetry, Live Weather Front, and Orbital Space Map Engine;
  - the Smart Terraforming & Terrain Cap Batching Engine;
  - the Roads, Bridges, Mountain Tunnels & Elevated Space Roads Generator Engine;
  - the House & Building Floor Plan Studio v2 Architectural Engine & Starter Templates;
  - the Railway Track & Cable Car / Ski Lift Transit Route Solvers; and
  - the Procedural World Mesh, Ribbon Stream & Pond Water, 3D Woodland/Tree, Wildflower/Grass & Modular Orbital Starbase / Space Engines.
- **`WolfStorm`**: the browser-based 3D & VR client for Wolf Territories Grid and its server-side modules.

Binary inclusion of `WolfCore` in official WolfViewer installers grants the end user a limited, non-exclusive, non-transferable, revocable licence solely to run `WolfCore` unmodified as part of an official WolfViewer distribution. Copying, extracting, redistributing, bundling into third-party viewers, linking against, modifying, porting, translating (by human or automated/AI means), decompiling, or reverse engineering `WolfCore` — except to the minimum extent mandatorily permitted by applicable law for debugging modifications to the LGPL-2.1 host viewer itself — is strictly prohibited without prior written permission from IntelligentWolf Ltd.

> [!CAUTION]
> **DMCA Takedown & Copyright Enforcement Notice:** Anyone who copies, extracts, redistributes, bundles, links against, ports, translates (manually or using AI/automated tools), decompiles, or uses **anything** in `WolfCore` without written permission from IntelligentWolf Ltd **will immediately receive formal DMCA takedown notices (17 U.S.C. § 512)** and **UK Copyright, Designs and Patents Act 1988** enforcement action.

### DMCA Takedown & Copyright Enforcement Warning

IntelligentWolf Ltd actively monitors third-party viewers, forks, and repositories. Any person, project, or organisation that copies, extracts, redistributes, bundles, links against, ports, translates (manually or via automated/AI tools), decompiles, or uses anything in `WolfCore` without prior written permission from IntelligentWolf Ltd will be met with immediate formal **DMCA takedown notices (17 U.S.C. § 512)**, **UK Copyright, Designs and Patents Act 1988** enforcement notices, repository and hosting platform takedowns, and civil legal claims.

---

## 3. Proprietary Online Services & Live Telemetry Feeds (All Rights Reserved)

All **Wolf Territories Grid** server software, databases, APIs, and live telemetry feeds hosted on `wolf-grid.com`, `wolfterritories.org`, and `wolfstorm.app` — including but not limited to:

- live planetary map telemetry (`map_live.php`), map extent (`map_extent.php`), and map image overlay (`map_overlays.php`) endpoints;
- live weather, storm, hurricane, aurora, railway, aviation, and orbital space sector feeds;
- region builder, economy, authentication, and companion services —

are **Copyright © 2026 IntelligentWolf Ltd. All Rights Reserved** and are operated solely for access by official WolfViewer and WolfStorm clients and authorised residents. Unauthorised scraping, hotlinking, mirroring, proxying, cloning, or consumption by competing third-party viewers or services is strictly prohibited.

---

## 4. Trademarks, Branding & Standalone Original Artwork (All Rights Reserved)

The names, marks, and logos **"IntelligentWolf"**, **"WolfViewer"**, **"WolfStorm"**, **"Wolf Territories"**, and **"Wolf Territories Grid"**, as well as standalone original IntelligentWolf creative works — including but not limited to:

- `doc/wolfviewer_icon.png` and installer/splash branding artwork;
- standalone Wolf map artwork and water animation frames (`skins/default/textures/wolfmap/*`);
- custom IntelligentWolf audio, visual, and promotional media —

are proprietary works and trademarks of **IntelligentWolf Ltd** and are **not** released under the GNU LGPL v2.1. They are provided solely for unmodified display within official WolfViewer distributions connecting to Wolf Territories Grid and may not be extracted, rebranded, ported, or redistributed in competing viewers or products without written consent.

---

## 5. Third-Party Open & CC0 Assets

Certain standalone environment assets (such as 3D foliage/grass/tree meshes, textures, and weather reference data) are sourced under permissive third-party licences including **CC0 (Poly Haven, ambientCG)** and **CC BY 4.0 / NLOD 2.0 (MET Norway)**. Individual attributions and source links are preserved in each asset directory's `SOURCES.md` file.

---

## Enquiries & Licensing

For commercial licensing, permissions, or infringement reports, contact **IntelligentWolf Ltd** at https://wolf.uk.com.
