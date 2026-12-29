/**
 * @file pbropaqueF.glsl
 *
 * $LicenseInfo:firstyear=2022&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2022, Linden Research, Inc.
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


#ifndef IS_HUD

// deferred opaque implementation

uniform sampler2D diffuseMap;  //always in sRGB space

uniform float metallicFactor;
uniform float roughnessFactor;
uniform vec3 emissiveColor;
uniform sampler2D bumpMap;
uniform sampler2D emissiveMap;
uniform sampler2D specularMap; // Packed: Occlusion, Metal, Roughness

out vec4 frag_data[4];

in vec3 vary_position;
in vec4 vertex_color;
in vec3 vary_normal;
in vec3 vary_tangent;
flat in float vary_sign;

in vec2 base_color_texcoord;
in vec2 normal_texcoord;
in vec2 metallic_roughness_texcoord;
in vec2 emissive_texcoord;

uniform float minimum_alpha; // PBR alphaMode: MASK, See: mAlphaCutoff, setAlphaCutoff()

vec3 linear_to_srgb(vec3 c);
vec3 srgb_to_linear(vec3 c);

uniform vec4 clipPlane;
uniform float clipSign;

void mirrorClip(vec3 pos);
vec4 encodeNormal(vec3 n, float env, float gbuffer_flag);

uniform mat3 normal_matrix;

#ifndef WOLF_INV_MODELVIEW_DEFINED
uniform mat4 inv_modelview;
#define WOLF_INV_MODELVIEW_DEFINED 1
#endif
#if !defined(HAS_SKIN)
#wolf_include "wolftk/wolfSnowCoverF.glsl"
#wolf_include "deferred/wolfSnowDetailF.glsl"
#wolf_include "wolftk/wolfNextGenPomF.glsl"
#else
uniform float wolf_avatar_snow;
uniform float wolf_avatar_wet;
#wolf_include "wolftk/wolfNextGenSkinF.glsl"
#endif

void main()
{
    mirrorClip(vary_position);

    vec2 wolf_pom_ofs = vec2(0.0);
    float wolf_pom_ao = 1.0;
    float sign = vary_sign;
    vec3 vN = vary_normal;
    vec3 vT = vary_tangent.xyz;
    vec3 vB = sign * cross(vN, vT);
#if !defined(HAS_SKIN)
    wolfMicroReliefPOM(bumpMap, normal_texcoord.xy, vary_position, normalize(vN), normalize(vT), normalize(vB), wolf_pom_ofs, wolf_pom_ao);
#endif
    vec2 wolf_base_uv = base_color_texcoord.xy + wolf_pom_ofs;
    vec2 wolf_norm_uv = normal_texcoord.xy + wolf_pom_ofs;
    vec2 wolf_orm_uv = metallic_roughness_texcoord.xy + wolf_pom_ofs;
    vec2 wolf_emi_uv = emissive_texcoord.xy + wolf_pom_ofs;

    vec4 basecolor = texture(diffuseMap, wolf_base_uv).rgba;
    basecolor.rgb = srgb_to_linear(basecolor.rgb);

    basecolor *= vertex_color;

    if (basecolor.a < minimum_alpha)
    {
        discard;
    }

    vec3 col = basecolor.rgb;

    // from mikktspace.com
    vec3 vNt = texture(bumpMap, wolf_norm_uv).xyz*2.0-1.0;
    vec3 tnorm = normalize( vNt.x * vT + vNt.y * vB + vNt.z * vN );

    // RGB = Occlusion, Roughness, Metal
    // default values, see LLViewerTexture::sDefaultPBRORMImagep
    //   occlusion 1.0
    //   roughness 0.0
    //   metal     0.0
    vec3 spec = texture(specularMap, wolf_orm_uv).rgb;
    spec.r *= wolf_pom_ao;

    spec.g *= roughnessFactor;
    spec.b *= metallicFactor;

    vec3 emissive = emissiveColor;
    emissive *= srgb_to_linear(texture(emissiveMap, wolf_emi_uv).rgb);

    tnorm *= gl_FrontFacing ? 1.0 : -1.0;

    float wolf_skin_a = 0.0;
#if !defined(HAS_SKIN)
    float wolf_em = clamp(max(emissive.r, max(emissive.g, emissive.b)), 0.0, 1.0);
    float wolf_sc = wolfSnowCoverView(vary_position, tnorm) * (1.0 - wolf_em);
    float snowGuard = wolfBakedSnowGuardLinear(col) * (1.0 - wolf_sc);
    if (wolf_sc > 0.001)
    {
        vec3 snow_srgb;
        vec3 wolf_reg_pos;
        float wolf_snow_rough, wolf_glint;
        wolfSnowDetailObject(vary_position, wolf_sc, 1.0, tnorm, snow_srgb, wolf_reg_pos, wolf_snow_rough, wolf_glint);
        vec3 wolf_snow_lin = srgb_to_linear(snow_srgb) + vec3(wolf_glint * 0.22);
        float wolf_eff_sc = wolf_sc;
#ifdef WOLF_SNOW_TRACKS
        float wolf_rut = 0.0, wolf_berm = 0.0, wolf_glaze = 0.0;
        vec2 wolf_tgrad = vec2(0.0);
        wolfSampleSnowTracks(wolf_reg_pos, wolf_sc, wolf_rut, wolf_berm, wolf_glaze, wolf_tgrad);
        if (wolf_rut > 0.005 || wolf_berm > 0.005 || wolf_glaze > 0.005)
        {
            wolf_snow_lin = mix(wolf_snow_lin, srgb_to_linear(vec3(0.50, 0.60, 0.76)), clamp(wolf_rut * 0.74, 0.0, 0.78));
            wolf_snow_lin = mix(wolf_snow_lin, srgb_to_linear(vec3(0.99, 0.995, 1.02)), clamp(wolf_berm * 0.62, 0.0, 0.65));
            spec.r *= mix(1.0, 1.0 - clamp(wolf_rut * 0.52, 0.0, 0.55), wolf_sc);
            wolf_snow_rough = mix(wolf_snow_rough, 0.20, clamp(wolf_glaze * 0.85, 0.0, 0.85));
            vec3 wolf_dn_w = vec3(-wolf_tgrad * 4.2, 0.0);
            vec3 wolf_dn_v = vec3(dot(wolf_inv_view[0].xyz, wolf_dn_w),
                                  dot(wolf_inv_view[1].xyz, wolf_dn_w),
                                  dot(wolf_inv_view[2].xyz, wolf_dn_w));
            tnorm = normalize(tnorm + wolf_dn_v * clamp((wolf_rut + wolf_berm) * 0.90 * wolf_sc, 0.0, 0.95));
            wolf_eff_sc = clamp(wolf_sc * (1.0 - wolf_rut * 0.22), 0.0, 1.0);
        }
#endif
        col = mix(col, wolf_snow_lin, wolf_eff_sc);
        spec.g = mix(spec.g, wolf_snow_rough, wolf_sc);
        spec.b = mix(spec.b, 0.0, wolf_sc);
    }

    float wetDamp = 0.0, puddleMask = 0.0;
    vec2 puddleFx = vec2(0.0);
    vec3 puddleN = tnorm;
    wolfRainSurfaceView(vary_position, tnorm, wolf_sc, wetDamp, puddleMask, puddleN, puddleFx);
    wolfApplyPbrPuddle(col, tnorm, puddleN, wetDamp, puddleMask, puddleFx, (1.0 - wolf_em) * (1.0 - snowGuard), spec);
#else
    float wolf_em = clamp(max(emissive.r, max(emissive.g, emissive.b)), 0.0, 1.0);
    vec3 wnorm = (inv_modelview * vec4(tnorm, 0.0)).xyz;
    float wlen = length(wnorm);
    float up = (wlen > 1e-5) ? clamp(wnorm.z / wlen, 0.0, 1.0) : 0.0;
    float av_snow = clamp(wolf_avatar_snow * smoothstep(0.32, 0.78, up), 0.0, 0.72) * (1.0 - wolf_em);
    float av_wet  = clamp(wolf_avatar_wet * smoothstep(0.10, 0.65, up), 0.0, 1.0) * (1.0 - wolf_em) * (1.0 - av_snow);
    if (av_wet > 0.001)
    {
        col *= mix(1.0, 0.56, av_wet);
        spec.g = mix(spec.g, min(spec.g * 0.40, 0.14), av_wet);
    }
    if (av_snow > 0.001)
    {
        col = mix(col, srgb_to_linear(vec3(0.92, 0.94, 0.98)), av_snow);
        spec.g = mix(spec.g, 0.85, av_snow);
        spec.b = mix(spec.b, 0.0, av_snow);
    }
    wolfPreparePbrAvatarSkin(col, spec.rgb, av_wet, av_snow, wolf_em, wolf_skin_a);
#endif

    // See: C++: addDeferredAttachments(), GLSL: softenLightF
    frag_data[0] = max(vec4(col, 0.0), vec4(0));                                                   // Diffuse
    frag_data[1] = max(vec4(spec.rgb, wolf_skin_a), vec4(0));                            // PBR linear packed Occlusion, Roughness, Metal, skin tag.
    frag_data[2] = encodeNormal(tnorm, 0, GBUFFER_FLAG_HAS_PBR); // normal, environment intensity, flags

#if defined(HAS_EMISSIVE)
    frag_data[3] = max(vec4(emissive,0), vec4(0));                                                // PBR sRGB Emissive
#endif
}

#else

// forward fullbright implementation for HUDs

uniform sampler2D diffuseMap;  //always in sRGB space

uniform vec3 emissiveColor;
uniform sampler2D emissiveMap;

out vec4 frag_color;

in vec3 vary_position;
in vec4 vertex_color;

in vec2 base_color_texcoord;
in vec2 emissive_texcoord;

uniform float minimum_alpha; // PBR alphaMode: MASK, See: mAlphaCutoff, setAlphaCutoff()

vec3 linear_to_srgb(vec3 c);
vec3 srgb_to_linear(vec3 c);

void main()
{
    vec4 basecolor = texture(diffuseMap, base_color_texcoord.xy).rgba;

    basecolor.a *= vertex_color.a;

    if (basecolor.a < minimum_alpha)
    {
        discard;
    }

    vec3 col = vertex_color.rgb * srgb_to_linear(basecolor.rgb);

    vec3 emissive = emissiveColor;
    emissive *= srgb_to_linear(texture(emissiveMap, emissive_texcoord.xy).rgb);

    col += emissive;

    // HUDs are rendered after gamma correction, output in sRGB space
    frag_color.rgb = linear_to_srgb(col);
    frag_color.a = 0.0;
}

#endif

