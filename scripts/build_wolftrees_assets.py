#!/usr/bin/env python3
"""
Build CC0 1.0 Poly Haven 3D painted tree assets (WTR1 binary meshes with watertight LOD0 &
Blender-decimated LOD1, 3 seamless tileable TAM_WRAP bark diffuse+normal pairs, and a
2048x2048 4x4 RGBA cutout foliage & blossom atlas with RGB dilation) for WolfViewer & WolfStorm.

All source assets are CC0 1.0 Universal (Public Domain) from polyhaven.com.
"""

import json
import math
import struct
import subprocess
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parent.parent
WORK_ROOT = Path("/home/paulc/NetBeansProjects/firestorm/region-terrain-work")
PH_CACHE = Path("/home/paulc/polyhaven-cache")

OUT_DIRS = [
    REPO_ROOT / "indra" / "newview" / "app_settings" / "wolftrees",
    Path("/home/paulc/NetBeansProjects/firestorm/wolfstorm/assets/trees"),
]

# 3 seamless tileable 512x512 bark texture pairs (bark_id 0, 1, 2).
# Broadleaf uses jacaranda_tree_branches (seamless seam_dx=3.9/dy=2.8) rather than trunk UV-island bake (19.2/22.9).
BARKS = [
    ("bark_broad", PH_CACHE / "jacaranda_tree" / "textures" / "jacaranda_tree_branches_diff_1k.jpg",
                   PH_CACHE / "jacaranda_tree" / "textures" / "jacaranda_tree_branches_nor_gl_1k.jpg"),
    ("bark_pine",  PH_CACHE / "pine_tree_01" / "textures" / "pine_tree_01_bark_diff_1k.jpg",
                   PH_CACHE / "pine_tree_01" / "textures" / "pine_tree_01_bark_nor_gl_1k.jpg"),
    ("bark_fir",   PH_CACHE / "fir_tree_01" / "textures" / "fir_tree_01_bark_diff_1k.jpg",
                   PH_CACHE / "fir_tree_01" / "textures" / "fir_tree_01_bark_nor_gl_1k.jpg"),
]

IW_RT = WORK_ROOT / "iw-campus" / "out" / "realtrees"
HM_RT = WORK_ROOT / "hollowmere" / "out" / "realtrees"

LEAF_CELL = 512
BLENDER_BIN = "/usr/bin/blender"


def dilate_rgb(rgb: np.ndarray, alpha: np.ndarray, fallback_rgb: tuple, passes: int = 12) -> np.ndarray:
    """Propagate opaque leaf RGB outward into transparent texels to eliminate dark mipmap fringes."""
    out = rgb.copy()
    mask = alpha > 210
    if not mask.any():
        mask = alpha > 96
    h, w, _ = out.shape
    for _ in range(passes):
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            sy = slice(max(0, dy), h + min(0, dy))
            sx = slice(max(0, dx), w + min(0, dx))
            ty = slice(max(0, -dy), h + min(0, -dy))
            tx = slice(max(0, -dx), w + min(0, -dx))
            fill = (~mask[ty, tx]) & mask[sy, sx]
            out[ty, tx][fill] = out[sy, sx][fill]
            mask[ty, tx] |= fill
    out[~mask] = np.array(fallback_rgb, dtype=np.uint8)
    return out


def recolor_leaves(rgb: np.ndarray, alpha: np.ndarray, mode: str) -> np.ndarray:
    """Shift verified CC0 leaf photographs into crisp summer, sakura blossom, or autumn palettes."""
    f = rgb.astype(np.float32)
    lum = 0.299 * f[:, :, 0] + 0.587 * f[:, :, 1] + 0.114 * f[:, :, 2]
    if mode == "summer_broad":
        out = np.power(np.clip(f / 255.0, 0.0, 1.0), 0.78) * np.array([0.88 * 255.0, 1.08 * 255.0, 0.72 * 255.0])
    elif mode == "summer_conifer":
        out = np.power(np.clip(f / 255.0, 0.0, 1.0), 0.80) * np.array([0.82 * 255.0, 1.04 * 255.0, 0.80 * 255.0])
    elif mode == "sakura_pink":
        t = np.clip(lum / 170.0, 0.2, 1.2)
        out = np.stack([205.0 * t + 38.0, 118.0 * t + 26.0, 148.0 * t + 34.0], axis=-1)
    elif mode == "sakura_rose":
        t = np.clip(lum / 165.0, 0.2, 1.2)
        out = np.stack([218.0 * t + 30.0, 132.0 * t + 32.0, 162.0 * t + 42.0], axis=-1)
    elif mode == "blossom_white":
        t = np.clip(lum / 155.0, 0.25, 1.18)
        out = np.stack([226.0 * t + 24.0, 212.0 * t + 22.0, 218.0 * t + 24.0], axis=-1)
    elif mode == "autumn_gold":
        t = np.clip(lum / 160.0, 0.18, 1.25)
        out = np.stack([212.0 * t + 28.0, 148.0 * t + 16.0, 34.0 * t + 4.0], axis=-1)
    elif mode == "autumn_crimson":
        t = np.clip(lum / 155.0, 0.18, 1.25)
        out = np.stack([198.0 * t + 26.0, 68.0 * t + 10.0, 28.0 * t + 4.0], axis=-1)
    elif mode == "autumn_amber":
        t = np.clip(lum / 155.0, 0.18, 1.25)
        out = np.stack([206.0 * t + 24.0, 96.0 * t + 12.0, 24.0 * t + 4.0], axis=-1)
    elif mode == "golden_birch":
        t = np.clip(lum / 160.0, 0.2, 1.22)
        out = np.stack([208.0 * t + 26.0, 178.0 * t + 20.0, 44.0 * t + 6.0], axis=-1)
    elif mode == "meadow_olive":
        out = np.power(np.clip(f / 255.0, 0.0, 1.0), 0.78) * np.array([1.02 * 255.0, 1.08 * 255.0, 0.68 * 255.0])
    else:
        out = f
    return np.clip(out, 0, 255).astype(np.uint8)


