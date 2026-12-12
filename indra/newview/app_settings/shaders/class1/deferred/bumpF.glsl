/**
 * @file bumpF.glsl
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

uniform float minimum_alpha;
uniform sampler2D diffuseMap;
uniform sampler2D bumpMap;

in vec3 vary_mat0;
in vec3 vary_mat1;
in vec3 vary_mat2;

in vec4 vertex_color;
in vec2 vary_texcoord0;
in vec3 vary_position;

void mirrorClip(vec3 pos);
vec4 encodeNormal(vec3 n, float env, float gbuffer_flag);

#if !defined(HAS_SKIN) && !defined(IS_HUD)
#wolf_include "wolftk/wolfSnowCoverF.glsl"
#wolf_include "deferred/wolfSnowDetailF.glsl"
#endif

void main()
{
    mirrorClip(vary_position);

    vec4 col = texture(diffuseMap, vary_texcoord0.xy);

    if(col.a < minimum_alpha)
    {
        discard;
    }
    col *= vertex_color;

    vec3 norm = texture(bumpMap, vary_texcoord0.xy).rgb * 2.0 - 1.0;

    vec3 tnorm = vec3(dot(norm,vary_mat0),
            dot(norm,vary_mat1),
            dot(norm,vary_mat2));

    vec3 nvn = normalize(tnorm);
    float wolf_env = vertex_color.a;
    vec4 wolf_spec = vec4(wolf_env);
#if !defined(HAS_SKIN) && !defined(IS_HUD)
    float wolf_sc = wolfSnowCoverView(vary_position, nvn);
    float snowGuard = wolfBakedSnowGuard(col.rgb) * (1.0 - wolf_sc);
    if (wolf_sc > 0.001)
    {
        vec3 wolf_snow_col, wolf_reg_pos;
        float wolf_snow_rough, wolf_glint;
        wolfSnowDetailObject(vary_position, wolf_sc, 1.0, nvn, wolf_snow_col, wolf_reg_pos, wolf_snow_rough, wolf_glint);
        float wolf_eff_sc = wolf_sc;
#ifdef WOLF_SNOW_TRACKS
        float wolf_rut = 0.0, wolf_berm = 0.0, wolf_glaze = 0.0;
        vec2 wolf_tgrad = vec2(0.0);
        wolfSampleSnowTracks(wolf_reg_pos, wolf_sc, wolf_rut, wolf_berm, wolf_glaze, wolf_tgrad);
        if (wolf_rut > 0.005 || wolf_berm > 0.005 || wolf_glaze > 0.005)
        {
            wolf_snow_col = mix(wolf_snow_col, vec3(0.48, 0.58, 0.74), clamp(wolf_rut * 0.76, 0.0, 0.80));
            wolf_snow_col = mix(wolf_snow_col, vec3(0.99, 0.995, 1.02), clamp(wolf_berm * 0.62, 0.0, 0.65));
            vec3 wolf_dn_w = vec3(-wolf_tgrad * 4.2, 0.0);
            vec3 wolf_dn_v = vec3(dot(wolf_inv_view[0].xyz, wolf_dn_w),
                                  dot(wolf_inv_view[1].xyz, wolf_dn_w),
                                  dot(wolf_inv_view[2].xyz, wolf_dn_w));
            nvn = normalize(nvn + wolf_dn_v * clamp((wolf_rut + wolf_berm) * 0.90 * wolf_sc, 0.0, 0.95));
            wolf_eff_sc = clamp(wolf_sc * (1.0 - wolf_rut * 0.22), 0.0, 1.0);
        }
#endif
        col.rgb = mix(col.rgb, wolf_snow_col, wolf_eff_sc);
        wolf_env *= (1.0 - wolf_sc);
        float glint_spec = 0.22 * wolf_glint * wolf_sc;
        wolf_spec = vec4(vec3(max(wolf_env, glint_spec)), max(wolf_env, (wolf_glint > 0.02) ? (0.72 * wolf_sc) : 0.0));
    }

    float wetDamp = 0.0, puddleMask = 0.0;
    vec2 puddleFx = vec2(0.0);
    vec3 puddleN = nvn;
    wolfRainSurfaceView(vary_position, nvn, wolf_sc, wetDamp, puddleMask, puddleN, puddleFx);
    vec3 wCol = col.rgb;
    vec3 wSpec = wolf_spec.rgb;
    float wGloss = wolf_spec.a;
    wolfApplyLegacyPuddle(wCol, nvn, puddleN, vary_position, wetDamp, puddleMask, puddleFx, snowGuard, wSpec, wGloss, wolf_env);
    col.rgb = wCol;
    wolf_spec = vec4(wSpec, wGloss);
#endif
    frag_data[0] = vec4(col.rgb, 0.0);
    frag_data[1] = wolf_spec; // spec
    frag_data[2] = encodeNormal(nvn, wolf_env, GBUFFER_FLAG_HAS_ATMOS);

#if defined(HAS_EMISSIVE)
    frag_data[3] = vec4(0, 0, 0, 0);
#endif
}
