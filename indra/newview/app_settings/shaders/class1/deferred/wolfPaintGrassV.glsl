/**
 * @file wolfPaintGrassV.glsl
 * @brief [MESH GRASS 2026-12-10] WolfViewer: 3D painted mesh grass (wolfterraingrass.cpp),
 *        with wind/hurricane sway, snowpack weight & frost, wetness, avatar trampling, and smooth distance fade.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer — Wolf Territories Grid
 * Copyright (C) 2026 IntelligentWolf Ltd.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

// Paired with deferred/bumpF.glsl so grass writes normal-mapped PBR surface data into the G-buffer
// alongside terrain, trees, and wildlife (receiving full deferred lighting, normal mapping, waxy
// specular highlights, shadows, fog, and aerial perspective).
//
// texcoord0: UV inside the 2x2 Poly Haven photogrammetry grass/wildflower atlas.
// texcoord1: x = blade flex in metres (0 at the root),
//            y = floor(tip_pct) + phase01 (0..100 integer blade height percentage + phase turn fraction).

uniform mat3 normal_matrix;
uniform mat4 modelview_projection_matrix;
uniform mat4 modelview_matrix;

uniform vec4 wolf_grass_chunk_origin;   // xyz = chunk origin in agent space, w = unused
uniform vec4 wolf_grass_cam;            // xyz = camera origin in agent space, w = unused
uniform vec4 wolf_grass_wind;           // xy = wind vector (strength-scaled), z = time (0..60 s), w = gust freq scale
uniform vec4 wolf_grass_weather;        // x = snowCover (0..1), y = rainWetness (0..1), z = fadeStartM, w = fadeEndM
uniform vec4 wolf_grass_sun;            // xyz = sun dir in agent space (normalized), w = sun intensity 0..1
uniform vec4 wolf_grass_trample[8];     // xyz = nearby avatar foot pos in agent space, w = radius m (0 = unused)

in vec3 position;
in vec4 diffuse_color;
in vec3 normal;
in vec2 texcoord0;
in vec2 texcoord1;
in vec4 tangent;

out vec3 vary_mat0;
out vec3 vary_mat1;
out vec3 vary_mat2;
out vec4 vertex_color;
out vec2 vary_texcoord0;
out vec3 vary_position;

void main()
{
    const float TWO_PI = 6.2831853;
    float tip = clamp(floor(texcoord1.y) * 0.01, 0.0, 1.0);
    float phase = fract(texcoord1.y) * TWO_PI;
    float flex = texcoord1.x;

    vec3 pos = position.xyz;
    vec3 world_pos = pos + wolf_grass_chunk_origin.xyz;

    // Distance fade at far ring: sink smoothly into the ground over fadeStartM..fadeEndM
    float cam_dist = length(world_pos.xy - wolf_grass_cam.xy);
    float fade = smoothstep(wolf_grass_weather.z, wolf_grass_weather.w, cam_dist);

    // Wind & hurricane travelling wave + constant directional lean
    vec2 wind = wolf_grass_wind.xy;
    float wind_len = length(wind);
    vec2 wind_dir = wind_len > 0.0001 ? (wind / wind_len) : vec2(1.0, 0.0);
    vec2 across = vec2(-wind_dir.y, wind_dir.x);

    // Zero movement when flex <= 0.0005 (short manicured lawn does not wave)
    float has_sway = step(0.0005, flex);

    // Periodic over 60 s: slow, spatially coherent travelling waves so neighbouring tufts sway together
    float w0 = TWO_PI * (floor(4.0 * wolf_grass_wind.w + 0.5) / 60.0) * wolf_grass_wind.z;
    float w1 = TWO_PI * (floor(9.0 * wolf_grass_wind.w + 0.5) / 60.0) * wolf_grass_wind.z;
    float w2 = TWO_PI * (floor(17.0 * wolf_grass_wind.w + 0.5) / 60.0) * wolf_grass_wind.z;
    float macro_wave = dot(world_pos.xy, wind_dir) * 0.075 + dot(world_pos.xy, across) * 0.035;
    float macro_gust = sin(w0 + macro_wave);
    float wave = dot(world_pos.xy, wind_dir) * 0.16;
    float phase_jit = (phase - 3.14159265);
    float gust = sin(w1 + wave + phase_jit * 0.07);
    float ripple = sin(w2 + wave * 1.4 + phase_jit * 0.14);

    // Gentle coherent oscillation plus steady directional lean in stronger winds / hurricanes
    float amp = min(0.18 + wind_len * 0.35, 0.72);
    float lean = clamp(wind_len * 0.45, 0.0, 0.65);
    float combined_wave = 0.62 * macro_gust + 0.28 * gust + 0.10 * ripple;
    vec2 bend = (flex * has_sway) * (wind_dir * (lean + amp * combined_wave) + across * (amp * 0.14 * ripple));

    // Avatar trampling (up to 8 nearest avatars within draw range)
    vec2 trample_xy = vec2(0.0);
    float trample_z = 0.0;
    for (int i = 0; i < 8; ++i)
    {
        float rad = wolf_grass_trample[i].w;
        if (rad > 0.001 && flex > 0.0001)
        {
            vec2 delta = world_pos.xy - wolf_grass_trample[i].xy;
            float d = length(delta);
            if (d < rad && abs(world_pos.z - wolf_grass_trample[i].z) < 2.2)
            {
                float push = 1.0 - (d / rad);
                push = push * push;
                vec2 out_dir = d > 0.001 ? (delta / d) : vec2(1.0, 0.0);
                trample_xy += out_dir * (push * flex * 1.05);
                trample_z += push * flex * 0.65;
            }
        }
    }

    pos.xy += bend + trample_xy;
    float total_bend = length(bend);
    pos.z -= min(total_bend * 0.22, flex * 0.48);
    float fade_sink = max(flex, tip * 0.14) * 1.15 * fade;
    pos.z -= flex * (0.25 * wolf_grass_weather.x * tip) + fade_sink + trample_z;

    vary_position = (modelview_matrix * vec4(pos, 1.0)).xyz;
    gl_Position = modelview_projection_matrix * vec4(pos, 1.0);
    vec3 bent_n = normalize(normal + vec3(bend.x, bend.y, 0.0) * 0.70);
    vec3 raw_t = tangent.xyz - bent_n * dot(bent_n, tangent.xyz);
    vec3 bent_t = length(raw_t) > 0.001 ? normalize(raw_t) : tangent.xyz;
    vec3 n = normalize(normal_matrix * bent_n);
    vec3 t = normalize(normal_matrix * bent_t);
    vec3 b = cross(n, t) * tangent.w;
    vary_mat0 = vec3(t.x, b.x, n.x);
    vary_mat1 = vec3(t.y, b.y, n.y);
    vary_mat2 = vec3(t.z, b.z, n.z);
    vary_texcoord0 = texcoord0;

    vec4 col = diffuse_color;
    // Subsurface chlorophyll translucency & sunlit gust crest sheen (Ghost of Tsushima style)
    vec3 to_cam = wolf_grass_cam.xyz - world_pos;
    vec3 view_dir = to_cam / max(length(to_cam), 0.001);
    float sun_int = clamp(wolf_grass_sun.w, 0.0, 1.0);
    float back_lit = pow(clamp(dot(-view_dir, wolf_grass_sun.xyz), 0.0, 1.0), 3.0);
    float sun_wrap = clamp(dot(bent_n, wolf_grass_sun.xyz) * 0.5 + 0.5, 0.0, 1.0);
    float sss = (0.14 * sun_wrap + 0.58 * back_lit) * smoothstep(0.16, 0.96, tip) * sun_int;
    float gust_sheen = (0.5 + 0.5 * macro_gust) * 0.05 * tip * sun_int * smoothstep(0.0, 0.03, flex);
    col.rgb += col.rgb * vec3(0.95, 1.18, 0.35) * sss + col.rgb * gust_sheen;

    // Rain darkens & saturates blades slightly; snow frosts upper blade tips
    col.rgb *= mix(1.0, 0.76, clamp(wolf_grass_weather.y, 0.0, 1.0) * 0.75);
    float frost = clamp(wolf_grass_weather.x, 0.0, 1.0) * smoothstep(0.18, 0.92, tip);
    col.rgb = mix(col.rgb, vec3(0.90, 0.94, 0.99), frost * 0.85);
    // Waxy cuticle specular/glossiness in vertex_color.a (consumed by bumpF.glsl wolf_spec)
    col.a = clamp(diffuse_color.a * (0.45 + 0.55 * tip), 0.0, 0.35);
    vertex_color = col;
}