def normal_from_luminance(rgb: np.ndarray, strength: float = 0.45) -> np.ndarray:
    lum = (0.299 * rgb[:, :, 0] + 0.587 * rgb[:, :, 1] + 0.114 * rgb[:, :, 2]).astype(np.float32) / 255.0
    gx = np.zeros_like(lum)
    gy = np.zeros_like(lum)
    gx[:, 1:-1] = (lum[:, 2:] - lum[:, :-2]) * 0.5 * strength * 6.0
    gy[1:-1, :] = (lum[:-2, :] - lum[2:, :]) * 0.5 * strength * 6.0
    nz = np.ones_like(lum)
    inv = 1.0 / np.sqrt(gx * gx + gy * gy + nz * nz)
    out = np.stack([
        (-gx * inv * 0.5 + 0.5) * 255.0,
        (-gy * inv * 0.5 + 0.5) * 255.0,
        (nz * inv * 0.5 + 0.5) * 255.0,
    ], axis=-1)
    return np.clip(out, 0, 255).astype(np.uint8)


def build_leaf_atlas() -> tuple[Image.Image, Image.Image]:
    atlas_rgb = np.zeros((2048, 2048, 3), dtype=np.uint8)
    atlas_a   = np.zeros((2048, 2048), dtype=np.uint8)
    atlas_n   = np.full((2048, 2048, 3), [128, 128, 255], dtype=np.uint8)

    specs = [
        (0, 0, IW_RT / "jacaranda_leaves.png", "summer_broad",   (68, 102, 42)),
        (1, 0, IW_RT / "island_leaves.png",    "summer_broad",   (64, 98, 38)),
        (2, 0, IW_RT / "small_leaves.png",     "summer_broad",   (76, 114, 46)),
        (3, 0, HM_RT / "fir_a_leaves.png",     "summer_conifer", (44, 72, 42)),
        (0, 1, HM_RT / "fir_b_leaves.png",     "summer_conifer", (42, 68, 40)),
        (1, 1, HM_RT / "pine_a_leaves.png",    "summer_conifer", (48, 76, 44)),
        (2, 1, HM_RT / "pine_b_leaves.png",    "summer_conifer", (48, 74, 42)),
        (3, 1, HM_RT / "fir_sap_a_leaves.png", "summer_conifer", (52, 84, 46)),
        (0, 2, IW_RT / "jacaranda_leaves.png", "sakura_pink",    (224, 152, 174)),
        (1, 2, IW_RT / "small_leaves.png",     "sakura_rose",    (232, 162, 184)),
        (2, 2, IW_RT / "jacaranda_leaves.png", "autumn_gold",    (212, 156, 44)),
        (3, 2, IW_RT / "island_leaves.png",    "autumn_crimson", (184, 74, 34)),
        (0, 3, IW_RT / "small_leaves.png",     "autumn_amber",   (198, 104, 34)),
        (1, 3, IW_RT / "jacaranda_leaves.png", "blossom_white",  (234, 224, 228)),
        (2, 3, IW_RT / "small_leaves.png",     "golden_birch",   (208, 180, 52)),
        (3, 3, IW_RT / "island_leaves.png",    "meadow_olive",   (96, 118, 52)),
    ]

    for col, row, src, mode, fb in specs:
        im = Image.open(src).convert("RGBA").resize((LEAF_CELL, LEAF_CELL), Image.Resampling.LANCZOS)
        arr = np.asarray(im, dtype=np.uint8)
        rgb = recolor_leaves(arr[:, :, :3], arr[:, :, 3], mode)
        a_boost = np.clip(arr[:, :, 3].astype(np.float32) * 1.18, 0, 255).astype(np.uint8)

        half = LEAF_CELL // 2
        for qy in (0, 1):
            for qx in (0, 1):
                sy = slice(qy * half, (qy + 1) * half)
                sx = slice(qx * half, (qx + 1) * half)
                rgb[sy, sx] = dilate_rgb(rgb[sy, sx], a_boost[sy, sx], fb, passes=12)

        nrm = normal_from_luminance(rgb, strength=0.45)
        ox, oy = col * LEAF_CELL, row * LEAF_CELL
        atlas_rgb[oy:oy + LEAF_CELL, ox:ox + LEAF_CELL] = rgb
        atlas_a[oy:oy + LEAF_CELL, ox:ox + LEAF_CELL] = a_boost
        atlas_n[oy:oy + LEAF_CELL, ox:ox + LEAF_CELL] = nrm
        opq = (a_boost > 128).mean() * 100.0
        print(f"  leaf cell({col},{row}) {src.name:22s} {mode:14s}: opq={opq:4.1f}%")

    return Image.fromarray(np.dstack([atlas_rgb, atlas_a]), "RGBA"), Image.fromarray(atlas_n, "RGB")


