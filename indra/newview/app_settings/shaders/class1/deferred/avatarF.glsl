/**
 * @file avatarF.glsl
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

uniform sampler2D diffuseMap;

uniform float minimum_alpha;
uniform mat4 inv_modelview;
uniform float wolf_avatar_snow;
uniform float wolf_avatar_wet;

in vec3 vary_normal;
in vec2 vary_texcoord0;
in vec3 vary_position;

void mirrorClip(vec3 pos);
vec4 encodeNormal(vec3 n, float env, float gbuffer_flag);

#wolf_include "wolftk/wolfNextGenSkinF.glsl"

void main()
{
    mirrorClip(vary_position);

    vec4 diff = texture(diffuseMap, vary_texcoord0.xy);

    if (diff.a < minimum_alpha)
    {
        discard;
    }

    vec3 nvn = normalize(vary_normal);
    vec3 wnorm = (inv_modelview * vec4(nvn, 0.0)).xyz;
    float wlen = length(wnorm);
    float up = (wlen > 1e-5) ? clamp(wnorm.z / wlen, 0.0, 1.0) : 0.0;
    float av_snow = clamp(wolf_avatar_snow * smoothstep(0.32, 0.78, up), 0.0, 0.72);
    float av_wet  = clamp(wolf_avatar_wet * smoothstep(0.10, 0.65, up), 0.0, 1.0) * (1.0 - av_snow);

    vec3 col = diff.rgb * mix(1.0, 0.72, av_wet);
    col = mix(col, vec3(0.92, 0.94, 0.98), av_snow);
    vec4 spec_out = (av_wet > 0.001) ? vec4(vec3(0.24 * av_wet), mix(0.0, 0.86, av_wet)) : vec4(0.0);
    float env = 0.30 * av_wet;

    float flag = GBUFFER_FLAG_HAS_ATMOS;
    wolfPrepareLegacyAvatarSkin(col, av_wet, av_snow, 0.0, true, spec_out, flag);

    frag_data[0] = vec4(col, 0.0);
    frag_data[1] = spec_out;
    frag_data[2] = encodeNormal(nvn.xyz, env, flag);

#if defined(HAS_EMISSIVE)
    frag_data[3] = vec4(0);
#endif
}

