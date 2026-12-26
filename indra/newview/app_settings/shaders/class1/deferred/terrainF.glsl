/**
 * @file class1\deferred\terrainF.glsl
 *
 * $LicenseInfo:firstyear=2007&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2007, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

/*[EXTRA_CODE_HERE]*/

out vec4 frag_data[4];

uniform sampler2D detail_0;
uniform sampler2D detail_1;
uniform sampler2D detail_2;
uniform sampler2D detail_3;
uniform sampler2D alpha_ramp;

in vec3 pos;
in vec3 vary_normal;
in vec4 vary_texcoord0;
in vec4 vary_texcoord1;

// <WolfViewer 2026-09-05> Terrain look — see lldrawpoolterrain.cpp renderFullShaderTextures()
// for the uniforms and terrainV.glsl for the varyings. With wolf_terrain_look the stock blend
// above the region's four detail textures gains:
//   1. each detail texture sampled at the normal scale and at a 4.3x coarser one, cross-faded
//      by view distance (30..140 m) so far ground stops showing the tile repeat;
//   1b. TRIPLANAR sampling on steep faces (2026-09-05, Paul: "weird banding"): the stock
//      texgen projects every detail texture straight down (object_plane_s/t are XY planes,
//      lldrawpoolterrain.cpp renderFullShaderTextures), so on a cliff one texel is smeared
//      down the whole face and the mountain sides read as horizontal stripes. Here the
//      texture is also projected along X and Y at the same detail scale and the three
//      projections are blended by the region-space normal, sharpened so level ground stays
//      exactly the stock look and only faces steeper than ~40 degrees change. The layer
//      MIX is untouched — which texture shows where is still the estate's composition.
//   1c. THE COMPOSITION ITSELF, per pixel (2026-09-05, Paul: "banding that just doesn't happen
//      in real life"). The stock composition (LLVLComposition::generateHeights) is
//      (height + noise - start_height) * 4 / height_range per composition TEXEL, read per
//      VERTEX (LLSurfacePatch::eval) and fed through the alpha-ramp fade: a pure function of
//      height, so on a mountain the layers are horizontal bands (the noise is 2-D — noise2()
//      reads vec[0..1] only — so it shifts the bands, it does not break them). Here the same
//      estate mapping (wolf_comp_start / wolf_comp_range, bilinear over the region exactly as
//      generateHeights does it) is evaluated per pixel with 2-D noise, then bent by what
//      shapes real ground cover:
//        - steep faces go to layer 2, the estate's mountain/rock slot (snow and turf do not
//          hold on a 35-degree face);
//        - hollows (the heightmap AO) go down a layer (soil and vegetation collect there);
//      and the four layers are blended by HEIGHT, not by a linear fade: each texture's
//      luminance stands in for its height map, and at a boundary the higher parts of one
//      texture poke through the other (Mishkinis, "Advanced Terrain Texture Splatting",
//      gamedeveloper.com), so grass fills the cracks of rock instead of a translucent band.
//   2. the heightmap AO (vertex colour) darkening creases and valley floors;
//   3. an optional snow line whitening high, not-too-steep ground.
// Removed the same day after Paul compared a snowy mountain with the box on and off: a
// slope-to-rock rule (it overrode the estate's snow on steep faces) and boundary noise on the
// composition (it mottled ground that sits on a layer boundary). The layer choice stays the
// estate's — the composition is never altered. wolf_terrain_look == 0 is the stock shader
// verbatim. The SAME constants are in WolfStorm (terrain_manager.js) — keep them in step.
in float vary_ao;
in float vary_up;
in vec3 vary_region_pos;
in vec3 vary_region_normal;
uniform mat3 normal_matrix;
uniform float wolf_terrain_look;
// <WolfViewer 2026-09-06> Sunlight caustics on submerged ground, focused through the
// spectral ocean's actual wave field (lldrawpoolterrain.cpp wolf_bind_caustics; the
// slope textures are wolfoceanfft.cpp's attachment 1: xy = dz/dx, dz/dy). A ray of sun
// reaching a submerged point came through the surface where the refracted sun direction
// hits it; the light there is focused by the surface curvature — a trough converges the
// rays below it, a crest spreads them — the footprint of a bundle of rays scaling by about
// 1 - d c lap (c ~ 0.25 for the water/air bend), so the irradiance is its inverse.
// Beer-Lambert over the depth with the EEP fog density.
// Source: wolfstorm/js/world/terrain/terrain_manager.js _installSplatShader caustics block.
uniform sampler2D wolfCausticTex0;
uniform sampler2D wolfCausticTex1;
uniform vec2  wolf_caustic_tile;
uniform float wolf_caustic_on;
uniform vec3  wolf_caustic_sun;
uniform float wolf_caustic_strength;
uniform float wolf_caustic_fog;
uniform float wolf_water_level;
#define WOLF_WATER_LEVEL_DEFINED 1
uniform vec2  wolf_caustic_origin;   // region origin in agent space: the cascades tile agent XY
float wolfWaveLaplacian(sampler2D t, vec2 uv, float texel)
{
    float hxx = texture(t, uv + vec2(texel, 0.0)).x - texture(t, uv - vec2(texel, 0.0)).x;
    float hyy = texture(t, uv + vec2(0.0, texel)).y - texture(t, uv - vec2(0.0, texel)).y;
    return (hxx + hyy) / (2.0 * texel);
}
float wolfCaustic(vec3 region_pos)
{
    if (wolf_caustic_on < 0.5 || region_pos.z >= wolf_water_level)
    {
        return 0.0;
    }
    float cdepth = wolf_water_level - region_pos.z;
    vec3 sd = normalize(wolf_caustic_sun);
    vec2 hit = region_pos.xy + wolf_caustic_origin + sd.xy / max(sd.z, 0.2) * cdepth * 0.75;
    float lap = wolfWaveLaplacian(wolfCausticTex1, hit / wolf_caustic_tile.y, 1.0 / 128.0) / wolf_caustic_tile.y
              + 0.35 * wolfWaveLaplacian(wolfCausticTex0, hit / wolf_caustic_tile.x, 1.0 / 128.0) / wolf_caustic_tile.x;
    float focus = 1.0 / max(abs(1.0 - cdepth * 0.25 * lap), 0.12);
    return clamp((focus - 1.0) * 2.0, 0.0, 3.0) * exp(-wolf_caustic_fog * 0.12 * cdepth) * wolf_caustic_strength;
}
// </WolfViewer>
// The same uniform terrainV.glsl feeds texgen_object with: .x is the detail scale
// (LLDrawPoolTerrain::sDetailScale), which the side projections reuse.
uniform vec4 object_plane_s;
// Estate height -> layer mapping, corners SW, SE, NW, NE (lldrawpoolterrain.cpp).
uniform vec4 wolf_comp_start;
uniform vec4 wolf_comp_range;
uniform float wolf_region_width;
uniform float wolf_terrain_snow_line;
uniform vec2 wolf_noise_offset;
// <WolfViewer 2026-09-18> SNOW ON THE GROUND (shared helper wolftk/wolfSnowCoverF.glsl)
#wolf_include "wolftk/wolfSnowCoverF.glsl"
#wolf_include "deferred/wolfSnowDetailF.glsl"

