/**
 * @file wolfterrainmeshexport.h
 * @brief WolfViewer: export a region's terrain heightmap as a 3D mesh (.glb binary glTF 2.0 or .obj).
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer — Wolf Territories Grid
 * Copyright (C) 2026 IntelligentWolf Ltd.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#ifndef WOLF_TERRAINMESHEXPORT_H
#define WOLF_TERRAINMESHEXPORT_H

#include <string>

class LLViewerRegion;

namespace WolfTerrainMeshExport
{
    /** True when the current agent may export the active region's terrain mesh. */
    bool canExportCurrentRegion();

    /** Open a Save dialog (.glb / .obj) for the active region's terrain and export on confirmation. */
    void promptAndExportCurrentRegion();

    /** Export `region`'s heightmap directly to `filepath` (.glb or .obj by extension). */
    bool exportRegionToFile(LLViewerRegion* region, const std::string& filepath, std::string& out_message);
}

#endif // WOLF_TERRAINMESHEXPORT_H
