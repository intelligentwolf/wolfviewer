/**
 * @file wolfterrainmeshexport.cpp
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

#include "llviewerprecompiledheaders.h"
#include "wolfterrainmeshexport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <vector>

#include <boost/json.hpp>

#include "llagent.h"
#include "llfilepicker.h"
#include "llnotificationsutil.h"
#include "llsurface.h"
#include "llsurfacepatch.h"
#include "llviewernetwork.h"
#include "llviewerregion.h"
#include "llviewermenufile.h"
#include "stringize.h"

namespace
{
    void alert_msg(const std::string& msg)
    {
        LLNotificationsUtil::add("GenericAlertOK", LLSD().with("MESSAGE", msg));
    }

    std::string sanitize_filename(const std::string& name)
    {
        std::string out;
        out.reserve(name.size());
        for (unsigned char c : name)
        {
            if (std::isalnum(c) || c == '-' || c == '_') out.push_back(static_cast<char>(c));
            else if (c == ' ') out.push_back('_');
        }
        if (out.empty()) out = "region";
        return out;
    }

    std::string lower_ext(const std::string& path)
    {
        const size_t dot = path.find_last_of('.');
        const size_t slash = path.find_last_of("/\\");
        if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
        std::string ext = path.substr(dot);
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return ext;
    }

    void append_u32_le(std::vector<uint8_t>& buf, uint32_t v)
    {
        buf.push_back(static_cast<uint8_t>(v & 0xff));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
        buf.push_back(static_cast<uint8_t>((v >> 16) & 0xff));
        buf.push_back(static_cast<uint8_t>((v >> 24) & 0xff));
    }

    void append_f32_le(std::vector<uint8_t>& buf, float v)
    {
        uint32_t u = 0;
        std::memcpy(&u, &v, sizeof(u));
        append_u32_le(buf, u);
    }

    struct TerrainGridData
    {
        std::string mRegionName;
        float mWidthM = 256.f;
        int mCells = 256;          // segments per edge
        int mVertsPerEdge = 257;   // mCells + 1
        size_t mMissingPatches = 0;
        std::vector<float> mHeights; // row-major [iy * vpe + ix], X = East, Y = North
        std::vector<float> mNormZup; // 3 * vpe * vpe (nx, ny, nz) in Z-up region space
    };

    bool sample_region_terrain(LLViewerRegion* region, TerrainGridData& out)
    {
        if (!region) return false;
        const LLSurface& land = region->getLand();
        const float width_m = llmax(1.f, region->getWidth());
        const float native_step = llmax(0.5f, land.getMetersPerGrid());
        // Cap at 1024 segments per edge so huge 2048m/4096m regions stay fast and Blender-friendly,
        // while standard 256m..1024m regions export at their exact 1 m native grid resolution.
        const int cells = llclamp(static_cast<int>(llround(width_m / llmax(native_step, width_m / 1024.f))), 1, 1024);
        const int vpe = cells + 1;
        const float step_m = width_m / static_cast<float>(cells);
        const float fallback_z = std::isfinite(region->getWaterHeight()) ? region->getWaterHeight() : 20.f;

        out.mRegionName = region->getName();
        out.mWidthM = width_m;
        out.mCells = cells;
        out.mVertsPerEdge = vpe;
        out.mMissingPatches = 0;
        out.mHeights.assign(static_cast<size_t>(vpe) * vpe, fallback_z);
        out.mNormZup.assign(static_cast<size_t>(vpe) * vpe * 3, 0.f);

        const bool check_patches = land.getPatchesPerEdge() > 0;
        for (int iy = 0; iy < vpe; ++iy)
        {
            const float ry = llmin(width_m - 0.001f, static_cast<float>(iy) * step_m);
            for (int ix = 0; ix < vpe; ++ix)
            {
                const float rx = llmin(width_m - 0.001f, static_cast<float>(ix) * step_m);
                const size_t idx = static_cast<size_t>(iy) * vpe + ix;
                if (check_patches)
                {
                    const LLSurfacePatch* patch = land.resolvePatchRegion(LLVector3(rx, ry, 0.f));
                    if (!patch || !patch->getHasReceivedData())
                    {
                        ++out.mMissingPatches;
                        out.mHeights[idx] = fallback_z;
                        continue;
                    }
                }
                const float h = land.resolveHeightRegion(rx, ry);
                out.mHeights[idx] = std::isfinite(h) ? h : fallback_z;
            }
        }

        // Smooth central-difference normals in region Z-up coordinates.
        for (int iy = 0; iy < vpe; ++iy)
        {
            const int iy0 = llmax(0, iy - 1);
            const int iy1 = llmin(vpe - 1, iy + 1);
            const float dy = static_cast<float>(iy1 - iy0) * step_m;
            for (int ix = 0; ix < vpe; ++ix)
            {
                const int ix0 = llmax(0, ix - 1);
                const int ix1 = llmin(vpe - 1, ix + 1);
                const float dx = static_cast<float>(ix1 - ix0) * step_m;

                const float hl = out.mHeights[static_cast<size_t>(iy) * vpe + ix0];
                const float hr = out.mHeights[static_cast<size_t>(iy) * vpe + ix1];
                const float hd = out.mHeights[static_cast<size_t>(iy0) * vpe + ix];
                const float hu = out.mHeights[static_cast<size_t>(iy1) * vpe + ix];

                float nx = (dx > 1e-6f) ? ((hl - hr) / dx) : 0.f;
                float ny = (dy > 1e-6f) ? ((hd - hu) / dy) : 0.f;
                float nz = 1.f;
                const float inv_len = 1.f / sqrtf(nx * nx + ny * ny + nz * nz);
                const size_t ni = (static_cast<size_t>(iy) * vpe + ix) * 3;
                out.mNormZup[ni + 0] = nx * inv_len;
                out.mNormZup[ni + 1] = ny * inv_len;
                out.mNormZup[ni + 2] = nz * inv_len;
            }
        }

        return true;
    }

    bool write_obj(const TerrainGridData& g, const std::string& filepath, std::string& out_error)
    {
        std::ofstream f(filepath, std::ios::binary | std::ios::trunc);
        if (!f.is_open())
        {
            out_error = "Could not open file for writing: " + filepath;
            return false;
        }

        const int vpe = g.mVertsPerEdge;
        const int cells = g.mCells;
        const float step_m = g.mWidthM / static_cast<float>(cells);
        const float inv_cells = 1.f / static_cast<float>(cells);

        f << "# Exported by WolfViewer (1 unit = 1 metre, Z-up, +X East, +Y North)\n";
        f << "# Region: " << g.mRegionName << " (" << g.mWidthM << " m x " << g.mWidthM << " m, "
          << vpe << "x" << vpe << " grid)\n";
        f << "o " << sanitize_filename(g.mRegionName) << "_terrain\n";

        std::string line;
        line.reserve(128);
        char buf[128];

        for (int iy = 0; iy < vpe; ++iy)
        {
            const float y = static_cast<float>(iy) * step_m;
            for (int ix = 0; ix < vpe; ++ix)
            {
                const float x = static_cast<float>(ix) * step_m;
                const float z = g.mHeights[static_cast<size_t>(iy) * vpe + ix];
                const int n = snprintf(buf, sizeof(buf), "v %.3f %.3f %.3f\n", x, y, z);
                if (n > 0) f.write(buf, n);
            }
        }
        for (int iy = 0; iy < vpe; ++iy)
        {
            const float v = static_cast<float>(iy) * inv_cells;
            for (int ix = 0; ix < vpe; ++ix)
            {
                const float u = static_cast<float>(ix) * inv_cells;
                const int n = snprintf(buf, sizeof(buf), "vt %.5f %.5f\n", u, v);
                if (n > 0) f.write(buf, n);
            }
        }
        for (int iy = 0; iy < vpe; ++iy)
        {
            for (int ix = 0; ix < vpe; ++ix)
            {
                const size_t ni = (static_cast<size_t>(iy) * vpe + ix) * 3;
                const int n = snprintf(buf, sizeof(buf), "vn %.4f %.4f %.4f\n",
                                       g.mNormZup[ni + 0], g.mNormZup[ni + 1], g.mNormZup[ni + 2]);
                if (n > 0) f.write(buf, n);
            }
        }

        // CCW faces with +Z upward normal: (i00, i10, i11) and (i00, i11, i01).
        for (int iy = 0; iy < cells; ++iy)
        {
            for (int ix = 0; ix < cells; ++ix)
            {
                const uint32_t i00 = static_cast<uint32_t>(iy * vpe + ix + 1);
                const uint32_t i10 = i00 + 1;
                const uint32_t i01 = static_cast<uint32_t>((iy + 1) * vpe + ix + 1);
                const uint32_t i11 = i01 + 1;
                const int n = snprintf(buf, sizeof(buf),
                                       "f %u/%u/%u %u/%u/%u %u/%u/%u\n"
                                       "f %u/%u/%u %u/%u/%u %u/%u/%u\n",
                                       i00, i00, i00, i10, i10, i10, i11, i11, i11,
                                       i00, i00, i00, i11, i11, i11, i01, i01, i01);
                if (n > 0) f.write(buf, n);
            }
        }

        f.flush();
        if (!f.good())
        {
            out_error = "Write failed while saving: " + filepath;
            return false;
        }
        return true;
    }

    bool write_glb(const TerrainGridData& g, const std::string& filepath, std::string& out_error)
    {
        const int vpe = g.mVertsPerEdge;
        const int cells = g.mCells;
        const float step_m = g.mWidthM / static_cast<float>(cells);
        const float inv_cells = 1.f / static_cast<float>(cells);
        const size_t vert_count = static_cast<size_t>(vpe) * vpe;
        const size_t idx_count = static_cast<size_t>(cells) * cells * 6;

        std::vector<uint8_t> bin;
        bin.reserve(vert_count * (12 + 12 + 8) + idx_count * 4 + 16);

        // glTF 2.0 right-handed Y-up: X = east, Y = height, Z = -north.
        // Verified CCW winding for +Y normal: (i00, i10, i11) and (i00, i11, i01).
        const uint32_t pos_off = static_cast<uint32_t>(bin.size());
        float min_x = 1e30f, min_y = 1e30f, min_z = 1e30f;
        float max_x = -1e30f, max_y = -1e30f, max_z = -1e30f;
        for (int iy = 0; iy < vpe; ++iy)
        {
            const float gz = -static_cast<float>(iy) * step_m;
            for (int ix = 0; ix < vpe; ++ix)
            {
                const float gx = static_cast<float>(ix) * step_m;
                const float gy = g.mHeights[static_cast<size_t>(iy) * vpe + ix];
                min_x = llmin(min_x, gx); max_x = llmax(max_x, gx);
                min_y = llmin(min_y, gy); max_y = llmax(max_y, gy);
                min_z = llmin(min_z, gz); max_z = llmax(max_z, gz);
                append_f32_le(bin, gx);
                append_f32_le(bin, gy);
                append_f32_le(bin, gz);
            }
        }
        const uint32_t pos_len = static_cast<uint32_t>(bin.size()) - pos_off;

        const uint32_t norm_off = static_cast<uint32_t>(bin.size());
        for (size_t i = 0; i < vert_count; ++i)
        {
            const float nx = g.mNormZup[i * 3 + 0];
            const float ny = g.mNormZup[i * 3 + 1];
            const float nz = g.mNormZup[i * 3 + 2];
            append_f32_le(bin, nx);
            append_f32_le(bin, nz);
            append_f32_le(bin, -ny);
        }
        const uint32_t norm_len = static_cast<uint32_t>(bin.size()) - norm_off;

        const uint32_t uv_off = static_cast<uint32_t>(bin.size());
        for (int iy = 0; iy < vpe; ++iy)
        {
            // glTF V=0 is top; flip V so standard image editors align north at top.
            const float v = 1.f - static_cast<float>(iy) * inv_cells;
            for (int ix = 0; ix < vpe; ++ix)
            {
                const float u = static_cast<float>(ix) * inv_cells;
                append_f32_le(bin, u);
                append_f32_le(bin, v);
            }
        }
        const uint32_t uv_len = static_cast<uint32_t>(bin.size()) - uv_off;

        const uint32_t idx_off = static_cast<uint32_t>(bin.size());
        for (int iy = 0; iy < cells; ++iy)
        {
            for (int ix = 0; ix < cells; ++ix)
            {
                const uint32_t i00 = static_cast<uint32_t>(iy * vpe + ix);
                const uint32_t i10 = i00 + 1;
                const uint32_t i01 = static_cast<uint32_t>((iy + 1) * vpe + ix);
                const uint32_t i11 = i01 + 1;
                append_u32_le(bin, i00);
                append_u32_le(bin, i10);
                append_u32_le(bin, i11);
                append_u32_le(bin, i00);
                append_u32_le(bin, i11);
                append_u32_le(bin, i01);
            }
        }
        const uint32_t idx_len = static_cast<uint32_t>(bin.size()) - idx_off;
        while ((bin.size() & 3u) != 0u) bin.push_back(0u);

        boost::json::object gltf;
        gltf["asset"] = {
            { "version", "2.0" },
            { "generator", "WolfViewer Terrain Mesh Exporter" }
        };
        gltf["scene"] = 0;
        gltf["scenes"] = boost::json::array {
            boost::json::object { { "nodes", boost::json::array { 0 } } }
        };
        const std::string mesh_name = sanitize_filename(g.mRegionName) + "_terrain";
        gltf["nodes"] = boost::json::array {
            boost::json::object { { "name", mesh_name }, { "mesh", 0 } }
        };
        gltf["materials"] = boost::json::array {
            boost::json::object {
                { "name", "Terrain" },
                { "doubleSided", true },
                { "pbrMetallicRoughness", boost::json::object {
                    { "baseColorFactor", boost::json::array { 0.72, 0.70, 0.66, 1.0 } },
                    { "metallicFactor", 0.0 },
                    { "roughnessFactor", 0.88 }
                }}
            }
        };
        gltf["meshes"] = boost::json::array {
            boost::json::object {
                { "name", mesh_name },
                { "primitives", boost::json::array {
                    boost::json::object {
                        { "attributes", boost::json::object {
                            { "POSITION", 0 },
                            { "NORMAL", 1 },
                            { "TEXCOORD_0", 2 }
                        }},
                        { "indices", 3 },
                        { "material", 0 }
                    }
                }}
            }
        };
        gltf["accessors"] = boost::json::array {
            boost::json::object {
                { "bufferView", 0 }, { "componentType", 5126 }, { "count", static_cast<uint64_t>(vert_count) }, { "type", "VEC3" },
                { "min", boost::json::array { min_x, min_y, min_z } },
                { "max", boost::json::array { max_x, max_y, max_z } }
            },
            boost::json::object {
                { "bufferView", 1 }, { "componentType", 5126 }, { "count", static_cast<uint64_t>(vert_count) }, { "type", "VEC3" }
            },
            boost::json::object {
                { "bufferView", 2 }, { "componentType", 5126 }, { "count", static_cast<uint64_t>(vert_count) }, { "type", "VEC2" }
            },
            boost::json::object {
                { "bufferView", 3 }, { "componentType", 5125 }, { "count", static_cast<uint64_t>(idx_count) }, { "type", "SCALAR" }
            }
        };
        gltf["bufferViews"] = boost::json::array {
            boost::json::object { { "buffer", 0 }, { "byteOffset", pos_off },  { "byteLength", pos_len },  { "target", 34962 } },
            boost::json::object { { "buffer", 0 }, { "byteOffset", norm_off }, { "byteLength", norm_len }, { "target", 34962 } },
            boost::json::object { { "buffer", 0 }, { "byteOffset", uv_off },   { "byteLength", uv_len },   { "target", 34962 } },
            boost::json::object { { "buffer", 0 }, { "byteOffset", idx_off },  { "byteLength", idx_len },  { "target", 34963 } }
        };
        gltf["buffers"] = boost::json::array {
            boost::json::object { { "byteLength", static_cast<uint64_t>(bin.size()) } }
        };

        std::string json = boost::json::serialize(gltf);
        while ((json.size() & 3u) != 0u) json.push_back(' ');

        const uint32_t total_len = static_cast<uint32_t>(12 + 8 + json.size() + 8 + bin.size());
        std::vector<uint8_t> header;
        header.reserve(20);
        append_u32_le(header, 0x46546C67u); // "glTF"
        append_u32_le(header, 2u);
        append_u32_le(header, total_len);
        append_u32_le(header, static_cast<uint32_t>(json.size()));
        append_u32_le(header, 0x4E4F534Au); // "JSON"

        std::vector<uint8_t> bin_hdr;
        bin_hdr.reserve(8);
        append_u32_le(bin_hdr, static_cast<uint32_t>(bin.size()));
        append_u32_le(bin_hdr, 0x004E4942u); // "BIN\0"

        std::ofstream f(filepath, std::ios::binary | std::ios::trunc);
        if (!f.is_open())
        {
            out_error = "Could not open file for writing: " + filepath;
            return false;
        }
        f.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        f.write(json.data(), static_cast<std::streamsize>(json.size()));
        f.write(reinterpret_cast<const char*>(bin_hdr.data()), static_cast<std::streamsize>(bin_hdr.size()));
        f.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
        f.flush();
        if (!f.good())
        {
            out_error = "Write failed while saving: " + filepath;
            return false;
        }
        return true;
    }

    void on_mesh_file_picked(const std::vector<std::string>& filenames)
    {
        if (filenames.empty() || filenames[0].empty()) return;
        LLViewerRegion* region = gAgent.getRegion();
        if (!region)
        {
            alert_msg("Cannot export terrain mesh: not currently in a region.");
            return;
        }
        std::string msg;
        WolfTerrainMeshExport::exportRegionToFile(region, filenames[0], msg);
        alert_msg(msg);
    }
}

bool WolfTerrainMeshExport::canExportCurrentRegion()
{
    LLViewerRegion* region = gAgent.getRegion();
    if (!region) return false;
    return gAgent.isGodlike() || region->canManageEstate();
}

void WolfTerrainMeshExport::promptAndExportCurrentRegion()
{
    LLViewerRegion* region = gAgent.getRegion();
    if (!region)
    {
        alert_msg("Cannot export terrain mesh: not currently in a region.");
        return;
    }
    if (!canExportCurrentRegion())
    {
        alert_msg("Only the region owner or an estate manager can export this region's terrain mesh.");
        return;
    }
    const std::string suggested = sanitize_filename(region->getName()) + "_terrain.glb";
    LLFilePickerReplyThread::startPicker(boost::bind(&on_mesh_file_picked, _1),
                                         LLFilePicker::FFSAVE_WOLF_TERRAIN_MESH,
                                         suggested);
}

bool WolfTerrainMeshExport::exportRegionToFile(LLViewerRegion* region, const std::string& raw_path, std::string& out_message)
{
    if (!region)
    {
        out_message = "Cannot export terrain mesh: no active region.";
        return false;
    }
    std::string path = raw_path;
    std::string ext = lower_ext(path);
    if (ext != ".glb" && ext != ".obj")
    {
        path += ".glb";
        ext = ".glb";
    }

    TerrainGridData grid;
    if (!sample_region_terrain(region, grid))
    {
        out_message = "Failed to sample region terrain heightmap.";
        return false;
    }

    std::string err;
    const bool ok = (ext == ".obj") ? write_obj(grid, path, err) : write_glb(grid, path, err);
    if (!ok)
    {
        out_message = "Could not export terrain mesh: " + err;
        LL_WARNS("WolfTerrainMeshExport") << out_message << LL_ENDL;
        return false;
    }

    const size_t verts = static_cast<size_t>(grid.mVertsPerEdge) * grid.mVertsPerEdge;
    const size_t tris = static_cast<size_t>(grid.mCells) * grid.mCells * 2;
    std::ostringstream oss;
    oss << "Exported terrain mesh for " << grid.mRegionName << ":\n"
        << path << "\n"
        << grid.mVertsPerEdge << " × " << grid.mVertsPerEdge << " grid ("
        << verts << " vertices, " << tris << " triangles, 1:1 metre scale).";
    if (grid.mMissingPatches > 0)
    {
        oss << "\nNote: " << grid.mMissingPatches
            << " grid samples belonged to terrain patches not yet loaded and used water height.";
    }
    out_message = oss.str();
    LL_INFOS("WolfTerrainMeshExport") << out_message << LL_ENDL;
    return true;
}