def compute_tangents(pos: np.ndarray, nrm: np.ndarray, uv: np.ndarray, tris: np.ndarray) -> np.ndarray:
    nv = len(pos)
    t_acc = np.zeros((nv, 3), dtype=np.float64)
    b_acc = np.zeros((nv, 3), dtype=np.float64)
    for i0, i1, i2 in tris:
        p0, p1, p2 = pos[i0], pos[i1], pos[i2]
        w0, w1, w2 = uv[i0], uv[i1], uv[i2]
        e1 = p1 - p0
        e2 = p2 - p0
        du1, dv1 = w1[0] - w0[0], w1[1] - w0[1]
        du2, dv2 = w2[0] - w0[0], w2[1] - w0[1]
        det = du1 * dv2 - du2 * dv1
        if abs(det) < 1e-12:
            continue
        inv_d = 1.0 / det
        t_tri = (dv2 * e1 - dv1 * e2) * inv_d
        b_tri = (-du2 * e1 + du1 * e2) * inv_d
        t_acc[i0] += t_tri; t_acc[i1] += t_tri; t_acc[i2] += t_tri
        b_acc[i0] += b_tri; b_acc[i1] += b_tri; b_acc[i2] += b_tri

    tan = np.zeros((nv, 4), dtype=np.float32)
    for vi in range(nv):
        n = nrm[vi]
        t = t_acc[vi] - n * float(np.dot(n, t_acc[vi]))
        tl = float(np.linalg.norm(t))
        if tl < 1e-6:
            up = np.array([1.0, 0.0, 0.0]) if abs(n[0]) < 0.8 else np.array([0.0, 1.0, 0.0])
            t = np.cross(up, n)
            tl = max(1e-6, float(np.linalg.norm(t)))
        t /= tl
        tw = -1.0 if float(np.dot(np.cross(n, t), b_acc[vi])) < 0.0 else 1.0
        tan[vi] = (float(t[0]), float(t[1]), float(t[2]), float(tw))
    return tan


def cylindrical_uvs(tri_p: np.ndarray) -> np.ndarray:
    """Fallback seamless cylindrical bark UVs for degenerate UV-less branch parts."""
    ang = np.arctan2(tri_p[:, :, 1], tri_p[:, :, 0])
    u = ang / (2.0 * math.pi)
    # Keep each triangle continuous across the -pi/+pi seam
    u_min = u.min(axis=1, keepdims=True)
    u_max = u.max(axis=1, keepdims=True)
    cross = (u_max - u_min) > 0.5
    u = np.where(cross & (u < 0.0), u + 1.0, u)
    uv = np.empty((len(tri_p), 3, 2), dtype=np.float64)
    uv[:, :, 0] = u * 2.0
    uv[:, :, 1] = tri_p[:, :, 2] * 6.0
    return uv


def split_connected_islands(tri_p: np.ndarray, tri_n: np.ndarray, tri_uv: np.ndarray) -> list[tuple[float, np.ndarray, np.ndarray, np.ndarray]]:
    """Group triangles into connected 3D components using union-find on quantized positions."""
    n = len(tri_p)
    if n == 0:
        return []
    parent = list(range(n))

    def find(i: int) -> int:
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    first_owner: dict[tuple[int, int, int], int] = {}
    q = np.round(tri_p * 10000.0).astype(np.int64)
    for ti in range(n):
        for ci in range(3):
            k = (int(q[ti, ci, 0]), int(q[ti, ci, 1]), int(q[ti, ci, 2]))
            prev = first_owner.get(k)
            if prev is None:
                first_owner[k] = ti
            else:
                ra, rb = find(prev), find(ti)
                if ra != rb:
                    parent[rb] = ra

    buckets: dict[int, list[int]] = {}
    for ti in range(n):
        r = find(ti)
        buckets.setdefault(r, []).append(ti)

    islands = []
    for idxs in buckets.values():
        ip = tri_p[idxs]
        inu = tri_n[idxs]
        iuv = tri_uv[idxs].copy()
        # Only shift UV island by a single whole integer if coordinates are far from origin (keeps seams intact!)
        if np.abs(iuv).max() > 16.0:
            iuv[:, :, 0] -= np.floor(iuv[:, :, 0].mean())
            iuv[:, :, 1] -= np.floor(iuv[:, :, 1].mean())
        pts = ip.reshape(-1, 3)
        diag = float(np.linalg.norm(pts.max(axis=0) - pts.min(axis=0)))
        islands.append((diag, ip, inu, iuv))
    islands.sort(key=lambda it: it[0], reverse=True)
    return islands


