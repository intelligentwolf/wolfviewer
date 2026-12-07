/**
 * @file class1\deferred\terrainF.glsl
 *
 * $LicenseInfo:firstyear=2023&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2023, Linden Research, Inc.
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

#define TERRAIN_PBR_DETAIL_EMISSIVE 0
#define TERRAIN_PBR_DETAIL_OCCLUSION -1
#define TERRAIN_PBR_DETAIL_NORMAL -2
#define TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS -3

#define TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE 0
#define TERRAIN_PAINT_TYPE_PBR_PAINTMAP 1

#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
#define TerrainCoord vec4[3]
#elif TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 1
#define TerrainCoord vec2
#endif

#define MIX_X    1 << 3
#define MIX_Y    1 << 4
#define MIX_Z    1 << 5
#define MIX_W    1 << 6

struct TerrainMix
{
    vec4 weight;
    int type;
};

TerrainMix get_terrain_mix_weights(float alpha1, float alpha2, float alphaFinal);
TerrainMix get_terrain_usage_from_weight3(vec3 weight3);

struct PBRMix
{
    vec4 col;       // RGB color with alpha, linear space
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_OCCLUSION)
    vec3 orm;       // Occlusion, roughness, metallic
#elif (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
    vec2 rm;        // Roughness, metallic
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
    vec3 vNt;       // Unpacked normal texture sample, vector
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
    vec3 emissive;  // RGB emissive color, linear space
#endif
};

PBRMix init_pbr_mix();

PBRMix terrain_sample_and_multiply_pbr(
    TerrainCoord terrain_coord
    , TerrainCoord terrain_ddx
    , TerrainCoord terrain_ddy
    , sampler2D tex_col
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
    , sampler2D tex_orm
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
    , sampler2D tex_vNt
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
    , float transform_sign
#endif
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
    , sampler2D tex_emissive
#endif
    , vec4 factor_col
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_OCCLUSION)
    , vec3 factor_orm
#elif (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
    , vec2 factor_rm
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
    , vec3 factor_emissive
#endif
    );

PBRMix mix_pbr(PBRMix mix1, PBRMix mix2, float mix2_weight);

out vec4 frag_data[4];

#if TERRAIN_PAINT_TYPE == TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE
uniform sampler2D alpha_ramp;
#elif TERRAIN_PAINT_TYPE == TERRAIN_PAINT_TYPE_PBR_PAINTMAP
uniform sampler2D paint_map;
#endif

// https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#additional-textures
uniform sampler2D detail_0_base_color;
uniform sampler2D detail_1_base_color;
uniform sampler2D detail_2_base_color;
uniform sampler2D detail_3_base_color;
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
uniform sampler2D detail_0_normal;
uniform sampler2D detail_1_normal;
uniform sampler2D detail_2_normal;
uniform sampler2D detail_3_normal;
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
uniform sampler2D detail_0_metallic_roughness;
uniform sampler2D detail_1_metallic_roughness;
uniform sampler2D detail_2_metallic_roughness;
uniform sampler2D detail_3_metallic_roughness;
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
uniform sampler2D detail_0_emissive;
uniform sampler2D detail_1_emissive;
uniform sampler2D detail_2_emissive;
uniform sampler2D detail_3_emissive;
#endif

uniform vec4[4] baseColorFactors; // See also vertex_color in pbropaqueV.glsl
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
uniform vec4 metallicFactors;
uniform vec4 roughnessFactors;
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
uniform vec3[4] emissiveColors;
#endif
uniform vec4 minimum_alphas; // PBR alphaMode: MASK, See: mAlphaCutoff, setAlphaCutoff()

in vec3 vary_position;
in vec3 vary_region_pos;   // <WolfViewer 2026-09-06>
in vec3 vary_vertex_normal;
in float vary_ao;
uniform mat3 normal_matrix;
vec3 srgb_to_linear(vec3 col);
// <WolfViewer 2026-09-06> caustics — see terrainF.glsl for the derivation; same function.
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
// <WolfViewer 2026-09-18> SNOW ON THE GROUND (shared helper wolftk/wolfSnowCoverF.glsl)
#wolf_include "wolftk/wolfSnowCoverF.glsl"
vec3 wolfSnowCover(vec3 ground, vec3 region_pos, float up)
{
    float cover = wolfSnowCoverWeight(region_pos, up, vec2(0.0));
    return (cover > 0.0) ? mix(ground, vec3(0.92, 0.94, 0.98), cover) : ground;
}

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
uniform float wolf_terrain_look;
uniform float wolf_paint_mode[6];  // per slot (WolfTerrainPaint::SLOTS): 0 follow the stroke, 1 world grid
uniform float wolf_paint_tile[6];  // per slot: metres per repeat (world grid)
uniform float wolf_paint_offx[6];  // per slot: region origin mod tile (metres)
uniform float wolf_paint_offy[6];
vec3 wsHexHash3Paint(ivec2 p)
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
vec4 wsPaintHex(sampler2D d, vec2 uv, vec2 ddx, vec2 ddy)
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
    vec3 w = b * b * b;
    w /= max(w.x + w.y + w.z, 1e-6);

    vec2 c0 = vec2(v0.x + 0.5 * v0.y, 0.86602540 * v0.y) * INV_HEX;
    vec2 c1 = vec2(v1.x + 0.5 * v1.y, 0.86602540 * v1.y) * INV_HEX;
    vec2 c2 = vec2(v2.x + 0.5 * v2.y, 0.86602540 * v2.y) * INV_HEX;

    vec3 h0 = wsHexHash3Paint(iv0);
    vec3 h1 = wsHexHash3Paint(iv1);
    vec3 h2 = wsHexHash3Paint(iv2);

    float a0 = (h0.z - 0.5) * 6.2831853;
    float a1 = (h1.z - 0.5) * 6.2831853;
    float a2 = (h2.z - 0.5) * 6.2831853;

    float ca0 = cos(a0), sa0 = sin(a0);
    float ca1 = cos(a1), sa1 = sin(a1);
    float ca2 = cos(a2), sa2 = sin(a2);

    mat2 r0 = mat2(ca0, sa0, -sa0, ca0);
    mat2 r1 = mat2(ca1, sa1, -sa1, ca1);
    mat2 r2 = mat2(ca2, sa2, -sa2, ca2);

    vec2 uv0 = r0 * (uv - c0) + h0.xy;
    vec2 uv1 = r1 * (uv - c1) + h1.xy;
    vec2 uv2 = r2 * (uv - c2) + h2.xy;

    vec4 blended = textureGrad(d, uv0, r0 * ddx, r0 * ddy) * w.x
                 + textureGrad(d, uv1, r1 * ddx, r1 * ddy) * w.y
                 + textureGrad(d, uv2, r2 * ddx, r2 * ddy) * w.z;
    vec4 mu = textureLod(d, uv, 5.5);
    float contrast = 1.0 + 0.55 * (inversesqrt(max(dot(w, w), 0.333333)) - 1.0);
    blended.rgb = clamp(mu.rgb + (blended.rgb - mu.rgb) * contrast, 0.0, 1.0);
    return blended;
}
vec4 wolfPaintSample(int slot, vec2 uv, vec2 ddx, vec2 ddy, bool hexLook)
{
    if (hexLook)
    {
        if (slot == 0) return wsPaintHex(wolfPaintTex0, uv, ddx, ddy);
        if (slot == 1) return wsPaintHex(wolfPaintTex1, uv, ddx, ddy);
        if (slot == 2) return wsPaintHex(wolfPaintTex2, uv, ddx, ddy);
        if (slot == 3) return wsPaintHex(wolfPaintTex3, uv, ddx, ddy);
        if (slot == 4) return wsPaintHex(wolfPaintTex4, uv, ddx, ddy);
        return wsPaintHex(wolfPaintTex5, uv, ddx, ddy);
    }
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
        vec4 c = wolfPaintSample(k, world ? uvWorld : uvRoad, world ? dwx / tile : dRx, world ? dwy / tile : dRy, world && (wolf_terrain_look > 0.5));
        // The texture's own alpha is respected on top of the stroke's opacity in the weight.
        float a = pw[k] * c.a;
        acc += a * c.rgb;
        cov += a;
    }
    float n = cov > 1.0 ? 1.0 / cov : 1.0;   // half-float rounding can lift the sum a hair over 1
    return ground * (1.0 - cov * n) + acc * n;
}
// </WolfViewer>

in vec3 vary_normal;
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
in vec3 vary_tangents[4];
flat in float vary_signs[4];
#endif

// vary_texcoord* are used for terrain composition, vary_coords are used for terrain UVs
#if TERRAIN_PAINT_TYPE == TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE
in vec4 vary_texcoord0;
in vec4 vary_texcoord1;
#elif TERRAIN_PAINT_TYPE == TERRAIN_PAINT_TYPE_PBR_PAINTMAP
in vec2 vary_texcoord;
#endif
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
in vec4[10] vary_coords;
#elif TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 1
in vec4[2] vary_coords;
#endif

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

float terrain_mix(TerrainMix tm, vec4 tms4);

#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
// from mikktspace.com
vec3 mikktspace(vec3 vNt, vec3 vT, float sign)
{
    vec3 vN = vary_normal;

    vec3 vB = sign * cross(vN, vT);
    vec3 tnorm = normalize( vNt.x * vT + vNt.y * vB + vNt.z * vN );

    tnorm *= gl_FrontFacing ? 1.0 : -1.0;

    return tnorm;
}
#endif

void main()
{
    // Compute screen-space UV gradients in strict uniform control flow before mirrorClip/wolfTunnelClip/switch branches.
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
    vec4 vary_ddx[10];
    vec4 vary_ddy[10];
    for (int i = 0; i < 10; ++i)
    {
        vary_ddx[i] = dFdx(vary_coords[i]);
        vary_ddy[i] = dFdy(vary_coords[i]);
    }
#elif TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 1
    vec4 vary_ddx[2];
    vec4 vary_ddy[2];
    for (int i = 0; i < 2; ++i)
    {
        vary_ddx[i] = dFdx(vary_coords[i]);
        vary_ddy[i] = dFdy(vary_coords[i]);
    }
#endif

    // Make sure we clip the terrain if we're in a mirror.
    mirrorClip(vary_position);
    wolfTunnelClip(vary_region_pos);   // <WolfViewer 2026-10-21/>

    TerrainMix tm;
#if TERRAIN_PAINT_TYPE == TERRAIN_PAINT_TYPE_HEIGHTMAP_WITH_NOISE
    float alpha1 = texture(alpha_ramp, vary_texcoord0.zw).a;
    float alpha2 = texture(alpha_ramp,vary_texcoord1.xy).a;
    float alphaFinal = texture(alpha_ramp, vary_texcoord1.zw).a;

    tm = get_terrain_mix_weights(alpha1, alpha2, alphaFinal);
#elif TERRAIN_PAINT_TYPE == TERRAIN_PAINT_TYPE_PBR_PAINTMAP
    tm = get_terrain_usage_from_weight3(texture(paint_map, vary_texcoord).xyz);
#endif

#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_OCCLUSION)
    // RGB = Occlusion, Roughness, Metal
    // default values, see LLViewerTexture::sDefaultPBRORMImagep
    //   occlusion 1.0
    //   roughness 0.0
    //   metal     0.0
    vec3[4] orm_factors;
    orm_factors[0] = vec3(1.0, roughnessFactors.x, metallicFactors.x);
    orm_factors[1] = vec3(1.0, roughnessFactors.y, metallicFactors.y);
    orm_factors[2] = vec3(1.0, roughnessFactors.z, metallicFactors.z);
    orm_factors[3] = vec3(1.0, roughnessFactors.w, metallicFactors.w);
#elif (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
    vec2[4] rm_factors;
    rm_factors[0] = vec2(roughnessFactors.x, metallicFactors.x);
    rm_factors[1] = vec2(roughnessFactors.y, metallicFactors.y);
    rm_factors[2] = vec2(roughnessFactors.z, metallicFactors.z);
    rm_factors[3] = vec2(roughnessFactors.w, metallicFactors.w);
#endif

    PBRMix pbr_mix = init_pbr_mix();
    PBRMix mix2;
    TerrainCoord terrain_texcoord;
    TerrainCoord terrain_ddx;
    TerrainCoord terrain_ddy;
    switch (tm.type & MIX_X)
    {
    case MIX_X:
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
        terrain_texcoord[0].xy = vary_coords[0].xy;
        terrain_texcoord[0].zw = vary_coords[0].zw;
        terrain_texcoord[1].xy = vary_coords[1].xy;
        terrain_texcoord[1].zw = vary_coords[1].zw;
        terrain_texcoord[2].xy = vary_coords[2].xy;
        terrain_ddx[0].xy = vary_ddx[0].xy; terrain_ddx[0].zw = vary_ddx[0].zw;
        terrain_ddx[1].xy = vary_ddx[1].xy; terrain_ddx[1].zw = vary_ddx[1].zw;
        terrain_ddx[2].xy = vary_ddx[2].xy;
        terrain_ddy[0].xy = vary_ddy[0].xy; terrain_ddy[0].zw = vary_ddy[0].zw;
        terrain_ddy[1].xy = vary_ddy[1].xy; terrain_ddy[1].zw = vary_ddy[1].zw;
        terrain_ddy[2].xy = vary_ddy[2].xy;
#elif TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 1
        terrain_texcoord = vary_coords[0].xy;
        terrain_ddx = vary_ddx[0].xy;
        terrain_ddy = vary_ddy[0].xy;
#endif
        mix2 = terrain_sample_and_multiply_pbr(
            terrain_texcoord
            , terrain_ddx
            , terrain_ddy
            , detail_0_base_color
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
            , detail_0_metallic_roughness
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
            , detail_0_normal
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
            , vary_signs[0]
#endif
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
            , detail_0_emissive
#endif
            , baseColorFactors[0]
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_OCCLUSION)
            , orm_factors[0]
#elif (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
            , rm_factors[0]
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
            , emissiveColors[0]
#endif
        );
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
        mix2.vNt = mikktspace(mix2.vNt, vary_tangents[0], vary_signs[0]);
#endif
        pbr_mix = mix_pbr(pbr_mix, mix2, tm.weight.x);
        break;
    default:
        break;
    }
    switch (tm.type & MIX_Y)
    {
    case MIX_Y:
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
        terrain_texcoord[0].xy = vary_coords[2].zw;
        terrain_texcoord[0].zw = vary_coords[3].xy;
        terrain_texcoord[1].xy = vary_coords[3].zw;
        terrain_texcoord[1].zw = vary_coords[4].xy;
        terrain_texcoord[2].xy = vary_coords[4].zw;
        terrain_ddx[0].xy = vary_ddx[2].zw; terrain_ddx[0].zw = vary_ddx[3].xy;
        terrain_ddx[1].xy = vary_ddx[3].zw; terrain_ddx[1].zw = vary_ddx[4].xy;
        terrain_ddx[2].xy = vary_ddx[4].zw;
        terrain_ddy[0].xy = vary_ddy[2].zw; terrain_ddy[0].zw = vary_ddy[3].xy;
        terrain_ddy[1].xy = vary_ddy[3].zw; terrain_ddy[1].zw = vary_ddy[4].xy;
        terrain_ddy[2].xy = vary_ddy[4].zw;
#elif TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 1
        terrain_texcoord = vary_coords[0].zw;
        terrain_ddx = vary_ddx[0].zw;
        terrain_ddy = vary_ddy[0].zw;
#endif
        mix2 = terrain_sample_and_multiply_pbr(
            terrain_texcoord
            , terrain_ddx
            , terrain_ddy
            , detail_1_base_color
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
            , detail_1_metallic_roughness
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
            , detail_1_normal
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
            , vary_signs[1]
#endif
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
            , detail_1_emissive
#endif
            , baseColorFactors[1]
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_OCCLUSION)
            , orm_factors[1]
#elif (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
            , rm_factors[1]
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
            , emissiveColors[1]
#endif
        );
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
        mix2.vNt = mikktspace(mix2.vNt, vary_tangents[1], vary_signs[1]);
#endif
        pbr_mix = mix_pbr(pbr_mix, mix2, tm.weight.y);
        break;
    default:
        break;
    }
    switch (tm.type & MIX_Z)
    {
    case MIX_Z:
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
        terrain_texcoord[0].xy = vary_coords[5].xy;
        terrain_texcoord[0].zw = vary_coords[5].zw;
        terrain_texcoord[1].xy = vary_coords[6].xy;
        terrain_texcoord[1].zw = vary_coords[6].zw;
        terrain_texcoord[2].xy = vary_coords[7].xy;
        terrain_ddx[0].xy = vary_ddx[5].xy; terrain_ddx[0].zw = vary_ddx[5].zw;
        terrain_ddx[1].xy = vary_ddx[6].xy; terrain_ddx[1].zw = vary_ddx[6].zw;
        terrain_ddx[2].xy = vary_ddx[7].xy;
        terrain_ddy[0].xy = vary_ddy[5].xy; terrain_ddy[0].zw = vary_ddy[5].zw;
        terrain_ddy[1].xy = vary_ddy[6].xy; terrain_ddy[1].zw = vary_ddy[6].zw;
        terrain_ddy[2].xy = vary_ddy[7].xy;
#elif TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 1
        terrain_texcoord = vary_coords[1].xy;
        terrain_ddx = vary_ddx[1].xy;
        terrain_ddy = vary_ddy[1].xy;
#endif
        mix2 = terrain_sample_and_multiply_pbr(
            terrain_texcoord
            , terrain_ddx
            , terrain_ddy
            , detail_2_base_color
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
            , detail_2_metallic_roughness
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
            , detail_2_normal
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
            , vary_signs[2]
#endif
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
            , detail_2_emissive
#endif
            , baseColorFactors[2]
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_OCCLUSION)
            , orm_factors[2]
#elif (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
            , rm_factors[2]
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
            , emissiveColors[2]
#endif
        );
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
        mix2.vNt = mikktspace(mix2.vNt, vary_tangents[2], vary_signs[2]);
#endif
        pbr_mix = mix_pbr(pbr_mix, mix2, tm.weight.z);
        break;
    default:
        break;
    }
    switch (tm.type & MIX_W)
    {
    case MIX_W:
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
        terrain_texcoord[0].xy = vary_coords[7].zw;
        terrain_texcoord[0].zw = vary_coords[8].xy;
        terrain_texcoord[1].xy = vary_coords[8].zw;
        terrain_texcoord[1].zw = vary_coords[9].xy;
        terrain_texcoord[2].xy = vary_coords[9].zw;
        terrain_ddx[0].xy = vary_ddx[7].zw; terrain_ddx[0].zw = vary_ddx[8].xy;
        terrain_ddx[1].xy = vary_ddx[8].zw; terrain_ddx[1].zw = vary_ddx[9].xy;
        terrain_ddx[2].xy = vary_ddx[9].zw;
        terrain_ddy[0].xy = vary_ddy[7].zw; terrain_ddy[0].zw = vary_ddy[8].xy;
        terrain_ddy[1].xy = vary_ddy[8].zw; terrain_ddy[1].zw = vary_ddy[9].xy;
        terrain_ddy[2].xy = vary_ddy[9].zw;
#elif TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 1
        terrain_texcoord = vary_coords[1].zw;
        terrain_ddx = vary_ddx[1].zw;
        terrain_ddy = vary_ddy[1].zw;
#endif
        mix2 = terrain_sample_and_multiply_pbr(
            terrain_texcoord
            , terrain_ddx
            , terrain_ddy
            , detail_3_base_color
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
            , detail_3_metallic_roughness
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
            , detail_3_normal
#if TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT == 3
            , vary_signs[3]
#endif
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
            , detail_3_emissive
#endif
            , baseColorFactors[3]
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_OCCLUSION)
            , orm_factors[3]
#elif (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
            , rm_factors[3]
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
            , emissiveColors[3]
#endif
        );
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
        mix2.vNt = mikktspace(mix2.vNt, vary_tangents[3], vary_signs[3]);
#endif
        pbr_mix = mix_pbr(pbr_mix, mix2, tm.weight.w);
        break;
    default:
        break;
    }

    float minimum_alpha = terrain_mix(tm, minimum_alphas);
    if (pbr_mix.col.a < minimum_alpha)
    {
        discard;
    }
    float base_color_factor_alpha = terrain_mix(tm, vec4(baseColorFactors[0].z, baseColorFactors[1].z, baseColorFactors[2].z, baseColorFactors[3].z));

#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_NORMAL)
    vec3 tnorm = normalize(pbr_mix.vNt);
#else
    vec3 tnorm = vary_normal;
#endif
    tnorm *= gl_FrontFacing ? 1.0 : -1.0;


#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_EMISSIVE)
#define mix_emissive pbr_mix.emissive
#else
#define mix_emissive vec3(0)
#endif
#if (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_OCCLUSION)
#define mix_orm pbr_mix.orm
#elif (TERRAIN_PBR_DETAIL >= TERRAIN_PBR_DETAIL_METALLIC_ROUGHNESS)
#define mix_orm vec3(1.0, pbr_mix.rm)
#else
// Matte plastic potato terrain
#define mix_orm vec3(1.0, 1.0, 0.0)
#endif
    // <WolfViewer> painted roads, snow settled on terrain/roads, micro-sparkle, and rain wetness/puddles
    vec3 wolf_col = wolfTerrainPaint(pbr_mix.col.xyz, vary_region_pos.xy);
    vec3 wolf_orm = mix_orm.rgb;
    float wolf_up = clamp(normalize(vary_vertex_normal).z, 0.0, 1.0);
    float wolf_sc = wolfSnowCoverWeight(vary_region_pos, wolf_up, vec2(0.0));
    float snowGuard = wolfBakedSnowGuardLinear(wolf_col) * (1.0 - wolf_sc);
    if (wolf_sc > 0.0)
    {
        float sparkle = wolfSnowSparkle(vary_region_pos, vary_position);
        vec3 snow_lin = srgb_to_linear(vec3(0.92, 0.94, 0.98)) + vec3(sparkle * 0.45);
        float snow_rough = 0.72 - sparkle * 0.35;
#ifdef WOLF_SNOW_TRACKS
        float rut = 0.0, berm = 0.0, glaze = 0.0;
        vec2 trackGrad = vec2(0.0);
        wolfSampleSnowTracks(vary_region_pos, wolf_sc, rut, berm, glaze, trackGrad);
        if (rut > 0.005 || berm > 0.005 || glaze > 0.005)
        {
            snow_lin = mix(snow_lin, srgb_to_linear(vec3(0.73, 0.81, 0.93)), clamp(rut * 0.55, 0.0, 0.65));
            snow_lin = mix(snow_lin, srgb_to_linear(vec3(0.97, 0.98, 1.00)), clamp(berm * 0.45, 0.0, 0.50));
            snow_rough = mix(snow_rough, 0.14, clamp(glaze * 0.85, 0.0, 0.90));
            vec3 trackN = normalize(normal_matrix * normalize(vec3(-trackGrad * 2.2, 1.0)));
            tnorm = normalize(mix(tnorm, trackN, clamp((rut + berm) * 0.85 * wolf_sc, 0.0, 0.90)));
        }
#endif
        wolf_col = mix(wolf_col, snow_lin, wolf_sc);
        wolf_orm.g = mix(wolf_orm.g, snow_rough, wolf_sc);
        wolf_orm.b = mix(wolf_orm.b, 0.0, wolf_sc);
    }
    float wetDamp = 0.0, puddleMask = 0.0;
    vec2 rippleSlope = vec2(0.0), puddleFx = vec2(0.0);
    wolfRainSurface(vary_region_pos, wolf_up, vary_ao, wolf_sc, length(vary_position), wetDamp, puddleMask, rippleSlope, puddleFx);
    vec3 puddleN = normalize(normal_matrix * normalize(vec3(-rippleSlope, 1.0)));
    wolfApplyPbrPuddle(wolf_col, tnorm, puddleN, wetDamp, puddleMask, puddleFx, 1.0 - snowGuard, wolf_orm);
    frag_data[0] = max(vec4(wolf_col * (1.0 + wolfCaustic(vary_region_pos)), 0.0), vec4(0));   // Diffuse
    frag_data[1] = max(vec4(wolf_orm, base_color_factor_alpha), vec4(0));                     // PBR linear packed Occlusion, Roughness, Metal.
    frag_data[2] = encodeNormal(tnorm, 0, GBUFFER_FLAG_HAS_PBR); // normal, flags

#if defined(HAS_EMISSIVE)
    frag_data[3] = max(vec4(mix_emissive,0), vec4(0));                                                // PBR sRGB Emissive
#endif
}

