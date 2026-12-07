// <WolfViewer 2026-12-02> #1078 Cold-temp snow on terrain & non-rigged world object surfaces (OpenGL + Native Vulkan).
// Included via #wolf_include in deferred/terrainF.glsl, deferred/pbrterrainF.glsl, and non-rigged object shaders.

uniform float     wolf_snow_cover;
uniform float     wolf_rain_wetness;
uniform float     wolf_rain_intensity;
uniform float     wolf_weather_time;
uniform float     wolf_indoors;
uniform sampler2D wolfShelterMap;
uniform vec2      wolf_shelter_origin;
uniform float     wolf_shelter_size;
#ifndef WOLF_WATER_LEVEL_DEFINED
uniform float     wolf_water_level;
#define WOLF_WATER_LEVEL_DEFINED 1
#endif
uniform vec3      wolf_region_origin;
uniform mat4      wolf_inv_view;

float wolfHash12I(ivec2 p)
{
    uvec2 q = uvec2(p) * uvec2(1597334673u, 3812015801u);
    uint n = (q.x ^ q.y) * 1597334673u;
    n = (n ^ (n >> 13u)) * 1274126177u;
    n = n ^ (n >> 16u);
    return float(n) * (1.0 / 4294967296.0);
}

float wolfHash13I(ivec3 p)
{
    uvec3 q = uvec3(p) * uvec3(1597334673u, 3812015801u, 2798796415u);
    uint n = (q.x ^ q.y ^ q.z) * 1597334673u;
    n = (n ^ (n >> 13u)) * 1274126177u;
    n = n ^ (n >> 16u);
    return float(n) * (1.0 / 4294967296.0);
}

float wolfSnowNoise(vec2 p)
{
    vec2 fl = floor(p);
    ivec2 i = ivec2(fl);
    vec2 f = p - fl;
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(wolfHash12I(i), wolfHash12I(i + ivec2(1, 0)), f.x),
               mix(wolfHash12I(i + ivec2(0, 1)), wolfHash12I(i + ivec2(1, 1)), f.x), f.y);
}

vec2 wolfRainDropLayer(vec2 xy, float t, float active_prob, out float out_h, out float out_crown)
{
    vec2 fl = floor(xy);
    ivec2 i = ivec2(fl);
    vec2 f = xy - fl;
    vec2 slope = vec2(0.0);
    out_h = 0.0;
    out_crown = 0.0;
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            ivec2 cell = i + ivec2(dx, dy);
            float r1 = wolfHash12I(cell);
            float r2 = wolfHash13I(ivec3(cell, 17));
            float rate = 0.82 + 0.36 * r1;
            float uTime = t * rate + r2;
            float cycle = floor(uTime);
            int ic = int(cycle);
            float phase = uTime - cycle;

            float rAct = wolfHash13I(ivec3(cell, ic * 3 + 1));
            if (rAct > active_prob) continue;

            vec2 rPos = vec2(
                wolfHash13I(ivec3(cell, ic * 3 + 2)),
                wolfHash13I(ivec3(cell, ic * 3 + 3))
            );
            vec2 dropPos = vec2(float(dx), float(dy)) + 0.16 + 0.68 * rPos;
            vec2 d = f - dropPos;
            float r2d = dot(d, d);
            if (r2d > 0.25) continue;
            float r = sqrt(r2d);
            vec2 dir = d / max(r, 1e-4);

            // Brief initial aerated crown splash on impact
            if (phase < 0.075 && r < 0.12)
            {
                float cLife = 1.0 - phase / 0.075;
                float cDist = abs(r - 0.055 * (phase / 0.075));
                float cRing = exp(-cDist * cDist * 900.0) * cLife;
                out_crown += cRing;
                slope += dir * ((r - 0.055 * (phase / 0.075)) * 18.0 * cRing);
            }

            // Dispersive capillary wave packet expanding outward
            float rFront = 0.45 * pow(max(phase, 1e-4), 0.74);
            float df = r - rFront;
            float wake = smoothstep(0.032, -0.008, df) * exp(-max(-df, 0.0) * 14.0);
            float spread = inversesqrt(max(r, 0.035)) * 0.24;
            float damp = pow(max(1.0 - phase, 1e-4), 1.65) * smoothstep(0.0, 0.03, phase);
            float env = wake * spread * damp * smoothstep(0.006, 0.025, r);
            float theta = df * 84.0 - phase * 8.0;
            out_h += cos(theta) * env;
            slope += dir * (-sin(theta) * env);
        }
    }
    return slope;
}