float wsTerrainHash(ivec2 p)
{
    uvec2 q = uvec2(p) * uvec2(1597334673u, 3812015801u);
    uint n = (q.x ^ q.y) * 1597334673u;
    n = (n ^ (n >> 13u)) * 1274126177u;
    n = n ^ (n >> 16u);
    return float(n) * (1.0 / 4294967296.0);
}

float wsTerrainNoise(vec2 p)
{
    vec2 fl = floor(p);
    ivec2 i = ivec2(fl);
    vec2 f = p - fl;
    f = f * f * (3.0 - 2.0 * f);
    float a = wsTerrainHash(i);
    float b = wsTerrainHash(i + ivec2(1, 0));
    float c = wsTerrainHash(i + ivec2(0, 1));
    float d = wsTerrainHash(i + ivec2(1, 1));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

vec3 wsHexHash3(ivec2 p)
{
    uvec3 v = uvec3(uvec2(p), uint(p.x) ^ (uint(p.y) * 1664525u + 1013904223u));
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return vec3(v) * (1.0 / 4294967296.0);
}

vec3 wsSafeNormalize(vec3 v)
{
    float l2 = dot(v, v);
    return l2 > 1e-6 ? v * inversesqrt(l2) : vec3(0.0, 0.0, 1.0);
}

// Compute equilateral simplex triangle-grid stochastic hex-tiling coordinates, rotated gradients,
// and C^2 seam-free interior weights (w = b^3 / sum(b^3)) with unit Jacobian (|det R| = 1).
void wsHexSetup(
    vec2 uv, vec2 ddx, vec2 ddy, float rotScale,
    out vec3 w,
    out vec2 uv0, out vec2 gx0, out vec2 gy0,
    out vec2 uv1, out vec2 gx1, out vec2 gy1,
    out vec2 uv2, out vec2 gx2, out vec2 gy2)
{
    const float HEX_SCALE = 1.25;
    const float INV_HEX = 1.0 / HEX_SCALE;
    vec2 skew = vec2(uv.x - 0.57735027 * uv.y, 1.15470054 * uv.y) * HEX_SCALE;
    vec2 fl = floor(skew);
    ivec2 i0 = ivec2(fl);
    vec2 f = skew - fl;
    bool lower = (f.x + f.y) <= 1.0;
    ivec2 iv0 = i0 + (lower ? ivec2(0, 0) : ivec2(1, 1));
    ivec2 iv1 = i0 + ivec2(1, 0);
    ivec2 iv2 = i0 + ivec2(0, 1);
    vec2 v0 = vec2(iv0);
    vec2 v1 = vec2(iv1);
    vec2 v2 = vec2(iv2);
    vec3 b = lower ? vec3(1.0 - f.x - f.y, f.x, f.y) : vec3(f.x + f.y - 1.0, 1.0 - f.y, 1.0 - f.x);
    w = b * b * b;
    w /= max(w.x + w.y + w.z, 1e-6);

    vec2 c0 = vec2(v0.x + 0.5 * v0.y, 0.86602540 * v0.y) * INV_HEX;
    vec2 c1 = vec2(v1.x + 0.5 * v1.y, 0.86602540 * v1.y) * INV_HEX;
    vec2 c2 = vec2(v2.x + 0.5 * v2.y, 0.86602540 * v2.y) * INV_HEX;

    vec3 h0 = wsHexHash3(iv0);
    vec3 h1 = wsHexHash3(iv1);
    vec3 h2 = wsHexHash3(iv2);

    float a0 = (h0.z - 0.5) * 6.2831853 * rotScale;
    float a1 = (h1.z - 0.5) * 6.2831853 * rotScale;
    float a2 = (h2.z - 0.5) * 6.2831853 * rotScale;

    float ca0 = cos(a0), sa0 = sin(a0);
    float ca1 = cos(a1), sa1 = sin(a1);
    float ca2 = cos(a2), sa2 = sin(a2);

    mat2 r0 = mat2(ca0, sa0, -sa0, ca0);
    mat2 r1 = mat2(ca1, sa1, -sa1, ca1);
    mat2 r2 = mat2(ca2, sa2, -sa2, ca2);

    uv0 = r0 * (uv - c0) + h0.xy; gx0 = r0 * ddx; gy0 = r0 * ddy;
    uv1 = r1 * (uv - c1) + h1.xy; gx1 = r1 * ddx; gy1 = r1 * ddy;
    uv2 = r2 * (uv - c2) + h2.xy; gx2 = r2 * ddx; gy2 = r2 * ddy;
}

vec4 wsDetail(sampler2D d, vec2 uv, vec2 ddx, vec2 ddy, float rotScale)
{
    vec3 w;
    vec2 uv0, gx0, gy0, uv1, gx1, gy1, uv2, gx2, gy2;
    wsHexSetup(uv, ddx, ddy, rotScale, w, uv0, gx0, gy0, uv1, gx1, gy1, uv2, gx2, gy2);
    vec4 blended = textureGrad(d, uv0, gx0, gy0) * w.x
                 + textureGrad(d, uv1, gx1, gy1) * w.y
                 + textureGrad(d, uv2, gx2, gy2) * w.z;
    vec4 mu = textureLod(d, uv, 5.5);
    float contrast = mix(1.0, inversesqrt(max(dot(w, w), 0.333333)), 0.55);
    blended.rgb = clamp(mu.rgb + (blended.rgb - mu.rgb) * contrast, 0.0, 1.0);
    return blended;
}

// One detail texture, triplanar with stochastic hex-tiling: top projection plus X and Y side projections.
vec4 wsTriplanar(sampler2D d, vec2 uvTop, vec2 dTopX, vec2 dTopY, vec2 uvX, vec2 dXX, vec2 dXY, vec2 uvY, vec2 dYX, vec2 dYY, vec3 w)
{
    vec4 c = wsDetail(d, uvTop, dTopX, dTopY, 1.0) * w.z;
    if (w.x + w.y > 0.002)
    {
        c += wsDetail(d, uvX, dXX, dXY, 0.08) * w.x + wsDetail(d, uvY, dYX, dYY, 0.08) * w.y;
    }
    return c;
}
// </WolfViewer>

// <WolfViewer 2026-09-10> Painted roads and tracks (wolfterrainpaint.cpp; Build > Paint).
// [SMOOTH EDGES 2026-10-27, ticket 262] The paint map (RGBA16F) is two sections of W x H texels
// stacked in one W x 2H texture (wolfterrainpaint.h RENDERING): section 0 = (along-phase =
// fract(metres along / tile) of the last road stroke, metres across its band from the left edge /
// tile, weight of slot 4, weight of slot 5), section 1 = (weights of slots 0-3). Each slot's weight
// is filtered bilinearly (by hand with texelFetch, inside one section) and every palette texture
// with a weight is mixed in by it, so two painted textures cross-fade where they meet. Until
// 10-27 one slot per texel was read from the NEAREST texel, which gave a 0.25 m staircase along
// every such seam ("a very jagged edge", ticket 262). The phase and across coordinate are
// blended only from texels whose weight is in a "road" slot (an unpainted texel no longer drags
// them to 0) and the phase is unwrapped against the heaviest one. A slot in "road" mode samples
// its palette texture at (across, along) - square tiles following the stroke; a slot in "world"
// mode at the region position / tile, phased by the region's global origin like the ground
// textures. LLImageRaw is bottom-up so v = 0 is the image bottom and the along-phase is sampled
// directly (WolfStorm samples 1 - along: its textures are top-down). Derivatives for textureGrad
// are taken in uniform control flow (dFdx in a divergent branch is undefined). Source:
// wolfstorm/js/world/terrain/terrain_manager.js wsTerrainPaint - keep them in step.
uniform sampler2D wolfPaintMap;
uniform sampler2D wolfPaintTex0;
uniform sampler2D wolfPaintTex1;
uniform sampler2D wolfPaintTex2;
uniform sampler2D wolfPaintTex3;
uniform sampler2D wolfPaintTex4;   // [6 SLOTS 2026-09-19] WolfTerrainPaint::SLOTS = 6
uniform sampler2D wolfPaintTex5;
uniform float wolf_paint_on;
uniform vec2  wolf_paint_size;     // metres the paint map covers ...
uniform vec2  wolf_paint_origin;   // ... starting here, region metres: (0,0) unless the region is
                                   // too big for one map and the map is a camera-following window
uniform float wolf_paint_mode[6];  // per slot (WolfTerrainPaint::SLOTS): 0 follow the stroke, 1 world grid
uniform float wolf_paint_tile[6];  // per slot: metres per repeat (world grid)
uniform float wolf_paint_offx[6];  // per slot: region origin mod tile (metres)
uniform float wolf_paint_offy[6];
uniform vec3  wolf_paint_tint[6];  // per slot: RGB colour tint (1,1,1 = untinted)
vec4 wolfPaintSample(int slot, vec2 uv, vec2 ddx, vec2 ddy)
{
    if (slot == 0) return textureGrad(wolfPaintTex0, uv, ddx, ddy);
    if (slot == 1) return textureGrad(wolfPaintTex1, uv, ddx, ddy);
    if (slot == 2) return textureGrad(wolfPaintTex2, uv, ddx, ddy);
    if (slot == 3) return textureGrad(wolfPaintTex3, uv, ddx, ddy);
    if (slot == 4) return textureGrad(wolfPaintTex4, uv, ddx, ddy);
    return textureGrad(wolfPaintTex5, uv, ddx, ddy);
}
vec3 wolfTerrainPaint(vec3 ground, vec2 region_xy)
{
    if (wolf_paint_on < 0.5) return ground;   // a uniform: the same for the whole draw
    vec2 puv = (region_xy - wolf_paint_origin) / wolf_paint_size;
    bool inside = puv.x >= 0.0 && puv.y >= 0.0 && puv.x <= 1.0 && puv.y <= 1.0;
    ivec2 msz = textureSize(wolfPaintMap, 0);
    msz.y = msz.y / 2;                                  // one section
    vec2 st = clamp(puv, 0.0, 1.0) * vec2(msz) - 0.5;   // texel centres on whole numbers
    vec2 fl = floor(st);
    vec2 fr = st - fl;
    ivec2 i0 = ivec2(fl);
    vec4 roadA = vec4(wolf_paint_mode[0] < 0.5 ? 1.0 : 0.0, wolf_paint_mode[1] < 0.5 ? 1.0 : 0.0,
                      wolf_paint_mode[2] < 0.5 ? 1.0 : 0.0, wolf_paint_mode[3] < 0.5 ? 1.0 : 0.0);
    vec2 roadB = vec2(wolf_paint_mode[4] < 0.5 ? 1.0 : 0.0, wolf_paint_mode[5] < 0.5 ? 1.0 : 0.0);
    vec4 w03 = vec4(0.0);
    vec2 w45 = vec2(0.0);
    float tph[4];
    float tac[4];
    float trw[4];
    float best = -1.0;
    float ref = 0.0;
    for (int t = 0; t < 4; ++t)
    {
        ivec2 o = ivec2(t - 2 * (t / 2), t / 2);
        ivec2 q = clamp(i0 + o, ivec2(0), msz - ivec2(1));
        vec4 s0 = texelFetch(wolfPaintMap, q, 0);
        vec4 s1 = texelFetch(wolfPaintMap, ivec2(q.x, q.y + msz.y), 0);
        float b = (o.x == 1 ? fr.x : 1.0 - fr.x) * (o.y == 1 ? fr.y : 1.0 - fr.y);
        w03 += b * s1;
        w45 += b * s0.zw;
        trw[t] = b * (dot(s1, roadA) + dot(s0.zw, roadB));
        tph[t] = s0.x;
        tac[t] = s0.y;
        if (trw[t] > best) { best = trw[t]; ref = s0.x; }
    }
    float rsum = trw[0] + trw[1] + trw[2] + trw[3];
    float along = 0.0;
    float across = 0.0;
    if (rsum > 1e-5)
    {
        for (int t = 0; t < 4; ++t)
        {
            float d = tph[t] - ref;
            along += trw[t] * (d - floor(d + 0.5));   // the shortest way round the wrap
            across += trw[t] * tac[t];
        }
        along = ref + along / rsum;
        across = across / rsum;
    }
    vec2 uvRoad = vec2(across, along);
    vec2 dRx = dFdx(uvRoad), dRy = dFdy(uvRoad);
    // the phase wraps at a whole tile: a step of about one between neighbouring pixels is the wrap
    dRx.y -= floor(dRx.y + 0.5);
    dRy.y -= floor(dRy.y + 0.5);
    vec2 dwx = dFdx(region_xy), dwy = dFdy(region_xy);
    if (!inside) return ground;
    float pw[6] = float[6](w03.x, w03.y, w03.z, w03.w, w45.x, w45.y);
    vec3 acc = vec3(0.0);
    float cov = 0.0;
    for (int k = 0; k < 6; ++k)
    {
        if (pw[k] < 0.002) continue;
        bool world = wolf_paint_mode[k] > 0.5;
        float tile = max(wolf_paint_tile[k], 0.01);
        vec2 uvWorld = (region_xy + vec2(wolf_paint_offx[k], wolf_paint_offy[k])) / tile;
        vec4 c = wolfPaintSample(k, world ? uvWorld : uvRoad, world ? dwx / tile : dRx, world ? dwy / tile : dRy);
        c.rgb *= wolf_paint_tint[k];
        // The texture's own alpha is respected on top of the stroke's opacity in the weight.
        float a = pw[k] * c.a;
        acc += a * c.rgb;
        cov += a;
    }
    float n = cov > 1.0 ? 1.0 / cov : 1.0;   // half-float rounding can lift the sum a hair over 1
    return ground * (1.0 - cov * n) + acc * n;
}
// </WolfViewer>

// <WolfViewer 2026-10-16> WOLF TERRAIN TEXTURES (wolfterrainlayers.cpp; Paul: "goes up to 4096
// metres so wolfviewer and wolfstorm people can see on high mountains"). With wolf_layers_on the
// ground colour comes from the region's eight Wolf layers instead of the four detail textures; the
// paint, the look's AO and snow line, the settled snow and the caustics below apply as before.
// The record and the band model are documented in wolfstorm php/terrain_paint.php; the same maths
// is in WolfStorm terrain_manager.js wsWolfLayers — keep them in step:
//   hz = height - bilinear(corner offsets SW, SE, NW, NE; x east, y north) + noise * 2 * amplitude
//   (noise: wsTerrainNoise at 25 m / 6 m / 2 m, weights 0.6 / 0.25 / 0.15, centred, -0.5..0.5);
//   layer 0 is the ground from the bottom; each later present layer i covers what is below it by
//   t_i = smoothstep(h_i - b_i/2, h_i + b_i/2, hz) (a nested mix: the weights sum to 1);
//   steep faces (1 - n.z from 0.22 to 0.40, about 39 to 53 degrees) turn to the cliff layer.
// Each layer tiles on the world grid at its own tile size, phased by the region's global origin
// (wolf_layer_off) so it is seamless across region borders; with the Enhanced terrain look the
// layers are also dual-scale and triplanar like the detail textures above. All eight textures are
// ONE sampler2DArray (one texture unit). SAMPLER COUNT: with it this program declares 16 samplers, so it is only compiled in above 16 units (the guard below)
// (detail_0-3, alpha_ramp, wolfCausticTex0/1, wolfPaintMap, wolfPaintTex0-5, wolfShelterMap,
// wolfTerrainLayers) — exactly the 16 an Apple GPU has; anything more here needs a texture array
// elsewhere first. The derivatives are taken in uniform control flow and the taps use textureGrad
// (dFdx in a divergent branch is undefined).
// [2026-10-16 MAC GUARD] Paul: "protect the mac version". The layers are compiled in only where the GPU reports more
// than 16 texture image units (llviewershadermgr.cpp WOLF_TERRAIN_LAYERS permutation, WolfTerrainLayers::supported:
// GL_MAX_TEXTURE_IMAGE_UNITS > 16, never on macOS). Without it this program declares no extra sampler at all - the
// 15 it had before - and wolf_layers_on is a constant 0, so the branch in main() is compiled away.
#ifdef WOLF_TERRAIN_LAYERS
uniform sampler2DArray wolfTerrainLayers;
uniform float wolf_layers_on;
uniform vec4  wolf_layer[8];         // start m, blend m, tile m, present (0/1)
uniform vec2  wolf_layer_off[8];     // region origin mod tile, metres
uniform vec4  wolf_layer_corner;     // band offsets at SW, SE, NW, NE, metres
uniform float wolf_layer_noise;      // band-edge noise amplitude, metres
uniform float wolf_layer_cliff;      // layer for steep faces, -1 = none
uniform vec2  wolf_layer_size;       // region width, height (m)
uniform vec2  wolf_layer_noise_off;  // region origin mod 1024 m
vec4 wolfLayerTap(float layer, vec2 uv, vec2 gx, vec2 gy, bool look, float rotScale)
{
    if (!look)
    {
        return textureGrad(wolfTerrainLayers, vec3(uv, layer), gx, gy);
    }
    vec3 w;
    vec2 uv0, gx0, gy0, uv1, gx1, gy1, uv2, gx2, gy2;
    wsHexSetup(uv, gx, gy, rotScale, w, uv0, gx0, gy0, uv1, gx1, gy1, uv2, gx2, gy2);
    vec4 blended = textureGrad(wolfTerrainLayers, vec3(uv0, layer), gx0, gy0) * w.x
                 + textureGrad(wolfTerrainLayers, vec3(uv1, layer), gx1, gy1) * w.y
                 + textureGrad(wolfTerrainLayers, vec3(uv2, layer), gx2, gy2) * w.z;
    vec4 mu = textureLod(wolfTerrainLayers, vec3(uv, layer), 5.5);
    float contrast = mix(1.0, inversesqrt(max(dot(w, w), 0.333333)), 0.55);
    blended.rgb = clamp(mu.rgb + (blended.rgb - mu.rgb) * contrast, 0.0, 1.0);
    return blended;
}
vec4 wolfLayerGround(vec3 region_pos, vec3 dRegX, vec3 dRegY, vec3 rn, bool look)
{
    vec2 rxy = region_pos.xy;
    float z = region_pos.z;
    vec2 f = clamp(rxy / max(wolf_layer_size, vec2(1.0)), 0.0, 1.0);
    float corner = mix(mix(wolf_layer_corner.x, wolf_layer_corner.y, f.x),
                       mix(wolf_layer_corner.z, wolf_layer_corner.w, f.x), f.y);
    vec2 nxy = rxy + wolf_layer_noise_off;
    float n = (wsTerrainNoise(nxy * 0.04) - 0.5) * 0.6 + (wsTerrainNoise(nxy * 0.17 + 7.3) - 0.5) * 0.25
            + (wsTerrainNoise(nxy * 0.55 + 3.1) - 0.5) * 0.15;
    float hz = z - corner + n * 2.0 * wolf_layer_noise;
    int ci = wolf_layer_cliff > -0.5 ? int(wolf_layer_cliff + 0.5) : -1;
    float w[8];
    int base = -1;
    for (int i = 0; i < 8; i++)
    {
        w[i] = 0.0;
        if (base < 0 && i != ci && wolf_layer[i].w > 0.5)
        {
            base = i;
            w[i] = 1.0;
        }
    }
    if (base < 0 && ci >= 0 && wolf_layer[ci].w > 0.5)
    {
        base = ci;
        w[ci] = 1.0;
    }
    for (int i = 0; i < 8; i++)
    {
        if (i <= base || i == ci) continue;
        vec4 L = wolf_layer[i];
        if (L.w < 0.5) continue;
        float t = smoothstep(L.x - 0.5 * L.y, L.x + 0.5 * L.y, hz);
        for (int j = 0; j < i; j++) w[j] *= 1.0 - t;
        w[i] = t;
    }
    if (ci >= 0)
    {
        float capW = 0.0;
        for (int j = 0; j < 8; j++)
        {
            if (j != ci && wolf_layer[j].w > 1.5) capW += w[j];
        }
        float cw = smoothstep(0.22, 0.40, 1.0 - clamp(rn.z, 0.0, 1.0)) * (1.0 - clamp(capW, 0.0, 1.0));
        for (int j = 0; j < 8; j++) w[j] *= 1.0 - cw;
        w[ci] += cw;
    }
    vec2 dX = dRegX.xy, dY = dRegY.xy;
    float dzX = dRegX.z, dzY = dRegY.z;
    vec3 tw = vec3(0.0, 0.0, 1.0);
    if (look)
    {
        tw = pow(abs(rn), vec3(6.0));
        tw /= (tw.x + tw.y + tw.z);
    }
    vec4 c = vec4(0.0);
    float ws = 0.0;
    for (int i = 0; i < 8; i++)
    {
        if (w[i] < 0.002) continue;
        float s = max(wolf_layer[i].z, 0.01);
        vec2 off = wolf_layer_off[i];
        float layer = float(i);
        vec4 col = wolfLayerTap(layer, (rxy + off) / s, dX / s, dY / s, look, 1.0) * tw.z;
        if (tw.x + tw.y > 0.002)
        {
            col += wolfLayerTap(layer, vec2(rxy.y + off.y, z) / s, vec2(dX.y, dzX) / s, vec2(dY.y, dzY) / s, look, 0.08) * tw.x;
            col += wolfLayerTap(layer, vec2(rxy.x + off.x, z) / s, vec2(dX.x, dzX) / s, vec2(dY.x, dzY) / s, look, 0.08) * tw.y;
        }
        c += col * w[i];
        ws += w[i];
    }
    return c / max(ws, 1e-4);
}
#else // WOLF_TERRAIN_LAYERS
const float wolf_layers_on = 0.0;
vec4 wolfLayerGround(vec3 region_pos, vec3 dRegX, vec3 dRegY, vec3 rn, bool look) { return vec4(0.0); }   // never reached: wolf_layers_on is 0
#endif // WOLF_TERRAIN_LAYERS
// </WolfViewer>

// <WolfViewer 2026-10-21> TUNNELS (wolffloatertunnels.cpp WolfTunnels::bindTerrain): no ground is drawn inside a region's
// tunnel boxes where the ground passes through them, so a tunnel's mouth is an open hole and the build inside shows (Paul on
// Moonfold: "there is no hole in the terrain"). Each box: centre (region metres) + turn about +Z in radians, half sizes. Only
// the visible surface and its depth are cut; the terrain's shadow pass is unchanged, so the hill still shades the mouth.
#define WOLF_TUNNELS_MAX 32
uniform int  wolf_tunnel_count;                    // 0 off a region with tunnels (no array is read then)
uniform vec4 wolf_tunnel_cy[WOLF_TUNNELS_MAX];     // xyz centre, w yaw
uniform vec4 wolf_tunnel_hs[WOLF_TUNNELS_MAX];     // xyz half sizes, w: 0 = a hole (no ground), > 0 = see-through ground
// [WOLF TUNNELS 2026-10-22] The Tunnels window's see-through ground (WolfTunnels::setSeeThrough, Paul: "the ground needs to be SEMI
// TRANSPARENT so you can see where it is but also see where your tunnel is going"): one more box, the last, whose w is the share of
// the ground's pixels left out in a 4 x 4 ordered (Bayer) pattern - a fine screen the deferred lighting lights as usual, through
// which what is under the ground shows. Read only inside a box, so a region with no box and no see-through pays nothing more.
float wolfBayer4()
{
    ivec2 q = ivec2(gl_FragCoord.xy) & 3;
    int i = q.x + 4 * q.y;
    // the 4 x 4 Bayer matrix, row by row: 0 8 2 10 / 12 4 14 6 / 3 11 1 9 / 15 7 13 5
    int m = (i == 0) ? 0 : (i == 1) ? 8 : (i == 2) ? 2 : (i == 3) ? 10 : (i == 4) ? 12 : (i == 5) ? 4 : (i == 6) ? 14 : (i == 7) ? 6
          : (i == 8) ? 3 : (i == 9) ? 11 : (i == 10) ? 1 : (i == 11) ? 9 : (i == 12) ? 15 : (i == 13) ? 7 : (i == 14) ? 13 : 5;
    return (float(m) + 0.5) / 16.0;
}
void wolfTunnelClip(vec3 rp)
{
    for (int i = 0; i < WOLF_TUNNELS_MAX; ++i)
    {
        if (i >= wolf_tunnel_count) break;
        vec3 d = rp - wolf_tunnel_cy[i].xyz;
        float c = cos(wolf_tunnel_cy[i].w), s = sin(wolf_tunnel_cy[i].w);
        // local = R(-yaw) * d, as WolfTunnels inBox / WolfSim WolfUndergroundVolumes
        vec3 l = vec3(c * d.x + s * d.y, -s * d.x + c * d.y, d.z);
        if (all(lessThanEqual(abs(l), wolf_tunnel_hs[i].xyz)))
        {
            // the first box the point is in decides: a hole drops it, the see-through box drops its share of the screen
            if (wolf_tunnel_hs[i].w <= 0.0 || wolfBayer4() < wolf_tunnel_hs[i].w) discard;
            return;
        }
    }
}
// </WolfViewer>

void mirrorClip(vec3 position);
vec4 encodeNormal(vec3 n, float env, float gbuffer_flag);

void main()
{
    vec2 dUvTopX = dFdx(vary_texcoord0.xy);
    vec2 dUvTopY = dFdy(vary_texcoord0.xy);
    vec3 dRegPosX = dFdx(vary_region_pos);
    vec3 dRegPosY = dFdy(vary_region_pos);

    mirrorClip(pos);
    wolfTunnelClip(vary_region_pos);   // <WolfViewer 2026-10-21/>
    /// Note: This should duplicate the blending functionality currently used for the terrain rendering.

    vec4 outColor;
    if (wolf_layers_on > 0.5)
    {
        // <WolfViewer 2026-10-16> the eight Wolf layers (wolfLayerGround above)
        outColor = wolfLayerGround(vary_region_pos, dRegPosX, dRegPosY, wsSafeNormalize(vary_region_normal), wolf_terrain_look > 0.5);
    }
    else
    {
    vec4 color0, color1, color2, color3;
    if (wolf_terrain_look > 0.5)
    {
        // <WolfViewer> terrain look, steps 1 and 1b (see the header comment)
        vec3 rn = wsSafeNormalize(vary_region_normal);
        vec3 w = pow(abs(rn), vec3(6.0));   // 6: level ground is all top, 45 degrees is half
        w /= (w.x + w.y + w.z);
        float scale = object_plane_s.x;
        vec2 uvTop = vary_texcoord0.xy;
        vec2 uvX = vary_region_pos.yz * scale;   // faces looking along X: the YZ plane
        vec2 uvY = vary_region_pos.xz * scale;   // faces looking along Y: the XZ plane
        vec2 dXX = dRegPosX.yz * scale; vec2 dXY = dRegPosY.yz * scale;
        vec2 dYX = dRegPosX.xz * scale; vec2 dYY = dRegPosY.xz * scale;
        color0 = wsTriplanar(detail_0, uvTop, dUvTopX, dUvTopY, uvX, dXX, dXY, uvY, dYX, dYY, w);
        color1 = wsTriplanar(detail_1, uvTop, dUvTopX, dUvTopY, uvX, dXX, dXY, uvY, dYX, dYY, w);
        color2 = wsTriplanar(detail_2, uvTop, dUvTopX, dUvTopY, uvX, dXX, dXY, uvY, dYX, dYY, w);
        color3 = wsTriplanar(detail_3, uvTop, dUvTopX, dUvTopY, uvX, dXX, dXY, uvY, dYX, dYY, w);
    }
    else
    {
        color0 = textureGrad(detail_0, vary_texcoord0.xy, dUvTopX, dUvTopY);
        color1 = textureGrad(detail_1, vary_texcoord0.xy, dUvTopX, dUvTopY);
        color2 = textureGrad(detail_2, vary_texcoord0.xy, dUvTopX, dUvTopY);
        color3 = textureGrad(detail_3, vary_texcoord0.xy, dUvTopX, dUvTopY);
    }

    if (wolf_terrain_look > 0.5)
    {
        // <WolfViewer> terrain look, step 1c: composition per pixel, then height blend.
        // Estate mapping, bilinear over the region with generateHeights' operand order:
        // bilinear(SW, SE, NW, NE, x, y) = (1-x)(1-y)SW + x(1-y)NW + (1-x)y SE + xy NE.
        vec2 f = clamp(vary_region_pos.xy / max(wolf_region_width, 1.0), 0.0, 1.0);
        float start = mix(mix(wolf_comp_start.x, wolf_comp_start.z, f.x),
                          mix(wolf_comp_start.y, wolf_comp_start.w, f.x), f.y);
        float range = mix(mix(wolf_comp_range.x, wolf_comp_range.z, f.x),
                          mix(wolf_comp_range.y, wolf_comp_range.w, f.x), f.y);
        float comp = (vary_region_pos.z - start) * 4.0 / max(range, 1.0);
        // The estate's High (start + range) is where comp reaches 4. From the 3/4 mark up to
        // High the top slot goes from "appearing" to CERTAIN: above High the peak is solid
        // snow whatever the noise or the hollows say, and only real cliffs stay rock.
        float solid = smoothstep(3.0, 4.0, comp);
        // 2-D noise in place of the stock 3-D one: a broad 25 m patchiness, a 6 m one and a
        // fine 2 m one (real cover is grainy at every scale — the reference photo's snow
        // line is hundreds of small patches, not a few big ones). Total swing +-0.65 of a
        // layer, so the estate's tuning still averages out the same but the low slot is not
        // dragged up the mountain by noise alone.
        vec2 nxy = vary_region_pos.xy + wolf_noise_offset;
        float n1 = wsTerrainNoise(nxy * 0.04);
        float n2 = wsTerrainNoise(nxy * 0.17 + 7.3);
        float n3 = wsTerrainNoise(nxy * 0.55 + 3.1);
        comp += (n1 - 0.5) * 0.7 + (n2 - 0.5) * 0.3 + (n3 - 0.5) * 0.3;
        // Steep faces are rock: from 25 degrees the mountain slot takes over, full by 45 —
        // except in the solid cap, where snow holds to 50 degrees and only a 60-degree
        // cliff is bare (the crater walls in the reference photo).
        vec3 rn2 = wsSafeNormalize(vary_region_normal);
        float steep = 1.0 - clamp(rn2.z, 0.0, 1.0);
        float rockW = mix(smoothstep(0.10, 0.30, steep), smoothstep(0.35, 0.55, steep), solid);
        // Hollows (the heightmap AO) hold what accumulates: in the snow zone that is snow —
        // the gullies at the snow line stay white first and longest, the streaks in the
        // reference photo — lower down it is soil and growth, so they pull towards the turf
        // slot but never below it (a sandy hollow half way up a mountain is not a thing).
        float hollow = 1.0 - clamp(vary_ao, 0.0, 1.0);
        float snowZone = smoothstep(1.6, 2.4, comp);
        float compUp = comp + hollow * 1.5;
        float compDown = max(comp - hollow * 1.5, min(comp, 1.0));
        comp = mix(compDown, compUp, snowZone);
        // Solid cap overrides the lot; the cliff rule is applied last so it still bites there.
        comp = mix(comp, 3.0, solid);
        comp = mix(comp, 2.0, rockW);
        comp = clamp(comp, 0.0, 3.0);
        // Linear layer weights (a tent of width 1 around each slot), then height blending:
        // each texture's luminance is its height, scaled to 0.45 so a fully weighted layer
        // can never be punched through (that needs another layer's height to beat 1 - depth
        // = 0.5), and 'depth' is how many height units still interlock (0.5: wide, feathered
        // edges, not cutouts). The top slot is treated as a FILLER — its
        // height is the inverse of its brightness — so where a thin snow cover meets rock the
        // rock's bright high points poke through it, as they do, instead of a white plate
        // winning everywhere because white is the brightest thing on the mountain.
        vec4 w = clamp(1.0 - abs(vec4(comp) - vec4(0.0, 1.0, 2.0, 3.0)), 0.0, 1.0);
        const vec3 lum = vec3(0.299, 0.587, 0.114);
        vec4 h = vec4(dot(color0.rgb, lum), dot(color1.rgb, lum), dot(color2.rgb, lum), 1.0 - dot(color3.rgb, lum)) * 0.45;
        vec4 wh = w + h;
        float ma = max(max(wh.x, wh.y), max(wh.z, wh.w)) - 0.5;
        vec4 b = max(wh - ma, 0.0) * step(0.001, w);
        outColor = (color0 * b.x + color1 * b.y + color2 * b.z + color3 * b.w) / max(b.x + b.y + b.z + b.w, 1e-4);
        // </WolfViewer>
    }
    else
    {
        float alpha1 = texture(alpha_ramp, vary_texcoord0.zw).a;
        float alpha2 = texture(alpha_ramp,vary_texcoord1.xy).a;
        float alphaFinal = texture(alpha_ramp, vary_texcoord1.zw).a;
        outColor = mix( mix(color3, color2, alpha2), mix(color1, color0, alpha1), alphaFinal );
    }
    }   // <WolfViewer 2026-10-16/> end of the stock four-texture path (wolf_layers_on == 0)

    // <WolfViewer 2026-09-10> painted roads/tracks: over the composition blend, under the
    // enhanced look's AO / snow (a road lies in its hollow and is snowed on like the ground).
    outColor.rgb = wolfTerrainPaint(outColor.rgb, vary_region_pos.xy);
    // </WolfViewer>

    float snowLineW = 0.0;
    vec3 nvn = wsSafeNormalize(vary_normal);
    vec4 wolf_spec = vec4(0.0, 0.0, 0.0, -1.0);
    float wolf_env = 0.0;
    if (wolf_terrain_look > 0.5)
    {
        // <WolfViewer> terrain look, steps 2 and 3
        outColor.rgb *= vary_ao;
        if (wolf_terrain_snow_line > 0.0)
        {
            vec2 nxy = vary_region_pos.xy + wolf_noise_offset;
            float n1 = wsTerrainNoise(nxy * 0.11);
            float steep = 1.0 - clamp(vary_up, 0.0, 1.0);
            float snowW = smoothstep(wolf_terrain_snow_line - 4.0, wolf_terrain_snow_line + 6.0,
                                     vary_region_pos.z + (n1 - 0.5) * 8.0)
                          * (1.0 - smoothstep(0.30, 0.55, steep));
            if (snowW > 0.001)
            {
                vec3 elevSnowCol;
                float elevRough, elevGlint;
                wolfSnowDetailTerrain(vary_region_pos, pos, normal_matrix, snowW, nvn, elevSnowCol, elevRough, elevGlint);
                outColor.rgb = mix(outColor.rgb, elevSnowCol, snowW);
                if (elevGlint > 0.02)
                {
                    wolf_spec = vec4(max(wolf_spec.rgb, vec3(0.22 * elevGlint * snowW)),
                                     max(wolf_spec.a, mix(0.25, 0.78, clamp(elevGlint, 0.0, 1.0))));
                }
            }
            snowLineW = snowW;
        }
    }

    // <WolfViewer 2026-09-18> snow that has settled from the weather
    float cover = wolfSnowCoverWeight(vary_region_pos, vary_up, wolf_noise_offset);
    float snowGuard = max(snowLineW, wolfBakedSnowGuard(outColor.rgb) * (1.0 - cover));
    if (cover > 0.001)
    {
        vec3 snowCol;
        float snowRough, snowGlint;
        wolfSnowDetailTerrain(vary_region_pos, pos, normal_matrix, cover, nvn, snowCol, snowRough, snowGlint);
        float eff_cover = cover;
        if (snowGlint > 0.02)
        {
            wolf_spec = vec4(max(wolf_spec.rgb, vec3(0.22 * snowGlint * cover)),
                             max(wolf_spec.a, mix(0.25, 0.78, clamp(snowGlint, 0.0, 1.0))));
        }
#ifdef WOLF_SNOW_TRACKS
        float rut = 0.0, berm = 0.0, glaze = 0.0;
        vec2 trackGrad = vec2(0.0);
        wolfSampleSnowTracks(vary_region_pos, cover, rut, berm, glaze, trackGrad);
        if (rut > 0.005 || berm > 0.005 || glaze > 0.005)
        {
            snowCol = mix(snowCol, vec3(0.48, 0.58, 0.74), clamp(rut * 0.76, 0.0, 0.80));
            snowCol = mix(snowCol, vec3(0.99, 0.995, 1.02), clamp(berm * 0.62, 0.0, 0.65));
            vec3 wolf_dn = normal_matrix * vec3(-trackGrad * 4.2, 0.0);
            nvn = wsSafeNormalize(nvn + wolf_dn * clamp((rut + berm) * 0.90, 0.0, 0.95));
            eff_cover = clamp(cover * (1.0 - rut * 0.22), 0.0, 1.0);
            if (glaze > 0.02)
            {
                wolf_spec = vec4(max(wolf_spec.rgb, vec3(0.18 * glaze)),
                                 max(wolf_spec.a, mix(-1.0, 0.68, glaze)));
                wolf_env = max(wolf_env, 0.16 * glaze);
            }
        }
#endif
        outColor.rgb = mix(outColor.rgb, snowCol, eff_cover);
    }
    // </WolfViewer>

    // <WolfViewer 2026-09-06> caustics on the sea bed
    outColor.rgb *= 1.0 + wolfCaustic(vary_region_pos);
    // </WolfViewer>

    float wetDamp = 0.0, puddleMask = 0.0;
    vec2 rippleSlope = vec2(0.0), puddleFx = vec2(0.0);
    wolfRainSurface(vary_region_pos, vary_up, vary_ao, max(cover, snowLineW), length(pos), wetDamp, puddleMask, rippleSlope, puddleFx);
    vec3 puddleN = normalize(normal_matrix * normalize(vec3(-rippleSlope, 1.0)));
    vec3 wSpec = wolf_spec.rgb;
    float wGloss = wolf_spec.a;
    wolfApplyLegacyPuddle(outColor.rgb, nvn, puddleN, pos, wetDamp, puddleMask, puddleFx, snowGuard, wSpec, wGloss, wolf_env);
    wolf_spec = vec4(wSpec, wGloss);

    outColor.a = 0.0; // yes, downstream atmospherics

    frag_data[0] = max(outColor, vec4(0));
    frag_data[1] = wolf_spec;
    frag_data[2] = encodeNormal(nvn.xyz, wolf_env, GBUFFER_FLAG_HAS_ATMOS);

#if defined(HAS_EMISSIVE)
    frag_data[3] = vec4(0);
#endif
}

