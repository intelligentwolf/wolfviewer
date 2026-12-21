#!/usr/bin/env python3
"""
[MESH GRASS 2026-12-10] Download CC0 photogrammetry grass, lawn turf, dry grass, and
wildflower models/textures from Poly Haven, build a 2048x2048 2x2 RGBA PNG diffuse atlas
with true alpha cutout masks, morphological RGB edge dilation, calibrated daylight brightness,
a softened 2048x2048 normal map atlas, and Z-up WGR1 indexed mesh prototypes for WolfViewer
and WolfStorm.

All source assets are CC0 1.0 Universal (Public Domain) from polyhaven.com.
"""

import json
import math
import struct
import urllib.request
import zipfile
from collections import deque
from pathlib import Path

import numpy as np
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parent.parent
OUT_DIRS = [
    REPO_ROOT / "indra" / "newview" / "app_settings" / "wolfgrass",
    Path("/home/paulc/NetBeansProjects/firestorm/wolfstorm/assets/grass"),
]
CACHE_DIR = REPO_ROOT / "build-linux-x86_64" / "_wolfgrass_cache"
UA = "WolfViewer-AssetBuilder/1.0"

# Cleanly isolated & repacked tuft boxes (x0, y0_top, x1, y1_bot) in 1024x1024 grass_medium_01 Q0/Q1
TUFT_BOXES = [
    (112, 697, 433,  844),
    (552, 737, 820,  844),
    ( 28, 905, 226, 1014),
    (302, 908, 583, 1014),
    (712, 881, 947, 1014),
]

# Verified crisp isolated wildflower blossom crop boxes in 1024x1024 celandine_01 atlas
BLOSSOM_BOXES = [
    (288, 752, 424, 896),  # 0: natural golden buttercup
    (460, 828, 584, 954),  # 1: whitened outer petals + golden center (oxeye daisy)
]
# Verified >96% opaque green leaf/stem patch in 1024x1024 celandine_01 atlas
STEM_BOX = (130, 50, 154, 110)

# Verified >98% opaque green blade strip in 1024x1024 grass_medium_01 atlas (Q0)
BLADE_STRIP_BOX = (852, 260, 866, 480)
GRASS005_ZIP_URL = "https://ambientcg.com/get?file=Grass005_1K-JPG.zip"

# 4x4 grid of 256x256 cells in Q3 (x: 1024..2048, y: 1024..2048)
Q3_CELL = 256
Q3_PAD = 14

# Cell coordinates (col, row) inside Q3
C_BUTTERCUP   = (0, 0)  # celandine_01 golden buttercup
C_OXEYE       = (1, 0)  # celandine_01 whitened oxeye daisy w/ golden eye
C_DANDELION   = (2, 0)  # dandelion_01 golden multi-ray head
C_PUFFBALL    = (3, 0)  # dandelion seed-clock puffball (fluffy ivory-silver radial rays)
C_GAZANIA_ORN = (0, 1)  # flower_gazania vivid flame-orange banded head
C_GAZANIA_GLD = (1, 1)  # flower_gazania sun-gold banded head
C_URSINIA     = (2, 1)  # flower_ursinia amber-orange sunburst daisy
C_COSMOS_WHT  = (3, 1)  # flower_ursinia whitened marguerite/cosmos daisy
C_PERIWINKLE  = (0, 2)  # periwinkle_plant shifted to classic Vinca blue-violet
C_PHLOX_LILAC = (1, 2)  # periwinkle_plant soft rose-lilac/magenta phlox & heather
C_LILY_GOLD   = (2, 2)  # flower_empodium golden 6-tepal star-lily
C_LILY_IVORY  = (3, 2)  # flower_empodium ivory-white 6-tepal star-lily
C_VELVET_RED  = (0, 3)  # periwinkle_plant broad petal recoloured crimson-scarlet (poppy/rose/tulip)
C_SUNFLOWER   = (1, 3)  # golden rayed sunflower w/ dark Fibonacci seed-disc centre
C_BROAD_LEAF  = (2, 3)  # periwinkle_plant glossy dark-green broad botanical leaf
C_STEM_STRIP  = (3, 3)  # celandine_01 green stem & calyx strip (fills safe vertical band)


def fetch(url: str, dst: Path) -> Path:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists() and dst.stat().st_size > 0:
        return dst
    print(f"Downloading {url} -> {dst.name}")
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=30) as r:
        dst.write_bytes(r.read())
    return dst


def fetch_json(url: str) -> dict:
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=30) as r:
        return json.loads(r.read())


def read_accessor(gltf: dict, bin_bytes: bytes, acc_idx: int) -> np.ndarray:
    acc = gltf["accessors"][acc_idx]
    bv = gltf["bufferViews"][acc["bufferView"]]
    count = acc["count"]
    comp_map = {
        5120: ("b", 1), 5121: ("B", 1),
        5122: ("h", 2), 5123: ("H", 2),
        5125: ("I", 4), 5126: ("f", 4),
    }
    type_cnt = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}
    fmt_c, csize = comp_map[acc["componentType"]]
    ncomp = type_cnt[acc["type"]]
    offset = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    stride = bv.get("byteStride", ncomp * csize)
    out = np.empty((count, ncomp), dtype=np.float64 if fmt_c == "f" else np.int64)
    st = struct.Struct("<" + fmt_c * ncomp)
    for i in range(count):
        out[i] = st.unpack_from(bin_bytes, offset + i * stride)
    return out


def dilate_rgb(rgb: np.ndarray, alpha: np.ndarray, fallback_rgb: tuple, passes: int = 12) -> np.ndarray:
    """Propagate opaque leaf/petal RGB outward into transparent texels to eliminate black fringes."""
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
        for vi in (i0, i1, i2):
            t_acc[vi] += t_tri
            b_acc[vi] += b_tri

    tan = np.zeros((nv, 4), dtype=np.float32)
    for vi in range(nv):
        n = nrm[vi]
        t = t_acc[vi] - n * np.dot(n, t_acc[vi])
        tl = float(np.linalg.norm(t))
        if tl < 1e-6:
            up = np.array([1.0, 0.0, 0.0]) if abs(n[0]) < 0.8 else np.array([0.0, 1.0, 0.0])
            t = np.cross(up, n)
            tl = max(1e-6, float(np.linalg.norm(t)))
        t /= tl
        tw = -1.0 if float(np.dot(np.cross(n, t), b_acc[vi])) < 0.0 else 1.0
        tan[vi] = (float(t[0]), float(t[1]), float(t[2]), float(tw))
    return tan


def _rooted_mask(fg: np.ndarray, seed_y: int | None = None, seed_x: int | None = None, root_rows: int = 8) -> np.ndarray:
    """Return 8-connected mask of pixels attached to the tuft component and grounded root band."""
    sh, sw = fg.shape
    comp = fg
    if seed_y is not None and seed_x is not None:
        sy, sx = seed_y, seed_x
        if not fg[sy, sx]:
            found = False
            for dy in range(-5, 6):
                for dx in range(-5, 6):
                    ny, nx = sy + dy, sx + dx
                    if 0 <= ny < sh and 0 <= nx < sw and fg[ny, nx]:
                        sy, sx = ny, nx
                        found = True
                        break
                if found:
                    break
        comp = np.zeros_like(fg)
        if fg[sy, sx]:
            q = deque([(sy, sx)])
            comp[sy, sx] = True
            while q:
                ry, rx = q.popleft()
                for dy in (-1, 0, 1):
                    ny = ry + dy
                    if ny < 0 or ny >= sh:
                        continue
                    for dx in (-1, 0, 1):
                        nx = rx + dx
                        if 0 <= nx < sw and not comp[ny, nx] and fg[ny, nx]:
                            comp[ny, nx] = True
                            q.append((ny, nx))

    rooted = np.zeros_like(comp)
    rq = deque()
    for ry in range(max(0, sh - root_rows), sh):
        for rx in np.where(comp[ry])[0]:
            ix = int(rx)
            if not rooted[ry, ix]:
                rooted[ry, ix] = True
                rq.append((ry, ix))
    while rq:
        ry, rx = rq.popleft()
        for dy in (-1, 0, 1):
            ny = ry + dy
            if ny < 0 or ny >= sh:
                continue
            for dx in (-1, 0, 1):
                nx = rx + dx
                if 0 <= nx < sw and not rooted[ny, nx] and comp[ny, nx]:
                    rooted[ny, nx] = True
                    rq.append((ny, nx))
    return rooted