float wolfSnowSparkle(vec3 region_pos, vec3 view_pos)
{
    float dist = length(view_pos);
    if (dist > 22.0) return 0.0;
    ivec2 cid = ivec2(floor(region_pos.xy * 22.0)) + ivec2(int(floor(region_pos.z * 8.0))) * ivec2(7, 11);
    float a = wolfHash12I(cid);
    if (a < 0.72) return 0.0;
    float b = wolfHash13I(ivec3(cid, 19));
    vec3 flakeN = normalize(vec3(a * 2.0 - 1.0, b * 2.0 - 1.0, 1.8));
    vec3 V = -normalize(view_pos);
    vec3 key = normalize(vec3(0.32, 0.41, 0.85));
    float spec = pow(max(dot(reflect(-V, flakeN), key), 0.0), 42.0);
    return spec * (1.0 - smoothstep(4.0, 22.0, dist)) * 0.65;
}

float wolfShelterCellOpen(vec2 texelCoord, float worldZ)
{
    vec2 rg = texture(wolfShelterMap, clamp(texelCoord, vec2(0.0), vec2(1.0))).rg;
    float raw = rg.r * 255.0 + rg.g * 65280.0;
    if (raw > 65534.5) return 1.0; // open sky
    if (raw < 0.5)     return 0.0; // not yet rayed: keep sheltered
    float roofZ = raw * 0.125 - 256.0;
    return step(roofZ - 1.35, worldZ);
}

float wolfShelterOpenAt(vec3 region_pos)
{
    vec2 suv = (region_pos.xy - wolf_shelter_origin) / max(wolf_shelter_size, 1.0);
    if (suv.x < 0.0 || suv.y < 0.0 || suv.x > 1.0 || suv.y > 1.0)
    {
        return 1.0 - smoothstep(0.25, 0.75, wolf_indoors);
    }
    const float N = 64.0;
    vec2 p = suv * N - 0.5;
    vec2 i = floor(p);
    vec2 f = p - i;
    vec2 invN = vec2(1.0 / N);
    float c00 = wolfShelterCellOpen((i + vec2(0.5, 0.5)) * invN, region_pos.z);
    float c10 = wolfShelterCellOpen((i + vec2(1.5, 0.5)) * invN, region_pos.z);
    float c01 = wolfShelterCellOpen((i + vec2(0.5, 1.5)) * invN, region_pos.z);
    float c11 = wolfShelterCellOpen((i + vec2(1.5, 1.5)) * invN, region_pos.z);
    float raw_open = mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
    return smoothstep(0.52, 0.78, raw_open);
}

float wolfSnowCoverWeight(vec3 region_pos, float world_up, vec2 noise_offset)
{
    if (wolf_snow_cover <= 0.0) return 0.0;
    float open = wolfShelterOpenAt(region_pos);
    if (open <= 0.001) return 0.0;
    float cn = wolfSnowNoise((region_pos.xy + noise_offset) * 0.23);
    float steep = 1.0 - clamp(world_up, 0.0, 1.0);
    return smoothstep(0.0, 0.6, wolf_snow_cover - cn * 0.35)
         * (1.0 - smoothstep(0.30, 0.55, steep))
         * smoothstep(wolf_water_level - 0.2, wolf_water_level + 0.4, region_pos.z)
         * open;
}

float wolfSnowCoverView(vec3 view_pos, vec3 view_norm)
{
    if (wolf_snow_cover <= 0.0) return 0.0;
    vec3 agent_pos  = (wolf_inv_view * vec4(view_pos, 1.0)).xyz;
    vec3 agent_norm = (wolf_inv_view * vec4(view_norm, 0.0)).xyz;
    float wlen = length(agent_norm);
    float world_up = (wlen > 1e-5) ? (agent_norm.z / wlen) : 0.0;
    return wolfSnowCoverWeight(agent_pos - wolf_region_origin, world_up, vec2(0.0));
}

