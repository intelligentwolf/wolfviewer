// <WolfViewer> #1294 High-quality procedural snow grain, micro-drift relief, and crystal glint.
// Requires #wolf_include "wolftk/wolfSnowCoverF.glsl" before this include.
// Returns sRGB snow color so both legacy deferred and linear PBR callers share one path.

float wolfSnowCrystalGlint(vec3 region_pos, vec3 view_pos, vec3 view_norm)
{
    float dist = length(view_pos);
    if (dist > 28.0) return 0.0;

    vec3 V = -view_pos / max(dist, 1e-4);
    vec3 key1 = normalize(vec3(0.32, 0.44, 0.84));
    vec3 key2 = normalize(vec3(-0.38, 0.28, 0.88));
    float glint = 0.0;
    bool is_local = wolf_obj_snow_cfg.x > 0.5;

    // Tier 1: close fine powder diamond facets (~1.85 cm grains, 0..16 m)
    if (dist < 16.0)
    {
        ivec3 cid1 = ivec3(floor(region_pos * 54.0));
        float a1 = wolfHash13I(cid1);
        if (a1 > 0.74)
        {
            float b1 = wolfHash13I(cid1 + ivec3(17, 31, 53));
            float c1 = wolfHash13I(cid1 + ivec3(71, 13, 29));
            vec3 fn1;
            if (is_local)
            {
                vec3 ln1 = normalize((b1 * 2.0 - 1.0) * wolf_obj_snow_u.xyz
                                   + (c1 * 2.0 - 1.0) * wolf_obj_snow_v.xyz
                                   + 1.55 * wolf_obj_snow_up.xyz);
                fn1 = vec3(dot(inv_modelview[0].xyz, ln1),
                           dot(inv_modelview[1].xyz, ln1),
                           dot(inv_modelview[2].xyz, ln1));
            }
            else
            {
                vec3 wn1 = normalize(vec3(b1 * 2.0 - 1.0, c1 * 2.0 - 1.0, 1.55));
                fn1 = vec3(dot(wolf_inv_view[0].xyz, wn1),
                           dot(wolf_inv_view[1].xyz, wn1),
                           dot(wolf_inv_view[2].xyz, wn1));
            }
            vec3 fnorm1 = normalize(mix(view_norm, normalize(fn1), 0.75));
            vec3 refl1 = reflect(-V, fnorm1);
            float l1 = max(dot(refl1, key1), 0.0);
            float l2 = max(dot(refl1, key2), 0.0);
            float s1 = pow(max(l1, 1e-4), 64.0) + 0.65 * pow(max(l2, 1e-4), 64.0);
            float fade1 = 1.0 - smoothstep(3.5, 16.0, dist);
            glint += s1 * fade1 * smoothstep(0.74, 0.98, a1);
        }
    }

    // Tier 2: mid-range wind-crusted crystal facets (~5.9 cm, 2..28 m)
    if (dist > 1.5 && dist < 28.0)
    {
        ivec3 cid2 = ivec3(floor(region_pos * 17.0)) + ivec3(19, 43, 7);
        float a2 = wolfHash13I(cid2);
        if (a2 > 0.82)
        {
            float b2 = wolfHash13I(cid2 + ivec3(23, 41, 11));
            float c2 = wolfHash13I(cid2 + ivec3(59, 7, 37));
            vec3 fn2;
            if (is_local)
            {
                vec3 ln2 = normalize((b2 * 2.0 - 1.0) * wolf_obj_snow_u.xyz
                                   + (c2 * 2.0 - 1.0) * wolf_obj_snow_v.xyz
                                   + 1.65 * wolf_obj_snow_up.xyz);
                fn2 = vec3(dot(inv_modelview[0].xyz, ln2),
                           dot(inv_modelview[1].xyz, ln2),
                           dot(inv_modelview[2].xyz, ln2));
            }
            else
            {
                vec3 wn2 = normalize(vec3(b2 * 2.0 - 1.0, c2 * 2.0 - 1.0, 1.65));
                fn2 = vec3(dot(wolf_inv_view[0].xyz, wn2),
                           dot(wolf_inv_view[1].xyz, wn2),
                           dot(wolf_inv_view[2].xyz, wn2));
            }
            vec3 fnorm2 = normalize(mix(view_norm, normalize(fn2), 0.65));
            vec3 refl2 = reflect(-V, fnorm2);
            float m1 = max(dot(refl2, key1), 0.0);
            float m2 = max(dot(refl2, key2), 0.0);
            float s2 = pow(max(m1, 1e-4), 44.0) + 0.55 * pow(max(m2, 1e-4), 44.0);
            float fade2 = smoothstep(1.5, 5.0, dist) * (1.0 - smoothstep(8.0, 28.0, dist));
            glint += s2 * fade2 * 0.65 * smoothstep(0.82, 0.99, a2);
        }
    }

    return clamp(glint, 0.0, 1.2);
}

