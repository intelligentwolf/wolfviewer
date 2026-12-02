// <WolfViewer 2026-12-02> #1078 Cold-temp snow on terrain & non-rigged world object surfaces (OpenGL + Native Vulkan).
// Included via #wolf_include in deferred/terrainF.glsl, deferred/pbrterrainF.glsl, and non-rigged object shaders.

uniform float     wolf_snow_cover;
uniform sampler2D wolfShelterMap;
uniform vec2      wolf_shelter_origin;
uniform float     wolf_shelter_size;
#ifndef WOLF_WATER_LEVEL_DEFINED
uniform float     wolf_water_level;
#define WOLF_WATER_LEVEL_DEFINED 1
#endif
uniform vec3      wolf_region_origin;

float wolfSnowHash(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float wolfSnowNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(wolfSnowHash(i), wolfSnowHash(i + vec2(1.0, 0.0)), f.x),
               mix(wolfSnowHash(i + vec2(0.0, 1.0)), wolfSnowHash(i + vec2(1.0, 1.0)), f.x), f.y);
}

float wolfShelterCellOpen(vec2 texelCoord, float worldZ)
{
    vec2 rg = texture(wolfShelterMap, clamp(texelCoord, vec2(0.0), vec2(1.0))).rg;
    float raw = rg.r * 255.0 + rg.g * 65280.0;
    if (raw > 65534.5) return 1.0; // open sky
    if (raw < 0.5)     return 0.0; // not yet rayed: keep sheltered
    float roofZ = raw * 0.125 - 256.0;
    return step(roofZ - 0.45, worldZ);
}

float wolfShelterOpenAt(vec3 region_pos)
{
    vec2 suv = (region_pos.xy - wolf_shelter_origin) / max(wolf_shelter_size, 1.0);
    if (suv.x < 0.0 || suv.y < 0.0 || suv.x > 1.0 || suv.y > 1.0)
    {
        return 1.0;
    }
    const float N = 32.0;
    vec2 p = suv * N - 0.5;
    vec2 i = floor(p);
    vec2 f = p - i;
    vec2 invN = vec2(1.0 / N);
    float c00 = wolfShelterCellOpen((i + vec2(0.5, 0.5)) * invN, region_pos.z);
    float c10 = wolfShelterCellOpen((i + vec2(1.5, 0.5)) * invN, region_pos.z);
    float c01 = wolfShelterCellOpen((i + vec2(0.5, 1.5)) * invN, region_pos.z);
    float c11 = wolfShelterCellOpen((i + vec2(1.5, 1.5)) * invN, region_pos.z);
    return mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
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

float wolfSnowCoverView(mat4 inv_mv, vec3 view_pos, vec3 view_norm)
{
    if (wolf_snow_cover <= 0.0) return 0.0;
    vec3 agent_pos  = (inv_mv * vec4(view_pos, 1.0)).xyz;
    vec3 agent_norm = (inv_mv * vec4(view_norm, 0.0)).xyz;
    float wlen = length(agent_norm);
    float world_up = (wlen > 1e-5) ? (agent_norm.z / wlen) : 0.0;
    return wolfSnowCoverWeight(agent_pos - wolf_region_origin, world_up, vec2(0.0));
}