void wolfRainSurface(vec3 region_pos, float world_up, float ao_val, float snow_cover, float view_dist,
                     out float wet_damp, out float puddle_mask, out vec2 ripple_slope, out vec2 puddle_fx)
{
    wet_damp = 0.0;
    puddle_mask = 0.0;
    ripple_slope = vec2(0.0);
    puddle_fx = vec2(0.0);
    if (wolf_rain_wetness <= 0.001) return;
    float open = wolfShelterOpenAt(region_pos);
    if (open <= 0.001) return;
    float above_water = smoothstep(wolf_water_level + 0.05, wolf_water_level + 0.35, region_pos.z);
    float snow_free = 1.0 - smoothstep(0.005, 0.06, snow_cover);
    float rain_zone = open * above_water * snow_free;
    if (rain_zone <= 0.001) return;

    float up_slope = clamp(world_up * 0.65 + 0.35, 0.25, 1.0);
    wet_damp = wolf_rain_wetness * up_slope * rain_zone;

    float flat_ok = smoothstep(0.92, 0.985, world_up);
    float fbm = wolfSnowNoise(region_pos.xy * 0.30) * 0.45
              + wolfSnowNoise(region_pos.xy * 0.82 + vec2(7.1, 13.7)) * 0.35
              + wolfSnowNoise(region_pos.xy * 1.95 + vec2(23.4, 5.9)) * 0.20;
    float hollow_bias = (1.0 - clamp(ao_val, 0.65, 1.0)) * 0.24;
    float basin = fbm + hollow_bias;
    float fill = smoothstep(0.06, 1.00, wolf_rain_wetness);
    float thresh = mix(0.75, 0.40, fill);
    puddle_mask = smoothstep(thresh - 0.03, thresh + 0.11, basin) * flat_ok * rain_zone;
    float rim_damp = smoothstep(thresh - 0.11, thresh + 0.02, basin) * flat_ok * rain_zone * 0.90;
    wet_damp = max(wet_damp, rim_damp * clamp(wolf_rain_wetness * 1.4, 0.0, 1.0));

    if (wolf_rain_intensity > 0.01 && puddle_mask > 0.03 && view_dist < 56.0)
    {
        float fade = 1.0 - smoothstep(20.0, 56.0, view_dist);
        float prob1 = clamp(0.28 + 0.62 * wolf_rain_intensity, 0.0, 0.92);
        float prob2 = clamp(0.18 + 0.56 * wolf_rain_intensity, 0.0, 0.85);
        float h1 = 0.0, c1 = 0.0, h2 = 0.0, c2 = 0.0;
        vec2 rotXY = vec2(0.8 * region_pos.x - 0.6 * region_pos.y,
                          0.6 * region_pos.x + 0.8 * region_pos.y);
        vec2 rp1 = wolfRainDropLayer(region_pos.xy * 3.5, wolf_weather_time * 1.05, prob1, h1, c1);
        vec2 rp2 = wolfRainDropLayer(rotXY * 6.1 + vec2(31.7, 19.3), wolf_weather_time * 1.32 + 0.37, prob2, h2, c2);
        vec2 rp = rp1 * 0.90 + vec2(0.8 * rp2.x + 0.6 * rp2.y, -0.6 * rp2.x + 0.8 * rp2.y) * 0.65;
        float k = (0.16 + 0.16 * wolf_rain_intensity) * puddle_mask * fade;
        ripple_slope = clamp(rp * k, vec2(-0.42), vec2(0.42));
        puddle_fx = vec2((h1 * 0.75 + h2 * 0.45) * puddle_mask * fade,
                         clamp(c1 + c2 * 0.75, 0.0, 1.0) * puddle_mask * fade);
    }
}

