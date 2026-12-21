#!/usr/bin/env python3
"""
Generate 32 illustrated UI icons and real 3D/CC0 preset thumbnails (128x128 RGBA PNG,
supersampled from 512x512 or rasterized directly from WTR1 3D meshes & CC0 atlases)
for the redesigned Paint the Ground floater in both WolfViewer and WolfStorm.

Outputs identically to:
  - indra/newview/skins/default/textures/wolfpaint/
  - /home/paulc/NetBeansProjects/firestorm/wolfstorm/assets/paint_ui/
And writes a labeled 8x4 contact sheet to the conversation scratch dir for visual check.
"""

import math
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

REPO_ROOT = Path(__file__).resolve().parent.parent
APP_SETTINGS = REPO_ROOT / "indra" / "newview" / "app_settings"
GRASS_DIFF = APP_SETTINGS / "wolfgrass" / "grass_diff.png"
TREE_DIR = APP_SETTINGS / "wolftrees"
TREE_BIN = TREE_DIR / "tree_meshes.bin"
TREE_LEAVES = TREE_DIR / "tree_leaves_diff.png"

OUT_DIRS = [
    REPO_ROOT / "indra" / "newview" / "skins" / "default" / "textures" / "wolfpaint",
    Path("/home/paulc/NetBeansProjects/firestorm/wolfstorm/assets/paint_ui"),
]
CONTACT_OUT = Path(
    "/home/paulc/.gemini/antigravity/brain/603f928b-6fbc-484a-908b-6dc7c3d37e3d/scratch/wolfpaint_ui_contact_sheet.png"
)

SS = 512
OUT_SZ = 128