float wolfSnowHeightSample(vec2 q, float w_macro, float w_mid, float w_fine)
{
    float h = 0.0;
    if (w_macro > 0.001)
    {
        vec2 qr = vec2(0.80 * q.x - 0.60 * q.y, 0.60 * q.x + 0.80 * q.y);
        h += (wolfSnowNoise(q * 0.74) - 0.5) * 0.50 * w_macro;
        h += (wolfSnowNoise(qr * 2.35 + vec2(11.3, 5.7)) - 0.5) * 0.30 * w_macro;
    }
    if (w_mid > 0.001)
    {
        h += (wolfSnowNoise(q * 8.8 + vec2(23.1, 17.9)) - 0.5) * 0.14 * w_mid;
    }
    if (w_fine > 0.001)
    {
        h += (wolfSnowNoise(q * 41.0 + vec2(7.7, 31.3)) - 0.5) * 0.06 * w_fine;
    }
    return h;
}

void wolfSnowReliefAndAlbedo(
    vec3 region_pos,
    vec3 view_pos,
    vec3 view_norm,
    float snow_cover,
    out vec3 out_snow_srgb,
    out vec2 out_world_slope,
    out float out_rough,
    out float out_glint)
{
    float dist = length(view_pos);
    float w_macro = 1.0 - smoothstep(40.0, 110.0, dist);
    float w_mid   = 1.0 - smoothstep(12.0, 36.0, dist);
    float w_fine  = 1.0 - smoothstep(3.0, 11.5, dist);

    vec2 p = region_pos.xy + region_pos.z * vec2(0.37, -0.29);
    float h0 = wolfSnowHeightSample(p, w_macro, w_mid, w_fine);

    float eps = mix(0.012, 0.08, smoothstep(3.0, 30.0, dist));
    float hx = wolfSnowHeightSample(p + vec2(eps, 0.0), w_macro, w_mid, w_fine);
    float hy = wolfSnowHeightSample(p + vec2(0.0, eps), w_macro, w_mid, w_fine);
    float sc_slope = smoothstep(0.05, 0.55, snow_cover);
    out_world_slope = clamp((vec2(hx - h0, hy - h0) / eps) * 0.16 * sc_slope, vec2(-0.34), vec2(0.34));

    float relief = clamp(h0 * 1.85 + 0.5, 0.0, 1.0);
    vec3 trough_srgb = vec3(0.845, 0.888, 0.965);
    vec3 crest_srgb  = vec3(0.962, 0.974, 0.996);

    out_glint = wolfSnowCrystalGlint(region_pos, view_pos, view_norm) * smoothstep(0.15, 0.70, snow_cover);
    out_snow_srgb = mix(trough_srgb, crest_srgb, relief) + vec3(0.96, 0.98, 1.04) * (out_glint * 0.34);
    out_rough = clamp(0.78 - relief * 0.10 - out_glint * 0.48, 0.16, 0.86);
}

void wolfSnowDetailTerrain(
    vec3 region_pos,
    vec3 view_pos,
    mat3 norm_mat,
    float snow_cover,
    inout vec3 view_norm,
    out vec3 out_snow_srgb,
    out float out_rough,
    out float out_glint)
{
    vec2 slope;
    wolfSnowReliefAndAlbedo(region_pos, view_pos, view_norm, snow_cover, out_snow_srgb, slope, out_rough, out_glint);
    vec3 dn = norm_mat * vec3(-slope, 0.0);
    view_norm = normalize(view_norm + dn * clamp(snow_cover, 0.0, 1.0));
}

void wolfSnowDetailObject(
    vec3 view_pos,
    float snow_cover,
    float blanket_smooth,
    inout vec3 view_norm,
    out vec3 out_snow_srgb,
    out vec3 out_reg_pos,
    out float out_rough,
    out float out_glint)
{
    vec3 world_reg_pos = (wolf_inv_view * vec4(view_pos, 1.0)).xyz - wolf_region_origin;
    bool is_local = wolf_obj_snow_cfg.x > 0.5;
    out_reg_pos = is_local ? wolfObjectLocalSurfPos(view_pos) : world_reg_pos;

    float up_mix = blanket_smooth * smoothstep(0.25, 0.95, snow_cover) * 0.38;
    if (up_mix > 0.001)
    {
        vec3 up_v = vec3(wolf_inv_view[0].z, wolf_inv_view[1].z, wolf_inv_view[2].z);
        float ulen = length(up_v);
        if (ulen > 1e-5)
        {
            view_norm = normalize(mix(view_norm, up_v / ulen, up_mix));
        }
    }

    vec2 slope;
    wolfSnowReliefAndAlbedo(out_reg_pos, view_pos, view_norm, snow_cover, out_snow_srgb, slope, out_rough, out_glint);
    vec3 dn_v;
    if (is_local)
    {
        vec3 dn_l = -slope.x * wolf_obj_snow_u.xyz - slope.y * wolf_obj_snow_v.xyz;
        dn_v = vec3(
            dot(inv_modelview[0].xyz, dn_l),
            dot(inv_modelview[1].xyz, dn_l),
            dot(inv_modelview[2].xyz, dn_l)
        );
    }
    else
    {
        vec3 wn = vec3(-slope, 0.0);
        dn_v = vec3(
            dot(wolf_inv_view[0].xyz, wn),
            dot(wolf_inv_view[1].xyz, wn),
            dot(wolf_inv_view[2].xyz, wn)
        );
    }
    view_norm = normalize(view_norm + dn_v * clamp(snow_cover, 0.0, 1.0));
    if (is_local) out_reg_pos = world_reg_pos;
}