vec3 wolfGeoViewNormal(vec3 view_pos, vec3 fallback_n)
{
    vec3 gx = dFdx(view_pos);
    vec3 gy = dFdy(view_pos);
    vec3 gn = cross(gx, gy);
    float l2 = dot(gn, gn);
    if (l2 > 1e-12)
    {
        gn *= inversesqrt(l2);
        if (dot(gn, fallback_n) < 0.0) gn = -gn;
        return gn;
    }
    return fallback_n;
}

void wolfRainSurfaceView(vec3 view_pos, vec3 view_norm, float snow_cover,
                         out float wet_damp, out float puddle_mask, out vec3 puddle_view_n, out vec2 puddle_fx)
{
    wet_damp = 0.0;
    puddle_mask = 0.0;
    puddle_view_n = view_norm;
    puddle_fx = vec2(0.0);
    if (wolf_rain_wetness <= 0.001) return;
    vec3 geo_norm   = wolfGeoViewNormal(view_pos, view_norm);
    vec3 agent_pos  = (wolf_inv_view * vec4(view_pos, 1.0)).xyz;
    vec3 agent_norm = (wolf_inv_view * vec4(geo_norm, 0.0)).xyz;
    float wlen = length(agent_norm);
    float world_up = (wlen > 1e-5) ? (agent_norm.z / wlen) : 0.0;
    vec2 ripple_slope;
    wolfRainSurface(agent_pos - wolf_region_origin, world_up, 0.76, snow_cover, length(view_pos),
                    wet_damp, puddle_mask, ripple_slope, puddle_fx);
    if (puddle_mask > 0.01)
    {
        vec3 wn = normalize(vec3(-ripple_slope, 1.0));
        // Transform covariant world normal to view space via transpose(mat3(wolf_inv_view))
        vec3 vn = vec3(dot(wolf_inv_view[0].xyz, wn), dot(wolf_inv_view[1].xyz, wn), dot(wolf_inv_view[2].xyz, wn));
        float vlen = length(vn);
        if (vlen > 1e-5) puddle_view_n = vn / vlen;
    }
}

// Suppress puddles on already snow-painted or white ice albedo textures
float wolfBakedSnowGuard(vec3 col_srgb)
{
    float mx = max(col_srgb.r, max(col_srgb.g, col_srgb.b));
    float mn = min(col_srgb.r, min(col_srgb.g, col_srgb.b));
    float luma = dot(col_srgb, vec3(0.299, 0.587, 0.114));
    return smoothstep(0.82, 0.93, luma) * (1.0 - smoothstep(0.035, 0.08, mx - mn));
}

float wolfBakedSnowGuardLinear(vec3 col_lin)
{
    return wolfBakedSnowGuard(pow(max(col_lin, vec3(0.0)), vec3(0.4545)));
}

// Physically-based puddle & raindrop ripple response for legacy deferred G-buffer shaders
void wolfApplyLegacyPuddle(inout vec3 col, inout vec3 nvn, vec3 puddleN, vec3 view_pos,
                           float wetDamp, float puddleMask, vec2 puddleFx, float snow_guard,
                           inout vec3 spec_rgb, inout float gloss, inout float env_int)
{
    float keep = 1.0 - clamp(snow_guard, 0.0, 1.0);
    float wd = wetDamp * keep;
    float pm = puddleMask * keep;
    if (wd <= 0.001 && pm <= 0.001) return;

    float ringH = puddleFx.x * keep;
    float crown = clamp(puddleFx.y * keep, 0.0, 1.0);
    float ringCrest = smoothstep(0.02, 0.22, ringH);

    col *= mix(1.0, 0.48, clamp(wd * 0.78 + pm * 0.40, 0.0, 1.0));
    col = mix(col, col * vec3(0.76, 0.80, 0.86) + vec3(0.012, 0.016, 0.022), pm * 0.30);
    col = mix(col, vec3(0.72, 0.76, 0.82), clamp(ringCrest * 0.14 + crown * 0.32, 0.0, 0.38));

    nvn = normalize(mix(nvn, puddleN, pm));
    float ndv = clamp(dot(nvn, -normalize(view_pos)), 0.0, 1.0);
    float baseGloss = max(gloss, 0.0);
    spec_rgb = max(spec_rgb, vec3(mix(0.18 * wd, 0.96, pm)));
    if (pm > 0.004)
    {
        gloss = mix(max(baseGloss, 0.90), mix(0.985, 0.91, crown), pm);
    }
    else if (wd > 0.004)
    {
        gloss = max(baseGloss, 0.62 * wd);
    }
    float grazingEnv = pm * (0.26 + 0.30 * pow(max(1.0 - ndv, 1e-4), 2.0) + 0.12 * ringCrest) + 0.03 * wd;
    env_int = max(env_int, clamp(grazingEnv, 0.0, 0.75));
}

