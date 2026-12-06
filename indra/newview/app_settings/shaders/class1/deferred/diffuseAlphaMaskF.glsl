/**
 * @file diffuseAlphaMaskF.glsl
 *
 * $LicenseInfo:firstyear=2011&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2011, Linden Research, Inc.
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

in vec3 vary_position;

in vec3 vary_normal;
in vec4 vertex_color;
in vec2 vary_texcoord0;

void mirrorClip(vec3 pos);

vec4 encodeNormal(vec3 n, float env, float gbuffer_flag);

#if !defined(HAS_SKIN) && !defined(IS_HUD)
#wolf_include "wolftk/wolfSnowCoverF.glsl"
#endif

void main()
{
    mirrorClip(vary_position);

    vec4 col = texture(diffuseMap, vary_texcoord0.xy) * vertex_color;

    if (col.a < minimum_alpha)
    {
        discard;
    }

    vec3 nvn = normalize(vary_normal);
    vec4 wolf_spec = vec4(0,0,0,0);
    float wolf_env = 0.0;
#if !defined(HAS_SKIN) && !defined(IS_HUD)
    float wolf_sc = wolfSnowCoverView(vary_position, nvn);
    float snowGuard = wolfBakedSnowGuard(col.rgb) * (1.0 - wolf_sc);
    col.rgb = mix(col.rgb, vec3(0.92, 0.94, 0.98), wolf_sc);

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
    frag_data[2] = encodeNormal(nvn.xyz, wolf_env, GBUFFER_FLAG_HAS_ATMOS);

#if defined(HAS_EMISSIVE)
    frag_data[3] = vec4(0);
#endif
}