def repack_clean_tufts(d: np.ndarray, n: np.ndarray, a: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Isolate the 5 photographed grass tufts from neighboring foliage/UV-bleed and repack with wide transparent moats."""
    specs = [
        (340, 860, 195, 756, 506,  896, 490),  # T0: wide lush tuft; taper right 16px before brown UV-bleed quad
        (700, 840, 595, 772, 856,  871, 836),  # T1: medium tuft; taper long right single whisker to pointed tip
        (120, 960,  22, 889, 209,  990, None), # T2: compact arching tuft above 3 vertical bleed pillars
        (370, 975, 242, 902, 512, 1000, None), # T3: spreading tuft above bottom vertical bleed stripe
        (690, 970, 588, 880, 811, 1005, None), # T4: tall arching tuft
    ]
    placements = [
        (120,  842),
        (560,  842),
        ( 36, 1012),
        (310, 1012),
        (720, 1012),
    ]
    fg_full = a > 16
    extracted = []
    for sx, sy, x0, y0, x1, y_root, right_taper_x in specs:
        sub_fg = fg_full[y0:y_root, x0:x1]
        sh, sw = sub_fg.shape
        rooted = _rooted_mask(sub_fg, sy - y0, sx - x0)
        sub_a = np.where(rooted, a[y0:y_root, x0:x1], 0).astype(np.float32)
        if right_taper_x is not None:
            loc_t0 = right_taper_x - x0
            for cx in range(max(0, loc_t0), sw):
                t = 1.0 - (cx - loc_t0 + 1) / max(1.0, float(sw - loc_t0))
                sub_a[:, cx] *= max(0.0, t * t)
        sub_a_u8 = np.clip(np.round(sub_a), 0, 255).astype(np.uint8)
        sub_a_u8 = np.where(_rooted_mask(sub_a_u8 > 16), sub_a_u8, 0)
        yy, xx = np.where(sub_a_u8 > 0)
        bx0, by0, bx1, by1 = int(xx.min()), int(yy.min()), int(xx.max()) + 1, sh
        extracted.append((
            d[y0 + by0:y0 + by1, x0 + bx0:x0 + bx1].copy(),
            n[y0 + by0:y0 + by1, x0 + bx0:x0 + bx1].copy(),
            sub_a_u8[by0:by1, bx0:bx1].copy(),
        ))

    d_out = d.copy()
    n_out = n.copy()
    a_out = a.copy()
    # Lower tuft band (682..1024) is unused by glTF meshes 3/4/5 (max_uv_y=674.7) or BLADE_STRIP_BOX (y<=480)
    a_out[682:1024, :] = 0
    n_out[682:1024, :] = np.array([128.0, 128.0, 255.0], dtype=n.dtype)

    for idx, ((sub_d, sub_n, sub_a), (dx, dy_root)) in enumerate(zip(extracted, placements)):
        h, w = sub_a.shape
        dy0 = dy_root - h
        d_out[dy0:dy_root, dx:dx + w] = sub_d
        n_out[dy0:dy_root, dx:dx + w] = sub_n
        a_out[dy0:dy_root, dx:dx + w] = sub_a
        # Extrude root row downward 6 texels so bilinear/mipmap sampling at v_root stays grounded
        bleed_end = min(1024, dy_root + 6)
        d_out[dy_root:bleed_end, dx:dx + w] = sub_d[-1:, :, :]
        n_out[dy_root:bleed_end, dx:dx + w] = sub_n[-1:, :, :]
        a_out[dy_root:bleed_end, dx:dx + w] = sub_a[-1:, :]

        expected_box = (dx - 8, dy0 - 8, dx + w + 8, dy_root + 2)
        assert expected_box == TUFT_BOXES[idx], f"TUFT_BOX[{idx}] mismatch: {expected_box} != {TUFT_BOXES[idx]}"

    return d_out, n_out, a_out


def isolate_celandine_sprites(a: np.ndarray) -> np.ndarray:
    """Zero unused foliage in Q3 outside STEM_BOX and the centered connected blossoms in BLOSSOM_BOXES."""
    a_clean = np.zeros_like(a)
    sx0, sy0, sx1, sy1 = STEM_BOX
    a_clean[max(0, sy0 - 4):min(1024, sy1 + 4), max(0, sx0 - 4):min(1024, sx1 + 4)] = \
        a[max(0, sy0 - 4):min(1024, sy1 + 4), max(0, sx0 - 4):min(1024, sx1 + 4)]

    for bx0, by0, bx1, by1 in BLOSSOM_BOXES:
        sub = a[by0:by1, bx0:bx1]
        fg = sub > 16
        sh, sw = fg.shape
        cy, cx = sh // 2, sw // 2
        if not fg[cy, cx]:
            found = False
            for r in range(1, 12):
                for dy in range(-r, r + 1):
                    for dx in range(-r, r + 1):
                        ny, nx = cy + dy, cx + dx
                        if 0 <= ny < sh and 0 <= nx < sw and fg[ny, nx]:
                            cy, cx = ny, nx
                            found = True
                            break
                    if found:
                        break
                if found:
                    break
        comp = np.zeros_like(fg)
        if fg[cy, cx]:
            q = deque([(cy, cx)])
            comp[cy, cx] = True
            while q:
                ry, rx = q.popleft()
                for dy in (-1, 0, 1):
                    ny = ry + dy
                    if ny < 0 or ny >= sh:
                        continue
                    for dx in (-1, 0, 1):
                        nx = rx + dx
                        if 0 <= nx < sw and not comp[ny, nx] and fg[ny, nx]:
                            comp[ny, nx] = True
                            q.append((ny, nx))
        a_clean[by0:by1, bx0:bx1] = np.where(comp, sub, 0)
    return a_clean


def build_tuft_rosette(box: tuple, qx: int, qy_top: int, group_id: int) -> dict:
    """
    Build a 3-plane crossed 3D curving grass tuft rosette (36 verts, 36 tris)
    mapped cleanly to one real studio-photographed Poly Haven tuft crop box.
    """
    x0, y0, x1, y1 = box
    pad_u = 2.0 / 1024.0
    pad_v = 2.0 / 1024.0
    u_loc0 = max(0.002, x0 / 1024.0 + pad_u)
    u_loc1 = min(0.998, x1 / 1024.0 - pad_u)
    v_top_g = max(0.002, y0 / 1024.0 + pad_v)
    v_bot_g = min(0.998, y1 / 1024.0 - pad_v)

    u0 = (qx + u_loc0) * 0.5
    u1 = (qx + u_loc1) * 0.5
    v_root = ((1 - qy_top) + (1.0 - v_bot_g)) * 0.5
    v_tip  = ((1 - qy_top) + (1.0 - v_top_g)) * 0.5

    pos_list, nrm_list, uv_list, tris_list = [], [], [], []
    aspect = (x1 - x0) / max(1.0, float(y1 - y0))
    w_half = 1.05 * float(np.clip(aspect / 2.20, 0.82, 1.22))
    u_cols = (0.0, 1.0 / 3.0, 2.0 / 3.0, 1.0)
    v_rows = (0.0, 0.5, 1.0)

    for p in range(3):
        ang = p * (math.pi / 3.0)
        ca, sa = math.cos(ang), math.sin(ang)
        rx, ry = -sa, ca          # along card width
        nx_p, ny_p = ca, sa       # perpendicular to card
        vbase = len(pos_list)

        for vt in v_rows:
            z = vt
            lean = 0.14 * vt * vt
            for ut in u_cols:
                s = (ut - 0.5) * 2.0                 # -1..+1
                w = s * w_half * (1.0 + 0.12 * vt)
                bowl = (0.10 - 0.20 * abs(s)) * (0.4 + 0.6 * vt)
                px = rx * w + nx_p * (bowl + lean * (0.5 - abs(s)))
                py = ry * w + ny_p * (bowl + lean * (0.5 - abs(s)))
                pz = z

                dnx, dny, dnz = 0.32 * px, 0.32 * py, 0.92
                dl = max(1e-6, math.hypot(dnx, dny, dnz))
                pos_list.append((px, py, pz))
                nrm_list.append((dnx / dl, dny / dl, dnz / dl))
                uv_list.append((u0 + (u1 - u0) * ut, v_root + (v_tip - v_root) * vt))

        for r in range(2):
            for c in range(3):
                i0 = vbase + r * 4 + c
                i1 = i0 + 1
                i2 = i0 + 4
                i3 = i2 + 1
                tris_list.append((i0, i1, i3))
                tris_list.append((i0, i3, i2))

    pos = np.array(pos_list, dtype=np.float64)
    nrm = np.array(nrm_list, dtype=np.float64)
    uv  = np.array(uv_list, dtype=np.float64)
    tris = np.array(tris_list, dtype=np.int64)
    tan = compute_tangents(pos, nrm, uv, tris)

    nv = len(pos)
    verts = np.empty((nv, 12), dtype=np.float32)
    verts[:, 0:3]   = pos.astype(np.float32)
    verts[:, 3:6]   = nrm.astype(np.float32)
    verts[:, 6:10]  = tan
    verts[:, 10:12] = uv.astype(np.float32)
    nat_r = float(np.hypot(pos[:, 0], pos[:, 1]).max())
    return {
        "group": group_id,
        "verts": verts,
        "indices": tris.ravel().astype(np.uint16),
        "nat_h": 0.25,
        "nat_r": nat_r,
    }


def _q3_cell_uv(cell: tuple[int, int], lu: float = 0.0, lv: float = 0.0) -> tuple[float, float]:
    """Map local [0..1]x[0..1] UV (GL bottom-up) inside a Q3 4x4 cell into 2048x2048 atlas UV."""
    col, row = cell
    pad = (Q3_PAD - 2) / float(Q3_CELL)
    cu = pad + (1.0 - 2.0 * pad) * np.clip(lu, 0.0, 1.0)
    cv = pad + (1.0 - 2.0 * pad) * np.clip(lv, 0.0, 1.0)
    # Q3 occupies u in [0.5, 1.0], v_gl in [0.0, 0.5] (image bottom half)
    u = 0.5 + ((col + cu) / 4.0) * 0.5
    v = (((3 - row) + cv) / 4.0) * 0.5
    return float(u), float(v)


def _norm3(v: np.ndarray) -> np.ndarray:
    l = float(np.linalg.norm(v))
    return v / l if l > 1e-6 else np.array([0.0, 0.0, 1.0], dtype=np.float64)


def _largest_center_component(alpha: np.ndarray, x0: int, y0: int, x1: int, y1: int,
                              pad_px: int = 12) -> tuple[np.ndarray, int, int, int, int]:
    """Extract the connected foreground component nearest the center of a crop box with soft padding."""
    H, W = alpha.shape
    ex0, ey0 = max(0, x0 - pad_px), max(0, y0 - pad_px)
    ex1, ey1 = min(W, x1 + pad_px), min(H, y1 + pad_px)
    sub = alpha[ey0:ey1, ex0:ex1]
    fg = sub > 24
    sh, sw = fg.shape
    cy, cx = (y0 + y1) // 2 - ey0, (x0 + x1) // 2 - ex0
    cy = max(0, min(sh - 1, cy))
    cx = max(0, min(sw - 1, cx))
    if not fg[cy, cx]:
        found = False
        for r in range(1, 32):
            for dy in range(-r, r + 1):
                ny = cy + dy
                if ny < 0 or ny >= sh:
                    continue
                for dx in (-r, r) if abs(dy) < r else range(-r, r + 1):
                    nx = cx + dx
                    if 0 <= nx < sw and fg[ny, nx]:
                        cy, cx = ny, nx
                        found = True
                        break
                if found:
                    break
            if found:
                break
    # Flood-fill restricted to the original crop box margin (+6 px) so neighboring atlas islands never leak in
    lim_x0, lim_y0 = max(0, x0 - ex0 - 6), max(0, y0 - ey0 - 6)
    lim_x1, lim_y1 = min(sw, x1 - ex0 + 6), min(sh, y1 - ey0 + 6)
    comp = np.zeros_like(fg)
    if fg[cy, cx]:
        q = deque([(cy, cx)])
        comp[cy, cx] = True
        while q:
            ry, rx = q.popleft()
            for dy in (-1, 0, 1):
                ny = ry + dy
                if ny < lim_y0 or ny >= lim_y1:
                    continue
                for dx in (-1, 0, 1):
                    nx = rx + dx
                    if lim_x0 <= nx < lim_x1 and not comp[ny, nx] and fg[ny, nx]:
                        comp[ny, nx] = True
                        q.append((ny, nx))
    mask_a = np.where(comp, sub, 0).astype(np.uint8)
    yy, xx = np.where(mask_a > 16)
    if len(yy) == 0:
        return sub[y0 - ey0:y1 - ey0, x0 - ex0:x1 - ex0].copy(), x0, y0, x1, y1
    bx0, by0, bx1, by1 = int(xx.min()), int(yy.min()), int(xx.max()) + 1, int(yy.max()) + 1
    return mask_a[by0:by1, bx0:bx1].copy(), ex0 + bx0, ey0 + by0, ex0 + bx1, ey0 + by1


def _fit_cell(rgb: np.ndarray, nrm: np.ndarray, alpha: np.ndarray,
              fallback_rgb: tuple, circular_feather: bool = False) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Fit a cropped RGBA sprite proportionally into a 256x256 cell with >=14px transparent moat + RGB dilation."""
    inner = Q3_CELL - 2 * Q3_PAD
    sh, sw = alpha.shape
    scale = inner / float(max(sh, sw, 1))
    nw = max(1, min(inner, int(round(sw * scale))))
    nh = max(1, min(inner, int(round(sh * scale))))

    r_im = Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8), "RGB").resize((nw, nh), Image.Resampling.LANCZOS)
    n_im = Image.fromarray(np.clip(nrm, 0, 255).astype(np.uint8), "RGB").resize((nw, nh), Image.Resampling.LANCZOS)
    a_im = Image.fromarray(np.clip(alpha, 0, 255).astype(np.uint8), "L").resize((nw, nh), Image.Resampling.LANCZOS)

    out_rgb = np.zeros((Q3_CELL, Q3_CELL, 3), dtype=np.uint8)
    out_nrm = np.full((Q3_CELL, Q3_CELL, 3), [128, 128, 255], dtype=np.uint8)
    out_a   = np.zeros((Q3_CELL, Q3_CELL), dtype=np.uint8)

    ox = (Q3_CELL - nw) // 2
    oy = (Q3_CELL - nh) // 2
    a_arr = np.asarray(a_im, dtype=np.uint8).copy()
    if circular_feather:
        yy, xx = np.mgrid[0:nh, 0:nw]
        rn = np.hypot((xx - nw * 0.5) / max(1.0, nw * 0.5), (yy - nh * 0.5) / max(1.0, nh * 0.5))
        fe = np.clip((0.99 - rn) / 0.14, 0.0, 1.0)
        a_arr = np.clip(a_arr.astype(np.float32) * fe, 0, 255).astype(np.uint8)

    out_rgb[oy:oy + nh, ox:ox + nw] = np.asarray(r_im, dtype=np.uint8)
    out_nrm[oy:oy + nh, ox:ox + nw] = np.asarray(n_im, dtype=np.uint8)
    out_a[oy:oy + nh, ox:ox + nw] = a_arr
    # Guarantee crisp 0 alpha moat on all 4 borders
    out_a[:Q3_PAD, :] = 0
    out_a[-Q3_PAD:, :] = 0
    out_a[:, :Q3_PAD] = 0
    out_a[:, -Q3_PAD:] = 0

    out_rgb = dilate_rgb(out_rgb, out_a, fallback_rgb, passes=14)
    return out_rgb, out_nrm, out_a


