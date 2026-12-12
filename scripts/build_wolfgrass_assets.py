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
    REPO_ROOT.parent.parent / "wolfstorm" / "assets" / "grass",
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

# Verified crisp isolated wildflower blossom crop boxes in 1024x1024 celandine_01 atlas (0.000 alpha on all 4 borders)
BLOSSOM_BOXES = [
    (288, 752, 424, 896),  # 0: natural golden buttercup
    (460, 828, 584, 954),  # 1: whitened outer petals + golden center (tintable)
]
# Padded region for outer-petal whitening so dilation picks up crisp white fringes
TINTABLE_BLOSSOM_PADS = [
    (460, 828, 584, 954),
]
# Verified >96% opaque green leaf/stem patch in 1024x1024 celandine_01 atlas
STEM_BOX = (130, 50, 154, 110)

# Verified >98% opaque green blade strip in 1024x1024 grass_medium_01 atlas (Q0)
BLADE_STRIP_BOX = (852, 260, 866, 480)
GRASS005_ZIP_URL = "https://ambientcg.com/get?file=Grass005_1K-JPG.zip"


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


def _q3_uv(x_px: float, y_px: float) -> tuple[float, float]:
    """Map pixel coords in 1024x1024 Q3 (qx=1, qy_top=1) into 2048x2048 atlas UV (GL bottom-up)."""
    u = (1.0 + np.clip(x_px / 1024.0, 0.002, 0.998)) * 0.5
    v = (1.0 - np.clip(y_px / 1024.0, 0.002, 0.998)) * 0.5
    return float(u), float(v)


def _norm3(v: np.ndarray) -> np.ndarray:
    l = float(np.linalg.norm(v))
    return v / l if l > 1e-6 else np.array([0.0, 0.0, 1.0], dtype=np.float64)


def prep_celandine_rgb(d: np.ndarray, a: np.ndarray) -> np.ndarray:
    """Boost celandine contrast and convert two blossoms' outer petals to crisp tintable white."""
    out = np.clip(d * 1.18, 0.0, 255.0)
    for x0, y0, x1, y1 in TINTABLE_BLOSSOM_PADS:
        sub = out[y0:y1, x0:x1]
        sub_a = a[y0:y1, x0:x1]
        h, w, _ = sub.shape
        cx, cy = w * 0.5, h * 0.5
        rx, ry = max(1.0, w * 0.5), max(1.0, h * 0.5)
        ys, xs = np.mgrid[0:h, 0:w]
        r_norm = np.hypot((xs - cx) / rx, (ys - cy) / ry)
        pw = np.clip((r_norm - 0.22) / (0.42 - 0.22), 0.0, 1.0)
        pw = pw * pw * (3.0 - 2.0 * pw)
        opaque = sub_a > 32
        lum = np.clip((0.40 * sub[:, :, 0] + 0.52 * sub[:, :, 1] + 0.08 * sub[:, :, 2]) * 1.32, 0.0, 252.0)
        white = np.stack([lum, lum, lum], axis=-1)
        blended = sub * (1.0 - pw[..., None]) + white * pw[..., None]
        sub[opaque] = blended[opaque]
    return out


