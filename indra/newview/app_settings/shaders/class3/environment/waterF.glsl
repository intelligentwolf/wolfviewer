/**
 * @file waterF.glsl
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

// [2026-09-12] WOLF_WATER_FULL: our wind-sea cascades, boat wash and baked shore/exposure/zone
// fields are 6 extra texture units in this stage. An Apple GPU has 16 for the whole fragment
// stage and the water program already spends 13 (19 with sun shadows) before any of ours, so the
// Water Shader would not link on Macs ("No definition of calcAtmospherics" is Apple's linker
// giving up) and every Mac crashed at startup. llviewershadermgr.cpp defines WOLF_WATER_FULL
// only when the measured unit count affords it; otherwise the samplers are compiled out, their
// *Ready gates are constant 0 so every dependent branch is dead, and the water is Firestorm's.
#ifdef WOLF_WATER_FULL
uniform sampler2D wolfDepthField;
uniform sampler2D fftDisp0;
uniform sampler2D fftDisp1;
uniform sampler2D fftDeriv0;
uniform sampler2D fftDeriv1;
uniform sampler2D wakeSampler;
uniform float depthReady;
// [DRY BUILDS 2026-10-26] [OPEN SEA SHORES 2026-10-26] the clearance field's terrain blocks (waterV.glsl declares the same)
uniform sampler2D wolfClearField;
uniform vec4 wolfClearLevel[5];
uniform vec4 wolfClearMisc;
uniform float fftReady;
uniform float wakeReady;
#define WOLF_TEX_WOLF_DEPTH_FIELD(uv) texture(wolfDepthField, uv)
#define WOLF_TEX_FFT_DISP_0(uv) texture(fftDisp0, uv)
#define WOLF_TEX_FFT_DISP_1(uv) texture(fftDisp1, uv)
#define WOLF_TEX_FFT_DERIV_0(uv) texture(fftDeriv0, uv)
#define WOLF_TEX_FFT_DERIV_1(uv) texture(fftDeriv1, uv)
#define WOLF_TEX_WAKE_SAMPLER(uv) texture(wakeSampler, uv)
#else
#define WOLF_TEX_WOLF_DEPTH_FIELD(uv) vec4(0.0)
#define WOLF_TEX_FFT_DISP_0(uv) vec4(0.0)
#define WOLF_TEX_FFT_DISP_1(uv) vec4(0.0)
#define WOLF_TEX_FFT_DERIV_0(uv) vec4(0.0)
#define WOLF_TEX_FFT_DERIV_1(uv) vec4(0.0)
#define WOLF_TEX_WAKE_SAMPLER(uv) vec4(0.0)
#define depthReady 0.0
#define fftReady 0.0
#define wakeReady 0.0
#endif

// class3/environment/waterF.glsl

#define WATER_MINIMAL 1

out vec4 frag_color;

#ifdef WOLF_WATER_FULL
// [T358 SHORE HOLES 2026-10-29] The per-pixel land rule in main() no longer cuts a hole in the sea where its conservative
// terrain test only MIGHT find land: it moves the fragment's depth back to where its view ray meets the height the water
// may stand at there, and the depth test against the terrain that is actually drawn decides (see main()).
// [W89 AMD WATER 2026-10-30] gl_FragDepth is NOT redeclared here (W88 had `layout (depth_greater) out float gl_FragDepth;`).
// This unit is linked with a dozen shared fragment objects (llshadermgr.cpp attachShaderFeatures) that do not redeclare it,
// and a glslang-based linker from before glslang #3920 (4056002eb2, July 2025; linkValidate.cpp mergeModes) treats "not
// redeclared" as a contradicting depth layout: AMD's driver (ticket 382, RX 7800 XT, 26.10.1) failed the Water Shader with
// "Contradictory depth layouts", and the retries then reported a missing calcAtmospherics. A plain write is valid everywhere
// (the redeclaration is optional; glslang #3920 relaxed the rule for that reason); the cost is the GPU's early depth test on this program.
uniform mat4 projection_matrix;   // LLRender::syncMatrices uploads it to every shader that declares it (llrender.cpp)
#endif

#ifdef HAS_SUN_SHADOW
float sampleDirectionalShadow(vec3 pos, vec3 norm, vec2 pos_screen);
#endif

vec3 scaleSoftClipFragLinear(vec3 l);
void calcAtmosphericVarsLinear(vec3 inPositionEye, vec3 norm, vec3 light_dir, out vec3 sunlit, out vec3 amblit, out vec3 atten, out vec3 additive);
vec4 applyWaterFogViewLinear(vec3 pos, vec4 color);

void mirrorClip(vec3 pos);
bool wolfInDry(vec3 p);   // <WolfViewer 2026-10-28/> [WOLF SEA TUNNEL] waterFogF.glsl

// PBR interface
vec2 BRDF(float NoV, float roughness);

void calcDiffuseSpecular(vec3 baseColor, float metallic, inout vec3 diffuseColor, inout vec3 specularColor);

void pbrIbl(vec3 diffuseColor,
    vec3 specularColor,
    vec3 radiance, // radiance map sample
    vec3 irradiance, // irradiance map sample
    float ao,       // ambient occlusion factor
    float nv,       // normal dot view vector
    float perceptualRoughness,
    out vec3 diffuse,
    out vec3 specular);

void pbrPunctual(vec3 diffuseColor, vec3 specularColor,
                    float perceptualRoughness,
                    float metallic,
                    vec3 n, // normal
                    vec3 v, // surface point to camera
                    vec3 l, // surface point to light
                    out float nl,
                    out vec3 diff,
                    out vec3 spec);

vec3 pbrBaseLight(vec3 diffuseColor,
                  vec3 specularColor,
                  float metallic,
                  vec3 pos,
                  vec3 norm,
                  float perceptualRoughness,
                  vec3 light_dir,
                  vec3 sunlit,
                  float scol,
                  vec3 radiance,
                  vec3 irradiance,
                  vec3 colorEmissive,
                  float ao,
                  vec3 additive,
                  vec3 atten);

uniform sampler2D bumpMap;
uniform sampler2D bumpMap2;
uniform float     blend_factor;
#ifdef TRANSPARENT_WATER
uniform sampler2D screenTex;
uniform sampler2D depthMap;
uniform float wolfEarlyDepthReject;   // [WATER EARLY REJECT 2026-11-07] 1: depthMap is the depth test's own buffer (lldrawpoolwater.cpp)
#endif

uniform sampler2D exclusionTex;

uniform int classic_mode;
uniform vec3 lightDir;
uniform vec3 specular;
uniform float blurMultiplier;
uniform float refScale;
uniform float kd;
uniform vec3 normScale;
uniform float fresnelScale;
uniform float fresnelOffset;
// <FS:WolfViewer> Swell height, the same value the vertex stage displaced by — the foam
// below has to know how big a crest IS before it can tell one from a trough. waveDir1 is
// the region's EEP wave direction; it is uploaded to the program, so declaring it here
// simply reads the same uniform waterV.glsl does, and the shoreline sets keep the tempo
// the region asked for.
uniform float waveAmplitude;
uniform vec2 waveDir1;
// <WolfViewer 2026-09-26> the swell converges on its region's centre (waterV.glsl)
uniform vec2 wolfSwellCentre;
uniform float wolfSwellHalf;
// The same wave clock waterV.glsl runs on (LLDrawPoolWater uploads WATER_TIME once for the
// whole program), so the shoreline sets keep step with the swell geometry.
uniform float time;
// [SMOOTH SEA 2026-10-28] the accumulated phases (waterV.glsl declares and explains the same): x the swell's clock,
// y the shore breakers' phase
uniform vec4 wolfSeaClock;
// 0 for the region's own water; for a wolfwater prim surface, the depth of water the prim
// represents (its Z extent). See LLVOWater::setBoundedWaterDepth.
uniform float boundedWaterDepth;
// The EEP water fog, uploaded for every water shader by LLSettingsVOWater::applySpecial.
// Region water never needs these here because its body comes from fog applied to submerged
// geometry; a bounded surface has to colour itself.
uniform vec3  waterFogColorLinear;
uniform float wolf_phys;
uniform float wolfSeaMss;   // [WolfViewer round 11] Cox-Munk mean square slope from the wind (wolftk/seaGlint.glsl; bindSceneUniforms)
#wolf_include "wolftk/seaGlint.glsl"
// [STARFOLD 2026-11-24, polish] above a Starfold space line the water far below is the lit planet surface (wolftk/starfoldPlanet.glsl):
// it mirrored the black sky over it and read DARK. sf_space_on: WolfStarfold::spaceFade (0 below the line's 300 m edge, in a probe
// face and off Starfold: lldrawpoolwater.cpp), so the water anywhere else is exactly as it was.
#wolf_include "wolftk/starfoldPlanet.glsl"
uniform float sf_space_on;
uniform vec3  wolf_light_h;    // [WOLF ENV 2026-10-12 physical] the light on the water / pi, pre-exposed
vec3 wolfWaterBody() { return waterFogColorLinear * (wolf_phys > 0.5 ? wolf_light_h : vec3(1.0)); }
// [T424 2026-11-01] Ticket 424 (Jimmy Olsen, TROMSO at night, Transparent Water off - the Low..MidHigh presets): a white
// strip along the horizon, between the sea and the sky. The water's body with no refraction behind it is the stock water fog
// over "2 km of water" laid on white (Source: Firestorm waterF.glsl:285, applyWaterFogViewLinear(viewVec*2048.0, vec4(1.0))).
// But viewVec * 2048 is 2048 m from the EYE, and applyWaterFogViewLinear returns the colour unfogged when that point is
// still above the water plane (Source: class1/environment/waterFogF.glsl:311-314) - so every water pixel more than 2048 m
// away got the bare white, and the water fog thinned to nothing (getWaterFogViewNoClip's under-water length 2048 - d -> 0,
// L -> 0, D -> 1: waterFogF.glsl:244-277) as the surface distance d neared 2048 m. Out at sea, with the draw distance
// above 2 km, the planes' last stretch before the far clip turned into a grey-white band under the horizon (white x the
// grazing-angle mix with the reflection, waterF.glsl calculateFresnelFactors / color = mix(fb, radiance, df2.x)).
// The point now lies 2048 m along the ray BELOW the surface the pixel shows, so every pixel looks through the same 2 km of
// water that near water always did (for near water, 2048 - d was already almost 2048: unchanged to the eye). Wolf
// Territories' sea is open ocean; a real ocean seen from above has no bright band under the horizon - at grazing angles
// it mirrors the sky (Fresnel reflectance -> 1) and is never brighter than the sky above it outside the sun's or moon's glint.
vec3 wolfDeepWaterPoint(vec3 surfaceEye, vec3 viewDir) { return surfaceEye + viewDir * 2048.0; }
// [WOLF ENV TAKRAM 2026-10-12] wolftk/atmosphereLibF.glsl (llviewershadermgr.cpp wolf_tk_attach): three-geospatial's aerial
// perspective and the clouds' Beer-shadow-map transmittance at an eye-space position.
#ifdef WOLF_TK_LIB
vec3 wolfTkAerialPerspective(vec3 eyePos, vec3 radiance);
float wolfTkCloudShadow(vec3 eyePos);
// [WolfViewer 2026-10-29 ticket 349] the clouds' fog and haze in front of a surface drawn after the composite (atmosphereLibF.glsl)
vec3 wolfTkNativeFog(vec3 eyePos, vec3 radiance);
#endif
// [WOLF ENV TAKRAM 2026-10-12] The foam's light. Under the native sky the frame is pre-exposed luminance, so the
// foam (a near-white Lambert surface: 0.9-0.95 x this) is lit by the sun (/ pi, x its shadow) and the sky (/ pi)
// as they are; the stock expression's 0.08 .. 1 clamp is in EEP display units (at night it made the foam glow).
float wolfFoamLight(vec3 sunlit, vec3 amblit, float shadow)
{
    if (wolf_phys > 0.5)
    {
        float lLen = length(lightDir);
        float cosL = lLen > 1e-6 ? max(lightDir.z / lLen, 0.0) : 0.0;
        return dot(sunlit * (cosL * shadow) + amblit, vec3(0.3333));
    }
    return clamp(dot(sunlit + amblit, vec3(0.3333)), 0.08, 1.0);
}
#ifdef WOLF_WATER_FULL
// [T871 SUN BEHIND TERRAIN 2026-11-15] Ticket 871 (Jimmy Olsen): the sun behind a mountain, its glint still on the water.
// The glint was hidden by the sun shadow map alone (`shadow` below), which is absent with shadows off and lit past its far
// split (shadowUtil.glsl sampleDirectionalShadow), so nothing hid it behind a hill. wolfsunterrain.h WolfSunTerrain: BLOCKS
// (4) camera-centred terrain blocks of N (256) texels, stacked in rows of one R32F texture, each texel the highest drawn
// terrain in its own square (NO_TERRAIN, -10000, where no region is). wolfSunTerrainBlock[b] = (agent-space SW corner of
// block b's texel grid, texel metres, 0), texel 0 = not uploaded; wolfSunTerrainMisc = (ready, the highest terrain in the
// blocks, the light's disc angular radius in radians, 0). Bound by lldrawpoolwater.cpp.
uniform sampler2D wolfSunTerrain;
uniform vec4 wolfSunTerrainBlock[4];
uniform vec4 wolfSunTerrainMisc;
const float WOLF_SUN_TERRAIN_N = 256.0;      // WolfSunTerrain::N
const float WOLF_SUN_TERRAIN_NONE = -10000.0; // WolfSunTerrain::NO_TERRAIN
// The terrain height at agent-space p from the finest block whose texel centres surround it (textureLod: it is read in a
// loop of varying length, where implicit derivatives are undefined).
float wolfSunTerrainHeight(vec2 p)
{
    for (int b = 0; b < 4; ++b)
    {
        vec4 L = wolfSunTerrainBlock[b];
        if (L.z <= 0.0)
        {
            continue;
        }
        vec2 g = (p - L.xy) / L.z;   // texel i's centre at g = i + 0.5
        if (g.x >= 0.5 && g.y >= 0.5 && g.x <= WOLF_SUN_TERRAIN_N - 0.5 && g.y <= WOLF_SUN_TERRAIN_N - 0.5)
        {
            return textureLod(wolfSunTerrain, vec2(g.x / WOLF_SUN_TERRAIN_N, (float(b) * WOLF_SUN_TERRAIN_N + g.y) / (4.0 * WOLF_SUN_TERRAIN_N)), 0.0).r;
        }
    }
    return WOLF_SUN_TERRAIN_NONE;
}
// How much of the light's disc is above the terrain seen from agent-space point p toward world direction l (unit, z up):
// 1 = all of it, 0 = none. The terrain horizon is the steepest elevation of the ground along the light's azimuth, marched
// out until even the disc's lowest edge clears the highest terrain there is; the part of the disc above it is Bruneton's
// smoothstep over the disc (brunetonCommon.glsl:237-239 GetTransmittanceToSun, the sun disc against the planet's horizon),
// here against the terrain's. The march grows 10% a step from 1 m: 96 steps reach about 9 km.
float wolfSunTerrainVisibility(vec3 p, vec3 l)
{
    float h = length(l.xy);
    float rise = wolfSunTerrainMisc.y - p.z;   // the most any ground stands above p
    if (wolfSunTerrainMisc.x < 0.5 || h < 1e-5 || rise <= 0.0)
    {
        return 1.0;
    }
    float r = wolfSunTerrainMisc.z;
    float elev = atan(l.z, h);
    float top = elev + r;                       // the disc's top edge
    float topTan = top < 1.5707 ? tan(top) : 1.0e30;
    float lowest = elev - r;
    float reach = lowest > 1e-4 ? rise / tan(lowest) : 1.0e5;
    vec2 dir = l.xy / h;
    float horizonTan = -1.0e6;                  // tan of the terrain horizon's elevation so far
    float d = 1.0;
    for (int i = 0; i < 96; ++i)
    {
        if (d > reach)
        {
            break;
        }
        float z = wolfSunTerrainHeight(p.xy + dir * d);
        horizonTan = max(horizonTan, (z - p.z) / d);
        if (horizonTan >= topTan)
        {
            return 0.0;                         // the whole disc is behind the ground
        }
        d *= 1.1;
    }
    return smoothstep(-r, r, elev - atan(horizonTan));
}
#endif
// [HARBOUR STRIPES 2026-10-28] Real surf foam is broken: a wave does not break all along its crest at once, and the
// whitewater it leaves is torn into patches with dark water between them. Without that every breaker and surf crest was
// one unbroken white line, and a train of them read as regular stripes. wolfFoamPatch is 0..1 coverage from two octaves
// of value noise (hash: Dave Hoskins, "Hash without Sine", hash12) at about 11 m and 4 m, drifting slowly so the patches
// move with the water; ALU only, no texture fetch, so it is safe in non-uniform branches.
float wolfFoamHash(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float wolfFoamNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(wolfFoamHash(i), wolfFoamHash(i + vec2(1.0, 0.0)), u.x),
               mix(wolfFoamHash(i + vec2(0.0, 1.0)), wolfFoamHash(i + vec2(1.0, 1.0)), u.x), u.y);
}
float wolfFoamPatch(vec2 wp, float t)
{
    float n = 0.65 * wolfFoamNoise(wp / 11.0 + vec2(t * 0.031, t * 0.017))
            + 0.35 * wolfFoamNoise(wp / 4.3 - vec2(t * 0.047, t * 0.029) + vec2(17.0, 5.0));
    return smoothstep(0.36, 0.66, n);
}
// [HARBOUR STRIPES 2026-10-28] Where a breaker of height H (crest to trough) makes whitewater, at water depth d:
// a wave breaks once it is higher than about 0.78 of the depth (McCowan's breaker index, Bosboom & Stive, Coastal
// Dynamics 5.2.5 - waterV.glsl uses the same number for its depth limit), so the surf zone is d < H / 0.78, softened
// either side of the break point; and how much: a wave of a few centimetres spills without whitewater, one of about
// 35 cm and more breaks white (0.05 .. 0.35 m: a look choice, not a measured constant).
float wolfBreakZone(float H, float d)
{
    float hB = H / 0.78;
    return 1.0 - smoothstep(0.8 * hB, 1.3 * hB + 0.05, d);
}
float wolfBreakEnergy(float H)
{
    return smoothstep(0.05, 0.35, H);
}
// <WolfViewer 2026-10-07> the sky's ocean to the true horizon (class1/deferred/skyF.glsl wolfHorizonSea)
uniform float wolf_sea_height;   // camera metres above the sea; < 0 = off
uniform float wolf_far_clip;     // the camera's far clip, metres
uniform float waterFogDensity;
// </FS:WolfViewer>
// <WolfViewer 2026-09-06> The rest of WolfStorm's water, ported (Water.js fragment stage
// — same names, same numbers, keep in step). See waterV.glsl for what each field is.
uniform float waveFrequency;
uniform float waveSpeed;
uniform float stormChaos;
uniform vec3  eyeVec;
uniform vec2  wolfRegionOrigin;
uniform vec2  depthRegionSize;
// <WolfViewer 2026-09-27> the field window's region-space corner (waterV.glsl depthOrigin,
// wolfwaterfield.cpp fieldWindow): non-zero on regions wider than 2048 m.
uniform vec2  depthOrigin;
uniform float depthWaterLevel;
uniform float shoreWavesEnabled;
uniform vec2  fftTile;
uniform vec2  fftFade;
uniform vec2  wakeRegionSize;
uniform vec2 wakeOrigin;   // <WolfViewer 2026-10-06/> the wake field window's south-west corner, region metres
uniform float wakeStrength;
// </WolfViewer>

//bigWave is (refCoord.w, view.w);
in vec4 refCoord;
in vec4 littleWave;
in vec4 view;
in vec3 vary_position;
in vec3 vary_normal;
in vec3 vary_tangent;
in vec3 vary_light_dir;
// <FS:WolfViewer> Analytic slope and crest height of the Gerstner swell the vertex stage
// displaced. See waterV.glsl.
in vec2 vary_wave_slope;
in float vary_wave_height;
// <WolfViewer> Waterfall sheets (wolfnaturalwater.cpp, LLVOWater::setWaterfall). Per plane:
// 1 = draw this surface as falling water — normals from the bump maps racing DOWN the face
// (scrolled by world height) and a foam-white body — instead of as a still surface.
uniform float wolfWaterfall;
in vec3 vary_world_pos;
// Per-fragment falling-water amount, 0..1 — max(wolfWaterfall, slope of a stream mesh),
// interpolated from the vertex stage so a ribbon blends into and out of a fall.
in float vary_fall;
uniform float wolfStream;
// [W112 WATERFALLS 2026-11-24] waterV.glsl: how a stream mesh's falling water looks here (LLVOWater::ConformingMesh::mCascade):
// r THIN (0 = the full water, 1 = none), g WHITE (a pool's brink, the plunge foam and spray), b AERATION (the share of the
// falling film turned to white threads). 0 for everything that is not a stream mesh.
in vec3 vary_wolf_cascade;
// </WolfViewer>
// <WolfViewer 2026-09-06> from waterV.glsl: shore phase + shoal, wake foam, the swell's
// local amplitude / wavelength jitter / exposure scale.
in vec4 vShore;   // [HARBOUR STRIPES 2026-10-28/] + z breaker height (m, crest to trough), w 1 = automatic surf
in float vWake;
in vec4 vSwell;
// [HURRICANE 2026-10-30] the storm swell train (class1 waterV.glsl, README "The storm swell's length"): its amplitude here (0 = none)
// and xy its direction, z 1 = set (else the region's waveDir1), w its length (lldrawpoolwater.cpp)
in float vStormSwellAmp;
// [WILD SEA 2026-10-30] class1 waterV.glsl: x k = W env(r) (the storm's share of the sea), y U_sea m/s, zw its direction; the
// drawn amplitude's storm factor (1 with no storm). README "The wild sea".
in vec4 vStormSea;
in float vStormGain;
uniform vec4 wolfSeaStormSwell;   // [ROUND 10] x A_MAX, y V_5, z on, w L_STORM (class1 waterV.glsl)
uniform vec4 wolfSeaStormEye;     // [ROUND 10] xy the eye (agent m): the storm swell runs out from it in rings
uniform vec4 wolfSeaStormMisc;    // [ROUND 10] zw the r < 1 m bearing (sin, cos)
in vec4 vSurf;   // [SURF rev3] crest (peak only), breaking, amplitude, wash
in vec4 vary_wolf_dry;   // [DRY BUILDS 2026-10-26] waterV.glsl: displaced agent xy, swash band ceiling, normal displacement
// </WolfViewer>
// </FS:WolfViewer>

vec3 BlendNormal(vec3 bump1, vec3 bump2)
{
    vec3 n = mix(bump1, bump2, blend_factor);
    return n;
}

vec3 srgb_to_linear(vec3 col);
vec3 linear_to_srgb(vec3 col);

vec3 atmosLighting(vec3 light);
vec3 scaleSoftClip(vec3 light);
vec3 toneMapNoExposure(vec3 color);

vec3 vN, vT, vB;

vec3 transform_normal(vec3 vNt)
{
    return normalize(vNt.x * vT + vNt.y * vB + vNt.z * vN);
}

void sampleReflectionProbesWater(inout vec3 ambenv, inout vec3 glossenv,
        vec2 tc, vec3 pos, vec3 norm, float glossiness, vec3 amblit_linear);

void sampleReflectionProbes(inout vec3 ambenv, inout vec3 glossenv,
        vec2 tc, vec3 pos, vec3 norm, float glossiness, bool transparent, vec3 amblit_linear);

void sampleReflectionProbesLegacy(inout vec3 ambenv, inout vec3 glossenv, inout vec3 legacyenv,
        vec2 tc, vec3 pos, vec3 norm, float glossiness, float envIntensity, bool transparent, vec3 amblit);


vec3 getPositionWithNDC(vec3 ndc);

#if defined(WOLF_WATER_FULL) && defined(TRANSPARENT_WATER)
vec4 wolfTraceWaterSSR(vec3 pos, vec3 reflDir, vec3 upN, float maxDist)
{
    float upDot = dot(reflDir, upN);
    if (upDot < 0.005)
    {
        reflDir = normalize(reflDir + upN * (0.005 - upDot));
    }
    if (reflDir.z >= 0.92)
    {
        return vec4(0.0);
    }
    float jitter = wolfFoamHash(gl_FragCoord.xy);
    float stepLen = max(0.35, -pos.z * 0.022);
    float t = stepLen * (0.35 + 0.65 * jitter);
    float tPrev = 0.0;
    bool hit = false;
    vec2 hitUv = vec2(0.0);
    vec3 marchPos = pos;

    for (int i = 0; i < 24; ++i)
    {
        marchPos = pos + reflDir * t;
        vec4 clip = projection_matrix * vec4(marchPos, 1.0);
        if (clip.w <= 0.0)
        {
            break;
        }
        vec2 uv = (clip.xy / clip.w) * 0.5 + 0.5;
        if (uv.x <= 0.002 || uv.x >= 0.998 || uv.y <= 0.002 || uv.y >= 0.998)
        {
            break;
        }
        float dSample = textureLod(depthMap, uv, 0.0).r;
        if (dSample < 0.99995)
        {
            vec3 scenePos = getPositionWithNDC(vec3(uv * 2.0 - 1.0, dSample * 2.0 - 1.0));
            float rayZ = -marchPos.z;
            float sceneZ = -scenePos.z;
            if (rayZ >= sceneZ && (rayZ - sceneZ) < max(2.5, stepLen * 2.4 + sceneZ * 0.06) && sceneZ > -pos.z * 0.65)
            {
                float lo = tPrev;
                float hi = t;
                for (int j = 0; j < 4; ++j)
                {
                    float mid = 0.5 * (lo + hi);
                    vec3 mPos = pos + reflDir * mid;
                    vec4 mClip = projection_matrix * vec4(mPos, 1.0);
                    if (mClip.w <= 0.0)
                    {
                        break;
                    }
                    vec2 mUv = (mClip.xy / mClip.w) * 0.5 + 0.5;
                    if (mUv.x <= 0.002 || mUv.x >= 0.998 || mUv.y <= 0.002 || mUv.y >= 0.998)
                    {
                        break;
                    }
                    float mD = textureLod(depthMap, mUv, 0.0).r;
                    vec3 mScene = getPositionWithNDC(vec3(mUv * 2.0 - 1.0, mD * 2.0 - 1.0));
                    if (-mPos.z >= -mScene.z)
                    {
                        hi = mid;
                        marchPos = mPos;
                        uv = mUv;
                        dSample = mD;
                        scenePos = mScene;
                    }
                    else
                    {
                        lo = mid;
                    }
                }
                if (dSample < 0.99995
                    && abs(-marchPos.z - (-scenePos.z)) < max(1.8, stepLen * 1.6 + (-scenePos.z) * 0.04)
                    && dot(scenePos - pos, upN) > 0.04)
                {
                    hit = true;
                    hitUv = uv;
                }
                break;
            }
        }
        tPrev = t;
        stepLen *= 1.20;
        t += stepLen;
    }

    if (!hit)
    {
        return vec4(0.0);
    }
    vec3 hitCol = textureLod(screenTex, hitUv, 0.0).rgb;
#if __VERSION__ >= 330
    if (any(equal(floatBitsToUint(hitCol) & uvec3(0x7F800000u), uvec3(0x7F800000u))))
    {
        return vec4(0.0);
    }
#else
    if (any(isnan(hitCol)) || any(isinf(hitCol)))
    {
        return vec4(0.0);
    }
#endif
    hitCol = max(hitCol, vec3(0.0));
    vec2 vig = smoothstep(vec2(0.0), vec2(0.07), hitUv) * (vec2(1.0) - smoothstep(vec2(0.91), vec2(1.0), hitUv));
    float backFade = 1.0 - smoothstep(0.25, 0.85, reflDir.z);
    float distFade = 1.0 - smoothstep(maxDist * 0.65, maxDist, -pos.z);
    float conf = clamp(vig.x * vig.y * backFade * distFade * 0.85, 0.0, 0.85);
    return vec4(hitCol, conf);
}

vec4 wolfSampleScreenSky(vec3 pos, vec3 skyRefl)
{
    if (skyRefl.z > 0.88)
    {
        return vec4(0.0);
    }
    vec4 clip = projection_matrix * vec4(pos + skyRefl * 2400.0, 1.0);
    if (clip.w <= 0.0)
    {
        return vec4(0.0);
    }
    vec2 uv = (clip.xy / clip.w) * 0.5 + 0.5;
    if (uv.x <= 0.006 || uv.x >= 0.994 || uv.y <= 0.006 || uv.y >= 0.994)
    {
        return vec4(0.0);
    }
    const float r = 0.006;
    if (textureLod(depthMap, uv, 0.0).r < 0.99995
        || textureLod(depthMap, uv + vec2( r, 0.0), 0.0).r < 0.99995
        || textureLod(depthMap, uv + vec2(-r, 0.0), 0.0).r < 0.99995
        || textureLod(depthMap, uv + vec2(0.0,  r), 0.0).r < 0.99995
        || textureLod(depthMap, uv + vec2(0.0, -r), 0.0).r < 0.99995)
    {
        return vec4(0.0);
    }
    vec3 skyCol = textureLod(screenTex, uv, 0.0).rgb;
#if __VERSION__ >= 330
    if (any(equal(floatBitsToUint(skyCol) & uvec3(0x7F800000u), uvec3(0x7F800000u))))
    {
        return vec4(0.0);
    }
#else
    if (any(isnan(skyCol)) || any(isinf(skyCol)))
    {
        return vec4(0.0);
    }
#endif
    skyCol = max(skyCol, vec3(0.0));
    vec2 vig = smoothstep(vec2(0.01), vec2(0.11), uv) * (vec2(1.0) - smoothstep(vec2(0.88), vec2(0.99), uv));
    float backFade = 1.0 - smoothstep(0.20, 0.82, skyRefl.z);
    return vec4(skyCol, clamp(vig.x * vig.y * backFade * 0.92, 0.0, 0.92));
}
#endif

void generateWaveNormals(out vec3 wave1, out vec3 wave2, out vec3 wave3)
{
    // Generate all of our wave normals.
    // We layer these back and forth.

    vec2 bigwave = vec2(refCoord.w, view.w);

    vec3 wave1_a = texture(bumpMap, bigwave).xyz * 2.0 - 1.0;
    vec3 wave2_a = texture(bumpMap, littleWave.xy).xyz * 2.0 - 1.0;
    vec3 wave3_a = texture(bumpMap, littleWave.zw).xyz * 2.0 - 1.0;

    vec3 wave1_b = texture(bumpMap2, bigwave).xyz * 2.0 - 1.0;
    vec3 wave2_b = texture(bumpMap2, littleWave.xy).xyz * 2.0 - 1.0;
    vec3 wave3_b = texture(bumpMap2, littleWave.zw).xyz * 2.0 - 1.0;

    wave1 = BlendNormal(wave1_a, wave1_b);
    wave2 = BlendNormal(wave2_a, wave2_b);
    wave3 = BlendNormal(wave3_a, wave3_b);
}

void calculateFresnelFactors(out vec3 df3, out vec2 df2, vec3 viewVec, vec3 wave1, vec3 wave2, vec3 wave3, vec3 wavef)
{
    // We calculate the fresnel here.
    // We do this by getting the dot product for each sets of waves, and applying scale and offset.

    df3 = max(vec3(0), vec3(
        dot(viewVec, wave1),
        dot(viewVec, (wave2 + wave3) * 0.5),
        dot(viewVec, wave3)
    ) * fresnelScale + fresnelOffset);

    df3 *= df3;

    df2 = max(vec2(0), vec2(
        df3.x + df3.y + df3.z,
        dot(viewVec, wavef) * fresnelScale + fresnelOffset
    ));
}

// <WolfViewer 2026-09-06> Jacobian of the Gerstner swell — Tessendorf's whitecap
// criterion ("Whitecap Phenomenology for Ocean Surface Simulation"): a surface point
// x' = x + D(x) folds where J = (1 + dDx/dx)(1 + dDy/dy) - (dDx/dy)^2 drops toward 0.
// For one train x' = x + Q A d cos(f), f = k(d.p - c t): dDx/dx = -Q A k d.x^2 sin f,
// dDy/dy = -Q A k d.y^2 sin f, dDx/dy = -Q A k d.x d.y sin f. Same three trains, same
// arguments, as waterV.glsl's w1..w3. Q is normalised by (k A numWaves) there, which makes
// J independent of the HEIGHT; real breaking is not (it starts near a steepness A k of
// 0.05), so the fold fraction is scaled by the dominant train's true steepness.
// Source: wolfstorm/js/libs/Water.js swellFoldFraction / swellWhitecap.
// [SMOOTH SEA 2026-10-28] `back` = how many units of shader time ago (0 = now): the swell's clock then, at its current
// rate (sqrt(waveFrequency + 0.001) x waveSpeed, lldrawpoolwater.cpp wolfUpdateSea), so the whitecap memory follows the
// crests waterV.glsl draws. The temporal phase is waterV.glsl wolfSwellPhaseT's (no jitter in it), the spatial one keeps it.
float swellFoldFraction(vec2 p, float back)
{
    vec2 pAbs = p;   // [ROUND 10] the fragment's agent xy, for the storm swell's rings (p is moved to the region centre below)
    float clock = wolfSeaClock.x - back * sqrt(waveFrequency + 0.001) * waveSpeed;
    float baseWl = 1.0 / (waveFrequency + 0.001);
    vec2 d1 = normalize(waveDir1);
    // <WolfViewer 2026-09-26> same direction and phase origin as waterV.glsl's swell
    if (wolfSwellHalf > 0.0)
    {
        vec2 rel = p - wolfSwellCentre;
        float r = length(rel);
        if (r > 0.5)
        {
            d1 = -rel / r;
        }
        p = rel;
    }
    vec2 d2 = vec2(d1.x * 0.819 - d1.y * 0.574, d1.x * 0.574 + d1.y * 0.819);
    vec2 d3 = vec2(d1.x * 0.5 + d1.y * 0.866, -d1.x * 0.866 + d1.y * 0.5);
    float A = vSwell.x;
    float jit = vSwell.y;
    float dxx = 0.0, dyy = 0.0, dxy = 0.0;
    vec3 wl = vec3(baseWl * 2.0 * jit, baseWl * 1.5 * jit, baseWl * 1.2);
    vec3 wlT = vec3(baseWl * 2.0, baseWl * 1.5, baseWl * 1.2);   // [SMOOTH SEA 2026-10-28/] unjittered, for the temporal phase
    vec3 amp = vec3(A * 0.4, A * 0.3, A * 0.25);
    vec3 st = vec3(0.65, 0.55, 0.5);
    vec2 dirs[3] = vec2[3](d1, d2, d3);
    for (int i = 0; i < 3; ++i)
    {
        float k = 6.28318 / wl[i];
        float f = k * dot(dirs[i], p) - sqrt(9.8 * (6.28318 / wlT[i]) / (waveFrequency + 0.001)) * clock;
        float Q = st[i] / (k * amp[i] * 8.0 + 0.001);
        float sn = Q * amp[i] * k * sin(f);
        dxx -= dirs[i].x * dirs[i].x * sn;
        dyy -= dirs[i].y * dirs[i].y * sn;
        dxy -= dirs[i].x * dirs[i].y * sn;
    }
    // [HURRICANE 2026-10-30] + the storm swell train, as waterV.glsl draws it: no jitter, steepness min(0.65, 8 k a), the same
    // position and clock. Its Q A k is k a (a long, low train): it barely moves the fold - a long swell does not break
    if (vStormSwellAmp > 0.0)
    {
        // [ROUND 10] out from the eye in rings: phase k |p - c|, direction (p - c) / |p - c| (class1 waterV.glsl wS)
        vec2 relS = pAbs - wolfSeaStormEye.xy;
        float rS = length(relS);
        vec2 dS = rS > 1.0 ? relS / rS : wolfSeaStormMisc.zw;
        float aS = vStormSwellAmp;
        float k = 6.28318 / wolfSeaStormSwell.w;
        // its own phase clock (wolfSeaClock.w, lldrawpoolwater.cpp mStormSwell), `back` shader-time units ago at its own omega
        float f = k * rS - (wolfSeaClock.w - back * sqrt(9.8 * k) * waveSpeed);
        float Q = min(0.65, 8.0 * k * aS) / (k * aS * 8.0 + 0.001);
        float sn = Q * aS * k * sin(f);
        dxx -= dS.x * dS.x * sn;
        dyy -= dS.y * dS.y * sn;
        dxy -= dS.x * dS.y * sn;
    }
    float J = (1.0 + dxx) * (1.0 + dyy) - dxy * dxy;
    // Q A k summed over the trains is (0.65 + 0.55 + 0.5) / 8 = 0.2125: normalise 1 - J.
    return clamp((1.0 - J) / 0.2125, 0.0, 1.0);
}

// [T508 2026-11-04] The swell's slope that the GEOMETRY no longer carries. class1 waterV.glsl band-limits each Gerstner
// train to the water lattice (wolfLatticeRes: 1 from 6 vertices a wave, 0 at 3) and its slope with it, so the vertex
// stage's vary_wave_slope holds only the drawable share (res x slope). This puts back (1 - res) x slope of the three
// dominant trains, per pixel, where no lattice can alias it: the sea out there shades as rough as it did, it just no
// longer heaves on vertices too far apart to draw it (ticket 508, "the irish sea is wobbling like jelly"). Same
// trains, directions, phase and amplitude (vSwell.x is the unlimited height) as waterV.glsl w1..w3 / gerstnerSlope; the
// lattice rule is waterV.glsl wolfLatticeStep (llvowater.cpp wolf_graded_axis), taken here at the fragment. Not
// mirrored: the cascades (the fragment reads them at full detail already) and the short trains w4..w8 (normal maps).
uniform vec4 wolfLatticeGrade;   // as waterV.glsl: xy the camera the lattice was graded about, zw the step scale; z <= 0 none
vec2 wolfSwellSlopeLost(vec2 p)
{
    if (wolfLatticeGrade.z <= 0.0 || wolfLatticeGrade.w <= 0.0 || vSwell.x <= 0.0)
    {
        return vec2(0.0);
    }
    vec2 sv = clamp(abs(p - wolfLatticeGrade.xy) * 0.04, 2.0, 128.0) * wolfLatticeGrade.zw;
    float vstep = max(sv.x, sv.y);
    float baseWl = 1.0 / (waveFrequency + 0.001);
    float jit = vSwell.y;
    vec2 d1 = normalize(waveDir1);
    if (wolfSwellHalf > 0.0)
    {
        vec2 rel = p - wolfSwellCentre;
        float r = length(rel);
        if (r > 0.5)
        {
            d1 = -rel / r;
        }
        p = rel;
    }
    vec2 d2 = vec2(d1.x * 0.819 - d1.y * 0.574, d1.x * 0.574 + d1.y * 0.819);
    vec2 d3 = vec2(d1.x * 0.5 + d1.y * 0.866, -d1.x * 0.866 + d1.y * 0.5);
    vec2 dirs[3] = vec2[3](d1, d2, d3);
    vec3 wl = vec3(baseWl * 2.0 * jit, baseWl * 1.5 * jit, baseWl * 1.2);   // drawn (jittered) lengths
    vec3 wlT = vec3(baseWl * 2.0, baseWl * 1.5, baseWl * 1.2);              // the temporal phase's (wolfSwellPhaseT)
    vec3 amp = vec3(vSwell.x * 0.4, vSwell.x * 0.3, vSwell.x * 0.25);
    vec2 lost = vec2(0.0);
    for (int i = 0; i < 3; ++i)
    {
        float keep = smoothstep(3.0, 6.0, wl[i] / vstep);
        if (keep >= 1.0) continue;
        float k = 6.28318 / wl[i];
        float f = mod(k * dot(dirs[i], p) - sqrt(9.8 * (6.28318 / wlT[i]) / (waveFrequency + 0.001)) * wolfSeaClock.x, 6.2831853);
        lost += dirs[i] * (amp[i] * k * cos(f)) * (1.0 - keep);
    }
    return lost;
}

float swellWhitecap(vec2 p, float back)
{
    float baseWl = 1.0 / (waveFrequency + 0.001);
    float k1 = 6.28318 / (baseWl * 2.0 * vSwell.y);
    float steep = vSwell.x * 0.4 * k1;
    float gain = smoothstep(0.02, 0.06, steep);
    // Only the very tip of the crest breaks — a band in the fold fraction.
    return smoothstep(0.78, 0.97, swellFoldFraction(p, back)) * gain;
}
// </WolfViewer>

void main()
{
#ifdef WOLF_WATER_FULL
    // [WATER EARLY REJECT 2026-11-07] gl_FragDepth is written below, so the GPU cannot test depth before running this shader.
    // The depth written is never nearer than gl_FragCoord.z (wolfFragDepth starts there and is only moved back:
    // clamp(..., gl_FragCoord.z, 1.0) at the shore rule), so where the scene's depth (depthMap: this frame's copy of the very
    // depth buffer the test reads, texel for texel - lldrawpoolwater.cpp sets wolfEarlyDepthReject only then) is already
    // nearer than this fragment by more than the depth buffer's rounding (24-bit: 2 steps of 1/16777215), the LESS / LEQUAL
    // test would discard it anyway. Dropping it here changes no pixel.
    // [T643 2026-11-08] Only with TRANSPARENT_WATER: depthMap and wolfEarlyDepthReject are declared under it (above), and
    // lldrawpoolwater.cpp sets wolfEarlyDepthReject to 1 only when LLPipeline::sRenderTransparentWater, so without it this
    // test never ran anyway. W99 had it outside, so with Transparent Water off (Graphics presets Low to Mid-High,
    // featuretable.txt "RenderTransparentWater 1 0") the Water Shader would not compile and the viewer stopped at start-up.
#ifdef TRANSPARENT_WATER
    if (wolfEarlyDepthReject > 0.5 && texelFetch(depthMap, ivec2(gl_FragCoord.xy), 0).r < gl_FragCoord.z - 2.0 / 16777215.0)
    {
        discard;
    }
#endif
    float wolfFragDepth = gl_FragCoord.z;   // [T358 SHORE HOLES 2026-10-29] written as gl_FragDepth at the end of main()
#endif
    mirrorClip(vary_position);
    // <WolfViewer 2026-10-28> [WOLF SEA TUNNEL] no water surface inside an air-filled volume (a sea tunnel's mouth
    // rising out of the sea, waves over it): waterFogF.glsl wolfInDry, wolfdryvolumes.cpp
    if (wolfInDry(vary_position))
    {
        discard;
    }
    // </WolfViewer>

    vN = vary_normal;
    vT = vary_tangent;
    vB = cross(vN, vT);

    vec3 pos = vary_position.xyz;
    float linear_depth = 1 / -pos.z;

    float dist = length(pos.xyz);

    //normalize view vector
    vec3 viewVec = normalize(pos.xyz);

    // Setup our waves.

    vec3 wave1 = vec3(0, 0, 1);
    vec3 wave2 = vec3(0, 0, 1);
    vec3 wave3 = vec3(0, 0, 1);

    generateWaveNormals(wave1, wave2, wave3);

    float dmod = sqrt(dist);
    vec2 distort = (refCoord.xy/refCoord.z) * 0.5 + 0.5;

    vec3 wavef = (wave1 + wave2 * 0.4 + wave3 * 0.6) * 0.5;

    // <FS:WolfViewer> Tilt the shading normal with the swell the vertex stage actually
    // built. Without this the geometry rolls but the LIGHT does not: a surface z = h(x,y)
    // has normal proportional to (-dh/dx, -dh/dy, 1), so a displaced crest that is still
    // shaded as though it were flat catches the sun in the wrong place and reads as a
    // painted stripe rather than a wave. wavef is tangent-space here (vT = +X, vB =
    // cross(vN,vT) = +Y, vN = +Z, all from waterV.glsl), so the slope goes straight into
    // its xy with no basis change.
    //
    // The 2.5 gain is carried over from WolfStorm's water (Water.js), where it was tuned
    // against this same formula: the raw slope of a gentle swell is around 0.05, which is
    // an order of magnitude below the normal-map detail it has to compete with, and at
    // unity gain the swell simply does not register in the lighting.
    wavef.xy += -(vary_wave_slope + wolfSwellSlopeLost(vary_world_pos.xy)) * 2.5;   // [T508 2026-11-04/] + the band-limited share
    // <WolfViewer> waterfall: replace the still-water ripples with a fast downward flow.
    // u runs across the sheet, v is the world height PLUS time: a feature of the map sits
    // where z*k + time*c is constant, so as time grows its z FALLS. (With the time term
    // subtracted the foam climbed the face — "waterfalls are going up hill", 2026-09-05.)
    // Blended by vary_fall rather than switched, so a stream mesh runs level, breaks
    // into whitewater over a ledge and calms again without a seam.
    if (vary_fall > 0.005)
    {
        vec2 fuv1 = vec2((vary_world_pos.x + vary_world_pos.y) * 0.35, vary_world_pos.z * 0.6 + time * 3.0);
        vec2 fuv2 = vec2((vary_world_pos.x - vary_world_pos.y) * 0.8,  vary_world_pos.z * 1.4 + time * 4.5);
        vec3 f1 = texture(bumpMap, fuv1).xyz * 2.0 - 1.0;
        vec3 f2 = texture(bumpMap2, fuv2).xyz * 2.0 - 1.0;
        vec3 fallN = normalize(vec3((f1.xy + f2.xy * 0.5) * 1.5, 1.0));
        wavef = normalize(mix(wavef, fallN, vary_fall));
        wave1 = normalize(mix(wave1, fallN, vary_fall));
        wave2 = normalize(mix(wave2, fallN, vary_fall));
        wave3 = normalize(mix(wave3, fallN, vary_fall));
    }
    // </WolfViewer>
    // <WolfViewer 2026-09-06> The shore-reactive wave field (Water.js [SHORE 2026-08-15]):
    // the baked depth field bends the surface detail toward the beach — crest lines follow
    // iso-depth contours and travel shoreward — with the phase and shoal factor from the
    // vertex stage, the single source of truth that also lifts the breaker geometry, so
    // the foam below sits on the geometric crests. The fragment adds only a noise wobble.
    vec2 regionXY = vary_world_pos.xy - wolfRegionOrigin;
    // [DRY BUILDS 2026-10-26] [OPEN SEA SHORES 2026-10-26] THE LAND RULE, PER PIXEL (wolfwaterfield.h WolfWaterClearance).
    // Paul 2026-10-26: "water should not appear on land", refined: never over steep land or cliffs, never above a small
    // swash band. At this pixel's own (displaced) place, over terrain at or above the water level: the sea may stand at
    // most the swash band's ceiling (Rcap, waterV.glsl's Hunt run-up, <= 0.5 m, 0 off open-sea beaches) above the water
    // level, and only where the terrain itself is no higher than that; anything else is held to that ceiling by its depth
    // ([T358 SHORE HOLES 2026-10-29] below; it was discarded, which holed the sea beside every shore). The terrain is the
    // clearance field's camera-centred terrain blocks (1 m over 256 m, then 4 m over 1024 m), each texel the HIGHEST
    // terrain within a texel of it, so the bilinear read is at or above the drawn terrain: conservative, on every region
    // size. waterV.glsl holds the land at the vertices wherever a triangle is not wholly inside a block. The water level is
    // the plane's own (the undisplaced vertex height).
#ifdef WOLF_WATER_FULL
    if (wolfClearMisc.y > 0.5 && boundedWaterDepth <= 0.0 && vary_wolf_dry.w > 0.0)
    {
        float plane = vary_world_pos.z;
        for (int b = 3; b < 5; ++b)
        {
            vec4 L = wolfClearLevel[b];
            vec2 g = (vary_wolf_dry.xy - L.xy) / max(L.z, 1e-3);
            if (L.z > 0.0 && g.x >= 0.5 && g.y >= 0.5 && g.x <= 255.5 && g.y <= 255.5)
            {
                float terrain = texture(wolfClearField, vec2(g.x / 256.0, (float(b) * 256.0 + g.y) / 1280.0)).r;
                float band = clamp(vary_wolf_dry.z, 0.0, 0.5);
                if (terrain >= plane && (terrain > plane + band || vary_wolf_dry.w > band))
                {
                    // [T358 SHORE HOLES 2026-10-29] Ticket 358 (Chad Deischer, Turtle bay): a black band along the shore. The
                    // block texel holds the HIGHEST terrain within a texel of it, so this test also passes up to about two
                    // texels (2 m near the camera, 8 m past 128 m) out over the sea floor beside the shore, where the terrain
                    // is UNDER the water - and the discard there cut a hole in the sea showing the bed as the water haze pass
                    // left it (black under a black EEP water fog: Jimmy's skies carry water_fog_color 0,0,0, density 16; with
                    // Transparent Water off, nothing at all - LLPipeline::isWaterClip culls what lies wholly under the water).
                    // The rule itself is "the sea stands no higher than the water level over land (the swash band's ceiling
                    // over a low open-sea beach)". So instead of discarding, this fragment is drawn where its view ray meets
                    // that ceiling: the depth test against the terrain actually drawn then hides it wherever the terrain is at
                    // or above the ceiling - exactly the land - and keeps it over the sea floor. A fragment at or under the
                    // ceiling needs nothing: terrain above it is already in front of it.
                    // Heights along the surface normal, which is world up for the region's water (waterV.glsl surf_n):
                    // vary_wolf_dry.w = this fragment above the undisplaced plane, eye_above = the eye above this fragment.
                    float ceiling = terrain > plane + band ? 0.0 : band;
                    float over = vary_wolf_dry.w - ceiling;
                    float eye_above = -dot(normalize(vary_normal), vary_position);
                    if (over > 0.0)
                    {
                        if (eye_above <= 0.0)
                        {
                            discard;   // the eye is level with or under this crest: its ray never comes down to the ceiling
                        }
                        // the ray from the eye (the eye-space origin) through this fragment reaches the ceiling at
                        // t = (eye_above + over) / eye_above > 1, i.e. always further away
                        vec4 ceil_clip = projection_matrix * vec4(vary_position * (1.0 + over / eye_above), 1.0);
                        wolfFragDepth = clamp(ceil_clip.z / ceil_clip.w * 0.5 + 0.5, gl_FragCoord.z, 1.0);
                    }
                }
                break;
            }
        }
    }
#endif
    float shoal = 0.0;
    float shoreCrest = 0.0;
    float shoreCos = 0.0;
    vec2 shoreDir = vec2(0.0);
    float shoreGain = clamp(waveAmplitude * 6.67, 0.25, 1.6);
    float fieldDepth = 1e6;
    if (depthReady > 0.5 && boundedWaterDepth <= 0.0)
    {
        // <WolfViewer 2026-09-27> minus the window origin, as waterV.glsl does. Without it a
        // region wider than 2048 m read its camera window's land at the wrong place: a white
        // zero-depth silhouette of the coast out at sea, jumping each time the window
        // recentred (Cape Cod, 3072 m). Water.js fragment same.
        vec2 sduv = (regionXY - depthOrigin) / depthRegionSize;
        if (sduv.x >= 0.0 && sduv.x <= 1.0 && sduv.y >= 0.0 && sduv.y <= 1.0)
        {
            vec4 dtex = WOLF_TEX_WOLF_DEPTH_FIELD( sduv);
            fieldDepth = max(depthWaterLevel - dtex.r, 0.0);
            if (shoreWavesEnabled > 0.5)
            {
                float conf = length(dtex.gb);
                if (conf > 0.02)
                {
                    shoreDir = dtex.gb / conf;
                    shoal = vShore.y;
                    if (shoal > 0.01)
                    {
                        float phase = vShore.x + (wave3.x + wave3.y) * (0.45 + stormChaos * 0.4);
                        float crest = sin(phase);
                        shoreCos = cos(phase);
                        shoreCrest = smoothstep(0.30, 0.95, crest) * shoal;
                    }
                }
            }
        }
    }

    // Tilt with the wind-sea cascades' slopes (Water.js FFT block): the normals persist
    // to 2.5x the displacement fade — at range the eye reads the lighting of the chop,
    // not its height — and the derivative textures are mipmapped so far water averages
    // toward flat. The cascades' accumulated whitecap channel is picked up here too.
    float fftFoam = 0.0;
    bool cascades = fftReady > 0.5 && boundedWaterDepth <= 0.0 && wolfStream <= 0.0 && wolfWaterfall <= 0.0;
    if (cascades)
    {
        float fdist = length(eyeVec.xy - vary_world_pos.xy);
        float n0f = 1.0 - smoothstep(fftFade.x, fftFade.x * 2.5, fdist);
        float n1f = 1.0 - smoothstep(fftFade.y, fftFade.y * 2.5, fdist);
        vec2 uv0 = vary_world_pos.xy / fftTile.x;
        vec2 uv1 = vary_world_pos.xy / fftTile.y;
        vec4 dv0 = WOLF_TEX_FFT_DERIV_0( uv0);
        vec4 dv1 = WOLF_TEX_FFT_DERIV_1( uv1);
        float chopActive = smoothstep(0.0005, 0.005, waveAmplitude);
        float gain0 = max(vSwell.z, 0.35 * smoothstep(0.02, 0.15, vSwell.z)) * chopActive;
        float gain1 = max(vSwell.z, 0.70 * smoothstep(0.01, 0.14, vSwell.z)) * chopActive;
        wavef.xy += -(dv0.xy * n0f * gain0 + dv1.xy * n1f * gain1) * 2.5;
        float fm0 = WOLF_TEX_FFT_DISP_0( uv0).a * n0f;
        float fm1 = WOLF_TEX_FFT_DISP_1( uv1).a * n1f;
        fftFoam = max(fm0, fm1 * 0.6) * vSwell.z * chopActive;
    }

    // Re-aim the surface detail toward the beach in shallow water: an extra detail tap
    // scrolled along -shoreDir plus a rhythmic crest tilt, so each passing wave catches
    // the sun like a real approaching swell. The tap is UNCONDITIONAL (a mipmapped
    // sample inside a non-uniform branch has undefined derivatives); in deep water the
    // mix weight is simply 0.
    vec2 shoreUV = vary_world_pos.xy * 0.22 - shoreDir * time * 0.45;
    vec3 waveShore = texture(bumpMap, shoreUV).xyz * 2.0 - 1.0;
    wavef = mix(wavef, waveShore, shoal * 0.5);
    wavef.xy += shoreDir * shoreCos * shoal * min(0.4 * shoreGain, 0.55);

    // Tilt with the wake's own slope (Water.js [WAKE 2026-08-21]) so the wash catches sun
    // and reflection instead of reading as a flat white smear.
    if (wakeReady > 0.5 && wakeStrength > 0.0)
    {
        vec2 wkuv = (regionXY - wakeOrigin) / wakeRegionSize;   // <WolfViewer 2026-10-06/> the field window
        if (wkuv.x >= 0.0 && wkuv.x <= 1.0 && wkuv.y >= 0.0 && wkuv.y <= 1.0)
        {
            float wkTexel = 1.0 / 512.0;
            vec4 tL = WOLF_TEX_WAKE_SAMPLER( wkuv - vec2(wkTexel, 0.0));
            vec4 tR = WOLF_TEX_WAKE_SAMPLER( wkuv + vec2(wkTexel, 0.0));
            vec4 tD = WOLF_TEX_WAKE_SAMPLER( wkuv - vec2(0.0, wkTexel));
            vec4 tU = WOLF_TEX_WAKE_SAMPLER( wkuv + vec2(0.0, wkTexel));
            float cL = tL.g - tL.b, cR = tR.g - tR.b;
            float cD = tD.g - tD.b, cU = tU.g - tU.b;
            wavef.xy += vec2(cL - cR, cD - cU) * 28.0 * wakeStrength;
        }
    }
    // </WolfViewer>
    // </FS:WolfViewer>

    vec3 df3 = vec3(0);
    vec2 df2 = vec2(0);

    vec3 sunlit;
    vec3 amblit;
    vec3 additive;
    vec3 atten;
    calcAtmosphericVarsLinear(pos.xyz, wavef, vary_light_dir, sunlit, amblit, additive, atten);

    calculateFresnelFactors(df3, df2, normalize(view.xyz), wave1, wave2, wave3, wavef);
    // [W112 WATERFALLS 2026-11-24] calculateFresnelFactors dots the AGENT-space view (view.xyz, waterV.glsl oEyeVec) with
    // TANGENT-space normals and the EEP's fresnelScale / fresnelOffset - an ocean model that holds only for a level surface.
    // On a fall the vertical part of the view is small, the factor sat at its offset floor (about three quarters
    // reflection) and the sheet hid the rock behind it (ticket 1039's opaque falls); on a shallow stream seen from above it
    // also reflected far more than a few centimetres of water do, and with Low's reflection probes off what it reflects is
    // black (a black channel). A stream mesh's normals are its real geometry everywhere, so its reflectance is Schlick's
    // (Schlick 1994, "An Inexpensive BRDF Model for Physically-based Rendering", Computer Graphics Forum 13(3)) on the real
    // surface normal: F = F0 + (1 - F0)(1 - cos theta)^5, F0 = ((n - 1)/(n + 1))^2 = 0.02 for water (n = 1.33).
    if (wolfStream > 0.0)
    {
        float cosT = clamp(abs(dot(viewVec, transform_normal(wavef))), 0.0, 1.0);
        df2.x = 0.02 + 0.98 * pow(1.0 - cosT, 5.0);
    }

    vec3 waver = wavef*3;

    vec3 up = transform_normal(vec3(0,0,1));
    float vdu = -dot(viewVec, up)*2;

    vec3 wave_ibl = wavef * normScale;
    wave_ibl.z *= 2.0;
    wave_ibl = transform_normal(normalize(wave_ibl));

    vec3 norm = transform_normal(normalize(wavef));

    vdu = clamp(vdu, 0, 1);
    //wavef.z *= max(vdu*vdu*vdu, 0.1);

    wavef = normalize(wavef);

    //wavef = vec3(0, 0, 1);
    wavef = transform_normal(wavef);

    float dist2 = dist;
    dist = max(dist, 5.0);

    //figure out distortion vector (ripply)
    vec2 distort2 = distort + waver.xy * refScale / max(dmod, 1.0) * 2;
    // [W112 WATERFALLS 2026-11-24] A falling film is a centimetre or two thick, and refraction shifts what is behind a
    // slab of water by about its thickness (at most d tan(theta_i - theta_t)), so the ground behind a fall is not displaced
    // visibly: with the fall's steep normal maps the stock offset scattered the screen copy into grain round every fall.
    if (wolfStream > 0.0)
    {
        distort2 = mix(distort2, distort, vary_fall);
    }

    distort2 = clamp(distort2, vec2(0), vec2(0.999));

    float shadow = 1.0f;

    float water_mask = texture(exclusionTex, distort).r;

#ifdef HAS_SUN_SHADOW
    shadow = sampleDirectionalShadow(pos.xyz, norm.xyz, distort);
#endif
#ifdef WOLF_WATER_FULL
    // [T871 SUN BEHIND TERRAIN 2026-11-15] the ground between this point and the light, at any distance and with shadows
    // off (wolfSunTerrainVisibility above). The shadow map sees the same hills where it reaches, so the two are the same
    // light's visibility: the smaller is kept, not the product, which would darken the shadow map's soft edge twice. The
    // point is the displaced surface: vary_wolf_dry.xy (agent space, waterV.glsl wave_pos) at the undisplaced plane
    // (vary_world_pos.z) + the displacement along the surface normal (vary_wolf_dry.w).
    vec3 lDirSafe = dot(lightDir, lightDir) > 1e-12 ? normalize(lightDir) : vec3(0.0, 0.0, 1.0);
    shadow = min(shadow, wolfSunTerrainVisibility(vec3(vary_wolf_dry.xy, vary_world_pos.z + vary_wolf_dry.w), lDirSafe));
#endif
#ifdef WOLF_TK_LIB
    // [WOLF ENV TAKRAM 2026-10-12] decision D2: the clouds' shadow on the sun's glint - an adaptation of three-geospatial
    // aerialPerspectiveEffect.frag:116-118 (sunIrradiance *= sunTransmittance) to LL's water lighting
    if (wolf_phys > 0.5) shadow *= wolfTkCloudShadow(pos.xyz);
#endif

    vec3 sunlit_linear = sunlit;
    float fade = 1;
    // <FS:WolfViewer> How deep the water is at this fragment, in metres along the view ray.
    // Set from the refraction depth buffer inside the TRANSPARENT_WATER block below, which
    // already unprojects it for the shoreline fade; left effectively infinite when there is
    // no depth to read (opaque water), which switches the shoreline foam off rather than
    // making it up.
    float wolf_water_depth = 1e6;
    // </FS:WolfViewer>
    bool wolf_behind_sky = false;   // <WolfViewer 2026-10-07/> nothing under this water but the sky
    vec3 wolfSeaBehind = vec3(0.0);   // [WOLF ENV TAKRAM 2026-10-12] the dome's sea behind this pixel (see below)
#ifdef TRANSPARENT_WATER
    float depth = texture(depthMap, distort).r;

    vec3 refPos = getPositionWithNDC(vec3(distort*2.0-vec2(1.0), depth*2.0-1.0));

    // Calculate some distance fade in the water to better assist with refraction blending and reducing the refraction texture's "disconnect".
#ifdef SHORELINE_FADE
    fade = max(0,min(1, (pos.z - refPos.z) / 10));
#else
    fade = 1;
#endif
    fade *= water_mask;
    distort2 = mix(distort, distort2, min(1, fade * 10));
    depth = texture(depthMap, distort2).r;

    refPos = getPositionWithNDC(vec3(distort2 * 2.0 - vec2(1.0), depth * 2.0 - 1.0));

    // <WolfViewer 2026-09-26> the bottom the foam depth is measured to (see below)
    vec3 wolfBottom = refPos;
    if (pos.z < refPos.z - 0.05)
    {
        distort2 = distort;
        // <WolfViewer 2026-09-26> The wave-distorted sample landed on something IN FRONT of
        // the water — an avatar, a wall rising out of it. Stock falls back to the undistorted
        // coordinate for the colour but kept refPos, and the depth below then came out
        // negative, clamped to 0: "zero-depth" water, i.e. full shoreline foam, flickering
        // white round every silhouette as the waves moved the distortion (Paul 09-26: "a
        // white flash around my avatar when the waves come in and buildings"). Measure the
        // foam depth at the fragment's own pixel instead, where nothing can be in front.
        wolfBottom = getPositionWithNDC(vec3(distort * 2.0 - vec2(1.0), texture(depthMap, distort).r * 2.0 - 1.0));
    }

    // <FS:WolfViewer> refPos is the geometry seen THROUGH the water, unprojected from the
    // refraction pass's depth buffer; pos is the water surface. Both are eye-space, so the
    // difference is how much water the view ray crosses before it hits the bottom. That is
    // a true depth — it reads the actual seabed, riverbed or pool floor, including prims —
    // and it costs nothing, because the two positions are already computed above for the
    // refraction blend.
    // <WolfViewer 2026-09-26> A bottom still in front of the surface is not a bottom: count
    // the water as deep (no foam) rather than as zero-depth (all foam).
    wolf_water_depth = (pos.z < wolfBottom.z - 0.05) ? 1e6 : max(0.0, pos.z - wolfBottom.z);
    // </FS:WolfViewer>

    vec4 fb = texture(screenTex, distort2);

    // <WolfViewer 2026-10-07> OPEN SEA. Paul: "it should draw sea as default?" Out past the regions
    // (the open sea, gaps between regions) the water has nothing under it: the refraction depth is
    // the clear value, as hazeF.glsl tests for the sky, so the screen behind it was the SKY and the
    // sea showed the sky through it - grey at night, white by day, around every region seen from the
    // air. Deep water instead: the same water fog the opaque path uses (below), over 2 km of it.
    // Not for a bounded pool or a waterfall, which have their own bodies further down.
    // With the horizon sea on (Wolf Territories) the sky behind already IS the sea - the sky's ocean
    // to the true horizon - so it is left as it is, and the planes fade into it at the far clip (below).
    wolf_behind_sky = texture(depthMap, distort2).r >= 1.0 && boundedWaterDepth <= 0.0 && vary_fall <= 0.005;
    if (wolf_behind_sky && wolf_sea_height < 0.0)
    {
        fb = applyWaterFogViewLinear(wolfDeepWaterPoint(pos.xyz, viewVec), vec4(1.0));   // [T424] 2 km below the surface, not from the eye
    }
    // [WOLF ENV TAKRAM 2026-10-12] Under the native sky the dome's sea (wolftk/skyF.glsl, three-geospatial's ground branch
    // with a water surface) already carries its own reflection and aerial perspective. Seen THROUGH this water it was
    // reflected twice and fogged by a second model, and the planes' far-clip blend into it showed as a seam. So the
    // water body (wolfWaterBody: the same fog colour x the same light / pi as the dome's sea body) is what lies under
    // open water here, and the dome's sea is kept only for the blend at the far clip (below).
    wolfSeaBehind = fb.rgb;
    if (wolf_phys > 0.5 && wolf_behind_sky && wolf_sea_height >= 0.0)
    {
        fb.rgb = wolfWaterBody();
    }
    if (wolf_phys > 0.5 && boundedWaterDepth <= 0.0 && vary_fall <= 0.005 && wolfStream <= 0.0)
    {
        float fogShare = wolf_behind_sky ? 1.0 : clamp(1.0 - exp(-wolf_water_depth * max(waterFogDensity, 0.0) * 0.18), 0.0, 1.0);
        fb.rgb *= mix(1.0, mix(0.58, 1.0, clamp(shadow, 0.0, 1.0)), fogShare);
    }
    // </WolfViewer>

#else
    // Source: stock Firestorm waterF.glsl:285 fb = applyWaterFogViewLinear(viewVec*2048.0, vec4(1.0)) - see wolfDeepWaterPoint
    vec4 fb = applyWaterFogViewLinear(wolfDeepWaterPoint(pos.xyz, viewVec), vec4(1.0));   // [T424] Jimmy Olsen's white horizon strip
    // [W112 WATERFALLS 2026-11-24] Ticket 1039 (Intel UHD 630, Transparent Water off): a stream or a fall is a few centimetres
    // of water over the ground, not 2 km of it - with the deep water fog behind it every fall was an opaque sheet ("a white
    // wall"). A stream mesh is BLENDED over what is already drawn instead (lldrawpoolwater.cpp pushWaterPlanes): nothing is
    // behind it here (fb = 0), its colour accumulates premultiplied and wolfBehind (below) is how much of the ground shows
    // through - the same composite the Transparent Water path makes in this shader with the refraction copy as fb.
    if (wolfStream > 0.0)
    {
        fb = vec4(0.0);
    }

    if (water_mask < 1)
        discard;
#endif

    float metallic = 1.0;
    float perceptualRoughness = blurMultiplier;
    float gloss      = 1 - perceptualRoughness;
    // lldrawpoolwater.cpp doubles blurMultiplier; preserve sharp cloud/sky features in cubemap probes
    float probeGloss = clamp(1.0 - perceptualRoughness * 0.45, 0.74, 0.98);

    vec3  irradiance = vec3(0);
    vec3  radiance  = vec3(0);
    vec3 legacyenv = vec3(0);

    // TODO: Make this an option.
#ifdef WATER_MINIMAL
    sampleReflectionProbesWater(irradiance, radiance, distort2, pos.xyz, wave_ibl.xyz, probeGloss, amblit);
#elif WATER_MINIMAL_PLUS
    sampleReflectionProbes(irradiance, radiance, distort2, pos.xyz, wave_ibl.xyz, probeGloss, false, amblit);
#endif

    vec3 diffuseColor = vec3(0);
    vec3 specularColor = vec3(0);
    vec3 specular_linear = srgb_to_linear(specular);
    calcDiffuseSpecular(specular_linear, metallic, diffuseColor, specularColor);

    vec3 v = -normalize(pos.xyz);

    vec3 colorEmissive = vec3(0);
    float ao = 1.0;
    vec3 light_dir = transform_normal(lightDir);
    vec3 lUnit = dot(light_dir, light_dir) > 1e-12 ? normalize(light_dir) : vec3(0.0, 0.0, 1.0);

    float NdotV = clamp(abs(dot(norm, v)), 0.001, 1.0);

    float nl = 0;
    vec3 diffPunc = vec3(0);
    vec3 specPunc = vec3(0);

    pbrPunctual(diffuseColor, specularColor, perceptualRoughness, metallic, normalize(wavef+up*max(dist, 32.0)/32.0*(1.0-vdu)), v, lUnit, nl, diffPunc, specPunc);

    vec3 punctual = clamp(nl * (diffPunc + specPunc), vec3(0), vec3(10)) * sunlit_linear * shadow * atten;
    // [WolfViewer round 11] under the native sky the sun's glint is Cox-Munk (wolftk/seaGlint.glsl), the same model as the dome's
    // open sea beyond the planes, so the two meet at the far clip with one highlight (the dawn band, round 10). On the normal
    // pbrPunctual is given above (it tends to the plane's with distance, where the slope pdf is the whole roughness). sunlit
    // is E_perp x exposure / pi under wolf_phys (WolfEnvironmentRender::sceneSunlit), so x pi gives E_perp x exposure, as
    // deferredUtil.glsl's sun term does (x M_PI under wolf_phys) - the stock punctual above lacked that pi.
    if (wolf_phys > 0.5)
    {
        vec3 nGlint = normalize(wavef + up * max(dist, 32.0) / 32.0 * (1.0 - vdu));
        float glintBroad = wolfSeaGlint(nGlint, v, lUnit, wolfSeaMss);
        float nearW = (1.0 - smoothstep(25.0, 90.0, dist2)) * smoothstep(0.001, 0.01, waveAmplitude);
        float glintNear = nearW > 0.0 ? wolfSeaGlint(norm, v, lUnit, max(wolfSeaMss * 0.35, 0.002)) : 0.0;
        punctual = mix(glintBroad, glintNear, 0.22 * nearW) * sunlit_linear * 3.14159265 * shadow * atten;   // pi: deferredUtil.glsl M_PI (not visible in this unit)
    }
    radiance *= mix(df2.y, 0.94, clamp(wolf_phys, 0.0, 1.0));
#if defined(WOLF_WATER_FULL) && defined(TRANSPARENT_WATER)
    float ssrMaxDist = min(max(wolf_far_clip, 250.0), 650.0);
    if (wolfEarlyDepthReject > 0.5 && boundedWaterDepth <= 0.0 && vary_fall <= 0.005)
    {
        vec4 wSsr = vec4(0.0);
        if (dist2 < ssrMaxDist)
        {
            float nTilt = mix(0.26, 0.09, smoothstep(25.0, 280.0, dist2)) * clamp(0.45 + perceptualRoughness * 1.4, 0.35, 1.0);
            vec3 reflN = normalize(mix(up, norm, nTilt));
            wSsr = wolfTraceWaterSSR(pos.xyz, reflect(viewVec, reflN), up, ssrMaxDist);
        }
        vec3 envRefl = radiance;
        if (wSsr.a < 0.99)
        {
            vec3 skyN = normalize(mix(up, norm, mix(0.16, 0.06, smoothstep(20.0, 260.0, dist2))));
            vec4 wSky = wolfSampleScreenSky(pos.xyz, reflect(viewVec, skyN));
            envRefl = mix(radiance, wSky.rgb, wSky.a);
        }
        radiance = mix(envRefl, wSsr.rgb, wSsr.a);
    }
#endif
    float baseRefl = min(1.0, df2.x);
    float reflMix = baseRefl;
#ifdef WOLF_WATER_FULL
    if (wolfStream <= 0.0 && vary_fall <= 0.005 && waveAmplitude > 0.001)
    {
        float slopeFade = 1.0 - smoothstep(90.0, max(wolf_far_clip * 0.45, 260.0), dist2);
        vec2 swellSlope = (vary_wave_slope + wolfSwellSlopeLost(vary_world_pos.xy)) * 1.2;
        vec3 swellN = transform_normal(normalize(vec3(-swellSlope, 1.0)));
        float fWave = wolfFresnelWater(clamp(dot(v, swellN), 0.0, 1.0));
        float fFlat = wolfFresnelWater(clamp(dot(v, up), 0.0, 1.0));
        float reflFloor = max(baseRefl * 0.78, 0.22);
        reflMix = clamp(baseRefl + (fWave - fFlat) * (0.45 * slopeFade), reflFloor, 0.98);
    }
#endif
    //radiance = toneMapNoExposure(radiance);
    vec3 color = vec3(0);
    color = mix(fb.rgb, radiance, reflMix) + punctual.rgb;
    // [W112 WATERFALLS 2026-11-24] what share of fb (the ground behind) is left in `color` - kept for the stream meshes' blend
    // (Transparent Water off) through every step a stream mesh takes below: this mix, the fade, the body tint, the white
    float wolfBehind = 1.0 - clamp(reflMix, 0.0, 1.0);

    // <WolfViewer 2026-09-06> Light through the crests (Water.js [SSS 2026-09-06]): a
    // crest is a thin sheet of water with the sun behind it, so it glows the translucent
    // green-cyan of the water body where a flat surface would only reflect (Atlas GDC
    // 2019, GodotOceanWaves). View direction against the sun direction bent by the
    // surface normal, raised to a power for the lobe, times how high on the crest the
    // fragment is; tied to the EEP fog colour, scaled by the shadowed sunlight so storm
    // clouds, terrain shadows and night extinguish it, suppressed where fresnel reflects.
    if (boundedWaterDepth <= 0.0 && waveAmplitude > 0.001)
    {
        vec3 toEye = -viewVec;
        vec3 sunE = dot(vary_light_dir, vary_light_dir) > 1e-12 ? normalize(vary_light_dir) : vec3(0.0, 0.0, 1.0);
        float sunUp = smoothstep(0.0, 0.18, dot(lightDir, lightDir) > 1e-12 ? normalize(lightDir).z : 0.0);
        float crestH = clamp(vary_wave_height / (waveAmplitude * 1.2 + 0.001), 0.0, 1.0);
        vec3 sunToEye = normalize(-sunE + norm * 0.35);
        float lobe = pow(max(0.0, dot(toEye, sunToEye)), 4.0);
        float thin = crestH * crestH;
        float sss = lobe * thin * (1.0 - clamp(reflMix, 0.0, 1.0)) * clamp(waveAmplitude * 2.5, 0.0, 1.0) * clamp(shadow, 0.0, 1.0) * sunUp;
        vec3 sssColor = waterFogColorLinear * 1.25 + vec3(0.003, 0.016, 0.018);
        color += sssColor * sunlit_linear * atten * sss * 0.45;
    }
    // </WolfViewer>

    float water_haze_scale = 4;

    if (classic_mode > 0)
        water_haze_scale = 1;

    // This looks super janky, but we do this to restore water haze in the distance.
    // These values were finagled in to try and bring back some of the distant brightening on legacy water.  Also works reasonably well on PBR skies such as PBR midday.
    // color = mix(color, additive * water_haze_scale, (1 - atten));

    // We shorten the fade here at the shoreline so it doesn't appear too soft from a distance.
    fade *= 60;
    fade = min(1, fade);
    color = mix(fb.rgb, color, fade);
    wolfBehind = 1.0 - fade * (1.0 - wolfBehind);   // [W112 WATERFALLS 2026-11-24/]

    // [WILD SEA 2026-10-30] README "The wild sea": the storm's sea is darker, x (1 - 0.35 k), k = W env(r) - full inside R, gone
    // by 1.3 R (CONVENTION 0.35: the sea under the storm's overcast; the region's sky is the region's own weather, not the storm's,
    // since the area rule of 12:53Z). The open sea only; the foam below is laid over it.
    bool wolfStormOpen = vStormSea.x > 0.001 && boundedWaterDepth <= 0.0 && wolfStream <= 0.0 && wolfWaterfall <= 0.0;
    if (wolfStormOpen)
    {
        color *= 1.0 - 0.35 * clamp(vStormSea.x, 0.0, 1.0);
    }

    // <FS:WolfViewer> Open-water foam lace on the swell crests.
    //
    // Ported from WolfStorm's water (Water.js, "ambient open-water foam lace"). Real sea
    // is not a clean surface: it carries thin lacy streaks of aerated water that gather on
    // the tops of the swell and thin out in the troughs. Without them a displaced surface
    // still reads as coloured jelly, because nothing on it tells you which way is up
    // except the lighting.
    //
    // The streaks come from thresholding two normal-map taps that have already been
    // sampled (no extra texture fetch), and they are concentrated by vary_wave_height —
    // the actual Gerstner crest height at this fragment — so the foam sits on the
    // geometry rather than floating over it. Everything scales with waveAmplitude, so
    // calm water stays clean and setting the swell to 0 removes this with it.
    //
    // Scaled by the scene light. An earlier version of this in WolfStorm used a constant
    // colour and the foam GLOWED white under a night sky.
    // <FS:WolfViewer> Give a BOUNDED surface a body of its own.
    //
    // Firestorm's water takes nearly all its colour from the refraction buffer and its
    // reflections; what makes the region ocean look like water rather than glass is the
    // water fog applied to the geometry BENEATH it. Nothing behind a pool prim has been
    // fogged, so without this a pool is very nearly invisible — which is exactly what a
    // transparent prim underneath one shows.
    //
    // Beer-Lambert absorption toward the region's EEP water fog colour over the prim's own
    // thickness, so a deep prim gives deep water and a shallow one gives a wash. The lower
    // clamp is a deliberate choice, not physics: a builder marking a paper-thin panel as
    // wolfwater still means "this is water", and 0.22 is the least tint that still reads as
    // such. The upper clamp keeps a very deep prim from going fully opaque.
    if (boundedWaterDepth > 0.0)
    {
        float absorb = 1.0 - exp(-waterFogDensity * boundedWaterDepth);
        // [W112 WATERFALLS 2026-11-24] A stream's film running down a face is a centimetre or two thick, not the ribbon's
        // depth: with the EEP water fog density the Beer-Lambert term above reached the 0.85 cap on every fall and drew a
        // near-black core. Where a stream mesh falls the tint goes to 0.08 (CONVENTION: enough to read as water) - never
        // more than the level stream's own.
        float tintK = clamp(absorb, 0.22, 0.85);
        if (wolfStream > 0.0)
        {
            tintK = mix(tintK, min(tintK, 0.08), vary_fall);
        }
        color = mix(color, wolfWaterBody(), tintK);
        wolfBehind *= 1.0 - tintK;
    }
    // <WolfViewer> waterfall body: aerated water is mostly white, in streaks that fall with
    // the flow (the same bump maps read as a brightness field, scrolled by world height).
    // [W112 WATERFALLS 2026-11-24] THE FALLS OF A STREAM MESH (wolfnaturalwater.cpp). Ticket 1039: every fall was the block
    // below - 35 % to 92 % white over its whole face, a white sheet as wide as the ribbon. Real falling water is mostly CLEAR:
    // a film or a jet with white threads that thicken the further it falls, and solid white only where it breaks - over a
    // pool's brink, in the plunge foam and spray at the foot (Koepke 1984, Applied Optics 23(11):1816: foam taken over its
    // area reflects ~22 % in the visible because most of it is thin and patchy). So, from the mesh's own per-vertex look
    // (vary_wolf_cascade, wolfnaturalwater.h LIP_BAND_M .. DENSE_W_M):
    //   threads  value noise stretched down the fall (2.5 m / 1 m long, 0.35 m / 0.15 m across) falling at 5 and 7 m/s
    //            (v = sqrt(2 g h) after 1.3 m and 2.5 m of free fall), white where it exceeds 1 - cover, cover = the
    //            aeration x the falling share, at most 0.7 (CONVENTION: never one sheet); beyond 60-250 m the fine noise
    //            would shimmer, so it goes to its mean there (as the storm streaks above)
    //   far      [W112 WATERFALLS 2026-11-24, Shadow: "a real waterfall stays visible as a white line from afar"] from 40 m to
    //            150 m away the threads, spray and churn become finer than a pixel and what is seen is their average over
    //            the whole fall, which white-water dominates (its reflectance is ten times the 2 % of the clear film): a
    //            falling reach goes to at least 0.65 white there (CONVENTION), and its sides stop thinning (the sides'
    //            fade is a near-field detail; far off it only ate the line)
    //   breaks   the WHITE channel in slow churning patches (0.6 m x 0.8 m, rising at 1.5 m/s: spray thrown up)
    //   water    what `color` already is: the reflection by Fresnel, the sun's glint, the ground seen through, the body
    //   thin     the sides and the gathering / dying ends let the ground through (THIN channel)
    // The look is the same with Transparent Water on (fb = the refraction copy) or off (blended, fb = 0 above).
    // Every value here is ALU (wolfFoamNoise), no extra texture fetch.
    if (wolfStream > 0.0)
    {
        float cThin = vary_wolf_cascade.r;
        float cWhite = vary_wolf_cascade.g;
        float cover = min(vary_wolf_cascade.b * vary_fall, 0.7);
        float farT = smoothstep(40.0, 150.0, dist);
        float across = littleWave.w * 5.0;   // waterV.glsl: littleWave.w = 0.2 x (metres across the ribbon + a slow sway)
        float zf = vary_world_pos.z;
        float tn = 0.6 * wolfFoamNoise(vec2(across / 0.35, (zf + time * 5.0) / 2.5))
                 + 0.4 * wolfFoamNoise(vec2(across / 0.15, (zf + time * 7.0) / 1.0) + vec2(11.0, 7.0));
        float threads = smoothstep(1.0 - cover - 0.15, 1.0 - cover + 0.15, tn) * step(0.002, cover);
        threads = mix(threads, cover, smoothstep(60.0, 250.0, dist));
        float churn = wolfFoamNoise(vec2(across / 0.6, (zf - time * 1.5) / 0.8) + vec2(3.0, 19.0));
        float breaks = cWhite * mix(0.55 + 0.45 * churn, 0.775, smoothstep(60.0, 250.0, dist));
        float white = clamp(max(max(threads * 0.75, breaks), 0.65 * vary_fall * farT), 0.0, 0.85);
        color = mix(color, vec3(0.93, 0.96, 0.99) * wolfFoamLight(sunlit_linear, amblit, shadow), white);
        wolfBehind *= 1.0 - white;
        float sheet = 1.0 - smoothstep(mix(0.5, 0.9, farT), 1.0, cThin);
        color = mix(fb.rgb, color, sheet);
        wolfBehind = 1.0 - sheet * (1.0 - wolfBehind);
    }
    else if (vary_fall > 0.005)
    {
        // z PLUS time, so the streaks fall (see the normal block above for the sign).
        float streak = texture(bumpMap, vec2((vary_world_pos.x - vary_world_pos.y) * 0.9, vary_world_pos.z * 0.25 + time * 2.2)).r;
        float streak2 = texture(bumpMap2, vec2((vary_world_pos.x + vary_world_pos.y) * 1.7, vary_world_pos.z * 0.7 + time * 3.6)).g;
        float foam = clamp(0.35 + 0.45 * streak + 0.25 * streak2, 0.0, 0.92) * vary_fall;
        float fallLight = wolfFoamLight(sunlit_linear, amblit, shadow);
        color = mix(color, vec3(0.93, 0.96, 0.99) * fallLight, foam);
    }
    // </WolfViewer>
    // </FS:WolfViewer>

    // <FS:WolfViewer> Shoreline foam — sets breaking on the shallows.
    //
    // Real water goes white where it shoals, and it does it in TRAVELLING BANDS, not as a
    // static rim: as a wave runs into shallow water it slows, the crests bunch up behind
    // it, and it breaks. The phase term below is WolfStorm's (Water.js shore waves):
    // sqrt(depth) is the shallow-water celerity relation, so adding it to the clock makes
    // crests bunch and slow exactly where the water gets thin, and the sets roll beachward
    // on their own.
    //
    // The depth is the real one measured off the refraction buffer above, so this follows
    // a hand-built riverbed or the lip of a wolfwater pool as readily as it follows terrain.
    //
    // DECLARED LIMIT vs WolfStorm: the foam is a fragment effect only. WolfStorm also LIFTS
    // the breaker geometry as it shoals, which needs the depth in the VERTEX stage — a
    // screen-space depth buffer cannot be read there, so that would need a baked terrain
    // heightfield and is not done here. The bands read correctly; they do not stand up.
    // A BOUNDED surface has no shoreline to break on. wolf_water_depth measures the gap to
    // whatever is behind the surface, and for a pool prim that gap is a few centimetres
    // everywhere — so this block, written for a beach, read the whole pool as maximally
    // shoaling and turned it to whitewater. Region water only.
    // <WolfViewer 2026-09-06> With the region's depth field baked, the shore is WolfStorm's
    // (Water.js [SHORE] / [SWASH 2026-08-21]): a Beer-Lambert shallow tint, a swash line
    // that advances up the beach on each crest and drains back on the trough (a cosine
    // synced to the same approaching-wave phase as the breakers, Cyanilux's shoreline
    // breakdown), ragged by the shore ripple tap, breaking foam brightest on the crests,
    // and faint caustic veins in the shallows. The depth is the baked TERRAIN field's, not
    // the refraction buffer's: that buffer measures the gap to whatever is behind the surface,
    // so a dock post, a hull or an avatar standing in the water got a white foam rim, and its
    // quantisation in the shallows drew a striped moire (2026-09-06 screenshot). The terrain
    // field is smooth and knows only the land — the same source WolfStorm's swash uses.
    float wDepth = fieldDepth;
    if (depthReady > 0.5 && boundedWaterDepth <= 0.0 && wDepth < 1e5)
    {
        float shallowF = exp(-waterFogDensity * 0.35 * wDepth);
        float depthLight = wolfFoamLight(sunlit_linear, amblit, shadow);
        float clump = clamp((waveShore.x + waveShore.y) * 0.7 + 0.5, 0.0, 1.0);
        float swash = shoreCos * 0.5 + 0.5;
        float bandW = 0.34 + 1.15 * swash;
        float band = 1.0 - clamp(wDepth / bandW, 0.0, 1.0);
        band = clamp(band + (clump - 0.5) * 0.30 * shoal, 0.0, 1.0);
        float fNoise = 0.55 + 0.45 * ((wave2.z + 1.0) * 0.5);
        // [WAVES 2026-09-10] ... on the open sea and the surf only (vSwell.w = shoreGate, 0 in
        // off / calm / small cells): an enclosed lake never goes white. Water.js same.
        // [HARBOUR STRIPES 2026-10-28] ...and as strong as the waves arriving there (vShore.z, the breaker's height):
        // a sheltered quay with a few centimetres of slop has no white rim.
        float shoreFoam = pow(band, 1.5) * fNoise * (0.78 + 0.34 * swash) * vSwell.w * wolfBreakEnergy(vShore.z);
        // [HARBOUR STRIPES 2026-10-28] THE ZEBRA STRIPES (Jimmy Olsen, TROMSO, 2026-10-28). The breaker phase is
        // 4.5 t + 8 sqrt(depth) (waterV.glsl breakers), so shoreCrest is a periodic function of DEPTH, and its foam used
        // to be drawn everywhere the smoothed depth is under 8 m: over a shallow harbour floor that is a ring of white
        // every 0.79 in sqrt(depth), each following a depth contour - regular white bands parallel to the shore filling
        // the harbour, whatever the waves' size. Real whitewater exists only where a wave has broken: inside the surf
        // zone (depth < H / 0.78 for the breaker's own height H), in proportion to the wave, torn into patches. The
        // breaker's geometry and the light on it are unchanged; only the white is confined.
        float breakFoam = shoreCrest * shoreCrest * (0.30 + 0.70 * clump) * shoreGain
                        * wolfBreakZone(vShore.z, wDepth) * wolfBreakEnergy(vShore.z)
                        * wolfFoamPatch(vary_world_pos.xy, time);
        float foamAmt = max(shoreFoam, breakFoam * 0.85);
        vec3 foamCol = vec3(0.93, 0.96, 0.98) * depthLight;
        float foamMix = clamp(foamAmt, 0.0, 0.85);
        color = mix(color, foamCol, foamMix);
        float lDirZ = dot(lightDir, lightDir) > 1e-12 ? max(normalize(lightDir).z, 0.0) : 0.0;
        float sunCaustic = smoothstep(0.08, 0.30, lDirZ) * shadow;
        if (sunCaustic > 0.001)
        {
            float veins = pow(smoothstep(0.40, 0.88, abs(wave2.x + wave3.y)), 2.2);
            vec3 causticLight = sunlit_linear * lDirZ * shadow * atten;
            color += (fb.rgb * 0.45 + wolfWaterBody() * 1.5) * veins * shallowF * sunCaustic
                   * clamp(dot(causticLight, vec3(0.3333)), 0.0, 1.5) * (1.0 - reflMix);
        }
    }
    else
    // </WolfViewer>
    if (boundedWaterDepth <= 0.0 && waveAmplitude > 0.001 && wolf_water_depth < 8.0)
    {
        float shoal = 1.0 - smoothstep(0.4, 5.0, wolf_water_depth);
        // Tempo follows the region's EEP wave direction magnitude, as the swell does (in wolfSeaClock.y now).
        // [SMOOTH SEA 2026-10-28] wolfSeaClock.y = time x 4.5 x speedScale, accumulated (waterV.glsl breakers same)
        float phase = wolfSeaClock.y + sqrt(max(wolf_water_depth, 0.0)) * 8.0
                    + (wave3.x + wave3.y) * 0.45;
        float crest = smoothstep(0.30, 0.95, sin(phase)) * shoal;
        // 0.85 was far too strong — every shallow patch went solidly white rather than
        // reading as a band of surf. Foam is a highlight on the water, not a replacement
        // for it.
        // [HARBOUR STRIPES 2026-10-28] The same rule as the depth-field branch above: white only inside the surf zone of
        // the breaker this water would carry (waterV.glsl bAmp's open-water height, 2 x min(0.10 + 0.9 A, 0.5) crest to
        // trough), in proportion to it, in patches - not as a ring every few metres across all water under 8 m.
        float fbH = 2.0 * min(0.10 + waveAmplitude * 0.9, 0.5);
        crest *= wolfBreakZone(fbH, wolf_water_depth) * wolfBreakEnergy(fbH) * wolfFoamPatch(vary_world_pos.xy, time);
        float breakFoam = clamp(crest * 0.45, 0.0, 0.45);
        float breakLight = wolfFoamLight(sunlit_linear, amblit, shadow);
        color = mix(color, vec3(0.95, 0.97, 0.99) * breakLight, breakFoam);
    }
    // </FS:WolfViewer>

    // [SURF 2026-09-07] Whitewater on the surf train (waterV.glsl vSurf; Water.js fragment,
    // same rule): a little on every crest top, a breaking lip and trailing wash where the
    // wave has hit the 0.78 h limit.
    if (vSurf.z > 0.005)
    {
        float sc = vSurf.x, sb = vSurf.y, sw = vSurf.w;
        float sNoise = 0.7 + 0.3 * ((wave2.z + 1.0) * 0.5);
        float sNoise2 = 0.6 + 0.4 * clamp((wave1.x + wave3.y) * 0.7 + 0.5, 0.0, 1.0);
        // (Paul 09-07: more whitewater, never full-bright, NOT a sheet over the whole crest
        // band) the PEAK of every surf wave carries some, a breaking wave is white from the
        // lip down, and the churn it leaves behind it (vSurf.w) is patchy wash. Water.js same.
        // [SURF 2026-09-20] Foam on the crest and the breaking lip only: the old face term
        // whitened the whole face of a big breaker, a white slab that bloomed (Paul: "that
        // weird white glow"). Water.js same.
        float crestFoam = sc * sc * (0.45 + 0.40 * sb) * sNoise;
        float face = smoothstep(0.78, 1.0, sc) * sb * 0.6;
        float wash = sw * 0.35 * sNoise2 * sNoise2;
        float sf = clamp(max(max(crestFoam, face), wash), 0.0, 0.65);
        // [HARBOUR STRIPES 2026-10-28] The automatic surf's whitewater is broken into patches (wolfFoamPatch); painted
        // surf (vShore.w = 0) keeps the look its designer painted.
        sf *= mix(1.0, wolfFoamPatch(vary_world_pos.xy, time), vShore.w);
        float surfLight = wolfFoamLight(sunlit_linear, amblit, shadow);
        color = mix(color, vec3(0.90, 0.94, 0.97) * surfLight, sf);
    }

    // <WolfViewer 2026-09-06> Breaking crests with MEMORY (Water.js [WHITECAPS]): the fold
    // at this world position now and 0.9 / 1.8 / 2.7 s ago, decaying — foam lingers
    // behind the crest that made it, so a sea reads as streaked rather than dotted; no
    // buffer, no readback. Combined by max with the cascades' accumulated foam. Gated
    // into patches by the slow big-scale tap: a whitecap is a streak here and there along
    // a crest, never the whole crest.
    if (boundedWaterDepth <= 0.0 && waveAmplitude > 0.001)
    {
        vec2 wp = vary_world_pos.xy;
        // [SMOOTH SEA 2026-10-28] now and 0.9 / 1.8 / 2.7 units of shader time ago, as before (swellFoldFraction)
        float cap = swellWhitecap(wp, 0.0);
        cap = max(cap, swellWhitecap(wp, 0.9) * 0.62);
        cap = max(cap, swellWhitecap(wp, 1.8) * 0.38);
        cap = max(cap, swellWhitecap(wp, 2.7) * 0.22);
        // (`patch` is a reserved GLSL keyword — NVIDIA rejects it, 2026-09-06 magenta water)
        float capPatch = smoothstep(0.35, 0.75, wave1.x * 0.5 + 0.5 + wave3.y * 0.2);
        cap = max(cap * capPatch, fftFoam);
        float ragged = 0.55 + 0.45 * clamp((wave2.x + wave3.y) * 0.8 + 0.5, 0.0, 1.0);
        float capMix = clamp(cap * ragged * 0.85, 0.0, 0.7);
        float capLight = wolfFoamLight(sunlit_linear, amblit, shadow);
        color = mix(color, vec3(0.93, 0.96, 0.98) * capLight, capMix);
    }
    // [WILD SEA 2026-10-30] README "The wild sea": the storm's foam, per point from the storm's own wind U_sea (waterV.glsl).
    //   whitecap fraction  F = min(1, 3.84e-6 U^3.41) k   (Monahan & O'Muircheartaigh 1980, J. Phys. Oceanogr. 10, 2094-2099,
    //                      the robust biweight fit: 1 % at 10 m/s, 10 % at 20, 42 % at 30, all of the sea by 37 m/s - the WMO Beaufort 12 "sea
    //                      completely white with driving spray")
    //   streaks            foam laid out in streaks ALONG the wind (Beaufort 8-9: "foam blown in well-marked streaks along the
    //                      direction of the wind"): value noise read 36 m along x 1.6 m across the wind and 12 m x 0.7 m, drifting
    //                      downwind; foam where it exceeds 1 - min(F, 0.7), so the covered share grows with F (CONVENTION: scales, 0.7)
    //   spindrift          on the crests from Beaufort 8 (17.2 m/s) to full at Beaufort 12 (32.7 m/s) (WMO Beaufort scale lower
    //                      bounds): crest height^2 x a fine downwind-streaked noise
    // All x k, so it fades out with the storm beyond its rim; the region's own whitecaps above are untouched.
    if (wolfStormOpen)
    {
        float k = clamp(vStormSea.x, 0.0, 1.0);
        float U = max(vStormSea.y, 0.0);
        float F = min(1.0, 3.84e-6 * pow(U, 3.41)) * k;
        vec2 wd = dot(vStormSea.zw, vStormSea.zw) > 1e-6 ? normalize(vStormSea.zw) : vec2(1.0, 0.0);
        vec2 wp = vary_world_pos.xy;
        float along = dot(wp, wd), across = dot(wp, vec2(-wd.y, wd.x));
        float sn = 0.6 * wolfFoamNoise(vec2(along / 36.0 - time * 0.05, across / 1.6))
                 + 0.4 * wolfFoamNoise(vec2(along / 12.0 - time * 0.11, across / 0.7) + vec2(7.0, 3.0));
        // [WILD SEA 2026-10-30] at most 40 % of the sea in streaks (CONVENTION; Paul ~16:4xZ: at 70 % the eyewall sea read as white
        // snow dunes in a real render - dark water must show between the streaks; was 0.7, and a full white sheet at F = 1 before that)
        float cover = min(F, 0.4);
        float streak = smoothstep(1.0 - cover, 1.0 - cover + 0.15, sn) * step(1e-4, cover);
        // [WILD SEA 2026-10-30] far away the 0.7-1.6 m streak and spray noise is finer than a pixel and shimmered into stripes (dock
        // test, high view): from 80 m to 300 m the streaks go to their mean cover and the spray noise to its mean (CONVENTION)
        float farFade = smoothstep(80.0, 300.0, length(pos.xyz));
        streak = mix(streak, cover, farFade);
        // [ROUND 10] over the whole drawn amplitude here, the storm swell's (vStormSwellAmp) included - else every point of a 14 m
        // swell was a "crest" and the spray covered the sea in one white sheet (WolfStorm Water.js, the same line)
        float crestS = clamp(vary_wave_height / (waveAmplitude * max(vStormGain, 1.0) * 1.2 + vStormSwellAmp + 0.001), 0.0, 1.0);
        float spray = k * smoothstep(17.2, 32.7, U) * crestS * crestS
                    * (0.5 + 0.5 * mix(wolfFoamNoise(vec2(along / 3.0 - time * 0.6, across / 0.8)), 0.5, farFade));
        float stormFoam = clamp(max(streak * 0.65 * (0.55 + 0.45 * crestS), spray * 0.9), 0.0, 0.85);   // [WILD SEA] streaks gather on the crests (CONVENTION)
        color = mix(color, vec3(0.93, 0.96, 0.98) * wolfFoamLight(sunlit_linear, amblit, shadow), stormFoam);
    }
    // Boat wash (Water.js [WAKE]): churned water is full of air, so it scatters rather
    // than reflects — brighter and denser than the swell's foam.
    if (vWake > 0.003)
    {
        float wash = clamp(pow(vWake, 0.7) * 0.80, 0.0, 0.70);
        float washLight = wolfFoamLight(sunlit_linear, amblit, shadow);
        color = mix(color, vec3(0.95, 0.97, 0.99) * washLight, wash);
    }
    // </WolfViewer>

    if (waveAmplitude > 0.001)
    {
        float lace = smoothstep(0.5, 0.9, abs(wave1.x + wave2.y));
        float crestF = clamp(vary_wave_height / (waveAmplitude * 1.2 + 0.001), 0.0, 1.0);
        float ambFoam = lace * (0.05 + 0.30 * crestF)
                      * clamp(waveAmplitude * 5.0, 0.0, 1.0)
                      // Open sea carries whitecaps; a garden pond does not.
                      * (boundedWaterDepth > 0.0 ? 0.3 : 1.0);
        float ambLight = wolfFoamLight(sunlit_linear, amblit, shadow);
        color = mix(color, vec3(0.90, 0.94, 0.97) * ambLight, ambFoam);
    }
    // </FS:WolfViewer>

    // [W112 WATERFALLS 2026-11-24] Transparent Water off: a stream mesh is blended (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) over the
    // ground already drawn, with alpha = what it covers; its premultiplied colour goes back to straight colour here, before
    // the distance haze and fog below are laid over it as they are over any surface.
    float wolfStreamAlpha = 1.0;
#ifndef TRANSPARENT_WATER
    if (wolfStream > 0.0)
    {
        wolfStreamAlpha = clamp(1.0 - wolfBehind, 0.0, 1.0);
        color /= max(wolfStreamAlpha, 0.001);
    }
#endif
#ifdef WOLF_TK_LIB
    // [WOLF ENV TAKRAM 2026-10-12] decision D14 / the water seam: the aerial perspective on the water, the same
    // three-geospatial function the composite gives the opaque frame and the dome gives its sea, so own-region,
    // neighbour and open-sea water fade into the distance alike
    if (wolf_phys > 0.5 && wolf_phys < 1.5) color = wolfTkAerialPerspective(pos.xyz, color);
#endif
#ifdef TRANSPARENT_WATER
    // <WolfViewer 2026-10-07> No edge where the planes stop: over the last stretch before the far
    // clip the water becomes the sky's ocean behind it (the same direction, the same sea), so it runs
    // on unbroken to the true horizon.
    if (wolf_behind_sky && wolf_sea_height >= 0.0 && wolf_far_clip > 0.0)
    {
        color = mix(color, wolf_phys > 0.5 ? wolfSeaBehind : fb.rgb, smoothstep(wolf_far_clip * 0.6, wolf_far_clip * 0.95, length(pos.xyz)));
    }
#endif
    // [STARFOLD 2026-11-24, polish] above the line: the open sea becomes the dome's own planet surface behind it (wolfSeaBehind:
    // skyF.glsl's sea branch, so the two meet with no seam); any other water (Transparent Water off, water over something)
    // shades the same surface itself, its clouds on its own place in km, lit by the light on the water / pi (wolfWaterBody's)
    if (sf_space_on > 0.0)
    {
        vec3 sfPlanet = wolfStarfoldSurface(wolfStarfoldCloud(vary_world_pos * 0.001), wolf_phys > 0.5 ? wolf_light_h : vec3(1.0));
#ifdef TRANSPARENT_WATER
        if (wolf_behind_sky && wolf_sea_height >= 0.0) sfPlanet = wolfSeaBehind;
#endif
        color = mix(color, sfPlanet, clamp(sf_space_on, 0.0, 1.0));
    }
#ifdef WOLF_TK_LIB
    // [WolfViewer 2026-10-29 ticket 349] the clouds' overlay - fog, haze, cloud - for the water's own distance, as the composite lays it
    // over the opaque frame: the water is drawn after the composite, whose overlay at these pixels was for the bed (or the sky) behind.
    // After the far-clip fade, so the sea that fades into the dome's takes the dome's fog there too (both sky modes, as alphaF.glsl)
    if (wolf_phys > 0.5) color = wolfTkNativeFog(pos.xyz, color);
#endif

    float spec = min(max(max(punctual.r, punctual.g), punctual.b), 0);

    frag_color = min(vec4(1),max(vec4(color.rgb, spec * water_mask), vec4(0)));
    // [WOLF ENV TAKRAM 2026-10-12] the frame is pre-exposed HDR under the native sky: the sun's glint and the bright
    // sky in the reflection are > 1 there, as the dome's sea beside it is (no clamp to 1, which drew a seam)
    if (wolf_phys > 0.5) frag_color.rgb = max(color.rgb, vec3(0.0));
#ifndef TRANSPARENT_WATER
    if (wolfStream > 0.0)
    {
        frag_color.a = wolfStreamAlpha;   // [W112 WATERFALLS 2026-11-24/] the blend's coverage (see above)
    }
#endif
#ifdef WOLF_WATER_FULL
    gl_FragDepth = wolfFragDepth;   // [T358 SHORE HOLES 2026-10-29] every path that is not discarded writes it
#endif
}