def _extract_flower_cell(diff_arr: np.ndarray, norm_arr: np.ndarray, alpha_arr: np.ndarray,
                         box: tuple[int, int, int, int], fallback_rgb: tuple,
                         color_fn=None, circular_feather: bool = False) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    x0, y0, x1, y1 = box
    ma, bx0, by0, bx1, by1 = _largest_center_component(alpha_arr, x0, y0, x1, y1, pad_px=12)
    rgb = diff_arr[by0:by1, bx0:bx1].astype(np.float32).copy()
    nrm = norm_arr[by0:by1, bx0:bx1].astype(np.float32).copy()
    if color_fn is not None:
        rgb = color_fn(rgb, ma)
    return _fit_cell(rgb, nrm, ma, fallback_rgb, circular_feather=circular_feather)


def _whiten_outer_petals(rgb: np.ndarray, a: np.ndarray, inner_r: float = 0.22, outer_r: float = 0.42) -> np.ndarray:
    out = np.clip(rgb * 1.18, 0.0, 255.0)
    h, w, _ = out.shape
    ys, xs = np.mgrid[0:h, 0:w]
    rn = np.hypot((xs - w * 0.5) / max(1.0, w * 0.5), (ys - h * 0.5) / max(1.0, h * 0.5))
    pw = np.clip((rn - inner_r) / max(0.01, outer_r - inner_r), 0.0, 1.0)
    pw = pw * pw * (3.0 - 2.0 * pw)
    lum = np.clip((0.36 * out[:, :, 0] + 0.52 * out[:, :, 1] + 0.12 * out[:, :, 2]) * 1.48 + 26.0, 0.0, 252.0)
    white = np.stack([lum, lum * 0.99, np.minimum(255.0, lum * 1.01)], axis=-1)
    blended = out * (1.0 - pw[..., None]) + white * pw[..., None]
    out[a > 24] = blended[a > 24]
    return out