def build_wildflower_spray(variant: int, group_id: int = 3) -> dict:
    """
    Build a multi-blossom Z-up 3D wildflower spray (5-6 slender arched stems + 3D cupped
    photographed blossom heads tilted 22-46 deg so blossoms read clearly side-on and overhead).
    """
    specs = (
        (5, (0, 0, 0, 0, 0)),  # 5 golden buttercups
        (6, (1, 1, 1, 1, 1, 1)),  # 6 tintable daisies (spread wide)
        (5, (1, 1, 1, 1, 1)),  # 5 tintable daisies (compact)
        (4, (1, 1, 1, 1)),     # 4 tintable daisies (airy)
    )
    count, b_seq = specs[variant % len(specs)]

    sx0, sy0, sx1, sy1 = STEM_BOX
    su0, sv_top = _q3_uv(sx0 + 2.0, sy0 + 2.0)
    su1, sv_bot = _q3_uv(sx1 - 2.0, sy1 - 2.0)

    pos_list, nrm_list, uv_list, tris_list = [], [], [], []

    for k in range(count):
        # Deterministic per-variant pseudo-random jitter
        h1 = ((variant * 131 + k * 73 + 17) % 97) / 96.0
        h2 = ((variant * 197 + k * 53 + 29) % 89) / 88.0
        h3 = ((variant * 251 + k * 41 + 11) % 83) / 82.0

        az = (2.0 * math.pi * k) / count + (h1 - 0.5) * 0.42 + variant * 0.37
        ca, sa = math.cos(az), math.sin(az)
        r_base = 0.02 + 0.04 * h2
        r_tip = 0.16 + 0.28 * h3
        bz = 0.74 + 0.24 * ((k % 3) * 0.35 + h1 * 0.30)

        p0 = np.array([ca * r_base, sa * r_base, 0.0], dtype=np.float64)
        p2 = np.array([ca * r_tip,  sa * r_tip,  bz], dtype=np.float64)
        p1 = np.array([(p0[0] + p2[0]) * 0.45, (p0[1] + p2[1]) * 0.45, bz * 0.52], dtype=np.float64)

        # Slender 3D stem: 2 crossed ribbons along bezier curve
        rad_dir = np.array([ca, sa, 0.0], dtype=np.float64)
        tan_dir = np.array([-sa, ca, 0.0], dtype=np.float64)
        for perp in (rad_dir, tan_dir):
            vbase = len(pos_list)
            for row_i, (t, pt, hw) in enumerate(((0.0, p0, 0.015), (0.5, p1, 0.012), (1.0, p2, 0.010))):
                v_uv = sv_bot + (sv_top - sv_bot) * t
                for col_i, sgn in enumerate((-1.0, 1.0)):
                    p = pt + perp * (sgn * hw)
                    dn = _norm3(np.array([0.25 * p[0], 0.25 * p[1], 0.95], dtype=np.float64))
                    pos_list.append(tuple(p))
                    nrm_list.append(tuple(dn))
                    uv_list.append((su0 if col_i == 0 else su1, v_uv))
            for r in range(2):
                i0 = vbase + r * 2
                i1, i2, i3 = i0 + 1, i0 + 2, i0 + 3
                tris_list.append((i0, i1, i3))
                tris_list.append((i0, i3, i2))

        # 3D cupped photographed blossom head at stem tip p2
        bidx = b_seq[k % len(b_seq)]
        bx0, by0, bx1, by1 = BLOSSOM_BOXES[bidx]
        bu0, bvt = _q3_uv(bx0, by0)
        bu1, bvb = _q3_uv(bx1, by1)

        tilt_deg = 22.0 + 24.0 * h2
        tilt = math.radians(tilt_deg)
        bn_raw = np.array([ca * math.sin(tilt), sa * math.sin(tilt), math.cos(tilt)], dtype=np.float64)
        bn = _norm3(bn_raw)

        # Tangent/bitangent frame on blossom disc with deterministic roll
        roll = (h1 * 2.0 - 1.0) * math.pi
        u_ref = _norm3(np.cross(np.array([0.0, 0.0, 1.0]), bn)) if abs(bn[2]) < 0.99 else tan_dir
        v_ref = _norm3(np.cross(bn, u_ref))
        bu_ax = u_ref * math.cos(roll) + v_ref * math.sin(roll)
        bv_ax = -u_ref * math.sin(roll) + v_ref * math.cos(roll)

        r_blossom = 0.105 + 0.030 * h3
        # Upward-biased normal so blossoms stay sunlit from any angle
        blossom_n = _norm3(bn * 0.45 + np.array([0.0, 0.0, 1.0]) * 0.55)

        vbase = len(pos_list)
        for gv in (-1.0, 0.0, 1.0):
            for gu in (-1.0, 0.0, 1.0):
                r2 = gu * gu + gv * gv
                # Center cupped down slightly (-0.022), corners lifted (+0.014)
                cup = -0.022 if r2 < 0.1 else (0.014 if r2 > 1.5 else 0.004)
                p = p2 + bu_ax * (gu * r_blossom) + bv_ax * (gv * r_blossom) + bn * cup
                pos_list.append(tuple(p))
                nrm_list.append(tuple(blossom_n))
                uv_list.append((bu0 + (bu1 - bu0) * (gu * 0.5 + 0.5),
                                bvb + (bvt - bvb) * (gv * 0.5 + 0.5)))

        for ry in range(2):
            for rx in range(2):
                i0 = vbase + ry * 3 + rx
                i1, i2, i3 = i0 + 1, i0 + 3, i0 + 4
                tris_list.append((i0, i1, i3))
                tris_list.append((i0, i3, i2))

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
        "nat_h": 0.45,
        "nat_r": nat_r,
    }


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
    # Q3 (1,1): celandine_01 wildflowers (1 natural golden buttercup + 2 whitened tintable daisy heads)
    prep_quadrant(
        ce_diff_p, ce_norm_p, ce_alpha_p, 1, 1,
        prep_celandine_rgb,
        (96, 116, 46), "celandine_01 wildflowers",
    )

    # Build WGR1 mesh prototypes:
    # Group 0: 5 photographed lush green tuft rosettes (from bottom Q0 tuft crops)
    # Group 1: 5 photographed dry golden tuft rosettes (from bottom Q1 tuft crops)
    # Group 2: 3 green 3D Poly Haven curved blade clumps (Q0) + 1 dry 3D clump (Q1)
    # Group 3: 4 multi-blossom 3D wildflower spray prototypes (Q3 golden buttercups + tintable daisies)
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

    for idx, pr in enumerate(protos):
        print(f"  proto[{idx:2d}] g={pr['group']} v={len(pr['verts']):3d} t={len(pr['indices']) // 3:3d} H={pr['nat_h']:.3f} R={pr['nat_r']:.3f}")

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

All 3D grass tufts, blades, lawn turf, and wildflowers in this folder were built by
`scripts/build_wolfgrass_assets.py` from **CC0 1.0 Universal (Public Domain)**
photogrammetry assets published on **Poly Haven** (https://polyhaven.com) and **ambientCG** (https://ambientcg.com):

- `grass_medium_01` (green + dry_diff + alpha cutout + normal) — https://polyhaven.com/a/grass_medium_01 (CC0)
- `Grass005` (seamless lush short-cut lawn diffuse + normalGL) — https://ambientcg.com/view?id=Grass005 (CC0)
- `celandine_01` (3D blooming wildflowers + alpha + normal) — https://polyhaven.com/a/celandine_01 (CC0)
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