def make_badge_bg(top_rgb, bot_rgb, rim_rgb=(110, 140, 175, 110), size=SS, radius=92):
    """Rounded smoked-glass card backdrop with vertical gradient and subtle rim highlight."""
    yy = np.linspace(0.0, 1.0, size, dtype=np.float32)[:, None]
    arr = np.zeros((size, size, 4), dtype=np.uint8)
    for c in range(3):
        arr[:, :, c] = np.clip(top_rgb[c] * (1.0 - yy) + bot_rgb[c] * yy, 0, 255).astype(np.uint8)
    arr[:, :, 3] = 255

    # Subtle radial glow near upper centre
    xx = np.linspace(-1.0, 1.0, size, dtype=np.float32)[None, :]
    yn = np.linspace(-1.0, 1.0, size, dtype=np.float32)[:, None]
    glow = np.exp(-((xx * xx) + ((yn + 0.32) ** 2)) * 2.2) * 28.0
    for c in range(3):
        arr[:, :, c] = np.clip(arr[:, :, c].astype(np.float32) + glow, 0, 255).astype(np.uint8)

    base = Image.fromarray(arr, "RGBA")
    mask = Image.new("L", (size, size), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle([8, 8, size - 9, size - 9], radius=radius, fill=255)
    out = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    out.paste(base, (0, 0), mask)

    dr = ImageDraw.Draw(out)
    dr.rounded_rectangle([10, 10, size - 11, size - 11], radius=radius - 2, outline=rim_rgb, width=6)
    return out


def finalize(img: Image.Image) -> Image.Image:
    return img.resize((OUT_SZ, OUT_SZ), Image.Resampling.LANCZOS)


def trim_and_scale(img: Image.Image, target_w: int, target_h: int) -> Image.Image:
    arr = np.asarray(img)
    ys, xs = np.where(arr[:, :, 3] > 28)
    if len(xs) > 0:
        crop = img.crop((int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1))
    else:
        crop = img
    cw, ch = crop.size
    sc = min(target_w / max(1, cw), target_h / max(1, ch))
    return crop.resize((max(1, int(cw * sc)), max(1, int(ch * sc))), Image.Resampling.LANCZOS)


def paste_centered(dst: Image.Image, src: Image.Image, cx: int, cy: int, max_sz: int, rot_deg: float = 0.0):
    s = trim_and_scale(src, max_sz, max_sz)
    if abs(rot_deg) > 0.1:
        s = s.rotate(rot_deg, resample=Image.Resampling.BICUBIC, expand=True)
    # Soft drop shadow
    sh = Image.new("RGBA", s.size, (8, 12, 16, 0))
    sh.putalpha(s.split()[3].point(lambda a: int(a * 0.45)))
    sh = sh.filter(ImageFilter.GaussianBlur(8))
    x0 = cx - s.width // 2
    y0 = cy - s.height // 2
    dst.alpha_composite(sh, (x0 + 4, y0 + 8))
    dst.alpha_composite(s, (x0, y0))


def q3_cell(grass_atlas: Image.Image, col: int, row: int) -> Image.Image:
    ox = 1024 + col * 256
    oy = 1024 + row * 256
    return grass_atlas.crop((ox + 6, oy + 6, ox + 250, oy + 250)).convert("RGBA")


def clip_to_badge(img: Image.Image, radius=92) -> Image.Image:
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle([8, 8, img.width - 9, img.height - 9], radius=radius, fill=255)
    out = Image.new("RGBA", img.size, (0, 0, 0, 0))
    out.paste(img, (0, 0), mask)
    return out


# ── Mode & UI Icons ────────────────────────────────────────────────────────────────────

def icon_tool_textures() -> Image.Image:
    img = make_badge_bg((42, 34, 24), (20, 17, 13), rim_rgb=(245, 185, 92, 190))
    dr = ImageDraw.Draw(img)
    # Winding golden cobbled path
    pts_left = [(110, 468), (155, 365), (210, 275), (225, 185), (265, 108)]
    pts_right = [(345, 468), (330, 365), (305, 275), (295, 185), (315, 108)]
    poly = pts_left + pts_right[::-1]
    dr.polygon(poly, fill=(142, 114, 78, 255))
    # Individual warm cobbles
    cobbles = [
        (170, 415, 68, 34, (206, 172, 122)),
        (252, 418, 62, 32, (186, 150, 102)),
        (195, 360, 58, 28, (194, 158, 108)),
        (262, 355, 52, 26, (214, 180, 128)),
        (216, 305, 48, 24, (200, 165, 115)),
        (266, 298, 42, 22, (176, 142, 96)),
        (232, 252, 42, 20, (212, 176, 126)),
        (250, 204, 38, 18, (192, 158, 110)),
        (268, 156, 32, 15, (218, 184, 134)),
    ]
    for x, y, w, h, col in cobbles:
        dr.rounded_rectangle([x - w // 2, y - h // 2, x + w // 2, y + h // 2], radius=8, fill=col + (255,), outline=(86, 66, 44, 255), width=3)
    # Artist paintbrush angled across upper right
    dr.line([(418, 112), (316, 232)], fill=(196, 128, 62, 255), width=30)
    dr.line([(412, 118), (324, 220)], fill=(228, 166, 94, 255), width=12)
    dr.polygon([(296, 224), (332, 252), (312, 274), (278, 246)], fill=(195, 202, 212, 255))
    dr.polygon([(276, 248), (308, 274), (254, 316), (242, 294)], fill=(246, 194, 84, 255))
    dr.rounded_rectangle([10, 10, SS - 11, SS - 11], radius=90, outline=(245, 185, 92, 190), width=6)
    return finalize(img)


def draw_grass_tuft(dst: Image.Image, cx: int, base_y: int, height: int, spread: int,
                    n_blades: int, col_base: tuple, col_tip: tuple, seed: int = 1, width_px: int = 16):
    """Draw lush curved tapered botanical grass blades (supersampled, anti-aliased)."""
    rng = np.random.default_rng(seed)
    dr = ImageDraw.Draw(dst, "RGBA")
    for i in range(n_blades):
        t = (i / max(1, n_blades - 1)) - 0.5
        bx = cx + t * spread * 0.72 + float(rng.uniform(-10, 10))
        by = base_y + float(rng.uniform(-8, 12))
        bh = height * float(rng.uniform(0.72, 1.12)) * (1.0 - 0.22 * abs(t) * 2.0)
        lean = t * spread * 1.15 + float(rng.uniform(-24, 24))
        hw = width_px * float(rng.uniform(0.72, 1.18))
        segs = 8
        left_pts, right_pts = [], []
        shade = float(rng.uniform(0.84, 1.14))
        for s in range(segs + 1):
            u = s / segs
            px = bx + lean * (u ** 1.55)
            py = by - bh * u + abs(lean) * 0.14 * (u ** 2.2)
            w = hw * (1.0 - u) ** 0.85
            left_pts.append((px - w * 0.5, py))
            right_pts.append((px + w * 0.5, py))
        # Draw 3 gradient bands along blade height
        for b0, b1 in ((0, 3), (3, 6), (6, 8)):
            u_mid = (b0 + b1) / (2.0 * segs)
            r = int(np.clip((col_base[0] * (1.0 - u_mid) + col_tip[0] * u_mid) * shade, 0, 255))
            g = int(np.clip((col_base[1] * (1.0 - u_mid) + col_tip[1] * u_mid) * shade, 0, 255))
            bl = int(np.clip((col_base[2] * (1.0 - u_mid) + col_tip[2] * u_mid) * shade, 0, 255))
            poly = left_pts[b0:b1 + 1] + right_pts[b0:b1 + 1][::-1]
            dr.polygon(poly, fill=(r, g, bl, 255))


def icon_tool_grass(grass_atlas: Image.Image) -> Image.Image:
    img = make_badge_bg((26, 48, 32), (14, 24, 16), rim_rgb=(104, 224, 118, 195))
    dr = ImageDraw.Draw(img)
    dr.ellipse([66, 366, 446, 466], fill=(32, 58, 28, 235))
    draw_grass_tuft(img, 256, 418, 270, 240, 17, (34, 88, 28), (112, 208, 72), seed=11, width_px=26)
    draw_grass_tuft(img, 256, 424, 235, 185, 11, (48, 116, 32), (148, 234, 96), seed=23, width_px=22)
    dr.rounded_rectangle([10, 10, SS - 11, SS - 11], radius=90, outline=(104, 224, 118, 195), width=6)
    return finalize(img)


def icon_tool_flowers(grass_atlas: Image.Image) -> Image.Image:
    img = make_badge_bg((42, 28, 44), (18, 22, 22), rim_rgb=(245, 130, 202, 195))
    leaf = q3_cell(grass_atlas, 2, 3)
    paste_centered(img, leaf, 165, 345, 220, rot_deg=-28)
    paste_centered(img, leaf, 348, 345, 220, rot_deg=26)
    paste_centered(img, q3_cell(grass_atlas, 0, 2), 160, 225, 205, rot_deg=-10)  # blue periwinkle
    paste_centered(img, q3_cell(grass_atlas, 0, 3), 344, 228, 205, rot_deg=12)   # crimson poppy
    paste_centered(img, q3_cell(grass_atlas, 1, 3), 256, 292, 232, rot_deg=0)    # sunflower front
    ImageDraw.Draw(img).rounded_rectangle([10, 10, SS - 11, SS - 11], radius=90, outline=(245, 130, 202, 195), width=6)
    return finalize(img)


def icon_tool_trees(tree_raw_0: Image.Image) -> Image.Image:
    inner = tree_raw_0.resize((SS - 20, SS - 20), Image.Resampling.LANCZOS)
    canvas = Image.new("RGBA", (SS, SS), (0, 0, 0, 0))
    canvas.paste(inner, (10, 10))
    img = clip_to_badge(canvas, radius=90)
    ImageDraw.Draw(img).rounded_rectangle([10, 10, SS - 11, SS - 11], radius=90, outline=(78, 212, 112, 205), width=7)
    return finalize(img)


def icon_tool_water() -> Image.Image:
    img = make_badge_bg((18, 56, 94), (10, 28, 52), rim_rgb=(96, 208, 255, 200))
    dr = ImageDraw.Draw(img)
    # Teardrop
    dr.polygon([(256, 86), (170, 240), (342, 240)], fill=(96, 214, 255, 255))
    dr.ellipse([156, 174, 356, 366], fill=(64, 188, 246, 255))
    dr.polygon([(256, 92), (182, 232), (330, 232)], fill=(120, 224, 255, 255))
    # Specular curve inside droplet
    dr.arc([186, 194, 314, 326], start=195, end=255, fill=(230, 250, 255, 230), width=18)
    # Two sparkling wave bands beneath
    for y0, col in ((378, (112, 220, 255, 240)), (424, (64, 172, 232, 220))):
        pts = [(x, y0 + int(math.sin(x * 0.032 + y0) * 16)) for x in range(74, 439, 12)]
        dr.line(pts, fill=col, width=18, joint="curve")
    dr.rounded_rectangle([10, 10, SS - 11, SS - 11], radius=90, outline=(96, 208, 255, 200), width=6)
    return finalize(img)


def icon_tool_erase() -> Image.Image:
    img = make_badge_bg((52, 24, 28), (24, 14, 18), rim_rgb=(255, 110, 116, 195))
    dr = ImageDraw.Draw(img)
    # Swept trail
    dr.polygon([(112, 404), (246, 328), (324, 396), (176, 444)], fill=(255, 184, 184, 72))
    dr.line([(92, 412), (404, 412)], fill=(224, 232, 240, 180), width=10)
    # Tilted two-tone eraser block
    er = Image.new("RGBA", (SS, SS), (0, 0, 0, 0))
    ed = ImageDraw.Draw(er)
    ed.rounded_rectangle([140, 176, 384, 316], radius=28, fill=(242, 236, 232, 255), outline=(92, 40, 44, 255), width=8)
    ed.rounded_rectangle([140, 176, 286, 316], radius=26, fill=(248, 108, 114, 255), outline=(92, 40, 44, 255), width=8)
    ed.rectangle([258, 180, 290, 312], fill=(248, 108, 114, 255))
    ed.line([(286, 180), (286, 312)], fill=(92, 40, 44, 255), width=6)
    er = er.rotate(-28, resample=Image.Resampling.BICUBIC)
    img.alpha_composite(er)
    # Clean sparkles
    for sx, sy, sr in ((130, 336, 18), (392, 132, 22), (350, 356, 14)):
        dr.polygon([(sx, sy - sr), (sx + sr // 3, sy - sr // 3), (sx + sr, sy),
                    (sx + sr // 3, sy + sr // 3), (sx, sy + sr),
                    (sx - sr // 3, sy + sr // 3), (sx - sr, sy), (sx - sr // 3, sy - sr // 3)],
                   fill=(255, 240, 210, 240))
    dr.rounded_rectangle([10, 10, SS - 11, SS - 11], radius=90, outline=(255, 110, 116, 195), width=6)
    return finalize(img)


def icon_shape_round() -> Image.Image:
    img = make_badge_bg((26, 34, 46), (16, 22, 30), rim_rgb=(130, 175, 220, 150))
    dr = ImageDraw.Draw(img)
    for g in range(112, 420, 72):
        dr.line([(g, 76), (g, 436)], fill=(120, 150, 185, 55), width=3)
        dr.line([(76, g), (436, g)], fill=(120, 150, 185, 55), width=3)
    dr.ellipse([104, 104, 408, 408], fill=(255, 188, 76, 68), outline=(255, 198, 88, 255), width=22)
    dr.ellipse([236, 236, 276, 276], fill=(255, 236, 175, 255))
    return finalize(img)


def icon_shape_square() -> Image.Image:
    img = make_badge_bg((26, 34, 46), (16, 22, 30), rim_rgb=(130, 175, 220, 150))
    dr = ImageDraw.Draw(img)
    for g in range(112, 420, 72):
        dr.line([(g, 76), (g, 436)], fill=(120, 150, 185, 55), width=3)
        dr.line([(76, g), (436, g)], fill=(120, 150, 185, 55), width=3)
    dr.rounded_rectangle([112, 112, 400, 400], radius=16, fill=(255, 188, 76, 68), outline=(255, 198, 88, 255), width=22)
    dr.ellipse([236, 236, 276, 276], fill=(255, 236, 175, 255))
    return finalize(img)


def icon_tile_grid() -> Image.Image:
    img = make_badge_bg((28, 36, 48), (16, 22, 30), rim_rgb=(140, 190, 235, 170))
    dr = ImageDraw.Draw(img)
    for r in range(3):
        for c in range(3):
            x0 = 96 + c * 110
            y0 = 96 + r * 110
            shade = 96 if (r + c) % 2 == 0 else 66
            dr.rounded_rectangle([x0, y0, x0 + 96, y0 + 96], radius=12, fill=(shade + 12, shade + 24, shade + 38, 255),
                                 outline=(180, 214, 245, 220), width=5)
    # North arrow accent
    dr.polygon([(256, 44), (234, 82), (278, 82)], fill=(255, 198, 88, 255))
    return finalize(img)


def icon_tile_path() -> Image.Image:
    img = make_badge_bg((28, 36, 48), (16, 22, 30), rim_rgb=(245, 192, 92, 180))
    dr = ImageDraw.Draw(img)
    pts = []
    for i in range(40):
        t = i / 39.0
        x = 128 + t * 256
        y = 384 - t * 256 + math.sin(t * math.pi * 1.8) * 72
        pts.append((x, y))
    dr.line(pts, fill=(214, 168, 92, 240), width=78, joint="curve")
    dr.line(pts, fill=(88, 66, 38, 200), width=64, joint="curve")
    for i in range(2, len(pts) - 2, 5):
        dr.ellipse([pts[i][0] - 8, pts[i][1] - 8, pts[i][0] + 8, pts[i][1] + 8], fill=(255, 228, 148, 255))
    # Direction arrow head
    dr.polygon([(404, 108), (350, 124), (388, 166)], fill=(255, 218, 118, 255))
    return finalize(img)


def icon_brush_hero() -> Image.Image:
    img = make_badge_bg((34, 48, 36), (18, 26, 20), rim_rgb=(255, 200, 92, 210))
    dr = ImageDraw.Draw(img)
    # Glowing painted swath
    sw = [(88, 386), (164, 342), (242, 356), (318, 326), (392, 344)]
    dr.line(sw, fill=(104, 224, 124, 175), width=42, joint="curve")
    dr.line(sw, fill=(255, 206, 98, 220), width=18, joint="curve")
    # Brush handle
    dr.line([(396, 86), (258, 240)], fill=(208, 144, 72, 255), width=36)
    dr.line([(388, 94), (266, 228)], fill=(242, 186, 112, 255), width=14)
    dr.polygon([(232, 226), (280, 268), (250, 300), (204, 258)], fill=(208, 218, 228, 255))
    dr.polygon([(202, 262), (246, 302), (176, 348), (162, 322)], fill=(122, 232, 134, 255))
    return finalize(img)


# ── Grass Preset Cards (0..4) ──────────────────────────────────────────────────────────

def build_grass_cards(grass_atlas: Image.Image) -> dict[str, Image.Image]:
    out = {}
    q_lawn = grass_atlas.crop((0, 1024, 1024, 2048)).convert("RGB").resize((SS, SS), Image.Resampling.LANCZOS)

    # 0: Lawn — manicured ambientCG Grass005 turf base + neat clipped upright blades
    c0 = make_badge_bg((106, 168, 208), (44, 88, 38), rim_rgb=(110, 210, 102, 190), radius=64)
    lawn_band = Image.new("RGBA", (SS, SS), (0, 0, 0, 0))
    lawn_band.paste(q_lawn.crop((0, 150, SS, SS)), (0, 240))
    c0.alpha_composite(clip_to_badge(lawn_band, radius=64))
    draw_grass_tuft(c0, 256, 278, 86, 410, 32, (52, 118, 34), (118, 206, 76), seed=101, width_px=15)
    draw_grass_tuft(c0, 256, 310, 74, 380, 26, (58, 128, 38), (132, 216, 86), seed=102, width_px=14)
    ImageDraw.Draw(c0).rounded_rectangle([10, 10, SS - 11, SS - 11], radius=62, outline=(110, 210, 102, 190), width=6)
    out["grass_0"] = finalize(c0)

    # 1: Meadow — lush dense green tufts
    c1 = make_badge_bg((78, 138, 186), (30, 68, 28), rim_rgb=(122, 224, 110, 195), radius=64)
    ImageDraw.Draw(c1).ellipse([-40, 340, SS + 40, SS + 60], fill=(38, 78, 30, 255))
    draw_grass_tuft(c1, 148, 418, 220, 190, 15, (30, 76, 26), (96, 178, 56), seed=201, width_px=20)
    draw_grass_tuft(c1, 368, 418, 225, 190, 15, (30, 76, 26), (96, 178, 56), seed=202, width_px=20)
    draw_grass_tuft(c1, 256, 428, 270, 240, 19, (40, 102, 30), (136, 222, 86), seed=203, width_px=22)
    out["grass_1"] = finalize(clip_to_badge(c1, radius=64))
    c1b = clip_to_badge(c1, radius=64)
    ImageDraw.Draw(c1b).rounded_rectangle([10, 10, SS - 11, SS - 11], radius=62, outline=(122, 224, 110, 195), width=6)
    out["grass_1"] = finalize(c1b)

    # 2: Tall Wild — soaring mixed emerald + golden wild stalks
    c2 = make_badge_bg((68, 116, 148), (40, 60, 24), rim_rgb=(156, 206, 98, 190), radius=64)
    ImageDraw.Draw(c2).ellipse([-40, 355, SS + 40, SS + 60], fill=(42, 62, 28, 255))
    draw_grass_tuft(c2, 165, 428, 320, 200, 14, (86, 86, 36), (192, 178, 86), seed=301, width_px=18)
    draw_grass_tuft(c2, 345, 428, 330, 200, 14, (44, 78, 28), (136, 196, 78), seed=302, width_px=18)
    draw_grass_tuft(c2, 256, 434, 352, 230, 18, (48, 92, 30), (168, 212, 92), seed=303, width_px=16)
    c2b = clip_to_badge(c2, radius=64)
    ImageDraw.Draw(c2b).rounded_rectangle([10, 10, SS - 11, SS - 11], radius=62, outline=(156, 206, 98, 190), width=6)
    out["grass_2"] = finalize(c2b)

    # 3: Mixed Wildflowers — clean lush tuft + real CC0 Q3 blossoms
    c3 = make_badge_bg((76, 134, 176), (34, 68, 30), rim_rgb=(218, 214, 108, 195), radius=64)
    ImageDraw.Draw(c3).ellipse([-40, 344, SS + 40, SS + 60], fill=(38, 76, 30, 255))
    draw_grass_tuft(c3, 256, 426, 258, 310, 24, (32, 82, 26), (114, 198, 72), seed=401, width_px=20)
    paste_centered(c3, q3_cell(grass_atlas, 0, 0), 156, 234, 132)  # buttercup
    paste_centered(c3, q3_cell(grass_atlas, 1, 0), 348, 224, 136)  # oxeye
    paste_centered(c3, q3_cell(grass_atlas, 0, 2), 252, 162, 128)  # blue
    paste_centered(c3, q3_cell(grass_atlas, 1, 2), 250, 294, 122)  # lilac
    c3b = clip_to_badge(c3, radius=64)
    ImageDraw.Draw(c3b).rounded_rectangle([10, 10, SS - 11, SS - 11], radius=62, outline=(218, 214, 108, 195), width=6)
    out["grass_3"] = finalize(c3b)

    # 4: Dry Reeds — tall sunlit wheat/amber waterside reeds
    c4 = make_badge_bg((118, 148, 172), (76, 62, 32), rim_rgb=(222, 192, 112, 195), radius=64)
    ImageDraw.Draw(c4).ellipse([-40, 354, SS + 40, SS + 60], fill=(68, 56, 30, 255))
    draw_grass_tuft(c4, 162, 428, 315, 195, 14, (112, 84, 34), (214, 178, 92), seed=501, width_px=16)
    draw_grass_tuft(c4, 352, 428, 325, 195, 14, (118, 90, 38), (222, 188, 102), seed=502, width_px=16)
    draw_grass_tuft(c4, 256, 434, 356, 220, 17, (132, 102, 44), (242, 212, 126), seed=503, width_px=15)
    # Seed plumes at reed tips
    dr4 = ImageDraw.Draw(c4)
    for rx, ry in ((186, 128), (254, 96), (324, 134)):
        dr4.ellipse([rx - 14, ry - 30, rx + 14, ry + 30], fill=(228, 196, 118, 240))
    c4b = clip_to_badge(c4, radius=64)
    ImageDraw.Draw(c4b).rounded_rectangle([10, 10, SS - 11, SS - 11], radius=62, outline=(222, 192, 112, 195), width=6)
    out["grass_4"] = finalize(c4b)
    return out


# ── Flower Preset Cards (5..12) ────────────────────────────────────────────────────────

def build_flower_cards(grass_atlas: Image.Image) -> dict[str, Image.Image]:
    leaf = q3_cell(grass_atlas, 2, 3)

    def base_card(top_rgb, bot_rgb, rim_rgb):
        c = make_badge_bg(top_rgb, bot_rgb, rim_rgb=rim_rgb, radius=64)
        paste_centered(c, leaf, 156, 350, 210, rot_deg=-30)
        paste_centered(c, leaf, 356, 350, 210, rot_deg=30)
        return c

    def finish(c, rim_rgb):
        ImageDraw.Draw(c).rounded_rectangle([10, 10, SS - 11, SS - 11], radius=62, outline=rim_rgb, width=6)
        return finalize(c)

    out = {}
    # 5: Dandelions & Puffballs
    rim = (242, 210, 82, 195)
    c = base_card((58, 86, 62), (24, 38, 24), rim)
    paste_centered(c, q3_cell(grass_atlas, 3, 0), 336, 224, 210)
    paste_centered(c, q3_cell(grass_atlas, 2, 0), 182, 258, 228)
    out["flower_5"] = finish(c, rim)

    # 6: Flame Gazanias
    rim = (248, 148, 62, 195)
    c = base_card((76, 52, 36), (30, 26, 20), rim)
    paste_centered(c, q3_cell(grass_atlas, 1, 1), 336, 226, 214, rot_deg=14)
    paste_centered(c, q3_cell(grass_atlas, 0, 1), 186, 256, 240, rot_deg=-10)
    out["flower_6"] = finish(c, rim)

    # 7: Periwinkle & Bluebells
    rim = (128, 156, 248, 195)
    c = base_card((38, 52, 86), (18, 28, 38), rim)
    paste_centered(c, q3_cell(grass_atlas, 0, 2), 186, 214, 194, rot_deg=-12)
    paste_centered(c, q3_cell(grass_atlas, 0, 2), 328, 226, 186, rot_deg=18)
    paste_centered(c, q3_cell(grass_atlas, 0, 2), 258, 314, 196, rot_deg=4)
    out["flower_7"] = finish(c, rim)

    # 8: Lavender & Heather
    rim = (196, 134, 242, 195)
    c = base_card((58, 42, 78), (24, 24, 34), rim)
    # 3 vertical whorled lavender spikes from periwinkle & lilac cutouts
    dr = ImageDraw.Draw(c)
    for sx, top_y, col_a, col_b in (
        (168, 128, (0, 2), (1, 2)),
        (256, 86,  (1, 2), (0, 2)),
        (344, 138, (0, 2), (1, 2)),
    ):
        dr.line([(sx, 410), (sx, top_y + 40)], fill=(78, 128, 56, 255), width=14)
        for tier in range(4):
            cell = col_a if tier % 2 == 0 else col_b
            paste_centered(c, q3_cell(grass_atlas, *cell), sx, top_y + 38 + tier * 52, 108 - tier * 4, rot_deg=tier * 28)
    out["flower_8"] = finish(c, rim)

    # 9: Poppies & Daisies
    rim = (244, 96, 108, 195)
    c = base_card((54, 64, 52), (26, 30, 24), rim)
    paste_centered(c, q3_cell(grass_atlas, 1, 0), 336, 214, 212, rot_deg=10)
    paste_centered(c, q3_cell(grass_atlas, 3, 1), 178, 322, 152, rot_deg=-8)
    paste_centered(c, q3_cell(grass_atlas, 0, 3), 186, 224, 226, rot_deg=-10)
    out["flower_9"] = finish(c, rim)

    # 10: Roses & Garden Blooms
    rim = (238, 118, 168, 195)
    c = base_card((62, 42, 54), (24, 28, 22), rim)
    paste_centered(c, q3_cell(grass_atlas, 3, 2), 338, 218, 186, rot_deg=12)
    paste_centered(c, q3_cell(grass_atlas, 1, 2), 182, 232, 208, rot_deg=-14)
    paste_centered(c, q3_cell(grass_atlas, 0, 3), 266, 302, 226, rot_deg=6)
    out["flower_10"] = finish(c, rim)

    # 11: Spring Tulips & Lilies
    rim = (244, 196, 110, 195)
    c = base_card((52, 72, 70), (22, 34, 26), rim)
    paste_centered(c, q3_cell(grass_atlas, 2, 2), 178, 248, 212, rot_deg=-14)
    paste_centered(c, q3_cell(grass_atlas, 3, 2), 338, 242, 204, rot_deg=12)
    paste_centered(c, q3_cell(grass_atlas, 0, 3), 258, 208, 196, rot_deg=0)
    out["flower_11"] = finish(c, rim)

    # 12: Tall Sunflowers
    rim = (246, 204, 72, 200)
    c = base_card((68, 108, 138), (28, 48, 24), rim)
    dr = ImageDraw.Draw(c)
    dr.line([(256, 444), (256, 220)], fill=(76, 126, 48, 255), width=22)
    dr.line([(162, 444), (176, 308)], fill=(68, 114, 42, 255), width=16)
    paste_centered(c, q3_cell(grass_atlas, 1, 3), 344, 286, 186, rot_deg=16)
    paste_centered(c, q3_cell(grass_atlas, 1, 3), 248, 218, 284, rot_deg=-6)
    out["flower_12"] = finish(c, rim)
    return out


# ── Real 3D WTR1 Tree Renders (0..7) ───────────────────────────────────────────────────

def load_wtr1():
    b = TREE_BIN.read_bytes()
    magic, ver, count, _ = struct.unpack_from("<4sIII", b, 0)
    assert magic == b"WTR1" and ver == 1
    off = 16
    protos = []
    for _ in range(count):
        bark, _, nat_h, cr = struct.unpack_from("<IIff", b, off)
        off += 16
        lods = []
        for _l in range(2):
            sub = {}
            for key in ("wood", "leaf"):
                vc, ic = struct.unpack_from("<II", b, off)
                off += 8
                v = np.frombuffer(b, np.float32, vc * 14, off).reshape(vc, 14).copy()
                off += vc * 14 * 4
                idx = np.frombuffer(b, np.uint16, ic, off).reshape(-1, 3).copy()
                off += ic * 2 + (2 if (ic & 1) else 0)
                sub[key] = (v, idx)
            lods.append(sub)
        protos.append({"bark": bark, "nat_h": nat_h, "crown_r": cr, "lod0": lods[0]})
    return protos


def rasterize_submesh(zbuf, img, v, tris, tex_rgba, alpha_test, ox, oy, scale, yaw_rad, base_y_px, light_dir):
    if len(tris) == 0:
        return
    H, W, _ = img.shape
    TH, TW, _ = tex_rgba.shape
    ca, sa = math.cos(yaw_rad), math.sin(yaw_rad)
    px_w = ca * v[:, 0] - sa * v[:, 1]
    py_w = sa * v[:, 0] + ca * v[:, 1]
    pz_w = v[:, 2]
    nx_w = ca * v[:, 3] - sa * v[:, 4]
    ny_w = sa * v[:, 3] + ca * v[:, 4]
    nz_w = v[:, 5]

    sx = ox + px_w * scale
    sy = base_y_px - pz_w * scale
    sz = py_w  # depth towards camera (-Y looks towards +Y, larger -py_w is closer)
    depth = -sz
    uv = v[:, 10:12]

    # Ambient + directional diffuse shading
    ndotl = np.clip(np.abs(nx_w * light_dir[0] + ny_w * light_dir[1] + nz_w * light_dir[2]), 0.0, 1.0)
    sh = (0.48 + 0.62 * ndotl).astype(np.float32)

    for i0, i1, i2 in tris:
        x0, y0, z0 = sx[i0], sy[i0], depth[i0]
        x1, y1, z1 = sx[i1], sy[i1], depth[i1]
        x2, y2, z2 = sx[i2], sy[i2], depth[i2]
        bx0 = max(0, int(min(x0, x1, x2)))
        bx1 = min(W - 1, int(max(x0, x1, x2)) + 1)
        by0 = max(0, int(min(y0, y1, y2)))
        by1 = min(H - 1, int(max(y0, y1, y2)) + 1)
        if bx0 > bx1 or by0 > by1:
            continue
        den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
        if abs(den) < 1e-4:
            continue
        yy, xx = np.mgrid[by0:by1 + 1, bx0:bx1 + 1]
        a = ((y1 - y2) * (xx - x2) + (x2 - x1) * (yy - y2)) / den
        b = ((y2 - y0) * (xx - x2) + (x0 - x2) * (yy - y2)) / den
        c = 1.0 - a - b
        m = (a >= 0.0) & (b >= 0.0) & (c >= 0.0)
        if not np.any(m):
            continue
        zv = a * z0 + b * z1 + c * z2
        cur_z = zbuf[by0:by1 + 1, bx0:bx1 + 1]
        vis = m & (zv > cur_z)
        if not np.any(vis):
            continue
        u = a * uv[i0, 0] + b * uv[i1, 0] + c * uv[i2, 0]
        vv = a * uv[i0, 1] + b * uv[i1, 1] + c * uv[i2, 1]
        if alpha_test:
            u_s = np.clip(u, 0.0, 1.0)
            v_s = np.clip(vv, 0.0, 1.0)
        else:
            u_s = np.mod(u, 1.0)
            v_s = np.mod(vv, 1.0)
        tx = np.clip((u_s * (TW - 1)).astype(np.int32), 0, TW - 1)
        # PNG is top-down while WTR1 UVs are OpenGL bottom-up!
        ty = np.clip(((1.0 - v_s) * (TH - 1)).astype(np.int32), 0, TH - 1)
        samp = tex_rgba[ty, tx]
        if alpha_test:
            vis &= (samp[:, :, 3] >= 108)
        if not np.any(vis):
            continue
        sv = (a * sh[i0] + b * sh[i1] + c * sh[i2])[:, :, None]
        lit = np.clip(samp[:, :, :3].astype(np.float32) * sv, 0, 255).astype(np.uint8)
        cur_z[vis] = zv[vis]
        img[by0:by1 + 1, bx0:bx1 + 1, :3][vis] = lit[vis]
        img[by0:by1 + 1, bx0:bx1 + 1, 3][vis] = 255


def build_tree_cards() -> dict[int, Image.Image]:
    protos = load_wtr1()
    leaves_rgba = np.asarray(Image.open(TREE_LEAVES).convert("RGBA"), dtype=np.uint8)
    barks = []
    for name in ("bark_broad", "bark_pine", "bark_fir"):
        im = Image.open(TREE_DIR / f"{name}_diff.jpg").convert("RGBA").resize((256, 256), Image.Resampling.BILINEAR)
        barks.append(np.asarray(im, dtype=np.uint8))

    # Render at 256x256 for super crisp anti-aliased downscale to 128x128
    RW = 256
    ld = np.array([0.45, -0.78, 0.44], dtype=np.float32)
    ld /= np.linalg.norm(ld)

    # (preset_idx, sky_top, sky_bot, rim, placements[(proto_id, dx_px, scale, yaw_rad)])
    specs = [
        (0, (78, 128, 168), (42, 68, 42), (96, 212, 118, 195), [(0, -48, 148, 0.4), (3, 52, 174, 0.9), (1, 0, 162, 0.1)]),
        (1, (84, 136, 178), (44, 68, 40), (108, 206, 98, 195), [(1, -34, 162, 0.3), (0, 24, 186, 1.1)]),
        (2, (98, 152, 184), (56, 82, 48), (156, 216, 118, 195), [(2, 0, 188, 0.6)]),
        (3, (78, 112, 146), (34, 54, 44), (92, 186, 148, 195), [(4, 46, 158, 0.8), (3, -24, 198, 0.2)]),
        (4, (86, 126, 162), (38, 60, 44), (96, 196, 132, 195), [(6, 44, 158, 0.7), (5, -26, 198, 0.1)]),
        (5, (108, 126, 168), (64, 52, 64), (242, 152, 188, 200), [(9, 0, 192, 0.5)]),
        (6, (94, 118, 154), (72, 48, 34), (238, 162, 68, 200), [(12, 44, 166, 0.6), (11, -24, 184, 0.2)]),
        (7, (92, 146, 182), (48, 76, 46), (112, 224, 128, 195), [(8, 42, 156, 0.4), (7, -30, 182, 0.9)]),
    ]

    cards = {}
    raws = {}
    for pidx, sky_top, sky_bot, rim, pls in specs:
        yy = np.linspace(0.0, 1.0, RW, dtype=np.float32)[:, None]
        bg_arr = np.zeros((RW, RW, 4), dtype=np.uint8)
        for ch in range(3):
            bg_arr[:, :, ch] = np.clip(sky_top[ch] * (1.0 - yy) + sky_bot[ch] * yy, 0, 255).astype(np.uint8)
        bg_arr[:, :, 3] = 255
        bg = Image.fromarray(bg_arr, "RGBA")
        # Soft ground hill strip at base
        ImageDraw.Draw(bg).ellipse([-24, RW - 48, RW + 24, RW + 28], fill=(42, 64, 34, 235))
        fg = np.zeros((RW, RW, 4), dtype=np.uint8)
        zbuf = np.full((RW, RW), -1e9, dtype=np.float32)
        for pid, dx, sc, yaw in pls:
            pr = protos[pid]
            wv, wi = pr["lod0"]["wood"]
            lv, li = pr["lod0"]["leaf"]
            ox = RW * 0.5 + dx
            base_y = RW - 24
            rasterize_submesh(zbuf, fg, wv, wi, barks[pr["bark"]], False, ox, 0, sc, yaw, base_y, ld)
            rasterize_submesh(zbuf, fg, lv, li, leaves_rgba, True, ox, 0, sc, yaw, base_y, ld)
        fg_im = Image.fromarray(fg, "RGBA")
        bg.alpha_composite(fg_im)
        raws[pidx] = bg.copy()
        card = clip_to_badge(bg, radius=32)
        ImageDraw.Draw(card).rounded_rectangle([5, 5, RW - 6, RW - 6], radius=30, outline=rim, width=4)
        cards[pidx] = card
    return cards, raws


def main():
    print("Loading CC0 grass & flower atlas...")
    grass_atlas = Image.open(GRASS_DIFF).convert("RGBA")

    print("Rendering real 3D WTR1 tree preset thumbnails...")
    tree_cards_hi, tree_raws = build_tree_cards()

    assets: dict[str, Image.Image] = {
        "tool_textures": icon_tool_textures(),
        "tool_grass":    icon_tool_grass(grass_atlas),
        "tool_flowers":  icon_tool_flowers(grass_atlas),
        "tool_trees":    icon_tool_trees(tree_raws[0]),
        "tool_water":    icon_tool_water(),
        "tool_erase":    icon_tool_erase(),
        "shape_round":   icon_shape_round(),
        "shape_square":  icon_shape_square(),
        "tile_grid":     icon_tile_grid(),
        "tile_path":     icon_tile_path(),
        "brush_hero":    icon_brush_hero(),
    }
    assets.update(build_grass_cards(grass_atlas))
    assets.update(build_flower_cards(grass_atlas))
    for i in range(8):
        assets[f"tree_{i}"] = finalize(tree_cards_hi[i])

    assert len(assets) == 32, f"Expected 32 assets, got {len(assets)}"

    for out_dir in OUT_DIRS:
        out_dir.mkdir(parents=True, exist_ok=True)
        for name, im in assets.items():
            im.save(out_dir / f"{name}.png", format="PNG", optimize=True)
        print(f"Wrote {len(assets)} PNGs -> {out_dir}")

    # Labeled 8x4 contact sheet for visual verification
    cols, rows = 8, 4
    cw, ch = 148, 160
    sheet = Image.new("RGBA", (cols * cw + 16, rows * ch + 16), (18, 22, 28, 255))
    dr = ImageDraw.Draw(sheet)
    try:
        font = ImageFont.load_default()
    except Exception:
        font = None
    for idx, (name, im) in enumerate(assets.items()):
        r, c = divmod(idx, cols)
        x = 8 + c * cw + 10
        y = 8 + r * ch + 6
        sheet.alpha_composite(im, (x, y))
        dr.text((x, y + 132), name, fill=(225, 232, 240, 255), font=font)
    CONTACT_OUT.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(CONTACT_OUT, format="PNG")
    print(f"Saved contact sheet -> {CONTACT_OUT}")


if __name__ == "__main__":
    main()