def weld_exact_wood(tri_p: np.ndarray, tri_n: np.ndarray, tri_uv: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """
    Weld ONLY exact duplicate (P, N, UV) corners — ZERO position averaging, ZERO dropped triangles.
    Returns (verts[N,14], indices[M] u16).
    """
    if len(tri_p) == 0:
        return np.zeros((0, 14), dtype=np.float32), np.zeros((0,), dtype=np.uint16)

    flat_p = tri_p.reshape(-1, 3)
    flat_n = tri_n.reshape(-1, 3)
    flat_uv = tri_uv.reshape(-1, 2)

    key_map: dict[tuple, int] = {}
    pos_list: list[tuple[float, float, float]] = []
    nrm_list: list[tuple[float, float, float]] = []
    uv_list: list[tuple[float, float]] = []
    corner_ids = np.empty((len(flat_p),), dtype=np.int32)

    for i in range(len(flat_p)):
        p = flat_p[i]; n = flat_n[i]; u = flat_uv[i]
        k = (
            int(round(float(p[0]) * 100000.0)),
            int(round(float(p[1]) * 100000.0)),
            int(round(float(p[2]) * 100000.0)),
            int(round(float(n[0]) * 1000.0)),
            int(round(float(n[1]) * 1000.0)),
            int(round(float(n[2]) * 1000.0)),
            int(round(float(u[0]) * 10000.0)),
            int(round(float(u[1]) * 10000.0)),
        )
        vid = key_map.get(k)
        if vid is None:
            vid = len(pos_list)
            key_map[k] = vid
            pos_list.append((float(p[0]), float(p[1]), float(p[2])))
            nrm_list.append((float(n[0]), float(n[1]), float(n[2])))
            uv_list.append((float(u[0]), float(u[1])))
        corner_ids[i] = vid

    raw_tris = corner_ids.reshape(-1, 3)
    keep_tris = [t for t in raw_tris if t[0] != t[1] and t[1] != t[2] and t[2] != t[0]]
    tris = np.array(keep_tris, dtype=np.int64)
    pos = np.array(pos_list, dtype=np.float64)
    nrm = np.array(nrm_list, dtype=np.float64)
    nl = np.linalg.norm(nrm, axis=1, keepdims=True)
    nrm = np.where(nl > 1e-6, nrm / np.maximum(nl, 1e-6), np.array([0.0, 0.0, 1.0]))
    uv = np.array(uv_list, dtype=np.float64)
    tan = compute_tangents(pos, nrm, uv, tris)

    # Sway = 0 on lower solid trunk, ramps smoothly on upper outer boughs.
    # Tip = low on vertical trunk bark so winter snow does NOT paint vertical bark white.
    rad = np.hypot(pos[:, 0], pos[:, 1])
    z = pos[:, 2]
    sway = np.clip((z - 0.30) * 0.55 + np.maximum(0.0, rad - 0.06) * 0.45, 0.0, 0.30)
    sway = np.where((z < 0.28) & (rad < 0.08), 0.0, sway)
    up_face = np.clip((nrm[:, 2] - 0.35) / 0.55, 0.0, 1.0)
    tip = 0.06 + 0.08 * np.clip(z, 0.0, 1.0) + up_face * (0.45 + 0.25 * np.clip(z, 0.0, 1.0))
    tip = np.clip(tip, 0.05, 0.88)

    verts = np.empty((len(pos), 14), dtype=np.float32)
    verts[:, 0:3]   = pos.astype(np.float32)
    verts[:, 3:6]   = nrm.astype(np.float32)
    verts[:, 6:10]  = tan
    verts[:, 10:12] = uv.astype(np.float32)
    verts[:, 12]    = sway.astype(np.float32)
    verts[:, 13]    = tip.astype(np.float32)
    return verts, tris.ravel().astype(np.uint16)


def decimate_wood_with_blender(wood_jobs: dict[str, tuple[np.ndarray, np.ndarray, np.ndarray]]) -> dict[str, tuple[np.ndarray, np.ndarray, np.ndarray]]:
    """Use headless Blender's manifold DECIMATE (COLLAPSE) to build hole-free LOD1 wood meshes."""
    if not wood_jobs:
        return {}
    with tempfile.TemporaryDirectory(prefix="wolftrees_lod1_") as tmp:
        tmp_p = Path(tmp)
        in_npz = tmp_p / "in.npz"
        out_npz = tmp_p / "out.npz"
        script_p = tmp_p / "decimate_lod1.py"
        save_dict = {}
        for name, (p, n, u) in wood_jobs.items():
            save_dict[f"{name}|P"] = p.astype(np.float32)
            save_dict[f"{name}|N"] = n.astype(np.float32)
            save_dict[f"{name}|UV"] = u.astype(np.float32)
        np.savez(in_npz, **save_dict)

        script_p.write_text(f"""
import bpy, numpy as np
data = np.load(r"{in_npz}")
names = sorted({{k.split("|")[0] for k in data.files}})
out = {{}}
for name in names:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    tp = data[name + "|P"]
    tuv = data[name + "|UV"]
    # Weld exact vertex positions so manifold collapse keeps trunk closed & watertight
    vmap = {{}}
    verts = []
    faces = []
    for ti in range(len(tp)):
        f = []
        for ci in range(3):
            p = tp[ti, ci]
            k = (round(float(p[0]), 5), round(float(p[1]), 5), round(float(p[2]), 5))
            vid = vmap.get(k)
            if vid is None:
                vid = len(verts)
                vmap[k] = vid
                verts.append((float(p[0]), float(p[1]), float(p[2])))
            f.append(vid)
        if f[0] != f[1] and f[1] != f[2] and f[2] != f[0]:
            faces.append(f)
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.update()
    # Copy loop UVs before decimation so Blender interpolates them cleanly
    uv_layer = me.uv_layers.new(name="UVMap")
    for li, loop in enumerate(me.loops):
        ti = li // 3
        ci = li % 3
        if ti < len(tuv):
            uv_layer.data[li].uv = (float(tuv[ti, ci, 0]), float(tuv[ti, ci, 1]))
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    mod = obj.modifiers.new("dec", "DECIMATE")
    mod.decimate_type = 'COLLAPSE'
    mod.ratio = 0.25
    mod.use_collapse_triangulate = True
    bpy.ops.object.modifier_apply(modifier=mod.name)
    me2 = obj.data
    me2.calc_loop_triangles()
    uvl = me2.uv_layers.active.data if me2.uv_layers.active else None
    P, N, UV = [], [], []
    for t in me2.loop_triangles:
        P.append([tuple(me2.vertices[v].co) for v in t.vertices])
        N.append([tuple(me2.vertices[v].normal) for v in t.vertices])
        UV.append([(uvl[l].uv[0], uvl[l].uv[1]) if uvl else (0.5, 0.5) for l in t.loops])
    out[name + "|P"] = np.array(P, np.float32)
    out[name + "|N"] = np.array(N, np.float32)
    out[name + "|UV"] = np.array(UV, np.float32)
np.savez(r"{out_npz}", **out)
""")
        res = subprocess.run([BLENDER_BIN, "-b", "--factory-startup", "-P", str(script_p)],
                             capture_output=True, text=True, timeout=120)
        if res.returncode != 0 or not out_npz.exists():
            raise RuntimeError(f"Blender LOD1 decimation failed (rc={res.returncode}):\n{res.stderr[-1000:]}\n{res.stdout[-500:]}")
        od = np.load(out_npz)
        return {name: (od[f"{name}|P"], od[f"{name}|N"], od[f"{name}|UV"]) for name in wood_jobs.keys()}


def build_leaf_submesh(tri_p: np.ndarray, tri_n: np.ndarray, tri_uv: np.ndarray,
                       cell_col: int, cell_row: int, max_cards: int,
                       scale_cap: float = 1.65) -> tuple[np.ndarray, np.ndarray]:
    """
    ph_trees.py writes 4 triangles per leaf card (t0,t1 front + duplicate coplanar t2,t3 back) with
    glTF top-down UV (v=0 at top). Take ONLY front 2 triangles (t0, t1), weld into a clean 4-vert
    quad, and flip v -> (1 - v) for OpenGL bottom-up atlases — eliminating all leaf z-fighting!
    """
    n_cards = len(tri_p) // 4
    if n_cards == 0:
        return np.zeros((0, 14), dtype=np.float32), np.zeros((0,), dtype=np.uint16)

    all_p = tri_p.reshape(-1, 3)
    c_centre = np.array([all_p[:, 0].mean(), all_p[:, 1].mean(),
                         all_p[:, 2].min() * 0.35 + all_p[:, 2].max() * 0.65], dtype=np.float64)

    if max_cards > 0 and n_cards > max_cards:
        step = n_cards / float(max_cards)
        pick = [min(n_cards - 1, int(i * step)) for i in range(max_cards)]
        card_scale = min(scale_cap, math.sqrt(n_cards / float(max_cards)))
    else:
        pick = list(range(n_cards))
        card_scale = 1.0

    pos_list, nrm_list, uv_list, tris_list = [], [], [], []
    for ci in pick:
        t0, t1 = ci * 4, ci * 4 + 1   # Front face only (skip coplanar back triangles t2, t3)
        qp = np.concatenate([tri_p[t0], tri_p[t1]], axis=0).astype(np.float64)
        qn = np.concatenate([tri_n[t0], tri_n[t1]], axis=0).astype(np.float64)
        qu = np.concatenate([tri_uv[t0], tri_uv[t1]], axis=0).astype(np.float64)
        ctr = qp.mean(axis=0)
        if card_scale != 1.0:
            qp = ctr + (qp - ctr) * card_scale

        # Weld the 6 corners of (t0, t1) down to 4 unique quad vertices
        local_map: dict[tuple, int] = {}
        local_ids = []
        for vi in range(6):
            p = qp[vi]
            k = (round(float(p[0]), 5), round(float(p[1]), 5), round(float(p[2]), 5),
                 round(float(qu[vi, 0]), 4), round(float(qu[vi, 1]), 4))
            vid = local_map.get(k)
            if vid is None:
                vid = len(pos_list)
                local_map[k] = vid
                dome = p - c_centre
                dl = float(np.linalg.norm(dome))
                dome = (dome / dl) if dl > 1e-6 else np.array([0.0, 0.0, 1.0])
                dome = dome * 0.78 + np.array([0.0, 0.0, 0.42])
                dome /= max(1e-6, float(np.linalg.norm(dome)))
                rn = qn[vi]
                rl = float(np.linalg.norm(rn))
                rn = (rn / rl) if rl > 1e-6 else dome
                n_mix = rn * 0.42 + dome * 0.58
                n_mix /= max(1e-6, float(np.linalg.norm(n_mix)))
                # Flip glTF top-down V -> OpenGL bottom-up V!
                u_loc = float(np.clip(qu[vi, 0], 0.008, 0.992))
                v_loc = 1.0 - float(np.clip(qu[vi, 1], 0.008, 0.992))
                pos_list.append((float(p[0]), float(p[1]), float(p[2])))
                nrm_list.append((float(n_mix[0]), float(n_mix[1]), float(n_mix[2])))
                uv_list.append(((cell_col + u_loc) * 0.25, ((3 - cell_row) + v_loc) * 0.25))
            local_ids.append(vid)
        tris_list.append((local_ids[0], local_ids[1], local_ids[2]))
        tris_list.append((local_ids[3], local_ids[4], local_ids[5]))

    pos = np.array(pos_list, dtype=np.float64)
    nrm = np.array(nrm_list, dtype=np.float64)
    uv  = np.array(uv_list, dtype=np.float64)
    tris = np.array(tris_list, dtype=np.int64)
    tan = compute_tangents(pos, nrm, uv, tris)

    rad = np.hypot(pos[:, 0], pos[:, 1])
    max_r = max(0.05, float(rad.max()))
    sway = 0.42 + 0.58 * np.clip(rad / max_r, 0.0, 1.0)
    tip = 0.58 + 0.42 * np.clip(pos[:, 2], 0.0, 1.0)

    verts = np.empty((len(pos), 14), dtype=np.float32)
    verts[:, 0:3]   = pos.astype(np.float32)
    verts[:, 3:6]   = nrm.astype(np.float32)
    verts[:, 6:10]  = tan
    verts[:, 10:12] = uv.astype(np.float32)
    verts[:, 12]    = sway.astype(np.float32)
    verts[:, 13]    = tip.astype(np.float32)
    return verts, tris.ravel().astype(np.uint16)


def dedup_triangles(tri_p: np.ndarray, tri_n: np.ndarray, tri_uv: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Remove exact duplicate coplanar triangles (e.g. Poly Haven jacaranda trunk stores every face twice)."""
    if len(tri_p) == 0:
        return tri_p, tri_n, tri_uv
    q = np.round(tri_p * 10000.0).astype(np.int64)
    seen: set[tuple] = set()
    keep = []
    for ti in range(len(tri_p)):
        a, b, c = tuple(q[ti, 0]), tuple(q[ti, 1]), tuple(q[ti, 2])
        if a == b or b == c or c == a:
            continue
        k = tuple(sorted((a, b, c)))
        if k in seen:
            continue
        seen.add(k)
        keep.append(ti)
    if len(keep) == len(tri_p):
        return tri_p, tri_n, tri_uv
    idx = np.array(keep, dtype=np.int64)
    return tri_p[idx], tri_n[idx], tri_uv[idx]


def extract_tree_geometry(npz_path: Path, trunk_override_npz: Path | None = None) -> dict:
    """Load, normalize Z-up, fix bark UVs, clamp scanned root skirts, and separate watertight trunk+branches."""
    d = np.load(npz_path)
    d_trunk = np.load(trunk_override_npz) if trunk_override_npz is not None else d
    leaf_p, leaf_n, leaf_uv = [], [], []
    trunk_p, trunk_n, trunk_uv = [], [], []
    branch_p, branch_n, branch_uv = [], [], []

    prefixes = sorted({k.split("|")[0] for k in d.keys() if "|" in k})
    for pre in prefixes:
        if pre.startswith("rt_") and trunk_override_npz is not None:
            continue
        p = d[f"{pre}|P"].astype(np.float64)
        n = d[f"{pre}|N"].astype(np.float64)
        u = d[f"{pre}|UV"].astype(np.float64)
        if pre.startswith("np_leaf_"):
            leaf_p.append(p); leaf_n.append(n); leaf_uv.append(u)
            continue
        # Convert glTF top-down V -> OpenGL bottom-up V on wood, OR synthesize cylindrical UVs if degenerate
        u_span = float(np.ptp(u[:, :, 0]))
        v_span = float(np.ptp(u[:, :, 1]))
        if u_span < 1e-3 and v_span < 1e-3:
            u_fixed = cylindrical_uvs(p)
        else:
            u_fixed = u.copy()
            u_fixed[:, :, 1] = 1.0 - u_fixed[:, :, 1]
        if pre.startswith("rt_"):
            p, n, u_fixed = dedup_triangles(p, n, u_fixed)
            trunk_p.append(p); trunk_n.append(n); trunk_uv.append(u_fixed)
        else:
            p, n, u_fixed = dedup_triangles(p, n, u_fixed)
            branch_p.append(p); branch_n.append(n); branch_uv.append(u_fixed)

    if trunk_override_npz is not None:
        t_prefixes = sorted({k.split("|")[0] for k in d_trunk.keys() if "|" in k and k.startswith("rt_")})
        for pre in t_prefixes:
            p = d_trunk[f"{pre}|P"].astype(np.float64)
            n = d_trunk[f"{pre}|N"].astype(np.float64)
            u = d_trunk[f"{pre}|UV"].astype(np.float64)
            u_span = float(np.ptp(u[:, :, 0]))
            v_span = float(np.ptp(u[:, :, 1]))
            if u_span < 1e-3 and v_span < 1e-3:
                u_fixed = cylindrical_uvs(p)
            else:
                u_fixed = u.copy()
                u_fixed[:, :, 1] = 1.0 - u_fixed[:, :, 1]
            p, n, u_fixed = dedup_triangles(p, n, u_fixed)
            trunk_p.append(p); trunk_n.append(n); trunk_uv.append(u_fixed)

    all_wood_p = trunk_p + branch_p
    all_p_raw = np.concatenate([a.reshape(-1, 3) for a in (all_wood_p + leaf_p)], axis=0)
    min_z = float(all_p_raw[:, 2].min())
    max_z = float(all_p_raw[:, 2].max())
    nat_h = max(0.5, max_z - min_z)

    ref_pts = np.concatenate([a.reshape(-1, 3) for a in (trunk_p if trunk_p else branch_p)], axis=0)
    base_mask = ref_pts[:, 2] < (min_z + 0.08 * nat_h)
    cx = float(ref_pts[base_mask, 0].mean()) if np.any(base_mask) else 0.0
    cy = float(ref_pts[base_mask, 1].mean()) if np.any(base_mask) else 0.0

    def norm_arr(arrs: list[np.ndarray]) -> np.ndarray:
        if not arrs:
            return np.zeros((0, 3, 3), dtype=np.float64)
        out = np.concatenate(arrs, axis=0).astype(np.float64)
        out[:, :, 0] = (out[:, :, 0] - cx) / nat_h
        out[:, :, 1] = (out[:, :, 1] - cy) / nat_h
        out[:, :, 2] = (out[:, :, 2] - min_z) / nat_h
        return out

    def norm_vec(arrs: list[np.ndarray]) -> np.ndarray:
        return np.concatenate(arrs, axis=0).astype(np.float64) if arrs else np.zeros((0, 3, 3), dtype=np.float64)

    def norm_uv(arrs: list[np.ndarray]) -> np.ndarray:
        return np.concatenate(arrs, axis=0).astype(np.float64) if arrs else np.zeros((0, 3, 2), dtype=np.float64)

    tp, tn, tu = norm_arr(trunk_p), norm_vec(trunk_n), norm_uv(trunk_uv)
    bp, bn, bu = norm_arr(branch_p), norm_vec(branch_n), norm_uv(branch_uv)
    lp, ln, lu = norm_arr(leaf_p), norm_vec(leaf_n), norm_uv(leaf_uv)

    # Pull extreme horizontal scanned ground-skirt flaps at the very bottom softly onto the trunk cylinder
    if len(tp) > 0:
        flat_t = tp.reshape(-1, 3)
        band = flat_t[(flat_t[:, 2] >= 0.04) & (flat_t[:, 2] <= 0.14)]
        if len(band) > 10:
            r_low = float(np.percentile(np.hypot(band[:, 0], band[:, 1]), 90))
            r_cap = max(0.03, r_low * 1.25)
            z_all = tp[:, :, 2]
            r_all = np.hypot(tp[:, :, 0], tp[:, :, 1])
            mask = (z_all < 0.028) & (r_all > r_cap)
            if np.any(mask):
                scale = np.where(mask, r_cap / np.maximum(r_all, 1e-6), 1.0)
                tp[:, :, 0] *= scale
                tp[:, :, 1] *= scale

    # Drop pathological decimation bridge-fin triangles from secondary branches ONLY (never touch solid rt_* trunks)
    if len(bp) > 0:
        b_area = 0.5 * np.linalg.norm(np.cross(bp[:, 1] - bp[:, 0], bp[:, 2] - bp[:, 0]), axis=1)
        b_e0 = np.linalg.norm(bp[:, 1] - bp[:, 0], axis=1)
        b_e1 = np.linalg.norm(bp[:, 2] - bp[:, 1], axis=1)
        b_e2 = np.linalg.norm(bp[:, 0] - bp[:, 2], axis=1)
        b_emax = np.maximum(b_e0, np.maximum(b_e1, b_e2))
        b_keep = (b_area <= 0.00075) & (b_emax <= 0.14)
        bp, bn, bu = bp[b_keep], bn[b_keep], bu[b_keep]

    # Group secondary branch geometry into connected components (whole limbs — ZERO random triangle dropping!)
    b_islands = split_connected_islands(bp, bn, bu)
    # Keep whole connected branch islands up to 1,600 triangles for LOD0
    kept_bp = [tp] if len(tp) else []
    kept_bn = [tn] if len(tn) else []
    kept_bu = [tu] if len(tu) else []
    lod1_bp = [tp] if len(tp) else []
    lod1_bn = [tn] if len(tn) else []
    lod1_bu = [tu] if len(tu) else []

    b_count = 0
    for idx, (_diag, ip, inu, iuv) in enumerate(b_islands):
        if idx == 0 and len(tp) == 0:
            kept_bp.append(ip); kept_bn.append(inu); kept_bu.append(iuv)
            lod1_bp.append(ip); lod1_bn.append(inu); lod1_bu.append(iuv)
            continue
        if b_count + len(ip) <= 1400 or b_count == 0:
            kept_bp.append(ip); kept_bn.append(inu); kept_bu.append(iuv)
            b_count += len(ip)
        # Keep LOD1 wood strictly to the solid rt_* trunk when present (prevents thin twigs stealing collapse budget)
        if len(tp) == 0 and idx < 4:
            lod1_bp.append(ip); lod1_bn.append(inu); lod1_bu.append(iuv)

    crown_r = float(np.hypot(lp.reshape(-1, 3)[:, 0], lp.reshape(-1, 3)[:, 1]).max()) if len(lp) else 0.35
    return {
        "nat_h": nat_h,
        "crown_r": crown_r,
        "wood_lod0": (np.concatenate(kept_bp, axis=0), np.concatenate(kept_bn, axis=0), np.concatenate(kept_bu, axis=0)),
        "wood_lod1_src": (np.concatenate(lod1_bp, axis=0), np.concatenate(lod1_bn, axis=0), np.concatenate(lod1_bu, axis=0)),
        "leaf": (lp, ln, lu),
    }


def main():
    print("Building CC0 2048x2048 tree foliage & blossom atlas...")
    leaves_diff, leaves_norm = build_leaf_atlas()

    print("Preparing 3 seamless tileable 512x512 bark diffuse+normal pairs...")
    bark_imgs = []
    for name, diff_p, norm_p in BARKS:
        d = Image.open(diff_p).convert("RGB").resize((512, 512), Image.Resampling.LANCZOS)
        n = Image.open(norm_p).convert("RGB").resize((512, 512), Image.Resampling.LANCZOS)
        na = np.asarray(n, dtype=np.float32)
        na = np.clip(128.0 + (na - 128.0) * 0.72, 0.0, 255.0).astype(np.uint8)
        bark_imgs.append((name, d, Image.fromarray(na, "RGB")))

    unique_npzs = {
        "jacaranda": (IW_RT / "jacaranda.npz", HM_RT / "bare_jacaranda.npz"),
        "island":    (IW_RT / "island.npz", None),
        "small":     (IW_RT / "small.npz", None),
        "fir_a":     (HM_RT / "fir_a.npz", None),
        "fir_b":     (HM_RT / "fir_b.npz", None),
        "pine_a":    (HM_RT / "pine_a.npz", None),
        "pine_b":    (HM_RT / "pine_b.npz", None),
        "fir_sap_a": (HM_RT / "fir_sap_a.npz", None),
        "fir_sap_b": (HM_RT / "fir_sap_b.npz", None),
    }
    print("Extracting watertight Z-up wood & front-face leaf quads...")
    extracted = {k: extract_tree_geometry(p, ov) for k, (p, ov) in unique_npzs.items()}

    print("Decimating LOD1 wood meshes cleanly in headless Blender...")
    lod1_wood = decimate_wood_with_blender({k: v["wood_lod1_src"] for k, v in extracted.items()})

    # Cache exact welded wood meshes once per species so seasonal variants reuse them cleanly
    wood_welded = {}
    for k, ex in extracted.items():
        w0 = weld_exact_wood(*ex["wood_lod0"])
        w1 = weld_exact_wood(*lod1_wood[k])
        wood_welded[k] = (w0, w1)

    proto_specs = [
        ("jacaranda", 0, 0, 0, "jacaranda_green"),  # 0
        ("island",    0, 1, 0, "island_green"),     # 1
        ("small",     0, 2, 0, "small_green"),      # 2
        ("fir_a",     2, 3, 0, "fir_a"),            # 3
        ("fir_b",     2, 0, 1, "fir_b"),            # 4
        ("pine_a",    1, 1, 1, "pine_a"),           # 5
        ("pine_b",    1, 2, 1, "pine_b"),           # 6
        ("fir_sap_a", 2, 3, 1, "fir_sap_a"),        # 7
        ("fir_sap_b", 2, 3, 1, "fir_sap_b"),        # 8
        ("jacaranda", 0, 0, 2, "sakura_jacaranda"), # 9
        ("small",     0, 1, 2, "sakura_small"),     # 10
        ("jacaranda", 0, 2, 2, "autumn_jacaranda"), # 11
        ("island",    0, 3, 2, "autumn_island"),    # 12
    ]

    print("Packing WTR1 LOD0+LOD1 tree mesh prototypes...")
    protos = []
    for key, bark_id, col, row, label in proto_specs:
        ex = extracted[key]
        w0, w1 = wood_welded[key]
        l0 = build_leaf_submesh(*ex["leaf"], col, row, max_cards=400, scale_cap=1.0)
        l1 = build_leaf_submesh(*ex["leaf"], col, row, max_cards=110, scale_cap=1.65)
        print(
            f"  tree[{label:16s}] bark={bark_id} H={ex['nat_h']:5.2f}m R={ex['crown_r']:.2f} "
            f"LOD0(w={len(w0[0]):4d}v/{len(w0[1])//3:4d}t, l={len(l0[0]):4d}v/{len(l0[1])//3:3d}t) "
            f"LOD1(w={len(w1[0]):4d}v/{len(w1[1])//3:3d}t, l={len(l1[0]):3d}v/{len(l1[1])//3:3d}t)"
        )
        protos.append({
            "bark_id": bark_id,
            "nat_h": ex["nat_h"],
            "crown_r": ex["crown_r"],
            "lods": [{"wood": w0, "leaf": l0}, {"wood": w1, "leaf": l1}],
        })

    chunks = [struct.pack("<4sIII", b"WTR1", 1, len(protos), 0)]
    for pr in protos:
        chunks.append(struct.pack("<IIff", pr["bark_id"], 0, pr["nat_h"], pr["crown_r"]))
        for lod in pr["lods"]:
            for key in ("wood", "leaf"):
                verts, idx = lod[key]
                vc, ic = len(verts), len(idx)
                chunks.append(struct.pack("<II", vc, ic))
                if vc > 0:
                    chunks.append(verts.tobytes())
                if ic > 0:
                    chunks.append(idx.tobytes())
                    if ic & 1:
                        chunks.append(b"\x00\x00")
    bin_blob = b"".join(chunks)

    sources_md = """# WolfTerrainTrees Photogrammetry Assets (`SOURCES.md`)

All 3D tree trunks, branches, bark maps, foliage cards, and seasonal blossom/autumn atlases
in this folder were built by `scripts/build_wolftrees_assets.py` from **CC0 1.0 Universal
(Public Domain)** photogrammetry assets published on **Poly Haven** (https://polyhaven.com):

- `jacaranda_tree` (broad spreading broadleaf canopy + bark + normalGL) — https://polyhaven.com/a/jacaranda_tree (CC0)
- `island_tree_01` (parkland broadleaf tree + bark + normalGL) — https://polyhaven.com/a/island_tree_01 (CC0)
- `tree_small_02` (light birch/alder grove tree + bark + normalGL) — https://polyhaven.com/a/tree_small_02 (CC0)
- `fir_tree_01` (alpine fir trunks, limbs, needles + bark + normalGL) — https://polyhaven.com/a/fir_tree_01 (CC0)
- `pine_tree_01` (Scots pine trunks, limbs, needles + bark + normalGL) — https://polyhaven.com/a/pine_tree_01 (CC0)
- `fir_sapling_medium` (young conifer saplings & understorey) — https://polyhaven.com/a/fir_sapling_medium (CC0)
"""

    for out_dir in OUT_DIRS:
        out_dir.mkdir(parents=True, exist_ok=True)
        leaves_diff.save(out_dir / "tree_leaves_diff.png", format="PNG", optimize=True)
        leaves_norm.save(out_dir / "tree_leaves_norm.jpg", format="JPEG", quality=88, optimize=True)
        for name, d, n in bark_imgs:
            d.save(out_dir / f"{name}_diff.jpg", format="JPEG", quality=88, optimize=True)
            n.save(out_dir / f"{name}_norm.jpg", format="JPEG", quality=86, optimize=True)
        (out_dir / "tree_meshes.bin").write_bytes(bin_blob)
        (out_dir / "SOURCES.md").write_text(sources_md)
        print(
            f"Wrote {out_dir} (leaves.png={(out_dir / 'tree_leaves_diff.png').stat().st_size // 1024}KB, "
            f"tree_meshes.bin={len(bin_blob) // 1024}KB)"
        )


if __name__ == "__main__":
    main()