// Physically-based puddle & raindrop ripple response for linear PBR G-buffer shaders
void wolfApplyPbrPuddle(inout vec3 col_lin, inout vec3 tnorm, vec3 puddleN,
                        float wetDamp, float puddleMask, vec2 puddleFx, float keep,
                        inout vec3 orm)
{
    float wd = wetDamp * keep;
    float pm = puddleMask * keep;
    if (wd <= 0.001 && pm <= 0.001) return;

    float ringH = puddleFx.x * keep;
    float crown = clamp(puddleFx.y * keep, 0.0, 1.0);
    float ringCrest = smoothstep(0.02, 0.22, ringH);

    col_lin *= mix(1.0, 0.48, clamp(wd * 0.82 + pm * 0.36, 0.0, 1.0));
    col_lin = mix(col_lin, vec3(0.42, 0.46, 0.52), clamp(ringCrest * 0.12 + crown * 0.28, 0.0, 0.34));
    orm.g *= mix(1.0, 0.40, wd);
    orm.g = mix(orm.g, mix(0.020, 0.065, crown), pm);
    orm.b = mix(orm.b, 0.0, pm);
    tnorm = normalize(mix(tnorm, puddleN, pm));
}

#ifdef WOLF_SNOW_TRACKS
uniform sampler2D wolfSnowTrackMap;
uniform vec4 wolf_snow_track_rect; // (ox, oy, inv_size_m, active)

// Sample 1024x1024 snow deformation map: rut depth, displaced berm, icy runner glaze, and height gradient.
void wolfSampleSnowTracks(vec3 region_pos, float snow_cover,
                          out float rut, out float berm, out float glaze, out vec2 grad)
{
    rut = 0.0;
    berm = 0.0;
    glaze = 0.0;
    grad = vec2(0.0);
    if (snow_cover < 0.05 || wolf_snow_track_rect.w < 0.5)
    {
        return;
    }
    vec2 uv = (region_pos.xy - wolf_snow_track_rect.xy) * wolf_snow_track_rect.z;
    if (uv.x <= 0.015 || uv.y <= 0.015 || uv.x >= 0.985 || uv.y >= 0.985)
    {
        return;
    }
    vec2 fade2 = smoothstep(0.015, 0.08, uv) * (1.0 - smoothstep(0.92, 0.985, uv));
    float fade = fade2.x * fade2.y * smoothstep(0.05, 0.28, snow_cover);
    vec3 c = texture(wolfSnowTrackMap, uv).rgb;
    rut   = clamp(c.r, 0.0, 1.0) * fade;
    berm  = clamp(c.g, 0.0, 1.0) * fade;
    glaze = clamp(c.b, 0.0, 1.0) * fade;

    float texel = 1.0 / 1024.0;
    vec3 xl = texture(wolfSnowTrackMap, uv - vec2(texel, 0.0)).rgb;
    vec3 xr = texture(wolfSnowTrackMap, uv + vec2(texel, 0.0)).rgb;
    vec3 yd = texture(wolfSnowTrackMap, uv - vec2(0.0, texel)).rgb;
    vec3 yu = texture(wolfSnowTrackMap, uv + vec2(0.0, texel)).rgb;
    float hx = ((xr.g * 0.55 - xr.r) - (xl.g * 0.55 - xl.r));
    float hy = ((yu.g * 0.55 - yu.r) - (yd.g * 0.55 - yd.r));
    grad = vec2(hx, hy) * fade;
}
#endif