def _synth_puffball_cell(seed_rgb: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Fluffy radial dandelion seed-clock puffball cell with fine feathery pappus filaments and dark achene hub."""
    S = Q3_CELL
    yy, xx = np.mgrid[0:S, 0:S].astype(np.float32)
    dx = (xx - S * 0.5) / (S * 0.5 - Q3_PAD - 2.0)
    dy = (yy - S * 0.5) / (S * 0.5 - Q3_PAD - 2.0)
    r = np.hypot(dx, dy)
    ang = np.arctan2(dy, dx)

    # Multi-frequency radial seed tufts simulating dense feathery pappus umbrellas
    rays = (
        0.55
        + 0.25 * np.cos(ang * 26.0 + 0.4)
        + 0.18 * np.cos(ang * 43.0 - 1.1)
        + 0.14 * np.sin(ang * 67.0 + r * 6.0)
    )
    halo = np.clip((0.98 - r) / 0.18, 0.0, 1.0) * np.clip(rays * 0.95 + 0.22, 0.0, 1.0)
    core_soft = np.clip((0.76 - r) / 0.35, 0.0, 1.0)
    star_tips = np.clip(1.0 - np.abs(r - (0.72 + 0.14 * np.sin(ang * 19.0))) / 0.11, 0.0, 1.0) * np.clip(rays - 0.15, 0.0, 1.0)
    alpha_f = np.clip(np.maximum(halo * 0.85, np.maximum(core_soft * 0.94, star_tips * 0.98)), 0.0, 1.0)
    # Dark fuzzy centre achene disc + bright fluffy ivory-silver perimeter
    centre_w = np.clip((0.20 - r) / 0.14, 0.0, 1.0)
    outer_shade = 0.84 + 0.16 * np.clip(r, 0.0, 1.0)
    tint_r = 246.0 * outer_shade * (1.0 - centre_w) + 112.0 * centre_w
    tint_g = 245.0 * outer_shade * (1.0 - centre_w) + 98.0 * centre_w
    tint_b = 238.0 * outer_shade * (1.0 - centre_w) + 74.0 * centre_w
    # Blend subtle warm texture modulation from the real CC0 dandelion photograph
    base_lum = (0.35 * seed_rgb[:, :, 0] + 0.50 * seed_rgb[:, :, 1] + 0.15 * seed_rgb[:, :, 2]).mean()
    tex_mod = 0.94 + 0.06 * np.clip(base_lum / 180.0, 0.5, 1.2)
    rgb = np.stack([tint_r * tex_mod, tint_g * tex_mod, tint_b * tex_mod], axis=-1)
    rgb = np.clip(rgb, 0.0, 255.0).astype(np.uint8)
    alpha = np.clip(alpha_f * 255.0, 0.0, 255.0).astype(np.uint8)
    alpha[:Q3_PAD, :] = 0
    alpha[-Q3_PAD:, :] = 0
    alpha[:, :Q3_PAD] = 0
    alpha[:, -Q3_PAD:] = 0

    nx = np.clip(128.0 + dx * 48.0, 40.0, 216.0)
    ny = np.clip(128.0 - dy * 48.0, 40.0, 216.0)
    nz = np.full_like(nx, 238.0)
    nrm = np.stack([nx, ny, nz], axis=-1).astype(np.uint8)
    rgb = dilate_rgb(rgb, alpha, (238, 236, 228), passes=12)
    return rgb, nrm, alpha


def _synth_sunflower_cell(gaz_diff: np.ndarray, gaz_norm: np.ndarray, gaz_alpha: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Golden multi-ray sunflower blossom derived from CC0 gazania petals around a Fibonacci dark seed disc."""
    rgb, nrm, alpha = _extract_flower_cell(
        gaz_diff, gaz_norm, gaz_alpha, (21, 676, 351, 1001), (225, 178, 26),
        color_fn=lambda r, a: np.clip(r * np.array([1.28, 1.38, 0.35]) + np.array([28.0, 22.0, 0.0]), 0.0, 255.0),
        circular_feather=True,
    )
    S = Q3_CELL
    yy, xx = np.mgrid[0:S, 0:S].astype(np.float32)
    dx = (xx - S * 0.5) / (S * 0.5 - Q3_PAD)
    dy = (yy - S * 0.5) / (S * 0.5 - Q3_PAD)
    r = np.hypot(dx, dy)
    ang = np.arctan2(dy, dx)

    # Outer crisp golden ray ring so sunflower reads unmistakably large and bright
    petal_wave = 0.78 + 0.22 * np.abs(np.cos(ang * 10.5))
    outer_a = np.clip((petal_wave - r) / 0.12, 0.0, 1.0)
    ray_shade = 0.90 + 0.18 * np.sin(ang * 21.0) * np.clip(r, 0.3, 1.0)
    ray_rgb = np.stack([
        np.clip(246.0 * ray_shade, 0, 255),
        np.clip(192.0 * ray_shade, 0, 255),
        np.clip(24.0 * ray_shade, 0, 255),
    ], axis=-1)
    # Mix CC0 gazania texture grain into outer petals
    use_photo = (alpha > 80) & (r > 0.36)
    blended_rgb = rgb.astype(np.float32) * 0.45 + ray_rgb * 0.55
    out_rgb = np.where(use_photo[..., None], blended_rgb, ray_rgb)
    out_a = np.clip(np.maximum(alpha.astype(np.float32) * 0.7, outer_a * 255.0), 0, 255).astype(np.uint8)

    # Dark Fibonacci seed disc centre (radius 0.40)
    disc = np.clip((0.41 - r) / 0.06, 0.0, 1.0)
    spiral_a = 0.5 + 0.5 * np.sin(ang * 13.0 + r * 42.0) * np.cos(ang * 21.0 - r * 36.0)
    ring_gold = np.clip(1.0 - np.abs(r - 0.36) / 0.055, 0.0, 1.0)
    disc_rgb = np.stack([
        48.0 + 48.0 * spiral_a + 96.0 * ring_gold,
        28.0 + 28.0 * spiral_a + 64.0 * ring_gold,
        12.0 + 10.0 * spiral_a + 14.0 * ring_gold,
    ], axis=-1)
    out_rgb = out_rgb * (1.0 - disc[..., None]) + disc_rgb * disc[..., None]
    out_rgb = np.clip(out_rgb, 0, 255).astype(np.uint8)
    out_a[:Q3_PAD, :] = 0
    out_a[-Q3_PAD:, :] = 0
    out_a[:, :Q3_PAD] = 0
    out_a[:, -Q3_PAD:] = 0

    nx = np.clip(nrm[:, :, 0].astype(np.float32) * (1.0 - disc) + (128.0 + dx * 60.0) * disc, 32, 224)
    ny = np.clip(nrm[:, :, 1].astype(np.float32) * (1.0 - disc) + (128.0 - dy * 60.0) * disc, 32, 224)
    nz = np.full_like(nx, 232.0)
    out_nrm = np.stack([nx, ny, nz], axis=-1).astype(np.uint8)
    out_rgb = dilate_rgb(out_rgb, out_a, (232, 182, 28), passes=12)
    return out_rgb, out_nrm, out_a


def _build_q3_flower_atlas(ce_diff_p: Path, ce_norm_p: Path, ce_alpha_p: Path,
                           cache_dir: Path) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Build 1024x1024 Q3 as a 4x4 grid of 256x256 CC0 Poly Haven flower & leaf sprites."""
    def load_set(diff_p: Path, norm_p: Path, alpha_p: Path):
        d = np.asarray(Image.open(diff_p).convert("RGB").resize((1024, 1024), Image.Resampling.LANCZOS), dtype=np.float32)
        n = np.asarray(Image.open(norm_p).convert("RGB").resize((1024, 1024), Image.Resampling.LANCZOS), dtype=np.float32)
        a = np.asarray(Image.open(alpha_p).convert("L").resize((1024, 1024), Image.Resampling.LANCZOS), dtype=np.uint8)
        return d, n, a

    ce_d, ce_n, ce_a = load_set(ce_diff_p, ce_norm_p, ce_alpha_p)
    da_d, da_n, da_a = load_set(
        cache_dir / "dandelion_01" / "dandelion_01_diff_1k.jpg",
        cache_dir / "dandelion_01" / "dandelion_01_nor_gl_1k.jpg",
        cache_dir / "dandelion_01" / "dandelion_01_alpha_1k.png",
    )
    ga_d, ga_n, ga_a = load_set(
        cache_dir / "flower_gazania" / "flower_gazania_diff_1k.jpg",
        cache_dir / "flower_gazania" / "flower_gazania_nor_gl_1k.jpg",
        cache_dir / "flower_gazania" / "flower_gazania_alpha_1k.png",
    )
    ur_d, ur_n, ur_a = load_set(
        cache_dir / "flower_ursinia" / "flower_ursinia_diff_1k.jpg",
        cache_dir / "flower_ursinia" / "flower_ursinia_nor_gl_1k.jpg",
        cache_dir / "flower_ursinia" / "flower_ursinia_alpha_1k.png",
    )
    pe_d, pe_n, pe_a = load_set(
        cache_dir / "periwinkle_plant" / "periwinkle_plant_diff_1k.jpg",
        cache_dir / "periwinkle_plant" / "periwinkle_plant_nor_gl_1k.jpg",
        cache_dir / "periwinkle_plant" / "periwinkle_plant_alpha_1k.png",
    )
    em_d, em_n, em_a = load_set(
        cache_dir / "flower_empodium" / "flower_empodium_diff_1k.jpg",
        cache_dir / "flower_empodium" / "flower_empodium_nor_gl_1k.jpg",
        cache_dir / "flower_empodium" / "flower_empodium_alpha_1k.png",
    )

    q3_rgb = np.zeros((1024, 1024, 3), dtype=np.uint8)
    q3_nrm = np.full((1024, 1024, 3), [128, 128, 255], dtype=np.uint8)
    q3_a   = np.zeros((1024, 1024), dtype=np.uint8)

    def place(cell: tuple[int, int], data: tuple[np.ndarray, np.ndarray, np.ndarray], name: str):
        c_rgb, c_nrm, c_a = data
        col, row = cell
        ox, oy = col * Q3_CELL, row * Q3_CELL
        q3_rgb[oy:oy + Q3_CELL, ox:ox + Q3_CELL] = c_rgb
        q3_nrm[oy:oy + Q3_CELL, ox:ox + Q3_CELL] = c_nrm
        q3_a[oy:oy + Q3_CELL, ox:ox + Q3_CELL] = c_a
        opq = (c_a > 128).mean() * 100.0
        mean = c_rgb[c_a > 128].mean(axis=0).round(0).tolist() if (c_a > 128).any() else [0, 0, 0]
        print(f"    Q3 cell({col},{row}) {name:16s}: opq={opq:4.1f}% rgb={mean}")

    # Row 0: buttercup, oxeye daisy, dandelion, seed puffball
    place(C_BUTTERCUP, _extract_flower_cell(ce_d, ce_n, ce_a, BLOSSOM_BOXES[0], (230, 192, 24),
                                            lambda r, a: np.clip(r * 1.24, 0, 255)), "buttercup")
    place(C_OXEYE, _extract_flower_cell(ce_d, ce_n, ce_a, BLOSSOM_BOXES[1], (242, 242, 236),
                                        lambda r, a: _whiten_outer_petals(r, a, 0.22, 0.42)), "oxeye_daisy")
    place(C_DANDELION, _extract_flower_cell(da_d, da_n, da_a, (591, 22, 806, 262), (242, 198, 22),
                                            lambda r, a: np.clip(r * np.array([1.28, 1.32, 0.80]), 0, 255)), "dandelion")
    place(C_PUFFBALL, _synth_puffball_cell(da_d[22:262, 591:806]), "puffball")

    # Row 1: flame gazania, gold gazania, ursinia, white cosmos
    place(C_GAZANIA_ORN, _extract_flower_cell(ga_d, ga_n, ga_a, (21, 676, 351, 1001), (228, 114, 24),
                                              lambda r, a: np.clip(r * np.array([1.30, 1.18, 0.90]), 0, 255)), "gazania_orange")
    place(C_GAZANIA_GLD, _extract_flower_cell(ga_d, ga_n, ga_a, (398, 747, 646, 997), (238, 178, 32),
                                              lambda r, a: np.clip(r * np.array([1.36, 1.56, 1.05]), 0, 255)), "gazania_gold")
    place(C_URSINIA, _extract_flower_cell(ur_d, ur_n, ur_a, (484, 232, 796, 498), (232, 134, 42),
                                          lambda r, a: np.clip(r * np.array([1.28, 1.24, 1.02]), 0, 255)), "ursinia_amber")
    place(C_COSMOS_WHT, _extract_flower_cell(ur_d, ur_n, ur_a, (484, 232, 796, 498), (246, 244, 240),
                                             lambda r, a: _whiten_outer_petals(r, a, 0.20, 0.34)), "cosmos_white")

    # Row 2: blue-violet periwinkle, rose-lilac phlox/heather, gold star-lily, ivory star-lily
    def to_vinca_blue(r: np.ndarray, a: np.ndarray) -> np.ndarray:
        lum = 0.35 * r[:, :, 0] + 0.45 * r[:, :, 1] + 0.20 * r[:, :, 2]
        out = np.stack([lum * 0.62 + 30.0, lum * 0.72 + 44.0, lum * 1.48 + 78.0], axis=-1)
        return np.clip(out, 0, 255)

    def to_phlox_lilac(r: np.ndarray, a: np.ndarray) -> np.ndarray:
        out = r * np.array([1.22, 1.18, 1.32]) + np.array([16.0, 12.0, 28.0])
        return np.clip(out, 0, 255)

    place(C_PERIWINKLE, _extract_flower_cell(pe_d, pe_n, pe_a, (295, 252, 539, 500), (112, 126, 224),
                                             to_vinca_blue), "periwinkle_blue")
    place(C_PHLOX_LILAC, _extract_flower_cell(pe_d, pe_n, pe_a, (815, 612, 990, 791), (206, 108, 186),
                                              to_phlox_lilac), "phlox_lilac")
    place(C_LILY_GOLD, _extract_flower_cell(em_d, em_n, em_a, (592, 526, 774, 717), (232, 206, 78),
                                            lambda r, a: np.clip(r * np.array([1.38, 1.30, 0.76]), 0, 255)), "star_lily_gold")
    place(C_LILY_IVORY, _extract_flower_cell(em_d, em_n, em_a, (599, 768, 773, 959), (242, 236, 224),
                                             lambda r, a: _whiten_outer_petals(r, a, 0.14, 0.34)), "star_lily_ivory")

    # Row 3: velvet crimson poppy/rose/tulip, sunflower, broad glossy garden leaf, solid green stem strip
    def to_velvet_crimson(r: np.ndarray, a: np.ndarray) -> np.ndarray:
        h, w, _ = r.shape
        yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
        rn = np.hypot((xx - w * 0.5) / max(1.0, w * 0.5), (yy - h * 0.5) / max(1.0, h * 0.5))
        eye = np.clip((0.24 - rn) / 0.12, 0.0, 1.0)
        lum = 0.45 * r[:, :, 0] + 0.35 * r[:, :, 1] + 0.20 * r[:, :, 2]
        petal = np.stack([np.clip(lum * 1.48 + 46.0, 0, 255),
                          np.clip(lum * 0.26 + 10.0, 0, 255),
                          np.clip(lum * 0.30 + 14.0, 0, 255)], axis=-1)
        dark = np.array([42.0, 10.0, 14.0], dtype=np.float32)
        return np.clip(petal * (1.0 - eye[..., None] * 0.85) + dark * (eye[..., None] * 0.85), 0, 255)

    place(C_VELVET_RED, _extract_flower_cell(pe_d, pe_n, pe_a, (295, 252, 539, 500), (206, 36, 44),
                                             to_velvet_crimson), "velvet_crimson")
    place(C_SUNFLOWER, _synth_sunflower_cell(ga_d, ga_n, ga_a), "sunflower")
    place(C_BROAD_LEAF, _extract_flower_cell(pe_d, pe_n, pe_a, (324, 819, 624, 993), (68, 108, 34),
                                             lambda r, a: np.clip(r * np.array([0.92, 1.24, 1.55]) + np.array([6.0, 14.0, 8.0]), 0, 255)), "broad_leaf")

    # Fill stem strip interior solidly so curved 3D stems map cleanly along V
    sx0, sy0, sx1, sy1 = STEM_BOX
    stem_crop = np.clip(ce_d[sy0:sy1, sx0:sx1] * np.array([0.94, 1.18, 0.92]), 0, 255).astype(np.uint8)
    stem_n_crop = np.clip(ce_n[sy0:sy1, sx0:sx1], 0, 255).astype(np.uint8)
    inner = Q3_CELL - 2 * Q3_PAD
    s_rgb = np.full((Q3_CELL, Q3_CELL, 3), [74, 114, 38], dtype=np.uint8)
    s_nrm = np.full((Q3_CELL, Q3_CELL, 3), [128, 128, 255], dtype=np.uint8)
    s_a   = np.zeros((Q3_CELL, Q3_CELL), dtype=np.uint8)
    s_rgb[Q3_PAD:Q3_PAD + inner, Q3_PAD:Q3_PAD + inner] = np.asarray(
        Image.fromarray(stem_crop, "RGB").resize((inner, inner), Image.Resampling.BILINEAR)
    )
    s_nrm[Q3_PAD:Q3_PAD + inner, Q3_PAD:Q3_PAD + inner] = np.asarray(
        Image.fromarray(stem_n_crop, "RGB").resize((inner, inner), Image.Resampling.BILINEAR)
    )
    s_a[Q3_PAD:Q3_PAD + inner, Q3_PAD:Q3_PAD + inner] = 255
    s_rgb = dilate_rgb(s_rgb, s_a, (74, 114, 38), passes=10)
    place(C_STEM_STRIP, (s_rgb, s_nrm, s_a), "stem_strip")
    return q3_rgb, q3_nrm, q3_a


class _GeoBuilder:
    """Compact Z-up botanical geometry builder keeping every flower prototype <= ~160 verts."""
    def __init__(self):
        self.pos: list[tuple[float, float, float]] = []
        self.nrm: list[tuple[float, float, float]] = []
        self.uv:  list[tuple[float, float]] = []
        self.tris: list[tuple[int, int, int]] = []

    def add_stem(self, p0: np.ndarray, p1: np.ndarray, p2: np.ndarray, hw0: float, hw1: float, hw2: float,
                 az: float, cell: tuple[int, int] = C_STEM_STRIP):
        # Single curved tapered ribbon (6 verts, 4 tris) — reads cleanly side-on at 50% lower vertex cost
        su0, sv_bot = _q3_cell_uv(cell, 0.25, 0.0)
        su1, sv_top = _q3_cell_uv(cell, 0.75, 1.0)
        ca, sa = math.cos(az), math.sin(az)
        perp = np.array([-sa, ca, 0.0], dtype=np.float64)
        vbase = len(self.pos)
        for t, pt, hw in ((0.0, p0, hw0), (0.5, p1, hw1), (1.0, p2, hw2)):
            vv = sv_bot + (sv_top - sv_bot) * t
            for col_i, sgn in enumerate((-1.0, 1.0)):
                p = pt + perp * (sgn * hw)
                dn = _norm3(np.array([0.24 * p[0], 0.24 * p[1], 0.96], dtype=np.float64))
                self.pos.append(tuple(p))
                self.nrm.append(tuple(dn))
                self.uv.append((su0 if col_i == 0 else su1, vv))
        for r in range(2):
            i0 = vbase + r * 2
            self.tris.append((i0, i0 + 1, i0 + 3))
            self.tris.append((i0, i0 + 3, i0 + 2))

    def add_leaf_card(self, origin: np.ndarray, dir_xy: np.ndarray, length: float, width: float,
                      pitch_deg: float, arch: float, cell: tuple[int, int] = C_BROAD_LEAF):
        # 4-vert pitched & arched botanical leaf quad (4 verts, 2 tris)
        lu0, lv0 = _q3_cell_uv(cell, 0.0, 0.0)
        lu1, lv1 = _q3_cell_uv(cell, 1.0, 1.0)
        fwd = _norm3(np.array([dir_xy[0], dir_xy[1], math.tan(math.radians(pitch_deg))], dtype=np.float64))
        side = _norm3(np.cross(np.array([0.0, 0.0, 1.0]), fwd))
        up = _norm3(np.cross(fwd, side))
        n = _norm3(up * 0.72 + np.array([0.0, 0.0, 0.65]))
        hw = width * 0.52
        vb = len(self.pos)
        tip = origin + fwd * length - up * arch
        self.pos.extend((
            tuple(origin - side * (hw * 0.7)),
            tuple(origin + side * (hw * 0.7)),
            tuple(tip - side * hw),
            tuple(tip + side * hw),
        ))
        self.nrm.extend((tuple(n),) * 4)
        self.uv.extend(((lu0, lv0), (lu1, lv0), (lu0, lv1), (lu1, lv1)))
        self.tris.append((vb, vb + 1, vb + 3))
        self.tris.append((vb, vb + 3, vb + 2))

    def add_blossom_cup(self, centre: np.ndarray, bn: np.ndarray, radius: float, cup_depth: float,
                        roll: float, cell: tuple[int, int], up_bias: float = 0.55):
        # 5-vert, 4-tri 3D cupped blossom pyramid (depressed centre + 4 lifted corners)
        bn = _norm3(bn)
        bu0, bvb = _q3_cell_uv(cell, 0.0, 0.0)
        bu1, bvt = _q3_cell_uv(cell, 1.0, 1.0)
        u_ref = _norm3(np.cross(np.array([0.0, 0.0, 1.0]), bn)) if abs(bn[2]) < 0.99 else np.array([1.0, 0.0, 0.0])
        v_ref = _norm3(np.cross(bn, u_ref))
        bu_ax = u_ref * math.cos(roll) + v_ref * math.sin(roll)
        bv_ax = -u_ref * math.sin(roll) + v_ref * math.cos(roll)
        blossom_n = _norm3(bn * (1.0 - up_bias) + np.array([0.0, 0.0, 1.0]) * up_bias)

        vb = len(self.pos)
        self.pos.append(tuple(centre - bn * cup_depth))
        self.nrm.append(tuple(blossom_n))
        self.uv.append(((bu0 + bu1) * 0.5, (bvb + bvt) * 0.5))
        for gu, gv in ((-1.0, -1.0), (1.0, -1.0), (1.0, 1.0), (-1.0, 1.0)):
            p = centre + bu_ax * (gu * radius) + bv_ax * (gv * radius) + bn * (cup_depth * 0.65)
            self.pos.append(tuple(p))
            self.nrm.append(tuple(blossom_n))
            self.uv.append((bu0 + (bu1 - bu0) * (gu * 0.5 + 0.5),
                            bvb + (bvt - bvb) * (gv * 0.5 + 0.5)))
        for k in range(4):
            self.tris.append((vb, vb + 1 + k, vb + 1 + ((k + 1) % 4)))

    def add_goblet(self, base: np.ndarray, axis: np.ndarray, radius: float, height: float,
                   cell: tuple[int, int], sides: int = 4, open_top: float = 1.25):
        """Compact 3D upright enclosed goblet/tulip or hanging bell cup (3 verts/petal)."""
        axis = _norm3(axis)
        u_ax = _norm3(np.cross(np.array([0.0, 0.0, 1.0]), axis)) if abs(axis[2]) < 0.99 else np.array([1.0, 0.0, 0.0])
        v_ax = _norm3(np.cross(axis, u_ax))
        pu0, pv0 = _q3_cell_uv(cell, 0.18, 0.14)
        pu1, pv1 = _q3_cell_uv(cell, 0.82, 0.86)
        pmu = (pu0 + pu1) * 0.5
        for k in range(sides):
            ang = (2.0 * math.pi * k) / sides
            rd = u_ax * math.cos(ang) + v_ax * math.sin(ang)
            sd = -u_ax * math.sin(ang) + v_ax * math.cos(ang)
            tw = radius * 0.92
            p_b = base + rd * (radius * 0.22)
            p_m0 = base + axis * (height * 0.55) + rd * (radius * 0.96) - sd * tw
            p_m1 = base + axis * (height * 0.55) + rd * (radius * 0.96) + sd * tw
            p_t  = base + axis * height + rd * (radius * open_top)
            n = _norm3(rd * 0.65 + np.array([0.0, 0.0, 0.65]))
            vb = len(self.pos)
            self.pos.extend((tuple(p_b), tuple(p_m0), tuple(p_m1), tuple(p_t)))
            self.nrm.extend((tuple(n),) * 4)
            self.uv.extend(((pmu, pv0), (pu0, (pv0 + pv1) * 0.52), (pu1, (pv0 + pv1) * 0.52), (pmu, pv1)))
            self.tris.append((vb, vb + 1, vb + 2))
            self.tris.append((vb + 1, vb + 3, vb + 2))

    def finalize(self, group_id: int, nat_h: float) -> dict:
        pos = np.array(self.pos, dtype=np.float64)
        nrm = np.array(self.nrm, dtype=np.float64)
        uv  = np.array(self.uv, dtype=np.float64)
        tris = np.array(self.tris, dtype=np.int64)
        tan = compute_tangents(pos, nrm, uv, tris)
        verts = np.empty((len(pos), 12), dtype=np.float32)
        verts[:, 0:3]   = pos.astype(np.float32)
        verts[:, 3:6]   = nrm.astype(np.float32)
        verts[:, 6:10]  = tan
        verts[:, 10:12] = uv.astype(np.float32)
        nat_r = float(np.hypot(pos[:, 0], pos[:, 1]).max()) if len(pos) else 0.35
        return {
            "group": group_id,
            "verts": verts,
            "indices": tris.ravel().astype(np.uint16),
            "nat_h": float(nat_h),
            "nat_r": nat_r,
        }


def _jitter(variant: int, k: int, a: int, b: int, m: int) -> float:
    return ((variant * a + k * b + 17) % m) / float(m - 1)


def build_wildflower_spray(variant: int, group_id: int = 3) -> dict:
    """Group 3: mixed wildflower sprays (buttercup, oxeye daisy, flame gazania, periwinkle)."""
    seqs = (
        (5, (C_BUTTERCUP, C_BUTTERCUP, C_OXEYE, C_BUTTERCUP, C_OXEYE)),
        (6, (C_OXEYE, C_COSMOS_WHT, C_BUTTERCUP, C_OXEYE, C_PERIWINKLE, C_COSMOS_WHT)),
        (5, (C_GAZANIA_ORN, C_GAZANIA_GLD, C_OXEYE, C_PERIWINKLE, C_GAZANIA_ORN)),
        (5, (C_PERIWINKLE, C_PHLOX_LILAC, C_OXEYE, C_PERIWINKLE, C_BUTTERCUP)),
    )
    count, seq = seqs[variant % len(seqs)]
    gb = _GeoBuilder()
    for k in range(count):
        h1, h2, h3 = _jitter(variant, k, 131, 73, 97), _jitter(variant, k, 197, 53, 89), _jitter(variant, k, 251, 41, 83)
        az = (2.0 * math.pi * k) / count + (h1 - 0.5) * 0.42 + variant * 0.37
        ca, sa = math.cos(az), math.sin(az)
        r0, r2 = 0.02 + 0.04 * h2, 0.16 + 0.28 * h3
        bz = 0.72 + 0.26 * ((k % 3) * 0.34 + h1 * 0.30)
        p0 = np.array([ca * r0, sa * r0, 0.0])
        p2 = np.array([ca * r2, sa * r2, bz])
        p1 = np.array([(p0[0] + p2[0]) * 0.45, (p0[1] + p2[1]) * 0.45, bz * 0.52])
        gb.add_stem(p0, p1, p2, 0.015, 0.012, 0.010, az)
        tilt = math.radians(20.0 + 24.0 * h2)
        bn = np.array([ca * math.sin(tilt), sa * math.sin(tilt), math.cos(tilt)])
        gb.add_blossom_cup(p2, bn, 0.11 + 0.03 * h3, 0.022, (h1 * 2.0 - 1.0) * math.pi, seq[k % len(seq)])
    return gb.finalize(group_id, 0.46)


def build_dandelion_clump(variant: int, group_id: int = 4) -> dict:
    """Group 4: basal rosette + multi-head golden dandelions & 3D spherical white seed puffballs."""
    gb = _GeoBuilder()
    is_puff = (variant % 2 == 1)
    # Basal rosette of radiating dark-green leaves
    for l in range(6):
        az = (2.0 * math.pi * l) / 6.0 + variant * 0.41
        gb.add_leaf_card(np.array([0.0, 0.0, 0.04]), np.array([math.cos(az), math.sin(az)]), 0.34, 0.15, 22.0, 0.08)
    count = 4 if is_puff else 5
    for k in range(count):
        h1, h2, h3 = _jitter(variant, k, 139, 71, 97), _jitter(variant, k, 211, 59, 89), _jitter(variant, k, 263, 47, 83)
        az = (2.0 * math.pi * k) / count + variant * 0.53 + (h1 - 0.5) * 0.40
        ca, sa = math.cos(az), math.sin(az)
        r2 = 0.14 + 0.24 * h3
        bz = (0.76 if is_puff else 0.62) + 0.24 * h2
        p0 = np.array([ca * 0.03, sa * 0.03, 0.0])
        p2 = np.array([ca * r2, sa * r2, bz])
        p1 = np.array([p2[0] * 0.42, p2[1] * 0.42, bz * 0.54])
        gb.add_stem(p0, p1, p2, 0.016, 0.013, 0.011, az)
        if is_puff and k % 3 != 0:
            # 3-plane intersecting sphere for volumetric seed-clock puffball from every viewing angle!
            pr = 0.13 + 0.025 * h1
            gb.add_blossom_cup(p2, np.array([0.0, 0.0, 1.0]), pr, 0.0, h1 * math.pi, C_PUFFBALL, up_bias=0.75)
            gb.add_blossom_cup(p2, np.array([ca, sa, 0.12]), pr, 0.0, 0.4, C_PUFFBALL, up_bias=0.65)
            gb.add_blossom_cup(p2, np.array([-sa, ca, 0.12]), pr, 0.0, 1.1, C_PUFFBALL, up_bias=0.65)
        else:
            tilt = math.radians(16.0 + 22.0 * h2)
            gb.add_blossom_cup(p2, np.array([ca * math.sin(tilt), sa * math.sin(tilt), math.cos(tilt)]),
                               0.125 + 0.025 * h3, 0.018, h1 * math.pi, C_DANDELION)
    return gb.finalize(group_id, 0.44)


def build_gazania_clump(variant: int, group_id: int = 5) -> dict:
    """Group 5: lush low foliage tuft + vibrant cupped flame-orange, sun-gold & ursinia sunburst blooms."""
    gb = _GeoBuilder()
    for l in range(7):
        az = (2.0 * math.pi * l) / 7.0 + variant * 0.29
        gb.add_leaf_card(np.array([0.0, 0.0, 0.03]), np.array([math.cos(az), math.sin(az)]), 0.36, 0.14, 30.0, 0.09)
    cells = (
        (C_GAZANIA_ORN, C_GAZANIA_GLD, C_GAZANIA_ORN, C_URSINIA, C_GAZANIA_GLD),
        (C_GAZANIA_GLD, C_URSINIA, C_GAZANIA_ORN, C_GAZANIA_GLD, C_URSINIA),
        (C_URSINIA, C_GAZANIA_ORN, C_URSINIA, C_GAZANIA_GLD, C_GAZANIA_ORN),
        (C_GAZANIA_ORN, C_GAZANIA_ORN, C_URSINIA, C_GAZANIA_GLD, C_GAZANIA_ORN),
    )[variant % 4]
    for k, cell in enumerate(cells):
        h1, h2, h3 = _jitter(variant, k, 127, 83, 97), _jitter(variant, k, 191, 61, 89), _jitter(variant, k, 241, 43, 83)
        az = (2.0 * math.pi * k) / len(cells) + variant * 0.62 + (h1 - 0.5) * 0.35
        ca, sa = math.cos(az), math.sin(az)
        r2 = 0.14 + 0.24 * h3
        bz = 0.58 + 0.34 * h2
        gb.add_stem(np.array([ca * 0.03, sa * 0.03, 0.0]),
                    np.array([ca * r2 * 0.45, sa * r2 * 0.45, bz * 0.55]),
                    np.array([ca * r2, sa * r2, bz]), 0.017, 0.014, 0.011, az)
        tilt = math.radians(18.0 + 26.0 * h2)
        gb.add_blossom_cup(np.array([ca * r2, sa * r2, bz]),
                           np.array([ca * math.sin(tilt), sa * math.sin(tilt), math.cos(tilt)]),
                           0.165 + 0.03 * h3, 0.030, h1 * math.pi, cell)
    return gb.finalize(group_id, 0.46)


def build_periwinkle_bluebell(variant: int, group_id: int = 6) -> dict:
    """Group 6: glossy broad-leaf creeper + 5-petal blue-violet Vinca & arching nodding bluebell stems."""
    gb = _GeoBuilder()
    n_leaves = 8 if variant % 2 == 0 else 6
    for l in range(n_leaves):
        az = (2.0 * math.pi * l) / float(n_leaves) + variant * 0.33
        r0 = 0.04 + 0.08 * (l % 2)
        gb.add_leaf_card(np.array([math.cos(az) * r0, math.sin(az) * r0, 0.04 + 0.05 * (l % 3)]),
                         np.array([math.cos(az), math.sin(az)]), 0.36, 0.21, 24.0, 0.09)
    if variant % 2 == 0:
        # Periwinkle Vinca groundcover blossoms
        for k in range(6):
            h1, h2 = _jitter(variant, k, 149, 67, 97), _jitter(variant, k, 223, 53, 89)
            az = (2.0 * math.pi * k) / 6.0 + variant * 0.45
            ca, sa = math.cos(az), math.sin(az)
            r2 = 0.16 + 0.26 * h2
            bz = 0.34 + 0.36 * h1
            gb.add_stem(np.array([ca * 0.04, sa * 0.04, 0.0]),
                        np.array([ca * r2 * 0.5, sa * r2 * 0.5, bz * 0.55]),
                        np.array([ca * r2, sa * r2, bz]), 0.015, 0.012, 0.010, az)
            tilt = math.radians(22.0 + 24.0 * h1)
            gb.add_blossom_cup(np.array([ca * r2, sa * r2, bz]),
                               np.array([ca * math.sin(tilt), sa * math.sin(tilt), math.cos(tilt)]),
                               0.13 + 0.02 * h2, 0.020, h1 * math.pi, C_PERIWINKLE if k % 4 != 3 else C_PHLOX_LILAC)
    else:
        # Arching stems hung with nodding 3D bell-shaped bluebells (compact <=170v!)
        for k in range(3):
            h1, h2 = _jitter(variant, k, 157, 79, 97), _jitter(variant, k, 229, 47, 89)
            az = (2.0 * math.pi * k) / 3.0 + variant * 0.51 + (h1 - 0.5) * 0.35
            ca, sa = math.cos(az), math.sin(az)
            r2 = 0.24 + 0.16 * h2
            bz = 0.88 + 0.12 * h1
            p0 = np.array([ca * 0.03, sa * 0.03, 0.0])
            p1 = np.array([ca * r2 * 0.35, sa * r2 * 0.35, bz * 0.72])
            p2 = np.array([ca * r2, sa * r2, bz * 0.90])
            gb.add_stem(p0, p1, p2, 0.016, 0.013, 0.010, az)
            n_bells = 3 if k < 2 else 2
            for b in range(n_bells):
                t = 0.52 + (0.23 * b if n_bells == 3 else 0.38 * b)
                bp = (1.0 - t) ** 2 * p0 + 2.0 * (1.0 - t) * t * p1 + t * t * p2
                drop_axis = np.array([ca * 0.28, sa * 0.28, -0.96])
                gb.add_goblet(bp, drop_axis, 0.062 + 0.01 * (n_bells - 1 - b), 0.115, C_PERIWINKLE, sides=4, open_top=1.45)
    return gb.finalize(group_id, 0.45)


def build_lavender_heather(variant: int, group_id: int = 7) -> dict:
    """Group 7: branching leafy base + 6 tall vertical 3D lavender & rose-heather spikes (compact <=150v)."""
    gb = _GeoBuilder()
    for l in range(6):
        az = (2.0 * math.pi * l) / 6.0 + variant * 0.27
        gb.add_leaf_card(np.array([0.0, 0.0, 0.02]), np.array([math.cos(az), math.sin(az)]), 0.32, 0.12, 46.0, 0.06)
    cell_a = C_PERIWINKLE if variant % 2 == 0 else C_PHLOX_LILAC
    cell_b = C_PHLOX_LILAC if variant % 2 == 0 else C_PERIWINKLE
    n_spikes = 6
    for k in range(n_spikes):
        h1, h2 = _jitter(variant, k, 163, 73, 97), _jitter(variant, k, 233, 41, 89)
        az = (2.0 * math.pi * k) / n_spikes + variant * 0.43 + (h1 - 0.5) * 0.30
        ca, sa = math.cos(az), math.sin(az)
        lean = 0.14 + 0.22 * h2
        top_z = 0.80 + 0.20 * h1
        p0 = np.array([ca * 0.03, sa * 0.03, 0.0])
        p1 = np.array([ca * lean * 0.42, sa * lean * 0.42, top_z * 0.50])
        p2 = np.array([ca * lean, sa * lean, top_z])
        gb.add_stem(p0, p1, p2, 0.015, 0.012, 0.008, az)
        # 2 crossed vertical tapered floret cards along upper spike + 1 crown cap
        mid_t = 0.50
        mp = (1.0 - mid_t) ** 2 * p0 + 2.0 * (1.0 - mid_t) * mid_t * p1 + mid_t * mid_t * p2
        spike_dir = _norm3(p2 - mp)
        c = cell_a if k % 3 != 0 else cell_b
        gb.add_leaf_card(mp, np.array([ca, sa]), top_z * 0.52, 0.125, 76.0, 0.01, cell=c)
        gb.add_leaf_card(mp, np.array([-sa, ca]), top_z * 0.50, 0.115, 76.0, 0.01, cell=cell_b if c == cell_a else cell_a)
        gb.add_blossom_cup(p2, spike_dir, 0.072, -0.018, az + h1, c, up_bias=0.6)
    return gb.finalize(group_id, 0.56)


def build_poppy_daisy(variant: int, group_id: int = 8) -> dict:
    """Group 8: deeply cupped 3D crimson-scarlet poppies w/ dark eyes + tall white oxeye/cosmos daisies."""
    gb = _GeoBuilder()
    for l in range(6):
        az = (2.0 * math.pi * l) / 6.0 + variant * 0.37
        gb.add_leaf_card(np.array([0.0, 0.0, 0.03]), np.array([math.cos(az), math.sin(az)]), 0.34, 0.14, 34.0, 0.08)
    count = 5
    for k in range(count):
        h1, h2, h3 = _jitter(variant, k, 173, 67, 97), _jitter(variant, k, 239, 53, 89), _jitter(variant, k, 271, 47, 83)
        az = (2.0 * math.pi * k) / count + variant * 0.49 + (h1 - 0.5) * 0.40
        ca, sa = math.cos(az), math.sin(az)
        r2 = 0.16 + 0.26 * h3
        bz = 0.70 + 0.30 * h2
        p2 = np.array([ca * r2, sa * r2, bz])
        gb.add_stem(np.array([ca * 0.02, sa * 0.02, 0.0]),
                    np.array([ca * r2 * 0.45, sa * r2 * 0.45, bz * 0.54]),
                    p2, 0.014, 0.011, 0.009, az)
        tilt = math.radians(16.0 + 22.0 * h2)
        bn = np.array([ca * math.sin(tilt), sa * math.sin(tilt), math.cos(tilt)])
        is_poppy = ((variant + k) % 2 == 0)
        if is_poppy:
            gb.add_goblet(p2 - bn * 0.03, bn, 0.135 + 0.025 * h3, 0.115, C_VELVET_RED, sides=4, open_top=1.35)
            gb.add_blossom_cup(p2, bn, 0.13 + 0.02 * h3, 0.048, h1 * math.pi, C_VELVET_RED)
        else:
            gb.add_blossom_cup(p2, bn, 0.135 + 0.025 * h3, 0.020, h1 * math.pi,
                               C_OXEYE if k % 2 == 0 else C_COSMOS_WHT)
    return gb.finalize(group_id, 0.54)


def build_rose_garden(variant: int, group_id: int = 9) -> dict:
    """Group 9: glossy broad-leaf garden bush + 4 concentric 2-layer 3D cupped crimson/blush roses (compact <=150v)."""
    gb = _GeoBuilder()
    for l in range(6):
        az = (2.0 * math.pi * l) / 6.0 + variant * 0.25
        zh = 0.10 + 0.28 * ((l % 3) * 0.5)
        gb.add_leaf_card(np.array([math.cos(az) * 0.08, math.sin(az) * 0.08, zh]),
                         np.array([math.cos(az), math.sin(az)]), 0.36, 0.22, 26.0 + 14.0 * (l % 2), 0.08)
    rose_cells = (C_VELVET_RED, C_PHLOX_LILAC, C_VELVET_RED, C_LILY_IVORY, C_PHLOX_LILAC)
    for k in range(4):
        h1, h2 = _jitter(variant, k, 179, 71, 97), _jitter(variant, k, 241, 59, 89)
        az = (2.0 * math.pi * k) / 4.0 + variant * 0.57
        ca, sa = math.cos(az), math.sin(az)
        r2 = 0.12 + 0.24 * h2
        bz = 0.62 + 0.34 * h1
        p2 = np.array([ca * r2, sa * r2, bz])
        gb.add_stem(np.array([ca * 0.04, sa * 0.04, 0.0]),
                    np.array([ca * r2 * 0.45, sa * r2 * 0.45, bz * 0.52]),
                    p2, 0.018, 0.015, 0.012, az)
        tilt = math.radians(18.0 + 22.0 * h2)
        bn = _norm3(np.array([ca * math.sin(tilt), sa * math.sin(tilt), math.cos(tilt)]))
        cell = rose_cells[(k + variant) % len(rose_cells)]
        # Concentric 2-layer cupped 3D rose bloom + inner bud goblet!
        gb.add_blossom_cup(p2, bn, 0.155, 0.048, h1 * math.pi, cell)
        gb.add_blossom_cup(p2 + bn * 0.028, bn, 0.105, 0.038, h1 * math.pi + 0.85, cell)
        gb.add_goblet(p2 + bn * 0.010, bn, 0.068, 0.088, cell, sides=4, open_top=0.90)
    return gb.finalize(group_id, 0.60)


def build_tulip_lily(variant: int, group_id: int = 10) -> dict:
    """Group 10: sheathing upright lance leaves + enclosed 6-tepal 3D tulip goblets & star-lilies."""
    gb = _GeoBuilder()
    for l in range(6):
        az = (2.0 * math.pi * l) / 6.0 + variant * 0.39
        gb.add_leaf_card(np.array([math.cos(az) * 0.04, math.sin(az) * 0.04, 0.02]),
                         np.array([math.cos(az), math.sin(az)]), 0.46, 0.13, 66.0, 0.06)
    palette = (
        (C_VELVET_RED, C_LILY_GOLD, C_PHLOX_LILAC, C_VELVET_RED),
        (C_LILY_GOLD, C_LILY_IVORY, C_GAZANIA_ORN, C_LILY_GOLD),
        (C_PHLOX_LILAC, C_VELVET_RED, C_LILY_IVORY, C_PHLOX_LILAC),
        (C_LILY_IVORY, C_LILY_GOLD, C_VELVET_RED, C_LILY_IVORY),
    )[variant % 4]
    for k, cell in enumerate(palette):
        h1, h2 = _jitter(variant, k, 181, 61, 97), _jitter(variant, k, 251, 47, 89)
        az = (2.0 * math.pi * k) / len(palette) + variant * 0.61
        ca, sa = math.cos(az), math.sin(az)
        r2 = 0.12 + 0.18 * h2
        bz = 0.64 + 0.24 * h1
        p2 = np.array([ca * r2, sa * r2, bz])
        gb.add_stem(np.array([ca * 0.03, sa * 0.03, 0.0]),
                    np.array([ca * r2 * 0.45, sa * r2 * 0.45, bz * 0.50]),
                    p2, 0.017, 0.015, 0.013, az)
        axis = _norm3(np.array([ca * 0.14, sa * 0.14, 0.99]))
        if cell in (C_LILY_GOLD, C_LILY_IVORY) and k % 2 == 1:
            gb.add_blossom_cup(p2 + axis * 0.04, axis, 0.155, 0.035, h1 * math.pi, cell)
        else:
            gb.add_goblet(p2, axis, 0.095 + 0.015 * h2, 0.195, cell, sides=6, open_top=0.92)
    return gb.finalize(group_id, 0.50)


def build_sunflower_clump(variant: int, group_id: int = 11) -> dict:
    """Group 11: sturdy tall stalks with alternating broad heart leaves + large tilted golden 3D sunflowers."""
    gb = _GeoBuilder()
    count = 3 if variant % 2 == 0 else 2
    for k in range(count):
        h1, h2 = _jitter(variant, k, 193, 79, 97), _jitter(variant, k, 257, 43, 89)
        az = (2.0 * math.pi * k) / count + variant * 0.77 + (h1 - 0.5) * 0.40
        ca, sa = math.cos(az), math.sin(az)
        r0 = 0.05 + 0.08 * k
        r2 = 0.14 + 0.20 * h2
        bz = 0.78 + 0.22 * (1.0 if k == 0 else h1)
        p0 = np.array([ca * r0, sa * r0, 0.0])
        p1 = np.array([ca * (r0 + r2) * 0.48, sa * (r0 + r2) * 0.48, bz * 0.52])
        p2 = np.array([ca * r2, sa * r2, bz])
        gb.add_stem(p0, p1, p2, 0.026, 0.021, 0.017, az)
        for l in range(4):
            lt = 0.22 + 0.17 * l
            lp = (1.0 - lt) ** 2 * p0 + 2.0 * (1.0 - lt) * lt * p1 + lt * lt * p2
            laz = az + (l * 2.15 + 0.5)
            gb.add_leaf_card(lp, np.array([math.cos(laz), math.sin(laz)]), 0.28, 0.22, 16.0, 0.09)
        face_az = variant * 0.8 + (h2 - 0.5) * 0.9
        tilt = math.radians(38.0 + 22.0 * h1)
        bn = _norm3(np.array([math.cos(face_az) * math.sin(tilt), math.sin(face_az) * math.sin(tilt), math.cos(tilt)]))
        rad = 0.21 + 0.05 * (1.0 if k == 0 else h2)
        gb.add_blossom_cup(p2 + bn * 0.02, bn, rad, 0.028, h1 * 0.6, C_SUNFLOWER, up_bias=0.35)
        # Back-side green calyx cup so sunflowers look crisp from behind too
        gb.add_goblet(p2 - bn * 0.04, bn, rad * 0.45, 0.06, C_BROAD_LEAF, sides=6, open_top=1.0)
    return gb.finalize(group_id, 0.95)


def _q0_uv(x_px: float, y_px: float) -> tuple[float, float]:
    """Map pixel coords in 1024x1024 Q0 (qx=0, qy_top=0) into 2048x2048 atlas UV (GL bottom-up)."""
    u = np.clip(x_px / 1024.0, 0.002, 0.998) * 0.5
    v = (1.0 + (1.0 - np.clip(y_px / 1024.0, 0.002, 0.998))) * 0.5
    return float(u), float(v)


def build_lawn_patch(variant: int, group_id: int = 2) -> dict:
    """
    Build a 0.55 m circular patch of 48 individual crisp upright 3D tapered mowed lawn blades
    (144 verts, 48 tris, Z-up normalized height 0..1) using Vogel golden-angle distribution.
    """
    bx0, by0, bx1, by1 = BLADE_STRIP_BOX
    u0, v_tip = _q0_uv(bx0 + 1.0, by0 + 1.0)
    u1, v_bot = _q0_uv(bx1 - 1.0, by1 - 1.0)
    u_mid = (u0 + u1) * 0.5

    golden = 2.3999632297
    pos_list, nrm_list, uv_list, tris_list = [], [], [], []
    n_blades = 48

    for k in range(n_blades):
        h1 = ((variant * 137 + k * 79 + 19) % 97) / 96.0
        h2 = ((variant * 193 + k * 59 + 31) % 89) / 88.0
        h3 = ((variant * 257 + k * 43 + 13) % 83) / 82.0
        h4 = ((variant * 311 + k * 67 + 23) % 79) / 78.0

        r = 0.48 * math.sqrt((k + 0.5) / n_blades) * (0.88 + 0.24 * h4)
        ang = k * golden + variant * 1.13 + (h1 - 0.5) * 0.35
        rx = r * math.cos(ang)
        ry = r * math.sin(ang)

        byaw = h2 * 2.0 * math.pi + k * 0.71
        lx, ly = math.cos(byaw), math.sin(byaw)
        wx, wy = -ly, lx

        hw = 0.018 + 0.008 * h1
        bh = 0.68 + 0.32 * h2
        lean = 0.03 + 0.06 * h3

        dn = _norm3(np.array([lx * 0.16, ly * 0.16, 0.987], dtype=np.float64))
        dn_t = tuple(dn)

        vbase = len(pos_list)
        pos_list.append((rx - wx * hw, ry - wy * hw, 0.0))
        pos_list.append((rx + wx * hw, ry + wy * hw, 0.0))
        pos_list.append((rx + lx * lean, ry + ly * lean, bh))
        nrm_list.extend((dn_t, dn_t, dn_t))
        uv_list.extend(((u0, v_bot), (u1, v_bot), (u_mid, v_tip)))
        tris_list.append((vbase, vbase + 1, vbase + 2))

    pos = np.array(pos_list, dtype=np.float64)
    nrm = np.array(nrm_list, dtype=np.float64)
    uv = np.array(uv_list, dtype=np.float64)
    tris = np.array(tris_list, dtype=np.int64)
    tan = compute_tangents(pos, nrm, uv, tris)

    verts = np.empty((len(pos), 12), dtype=np.float32)
    verts[:, 0:3] = pos.astype(np.float32)
    verts[:, 3:6] = nrm.astype(np.float32)
    verts[:, 6:10] = tan
    verts[:, 10:12] = uv.astype(np.float32)
    nat_r = float(np.hypot(pos[:, 0], pos[:, 1]).max())
    return {
        "group": group_id,
        "verts": verts,
        "indices": tris.ravel().astype(np.uint16),
        "nat_h": 0.10,
        "nat_r": nat_r,
    }


def process_gltf_mesh(gltf: dict, bin_bytes: bytes, mesh_idx: int, qx: int, qy_top: int,
                      group_id: int, raw_n_weight: float) -> dict:
    prim = gltf["meshes"][mesh_idx]["primitives"][0]
    attrs = prim["attributes"]
    pos_y = read_accessor(gltf, bin_bytes, attrs["POSITION"])
    nrm_y = read_accessor(gltf, bin_bytes, attrs["NORMAL"])
    uv_g  = read_accessor(gltf, bin_bytes, attrs["TEXCOORD_0"])
    if "indices" in prim:
        tris = read_accessor(gltf, bin_bytes, prim["indices"]).ravel().reshape(-1, 3)
    else:
        tris = np.arange(len(pos_y), dtype=np.int64).reshape(-1, 3)

    # glTF Y-up -> SL Z-up via +90 deg X rotation: (x, -z, y)
    pos = np.empty_like(pos_y)
    pos[:, 0] = pos_y[:, 0]
    pos[:, 1] = -pos_y[:, 2]
    pos[:, 2] = pos_y[:, 1]

    raw_n = np.empty_like(nrm_y)
    raw_n[:, 0] = nrm_y[:, 0]
    raw_n[:, 1] = -nrm_y[:, 2]
    raw_n[:, 2] = nrm_y[:, 1]
    rl = np.linalg.norm(raw_n, axis=1, keepdims=True)
    raw_n = np.where(rl > 1e-6, raw_n / np.maximum(rl, 1e-6), np.array([0.0, 0.0, 1.0]))

    min_z = float(pos[:, 2].min())
    max_z = float(pos[:, 2].max())
    nat_h = max(1e-4, max_z - min_z)
    pos[:, 2] -= min_z

    # Prune unrooted floating scan debris clusters and seat near-ground perimeter blades on z=0
    nv_raw = len(pos)
    adj = [set() for _ in range(nv_raw)]
    for i0, i1, i2 in tris:
        a_i, b_i, c_i = int(i0), int(i1), int(i2)
        adj[a_i].update((b_i, c_i))
        adj[b_i].update((a_i, c_i))
        adj[c_i].update((a_i, b_i))
    dists = np.linalg.norm(pos[:, None, :] - pos[None, :, :], axis=-1)
    ni, nj = np.where(dists < 0.006)
    for ii, jj in zip(ni, nj):
        if ii != jj:
            adj[int(ii)].add(int(jj))

    seen = [False] * nv_raw
    keep_v = np.zeros(nv_raw, dtype=bool)
    for v in range(nv_raw):
        if seen[v]:
            continue
        stack = [v]
        seen[v] = True
        comp = []
        while stack:
            u = stack.pop()
            comp.append(u)
            for nb in adj[u]:
                if not seen[nb]:
                    seen[nb] = True
                    stack.append(nb)
        c_min_z = float(pos[comp, 2].min())
        if c_min_z <= 0.06 * nat_h:
            if c_min_z > 0.002:
                pos[comp, 2] -= c_min_z
            keep_v[comp] = True

    if not np.all(keep_v):
        old_to_new = np.full(nv_raw, -1, dtype=np.int64)
        kept_idx = np.flatnonzero(keep_v)
        old_to_new[kept_idx] = np.arange(len(kept_idx), dtype=np.int64)
        pos = pos[kept_idx]
        raw_n = raw_n[kept_idx]
        uv_g = uv_g[kept_idx]
        tri_mask = keep_v[tris[:, 0]] & keep_v[tris[:, 1]] & keep_v[tris[:, 2]]
        tris = old_to_new[tris[tri_mask]]
        nat_h = max(1e-4, float(pos[:, 2].max() - pos[:, 2].min()))
        pos[:, 2] -= float(pos[:, 2].min())

    root_mask = pos[:, 2] < 0.18 * nat_h
    cx = float(pos[root_mask, 0].mean()) if np.any(root_mask) else float(pos[:, 0].mean())
    cy = float(pos[root_mask, 1].mean()) if np.any(root_mask) else float(pos[:, 1].mean())
    pos[:, 0] -= cx
    pos[:, 1] -= cy
    nat_r = float(np.hypot(pos[:, 0], pos[:, 1]).max()) / nat_h
    pos /= nat_h

    # Upward-biased hemispherical dome normals guarantee nz >= 0.65 so backfaces never turn black
    dome = np.empty_like(pos)
    dome[:, 0] = pos[:, 0] * 0.25
    dome[:, 1] = pos[:, 1] * 0.25
    dome[:, 2] = 1.0
    dl = np.linalg.norm(dome, axis=1, keepdims=True)
    dome /= np.maximum(dl, 1e-6)
    nrm = raw_n * raw_n_weight + dome * (1.0 - raw_n_weight)
    nl = np.linalg.norm(nrm, axis=1, keepdims=True)
    nrm /= np.maximum(nl, 1e-6)

    uv = np.empty_like(uv_g)
    uv[:, 0] = (qx + np.clip(uv_g[:, 0], 0.002, 0.998)) * 0.5
    uv[:, 1] = ((1 - qy_top) + (1.0 - np.clip(uv_g[:, 1], 0.002, 0.998))) * 0.5

    tan = compute_tangents(pos, nrm, uv, tris)
    verts = np.empty((len(pos), 12), dtype=np.float32)
    verts[:, 0:3]   = pos.astype(np.float32)
    verts[:, 3:6]   = nrm.astype(np.float32)
    verts[:, 6:10]  = tan
    verts[:, 10:12] = uv.astype(np.float32)

    return {
        "group": group_id,
        "verts": verts,
        "indices": tris.ravel().astype(np.uint16),
        "nat_h": float(nat_h),
        "nat_r": float(nat_r),
    }


def main():
    diff_atlas = Image.new("RGBA", (2048, 2048))
    norm_atlas = Image.new("RGB", (2048, 2048))

    # Fetch Poly Haven metadata
    m1 = fetch_json("https://api.polyhaven.com/files/grass_medium_01")
    ce = fetch_json("https://api.polyhaven.com/files/celandine_01")

    def prep_quadrant(diff_path: Path, norm_path: Path, alpha_path: Path | None,
                      qx: int, qy_top: int, color_fn, fallback_rgb: tuple, name: str):
        d = np.asarray(Image.open(diff_path).convert("RGB").resize((1024, 1024), Image.Resampling.LANCZOS), dtype=np.float32)
        n = np.asarray(Image.open(norm_path).convert("RGB").resize((1024, 1024), Image.Resampling.LANCZOS), dtype=np.float32)
        if alpha_path is not None:
            a = np.asarray(Image.open(alpha_path).convert("L").resize((1024, 1024), Image.Resampling.LANCZOS), dtype=np.uint8)
        else:
            a = np.full((1024, 1024), 255, dtype=np.uint8)

        d = np.clip(color_fn(d, a), 0.0, 255.0).astype(np.uint8)
        if alpha_path is not None:
            if (qx, qy_top) in ((0, 0), (1, 0)):
                d, n, a = repack_clean_tufts(d, n, a)
            elif (qx, qy_top) == (1, 1):
                a = isolate_celandine_sprites(a)
            opaque_mean = d[a > 128].mean(axis=0).round(1)
            print(f"  quad ({qx},{qy_top}) {name}: opaque_mean={opaque_mean.tolist()} pct_opaque={(a > 128).mean() * 100:.1f}%")
            d = dilate_rgb(d, a, fallback_rgb, passes=12)
        else:
            print(f"  quad ({qx},{qy_top}) {name}: solid mean={d.mean(axis=(0, 1)).round(1).tolist()}")

        # Soften normal extremes so steep leaf normals never plunge to black
        n_soft = np.clip(128.0 + (n - 128.0) * 0.55, 0.0, 255.0).astype(np.uint8)

        rgba = np.dstack([d, a])
        ox, oy = qx * 1024, qy_top * 1024
        diff_atlas.paste(Image.fromarray(rgba, "RGBA"), (ox, oy))
        norm_atlas.paste(Image.fromarray(n_soft, "RGB"), (ox, oy))

    # Download Q0 & Q1: grass_medium_01 (green + dry + real alpha + nor_gl + glTF)
    c1 = CACHE_DIR / "grass_medium_01"
    m1_inc = m1["gltf"]["1k"]["gltf"]["include"]
    m1_gltf_p  = fetch(m1["gltf"]["1k"]["gltf"]["url"], c1 / "grass_medium_01_1k.gltf")
    m1_bin_p   = fetch(m1_inc["grass_medium_01.bin"]["url"], c1 / "grass_medium_01.bin")
    m1_diff_p  = fetch(m1_inc["textures/grass_medium_01_diff_1k.jpg"]["url"], c1 / "grass_medium_01_diff_1k.jpg")
    m1_dry_p   = fetch(m1["dry_diff"]["1k"]["png"]["url"], c1 / "grass_medium_01_dry_diff_1k.png")
    m1_alpha_p = fetch(m1["Alpha"]["1k"]["png"]["url"], c1 / "grass_medium_01_alpha_1k.png")
    m1_norm_p  = fetch(m1_inc["textures/grass_medium_01_nor_gl_1k.jpg"]["url"], c1 / "grass_medium_01_nor_gl_1k.jpg")

    # Download Q2: ambientCG Grass005 CC0 1K lush short-cut lawn turf (Color + NormalGL)
    c_g5 = CACHE_DIR / "grass005"
    g5_zip_p = fetch(GRASS005_ZIP_URL, c_g5 / "Grass005_1K-JPG.zip")
    g5_diff_p = c_g5 / "Grass005_1K-JPG_Color.jpg"
    g5_norm_p = c_g5 / "Grass005_1K-JPG_NormalGL.jpg"
    if not g5_diff_p.exists() or not g5_norm_p.exists():
        with zipfile.ZipFile(g5_zip_p, "r") as zf:
            for member in zf.namelist():
                if member.endswith("_Color.jpg"):
                    g5_diff_p.write_bytes(zf.read(member))
                elif member.endswith("_NormalGL.jpg"):
                    g5_norm_p.write_bytes(zf.read(member))
    if not g5_diff_p.exists() or not g5_norm_p.exists():
        raise RuntimeError(f"Missing _Color.jpg or _NormalGL.jpg inside {g5_zip_p}")

    # Download Q3: celandine_01 wildflowers + real alpha + nor_gl
    c3 = CACHE_DIR / "celandine_01"
    ce_inc = ce["gltf"]["1k"]["gltf"]["include"]
    ce_diff_p  = fetch(ce_inc["textures/celandine_01_diff_1k.jpg"]["url"], c3 / "celandine_01_diff_1k.jpg")
    ce_alpha_p = fetch(ce["Alpha"]["1k"]["png"]["url"], c3 / "celandine_01_alpha_1k.png")
    ce_norm_p  = fetch(ce_inc["textures/celandine_01_nor_gl_1k.jpg"]["url"], c3 / "celandine_01_nor_gl_1k.jpg")

    # Q0 (0,0): calibrated lush green grass_medium_01 (lifts shadow troughs cleanly)
    prep_quadrant(
        m1_diff_p, m1_norm_p, m1_alpha_p, 0, 0,
        lambda d, a: np.power(np.clip(d / 255.0, 0.0, 1.0), 0.50) * np.array([0.90 * 255.0, 1.10 * 255.0, 0.84 * 255.0]),
        (92, 128, 48), "grass_medium_01 lush green",
    )
    # Q1 (1,0): warm sunlit golden dry grass_medium_01
    prep_quadrant(
        m1_dry_p, m1_norm_p, m1_alpha_p, 1, 0,
        lambda d, a: d * np.array([0.96, 0.88, 0.66]),
        (190, 165, 105), "grass_medium_01 dry gold",
    )
    # Q2 (0,1): ambientCG Grass005 clean mowed green lawn turf
    prep_quadrant(
        g5_diff_p, g5_norm_p, None, 0, 1,
        lambda d, a: d * np.array([0.96, 1.02, 0.94]),
        (76, 118, 36), "ambientCG Grass005 lush lawn turf",
    )
    # Q3 (1,1): 4x4 grid of 16 CC0 Poly Haven flower, puffball, broad-leaf & stem sprites
    print("  building Q3 (1,1) 4x4 flower atlas...")
    q3_rgb, q3_nrm, q3_a = _build_q3_flower_atlas(ce_diff_p, ce_norm_p, ce_alpha_p, CACHE_DIR)
    q3_n_soft = np.clip(128.0 + (q3_nrm.astype(np.float32) - 128.0) * 0.55, 0.0, 255.0).astype(np.uint8)
    diff_atlas.paste(Image.fromarray(np.dstack([q3_rgb, q3_a]), "RGBA"), (1024, 1024))
    norm_atlas.paste(Image.fromarray(q3_n_soft, "RGB"), (1024, 1024))

    # Build WGR1 mesh prototypes across 12 groups (53 prototypes total, <= 64 WGR1 limit):
    # Group 0:  5 photographed lush green tuft rosettes (from bottom Q0 tuft crops)
    # Group 1:  5 photographed dry golden tuft rosettes (from bottom Q1 tuft crops)
    # Group 2:  3 green + 1 dry Poly Haven 3D glTF curved blade clumps + 3 mowed lawn patches
    # Group 3:  4 mixed wildflower sprays (buttercup, oxeye, gazania, periwinkle)
    # Group 4:  4 dandelions & 3D spherical white seed-clock puffballs
    # Group 5:  4 flame & gold gazanias + ursinia sunbursts
    # Group 6:  4 periwinkle Vinca creepers & nodding 3D bluebell stems
    # Group 7:  4 tall vertical whorled lavender & rose-heather spikes
    # Group 8:  4 deeply cupped 3D crimson poppies & white oxeye/cosmos daisies
    # Group 9:  4 lush garden rose bushes w/ concentric 3-ring cupped blooms
    # Group 10: 4 upright 6-tepal tulip goblets & star-lilies
    # Group 11: 4 tall leafy-stalked 3D sunflowers
    protos = []
    for box in TUFT_BOXES:
        protos.append(build_tuft_rosette(box, 0, 0, 0))
    for box in TUFT_BOXES:
        protos.append(build_tuft_rosette(box, 1, 0, 1))

    m1_gltf = json.loads(m1_gltf_p.read_text())
    m1_bin = m1_bin_p.read_bytes()
    for midx in (3, 4, 5):
        protos.append(process_gltf_mesh(m1_gltf, m1_bin, midx, 0, 0, 2, 0.30))
    protos.append(process_gltf_mesh(m1_gltf, m1_bin, 4, 1, 0, 2, 0.30))
    for lv in range(3):
        protos.append(build_lawn_patch(lv, 2))

    for v in range(4):
        protos.append(build_wildflower_spray(v, 3))
    for v in range(4):
        protos.append(build_dandelion_clump(v, 4))
    for v in range(4):
        protos.append(build_gazania_clump(v, 5))
    for v in range(4):
        protos.append(build_periwinkle_bluebell(v, 6))
    for v in range(4):
        protos.append(build_lavender_heather(v, 7))
    for v in range(4):
        protos.append(build_poppy_daisy(v, 8))
    for v in range(4):
        protos.append(build_rose_garden(v, 9))
    for v in range(4):
        protos.append(build_tulip_lily(v, 10))
    for v in range(4):
        protos.append(build_sunflower_clump(v, 11))

    assert len(protos) <= 64, f"WGR1 proto cap exceeded: {len(protos)}"

    for idx, pr in enumerate(protos):
        print(f"  proto[{idx:2d}] g={pr['group']:2d} v={len(pr['verts']):3d} t={len(pr['indices']) // 3:3d} H={pr['nat_h']:.3f} R={pr['nat_r']:.3f}")

    chunks = [struct.pack("<4sIII", b"WGR1", 1, len(protos), 0)]
    for pr in protos:
        vc, ic = len(pr["verts"]), len(pr["indices"])
        chunks.append(struct.pack("<IIIff", pr["group"], vc, ic, pr["nat_h"], pr["nat_r"]))
        chunks.append(pr["verts"].tobytes())
        chunks.append(pr["indices"].tobytes())
        if ic & 1:
            chunks.append(b"\x00\x00")
    bin_blob = b"".join(chunks)

    sources_md = """# WolfTerrainGrass Photogrammetry Assets (`SOURCES.md`)

All 3D grass tufts, blades, lawn turf, and flowers in this folder were built by
`scripts/build_wolfgrass_assets.py` from **CC0 1.0 Universal (Public Domain)**
photogrammetry assets published on **Poly Haven** (https://polyhaven.com) and **ambientCG** (https://ambientcg.com):

- `grass_medium_01` (green + dry_diff + alpha cutout + normal) — https://polyhaven.com/a/grass_medium_01 (CC0)
- `Grass005` (seamless lush short-cut lawn diffuse + normalGL) — https://ambientcg.com/view?id=Grass005 (CC0)
- `celandine_01` (golden buttercup, oxeye daisy, stem strip + alpha + normal) — https://polyhaven.com/a/celandine_01 (CC0)
- `dandelion_01` (golden dandelion heads, seed-clock puffball inspiration + alpha + normal) — https://polyhaven.com/a/dandelion_01 (CC0)
- `flower_gazania` (flame-orange & sun-gold gazanias, sunflower outer petals + alpha + normal) — https://polyhaven.com/a/flower_gazania (CC0)
- `flower_ursinia` (amber ursinia & white cosmos/marguerite daisies + alpha + normal) — https://polyhaven.com/a/flower_ursinia (CC0)
- `periwinkle_plant` (Vinca blue-violet periwinkle, rose-lilac phlox, velvet crimson petals, broad glossy leaves + alpha + normal) — https://polyhaven.com/a/periwinkle_plant (CC0)
- `flower_empodium` (golden & ivory 6-tepal star-lilies + alpha + normal) — https://polyhaven.com/a/flower_empodium (CC0)
"""

    for out_dir in OUT_DIRS:
        out_dir.mkdir(parents=True, exist_ok=True)
        stale_jpg = out_dir / "grass_diff.jpg"
        if stale_jpg.exists():
            stale_jpg.unlink()
        diff_atlas.save(out_dir / "grass_diff.png", format="PNG", optimize=True)
        norm_atlas.save(out_dir / "grass_norm.jpg", format="JPEG", quality=90, optimize=True)
        (out_dir / "grass_meshes.bin").write_bytes(bin_blob)
        (out_dir / "SOURCES.md").write_text(sources_md)
        print(
            f"Wrote {out_dir} (diff.png={(out_dir / 'grass_diff.png').stat().st_size // 1024}KB, "
            f"norm.jpg={(out_dir / 'grass_norm.jpg').stat().st_size // 1024}KB, meshes.bin={len(bin_blob) // 1024}KB)"
        )


if __name__ == "__main__":
    main()
