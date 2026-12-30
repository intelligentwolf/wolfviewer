/**
 * @file llshadermgr.cpp
 * @brief Shader manager implementation.
 *
 * $LicenseInfo:firstyear=2005&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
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

#include "linden_common.h"
#include "llshadermgr.h"
#include "vk/wolfvkshader.h"   // [VULKAN BACKEND 2026-11-08/] WolfVkShaderMirror::unitRecipe
#include "vk/wolfcoreloader.h"
#include "llrender.h"
#include "llfile.h"
#include "lldir.h"
#include "llsdutil.h"
#include "llsdserialize.h"
#include "hbxxh.h"
#include <functional>

#if LL_DARWIN
#include "OpenGL/OpenGL.h"
#endif

// Lots of STL stuff in here, using namespace std to keep things more readable
using std::vector;
using std::pair;
using std::make_pair;
using std::string;

LLShaderMgr * LLShaderMgr::sInstance = NULL;

LLShaderMgr::LLShaderMgr()
{
}


LLShaderMgr::~LLShaderMgr()
{
}

// static
LLShaderMgr * LLShaderMgr::instance()
{
    if(NULL == sInstance)
    {
        LL_ERRS("Shaders") << "LLShaderMgr should already have been instantiated by the application!" << LL_ENDL;
    }

    return sInstance;
}

bool LLShaderMgr::attachShaderFeatures(LLGLSLShader * shader)
{
    llassert_always(shader != NULL);
    LLShaderFeatures *features = & shader->mFeatures;

    if (features->attachNothing)
    {
        return true;
    }
    //////////////////////////////////////
    // Attach Vertex Shader Features First
    //////////////////////////////////////

    // NOTE order of shader object attaching is VERY IMPORTANT!!!
    if (features->calculatesAtmospherics || features->hasGamma || features->isDeferred)
    {
        if (!shader->attachVertexObject("windlight/atmosphericsVarsV.glsl"))
        {
            return false;
        }
    }

    if (features->calculatesLighting || features->calculatesAtmospherics)
    {
        if (!shader->attachVertexObject("windlight/atmosphericsHelpersV.glsl"))
        {
            return false;
        }
    }

    if (features->calculatesLighting)
    {
        if (features->isSpecular)
        {
            if (!shader->attachVertexObject("lighting/lightFuncSpecularV.glsl"))
            {
                return false;
            }

            if (!features->isAlphaLighting)
            {
                if (!shader->attachVertexObject("lighting/sumLightsSpecularV.glsl"))
                {
                    return false;
                }
            }

            if (!shader->attachVertexObject("lighting/lightSpecularV.glsl"))
            {
                return false;
            }
        }
        else
        {
            if (!shader->attachVertexObject("lighting/lightFuncV.glsl"))
            {
                return false;
            }

            if (!features->isAlphaLighting)
            {
                if (!shader->attachVertexObject("lighting/sumLightsV.glsl"))
                {
                    return false;
                }
            }

            if (!shader->attachVertexObject("lighting/lightV.glsl"))
            {
                return false;
            }
        }
    }

    // NOTE order of shader object attaching is VERY IMPORTANT!!!
    if (features->calculatesAtmospherics)
    {
        if (!shader->attachVertexObject("environment/srgbF.glsl")) // NOTE -- "F" suffix is superfluous here, there is nothing fragment specific in srgbF
        {
            return false;
        }

        if (!shader->attachVertexObject("windlight/atmosphericsFuncs.glsl")) {
            return false;
        }

        if (!shader->attachVertexObject("windlight/atmosphericsV.glsl"))
        {
            return false;
        }
    }

    if (features->hasSkinning)
    {
        if (!shader->attachVertexObject("avatar/avatarSkinV.glsl"))
        {
            return false;
        }
    }

    if (features->hasObjectSkinning)
    {
        shader->mRiggedVariant = shader;
        if (!shader->attachVertexObject("avatar/objectSkinV.glsl"))
        {
            return false;
        }
    }

    if (!shader->attachVertexObject("deferred/textureUtilV.glsl"))
    {
        return false;
    }

    ///////////////////////////////////////
    // Attach Fragment Shader Features Next
    ///////////////////////////////////////

    // NOTE order of shader object attaching is VERY IMPORTANT!!!

    if (!shader->attachFragmentObject("deferred/globalF.glsl"))
    {
        return false;
    }

    if (features->hasSrgb || features->hasAtmospherics || features->calculatesAtmospherics || features->isDeferred)
    {
        if (!shader->attachFragmentObject("environment/srgbF.glsl"))
        {
            return false;
        }
    }

    if(features->calculatesAtmospherics || features->hasGamma || features->isDeferred)
    {
        if (!shader->attachFragmentObject("windlight/atmosphericsVarsF.glsl"))
        {
            return false;
        }
    }

    if (features->calculatesLighting || features->calculatesAtmospherics)
    {
        if (!shader->attachFragmentObject("windlight/atmosphericsHelpersF.glsl"))
        {
            return false;
        }
    }

    // we want this BEFORE shadows and AO because those facilities use pos/norm access
    if (features->isDeferred || features->hasReflectionProbes)
    {
        if (!shader->attachFragmentObject("deferred/deferredUtil.glsl"))
        {
            return false;
        }
    }

    if (features->hasFullGBuffer)
    {
        if (!shader->attachFragmentObject("deferred/gbufferUtil.glsl"))
        {
            return false;
        }
    }

    if (features->hasScreenSpaceReflections || features->hasReflectionProbes)
    {
        if (!shader->attachFragmentObject("deferred/screenSpaceReflUtil.glsl"))
        {
            return false;
        }
    }

    if (features->hasShadows)
    {
        if (!shader->attachFragmentObject("deferred/shadowUtil.glsl"))
        {
            return false;
        }
    }

    if (features->hasReflectionProbes)
    {
        if (!shader->attachFragmentObject("deferred/reflectionProbeF.glsl"))
        {
            return false;
        }
    }

    if (features->hasAmbientOcclusion)
    {
        if (!shader->attachFragmentObject("deferred/aoUtil.glsl"))
        {
            return false;
        }
    }

    if (features->hasGamma || features->isDeferred)
    {
        if (!shader->attachFragmentObject("windlight/gammaF.glsl"))
        {
            return false;
        }
    }

    if (features->hasAtmospherics || features->isDeferred)
    {
        if (!shader->attachFragmentObject("windlight/atmosphericsFuncs.glsl")) {
            return false;
        }

        if (!shader->attachFragmentObject("windlight/atmosphericsF.glsl"))
        {
            return false;
        }
    }

    if (features->isPBRTerrain)
    {
        if (!shader->attachFragmentObject("deferred/pbrterrainUtilF.glsl"))
        {
            return false;
        }
    }

    if (features->hasTonemap)
    {
        if (!shader->attachFragmentObject("deferred/tonemapUtilF.glsl"))
        {
            return false;
        }
    }

    // NOTE order of shader object attaching is VERY IMPORTANT!!!
    if (features->hasAtmospherics)
    {
        if (!shader->attachFragmentObject("environment/waterFogF.glsl"))
        {
            return false;
        }
    }

    if (features->hasLighting)
    {
        if (features->mIndexedTextureChannels <= 1)
        {
            if (features->hasAlphaMask)
            {
                if (!shader->attachFragmentObject("lighting/lightAlphaMaskNonIndexedF.glsl"))
                {
                    return false;
                }
            }
            else
            {
                if (!shader->attachFragmentObject("lighting/lightNonIndexedF.glsl"))
                {
                    return false;
                }
            }
        }
        else
        {
            if (features->hasAlphaMask)
            {
                if (!shader->attachFragmentObject("lighting/lightAlphaMaskF.glsl"))
                {
                    return false;
                }
            }
            else
            {
                if (!shader->attachFragmentObject("lighting/lightF.glsl"))
                {
                    return false;
                }
            }
            shader->mFeatures.mIndexedTextureChannels = llmax(LLGLSLShader::sIndexedTextureChannels, 1);
        }
    }

    if (features->mIndexedTextureChannels <= 1)
    {
        if (!shader->attachVertexObject("objects/nonindexedTextureV.glsl"))
        {
            return false;
        }
    }
    else
    {
        if (!shader->attachVertexObject("objects/indexedTextureV.glsl"))
        {
            return false;
        }
    }

    return true;
}

//============================================================================
// Load Shader

static std::string get_shader_log(GLuint ret)
{
    std::string res;

    //get log length
    GLint length;
    glGetShaderiv(ret, GL_INFO_LOG_LENGTH, &length);
    if (length > 0)
    {
        //the log could be any size, so allocate appropriately
        GLchar* log = new GLchar[length];
        glGetShaderInfoLog(ret, length, &length, log);
        res = std::string((char *)log);
        delete[] log;
    }
    // <FS:LO> Fix intel GLSL compiler spitting out "No errors." instead of an empty string like others do when there are no errors, causing log spam.
    if(!strcmp(res.c_str(),"No errors.\n"))
    {
        res = "";
    }
    // </FS:LO>
    return res;
}

static std::string get_program_log(GLuint ret)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_SHADER;
    std::string res;

    //get log length
    GLint length;
    glGetProgramiv(ret, GL_INFO_LOG_LENGTH, &length);
    if (length > 0)
    {
        //the log could be any size, so allocate appropriately
        GLchar* log = new GLchar[length];
        glGetProgramInfoLog(ret, length, &length, log);
        res = std::string((char*)log);
        delete[] log;
    }
    return res;
}

// get the info log for the given object, be it a shader or program object
// NOTE: ret MUST be a shader OR a program object
static std::string get_object_log(GLuint ret)
{
    if (glIsProgram(ret))
    {
        return get_program_log(ret);
    }
    else
    {
        llassert(glIsShader(ret));
        return get_shader_log(ret);
    }
}

//dump shader source for debugging
void LLShaderMgr::dumpShaderSource(U32 shader_code_count, GLchar** shader_code_text)
{
    char num_str[16]; // U32 = max 10 digits

    LL_SHADER_LOADING_WARNS() << "\n";

    for (U32 i = 0; i < shader_code_count; i++)
    {
        snprintf(num_str, sizeof(num_str), "%4d: ", i+1);
        std::string line_number(num_str);
        LL_CONT << line_number << shader_code_text[i];
    }
    LL_CONT << LL_ENDL;
}

// <WolfViewer 2026-09-11> See LLShaderMgr::getLastShaderErrors.
static std::string sLastShaderErrors;

void LLShaderMgr::dumpObjectLog(GLuint ret, bool warns, const std::string& filename)
{
    std::string log;
    log = get_object_log(ret);
    std::string fname = filename;
    if (filename.empty())
    {
        fname = "unknown shader file";
    }

    if (log.length() > 0)
    {
        LL_SHADER_LOADING_WARNS() << "Shader loading from " << fname << LL_ENDL;
        LL_SHADER_LOADING_WARNS() << "\n" << log << LL_ENDL;

        // <WolfViewer 2026-09-11> Keep failures (warns == true) for the crash message. Bounded
        // on both sides: one entry cannot flood the buffer and the buffer cannot grow without
        // limit, because this sits on the shader-loading path and runs for every program.
        if (warns)
        {
            std::string entry = fname + ": " + log;
            if (entry.size() > 700) { entry.resize(700); }
            sLastShaderErrors = entry + "\n" + sLastShaderErrors;
            if (sLastShaderErrors.size() > 2400) { sLastShaderErrors.resize(2400); }
        }
    }
 }

std::string LLShaderMgr::getLastShaderErrors()
{
    return sLastShaderErrors;
}

// <WolfViewer 2026-09-05> The program binary cache (loadCachedProgramBinary) is keyed by
// LLGLSLShader::hash(), which upstream builds from the shader file NAMES, defines, features and
// GL strings — never the file contents. A rebuilt viewer with the same version number and an
// edited .glsl therefore kept loading yesterday's program from the cache ("Loaded cached binary
// for shader: Deferred Terrain Shader" while terrainF.glsl on disk had changed). Hashing the
// bytes of every file the program is built from makes the key follow the source.
void LLShaderMgr::hashShaderFileContents(HBXXH128& hash_obj, const std::string& filename, S32 shader_level)
{
    for (S32 gpu_class = shader_level; gpu_class > 0; gpu_class--)
    {   // same search as loadShaderFile(): current gpu class down to class 1
        std::stringstream fname;
        fname << getShaderDirPrefix();
        fname << gpu_class << gDirUtilp->getDirDelimiter() << filename;
        const std::string open_file_name = fname.str();
        LLFILE* file = LLFile::fopen(open_file_name, "rb");
        if (!file)
        {
            continue;
        }
        hash_obj.update(open_file_name);
        std::string text;
        U8 buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), file)) > 0)
        {
            hash_obj.update(buf, n);
            text.append((const char*)buf, n);
        }
        fclose(file);
        // [WOLF ENV 2026-10-12] the files a `#wolf_include` line pulls in (loadShaderFile) are part of the
        // program too: hash them, so editing an included file cannot leave a stale cached binary
        hashWolfIncludes(hash_obj, text, 0);
        return;
    }

    std::string vault_text;
    if (WolfCoreLoader::readVaultShader(filename, vault_text))
    {
        const std::string vname = getShaderDirPrefix() + "1" + gDirUtilp->getDirDelimiter() + filename;
        hash_obj.update(vname);
        if (!vault_text.empty())
        {
            hash_obj.update(vault_text);
        }
        hashWolfIncludes(hash_obj, vault_text, 0);
    }
}

void LLShaderMgr::hashWolfIncludes(HBXXH128& hash_obj, const std::string& text, S32 depth)
{
    if (depth >= 8) return;   // the same nesting limit as loadShaderFile
    static const std::string KEY = "#wolf_include \"";
    size_t pos = 0;
    while ((pos = text.find(KEY, pos)) != std::string::npos)
    {
        const size_t start = pos + KEY.size();
        const size_t end = text.find('"', start);
        if (end == std::string::npos) break;
        const std::string rel = text.substr(start, end - start);
        const std::string path = getShaderDirPrefix() + "1" + gDirUtilp->getDirDelimiter() + rel;
        pos = end + 1;
        LLFILE* file = LLFile::fopen(path, "rb");
        if (file)
        {
            hash_obj.update(path);
            std::string inc;
            U8 buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), file)) > 0)
            {
                hash_obj.update(buf, n);
                inc.append((const char*)buf, n);
            }
            fclose(file);
            hashWolfIncludes(hash_obj, inc, depth + 1);
            continue;
        }
        std::string inc;
        if (WolfCoreLoader::readVaultShader(rel, inc))
        {
            hash_obj.update(path);
            if (!inc.empty())
            {
                hash_obj.update(inc);
            }
            hashWolfIncludes(hash_obj, inc, depth + 1);
        }
    }
}
// </WolfViewer>

namespace
{
    bool wolfOpenSourceShaderStub(const std::string& filename, std::string& out_text)
    {
        if (WolfCoreLoader::hasShaderVault())
        {
            return false;
        }
        std::string norm = filename;
        for (char& ch : norm)
        {
            if (ch == '\\') ch = '/';
        }
        if (norm == "wolftk/wolfSnowCoverF.glsl")
        {
            out_text =
                "uniform float wolf_snow_cover;\n"
                "uniform float wolf_rain_wetness;\n"
                "uniform float wolf_rain_intensity;\n"
                "uniform float wolf_weather_time;\n"
                "uniform float wolf_indoors;\n"
                "uniform float wolf_auto_pbr;\n"
                "uniform sampler2D wolfShelterMap;\n"
                "uniform vec2 wolf_shelter_origin;\n"
                "uniform float wolf_shelter_size;\n"
                "#ifndef WOLF_WATER_LEVEL_DEFINED\n"
                "uniform float wolf_water_level;\n"
                "#define WOLF_WATER_LEVEL_DEFINED 1\n"
                "#endif\n"
                "uniform vec3 wolf_region_origin;\n"
                "uniform mat4 wolf_inv_view;\n"
                "#ifndef WOLF_INV_MODELVIEW_DEFINED\n"
                "uniform mat4 inv_modelview;\n"
                "#define WOLF_INV_MODELVIEW_DEFINED 1\n"
                "#endif\n"
                "uniform vec4 wolf_obj_snow_u;\n"
                "uniform vec4 wolf_obj_snow_v;\n"
                "uniform vec4 wolf_obj_snow_up;\n"
                "uniform vec4 wolf_obj_snow_cfg;\n"
                "float wolfHash12I(ivec2 p) { return 0.0; }\n"
                "float wolfHash13I(ivec3 p) { return 0.0; }\n"
                "float wolfSnowNoise(vec2 p) { return 0.0; }\n"
                "vec2 wolfRainDropLayer(vec2 xy, float t, float active_prob, out float out_h, out float out_crown) { out_h = 0.0; out_crown = 0.0; return vec2(0.0); }\n"
                "float wolfSnowSparkle(vec3 region_pos, vec3 view_pos) { return 0.0; }\n"
                "float wolfShelterCellOpen(vec2 texelCoord, float worldZ) { return 1.0; }\n"
                "float wolfShelterOpenAt(vec3 region_pos) { return 1.0; }\n"
                "vec3 wolfObjectLocalSurfPos(vec3 view_pos) { return vec3(0.0); }\n"
                "float wolfDynShelterCellOpen(vec2 texelCoord, float localH) { return 1.0; }\n"
                "float wolfDynShelterOpenAt(vec3 localSurfPos) { return 1.0; }\n"
                "float wolfSnowCoverWeight(vec3 region_pos, float world_up, vec2 noise_offset) { return 0.0; }\n"
                "float wolfSnowCoverView(vec3 view_pos, vec3 view_norm) { return 0.0; }\n"
                "void wolfRainSurface(vec3 region_pos, float world_up, float ao_val, float snow_cover, float view_dist, out float wet_damp, out float puddle_mask, out vec2 ripple_slope, out vec2 puddle_fx) { wet_damp = 0.0; puddle_mask = 0.0; ripple_slope = vec2(0.0); puddle_fx = vec2(0.0); }\n"
                "vec3 wolfGeoViewNormal(vec3 view_pos, vec3 fallback_n) { return fallback_n; }\n"
                "void wolfRainSurfaceView(vec3 view_pos, vec3 view_norm, float snow_cover, out float wet_damp, out float puddle_mask, out vec3 puddle_view_n, out vec2 puddle_fx) { wet_damp = 0.0; puddle_mask = 0.0; puddle_view_n = view_norm; puddle_fx = vec2(0.0); }\n"
                "float wolfBakedSnowGuard(vec3 col_srgb) { return 0.0; }\n"
                "float wolfBakedSnowGuardLinear(vec3 col_lin) { return 0.0; }\n"
                "void wolfApplyLegacyPuddle(inout vec3 col, inout vec3 nvn, vec3 puddleN, vec3 view_pos, float wetDamp, float puddleMask, vec2 puddleFx, float snow_guard, inout vec3 spec_rgb, inout float gloss, inout float env_int) {}\n"
                "void wolfApplyPbrPuddle(inout vec3 col_lin, inout vec3 tnorm, vec3 puddleN, float wetDamp, float puddleMask, vec2 puddleFx, float keep, inout vec3 orm) {}\n"
                "#ifdef WOLF_SNOW_TRACKS\n"
                "uniform sampler2D wolfSnowTrackMap;\n"
                "uniform vec4 wolf_snow_track_rect;\n"
                "void wolfSampleSnowTracks(vec3 region_pos, float snow_cover, out float rut, out float berm, out float glaze, out vec2 grad) { rut = 0.0; berm = 0.0; glaze = 0.0; grad = vec2(0.0); }\n"
                "#endif\n";
            return true;
        }
        if (norm == "wolftk/filamentAgx.glsl")
        {
            out_text =
                "uniform vec3 wolf_white_point;\n"
                "uniform float wolf_tone_contrast;\n"
                "uniform float wolf_tone_sat;\n"
                "uniform float wolf_tone_pivot;\n"
                "vec3 wolfFilamentAgx(vec3 exposedLinearSrgb) { return clamp(exposedLinearSrgb, vec3(0.0), vec3(1.0)); }\n";
            return true;
        }
        if (norm == "wolftk/seaGlint.glsl")
        {
            out_text =
                "float wolfCoxMunkMss(float windSpeed) { return 0.0; }\n"
                "float wolfFresnelWater(float cosI) { return 0.02 + 0.98 * pow(1.0 - clamp(cosI, 0.0, 1.0), 5.0); }\n"
                "float wolfSeaGlint(vec3 n, vec3 v, vec3 l, float mss) { return 0.0; }\n";
            return true;
        }
        if (norm == "wolftk/starfoldPlanet.glsl")
        {
            out_text =
                "float wolfStarfoldCloud(vec3 km) { return 0.0; }\n"
                "vec3 wolfStarfoldSurface(float cloud, vec3 lightOverPi) { return vec3(0.0); }\n";
            return true;
        }
        if (norm == "deferred/wolfAuroraF.glsl")
        {
            out_text =
                "vec3 wolfAuroraRadiance(vec3 dir, out float scotopic) { scotopic = 0.0; return vec3(0.0); }\n"
                "vec3 wolfAuroraRadiance(vec3 dir) { return vec3(0.0); }\n"
                "vec3 wolfAuroraPhysical(vec3 dir, vec3 transmittance) { return vec3(0.0); }\n"
                "vec3 wolfAuroraDisplay(vec3 dir) { return vec3(0.0); }\n";
            return true;
        }
        if (norm == "deferred/wolfStarfoldSkyF.glsl")
        {
            out_text =
                "vec4 wolfStarfoldPlanet(vec3 dir) { return vec4(0.0); }\n";
            return true;
        }
        if (norm == "wolftk/wolfNextGenAoF.glsl")
        {
            out_text = "bool wolfCalcGTAO(vec4 pos, vec3 norm, vec2 pos_screen, out float out_ao) { out_ao = 1.0; return false; }\n";
            return true;
        }
        if (norm == "wolftk/wolfNextGenShadowF.glsl")
        {
            out_text =
                "bool wolfDirectionalShadow(vec3 pos, vec3 norm, vec2 pos_screen, out float out_shadow) { out_shadow = 1.0; return false; }\n"
                "bool wolfSpotShadow(vec3 pos, vec3 norm, int index, vec2 pos_screen, out float out_shadow) { out_shadow = 1.0; return false; }\n";
            return true;
        }
        if (norm == "wolftk/wolfNextGenContactF.glsl")
        {
            out_text = "float wolfContactShadow(vec3 pos, vec3 norm, vec2 pos_screen) { return 1.0; }\n";
            return true;
        }
        if (norm == "wolftk/wolfNextGenGiF.glsl")
        {
            out_text =
                "void wolfComputeSSGI(vec2 tc, vec3 pos, vec3 norm, vec3 light_dir, vec3 sunlit_linear, float ambocc, out vec3 out_bounce, out vec3 out_bent_norm) { out_bounce = vec3(0.0); out_bent_norm = norm; }\n"
                "bool wolfApplyLegacyMicroPbr(vec3 baseColorLin, vec4 specLinAndGloss, float envIntensity, vec3 posView, vec3 normView, vec3 lightDir, vec3 sunlitLin, float sunVis, float ambocc, vec3 glossenv, vec3 legacyenv, float fullbrightMask, float skinWeight, int classicMode, float wolfPhys, inout vec3 color) { return false; }\n"
                "void wolfApplyEepHighlightShoulder(float wolfPhys, int cubeSnapshot, float keepMask, inout vec3 color) {}\n";
            return true;
        }
        if (norm == "wolftk/wolfNextGenSsrF.glsl")
        {
            out_text =
                "float wolfSsrMinGlossValue() { return 0.9; }\n"
                "bool wolfTapSSR(int totalSamples, vec2 tc, vec3 viewPos, vec3 n, inout vec4 collectedColor, float glossiness, out float out_hits) { out_hits = 0.0; return false; }\n";
            return true;
        }
        if (norm == "wolftk/wolfNextGenPomF.glsl")
        {
            out_text = "void wolfMicroReliefPOM(sampler2D normalTex, vec2 baseUv, vec3 viewPos, vec3 vN, vec3 vT, vec3 vB, out vec2 outUvOffset, out float outMicroAo) { outUvOffset = vec2(0.0); outMicroAo = 1.0; }\n";
            return true;
        }
        if (norm == "wolftk/wolfNextGenSkinF.glsl")
        {
            out_text =
                "void wolfPreparePbrAvatarSkin(vec3 linCol, inout vec3 orm, float avWet, float avSnow, float emMask, out float outSpecAlpha) { outSpecAlpha = 0.0; }\n"
                "void wolfPrepareLegacyAvatarSkin(vec3 srgbCol, float avWet, float avSnow, float emissive, bool isSystemAvatar, inout vec4 specOut, inout float gbufferFlag) {}\n"
                "float wolfDecodePbrSkinWeight(vec4 specInfo) { return 0.0; }\n"
                "float wolfDecodeLegacySkinWeight(float gbufferFlag) { return 0.0; }\n"
                "float wolfComputeSkinCurvature(vec3 posView, vec3 normView) { return 0.0; }\n"
                "void wolfApplySunSkinPbr(vec3 diffuseColor, float perceptualRoughness, vec3 norm, vec3 v, vec3 lightDir, vec3 sunlitLinear, float scol, float curv, float skinW, int classicMode, float wolfPhys, inout vec3 color) {}\n"
                "void wolfApplySunSkinLegacy(vec3 baseColorLin, vec3 norm, vec3 v, vec3 lightDir, vec3 sunlitLinear, float scol, float curv, float skinW, int classicMode, inout vec3 color) {}\n"
                "bool wolfApplyLocalLightSkin(bool isPbr, vec3 diffuseLin, float roughnessOrGloss, vec3 n, vec3 v, vec3 lvUnnorm, vec3 intensityLin, float shadowVal, float curv, float skinW, inout vec3 accumColor) { return false; }\n"
                "bool wolfApplyLegacyLocalLightSpec(vec4 specLinAndGloss, vec3 n, vec3 v, vec3 lvUnnorm, vec3 lightColAtten, float shadowVal, inout vec3 accumColor) { return false; }\n";
            return true;
        }
        return false;
    }

    bool wolfReadDiskFileText(const std::string& path, std::string& out_raw)
    {
        LLFILE* f = LLFile::fopen(path, "r");   /* Flawfinder: ignore */
        if (!f)
        {
            return false;
        }
        out_raw.clear();
        char buf[4096];
        while (NULL != fgets(buf, sizeof(buf), f))
        {
            out_raw.append(buf);
        }
        fclose(f);
        return true;
    }

    bool wolfReadClassShaderText(const std::string& dir_prefix, S32 want_level, const std::string& filename, S32& found_level, std::string& out_raw, std::string& out_open_name)
    {
        for (S32 gpu_class = want_level; gpu_class > 0; --gpu_class)
        {
            std::stringstream fname;
            fname << dir_prefix << gpu_class << gDirUtilp->getDirDelimiter() << filename;
            out_open_name = fname.str();
            if (wolfReadDiskFileText(out_open_name, out_raw))
            {
                found_level = gpu_class;
                return true;
            }
        }
        if (WolfCoreLoader::readVaultShader(filename, out_raw) || wolfOpenSourceShaderStub(filename, out_raw))
        {
            found_level = 1;
            out_open_name = dir_prefix + "1" + gDirUtilp->getDirDelimiter() + filename;
            return true;
        }
        found_level = 0;
        return false;
    }

    void wolfExpandLines(const std::string& dir_prefix, const std::string& raw, S32 depth, std::vector<std::string>& out_lines, const std::string& parent_name)
    {
        const std::string wolf_dir = dir_prefix + "1" + gDirUtilp->getDirDelimiter();
        size_t pos = 0;
        while (pos < raw.size())
        {
            const size_t nl = raw.find('\n', pos);
            const size_t line_end = (nl == std::string::npos) ? raw.size() : (nl + 1);
            // Match fgets(line, 1024, f): split lines longer than 1023 bytes into 1023-byte chunks.
            for (size_t off = pos; off < line_end; off += 1023)
            {
                const size_t chunk_len = std::min<size_t>(1023, line_end - off);
                std::string chunk = raw.substr(off, chunk_len);
                if (off == pos && depth < 8)
                {
                    const char* p = chunk.c_str();
                    while (*p == ' ' || *p == '\t') ++p;
                    static const char KEY[] = "#wolf_include \"";
                    if (strncmp(p, KEY, sizeof(KEY) - 1) == 0)
                    {
                        const char* name = p + sizeof(KEY) - 1;
                        const char* end = strchr(name, '"');
                        if (end)
                        {
                            const std::string rel(name, static_cast<size_t>(end - name));
                            const std::string path = wolf_dir + rel;
                            std::string inc;
                            if (wolfReadDiskFileText(path, inc) || WolfCoreLoader::readVaultShader(rel, inc) || wolfOpenSourceShaderStub(rel, inc))
                            {
                                wolfExpandLines(dir_prefix, inc, depth + 1, out_lines, parent_name);
                                out_lines.emplace_back("\n");
                                continue;
                            }
                            LL_WARNS("ShaderLoading") << "wolf_include not found: " << path << " (in " << parent_name << ")" << LL_ENDL;
                        }
                    }
                }
                out_lines.push_back(std::move(chunk));
            }
            pos = line_end;
        }
    }
} // namespace

GLuint LLShaderMgr::loadShaderFile(const std::string& filename, S32 & shader_level, GLenum type, std::map<std::string, std::string>* defines, S32 texture_index_channels)
{

// endsure work-around for missing GLSL funcs gets propogated to feature shader files (e.g. srgbF.glsl)
#if LL_DARWIN
    if (!gGLManager.mIsApple && defines)
    {
        (*defines)["OLD_SELECT"] = "1";
    }
#endif

    GLenum error = GL_NO_ERROR;

    if (!gGLManager.mIsNativeVulkan)
    {
        error = glGetError();
        if (error != GL_NO_ERROR)
        {
            LL_SHADER_LOADING_WARNS() << "GL ERROR entering loadShaderFile(): " << error << " for file: " << filename << LL_ENDL;
        }
    }

    if (filename.empty())
    {
        LL_WARNS("ShaderLoading") << "tried loading empty filename" << LL_ENDL;
        return 0;
    }


    //read in from file (disk class N..1, or encrypted WolfCore vault / open-source fallback stub)
    S32 try_gpu_class = shader_level;
    S32 gpu_class = 0;

    std::string open_file_name;
    std::string raw_shader_source;
    const bool found_shader = wolfReadClassShaderText(getShaderDirPrefix(), try_gpu_class, filename, gpu_class, raw_shader_source, open_file_name);

    if (!found_shader)
    {
        if (gDirUtilp->fileExists(open_file_name))
        {
            LL_WARNS("ShaderLoading") << "GLSL Shader file failed to open: " << open_file_name << LL_ENDL;
        }
        else
        {
            LL_WARNS("ShaderLoading") << "GLSL Shader file not found: " << open_file_name << LL_ENDL;
        }
        return 0;
    }

    // [VULKAN BACKEND 2026-11-08] remember how this object was stitched (class found, version line, defines, channels), so the
    // Vulkan backend can name the SPIR-V the build made for the programs this object joins (WolfVkShaderMirror::create).
    {
        const std::string stage = (type == GL_VERTEX_SHADER) ? "vert" : (type == GL_FRAGMENT_SHADER ? "frag" : "geom");
#if LL_DARWIN
        const bool old_select = !gGLManager.mIsApple;   // :551-556 / llglslshader.cpp createShader OLD_SELECT
#else
        const bool old_select = false;
#endif
        // [SPV KEY 2026-11-26] the defines this file uses, as the build's key has them (shader_check.py recipe_defines)
        const std::set<std::string>* words = wolfVkFileWords(filename, gpu_class);
        if (words)
        {
            const std::map<std::string, std::string> used = defines ? WolfVkShaderMirror::usedDefines(*words, *defines) : std::map<std::string, std::string>();
            mWolfVkUnitRecipes[stage + "|" + filename] = WolfVkShaderMirror::unitRecipe(stage, filename, gpu_class,
                WolfVkShaderMirror::versionLine(type == GL_GEOMETRY_SHADER), &used, texture_index_channels, gGLManager.mIsAMD, old_select);
        }
        else
        {
            // no recipe: a program joining this object reports "no recipe recorded" and stays on OpenGL
            mWolfVkUnitRecipes.erase(stage + "|" + filename);
            LL_WARNS("Vulkan") << "Could not re-read " << filename << " (class " << gpu_class << ") for its Vulkan recipe" << LL_ENDL;
        }
    }

    if (gGLManager.mIsNativeVulkan)
    {
        // [NATIVE VULKAN 2026-11-26] Skip OpenGL shader compilation; SPIR-V is loaded from the precompiled store.
        static GLuint sWolfNativeShaderHandle = 1;
        GLuint ret = sWolfNativeShaderHandle++;
        if (type == GL_VERTEX_SHADER)
        {
            mVertexShaderObjects[filename] = ret;
        }
        else if (type == GL_FRAGMENT_SHADER)
        {
            mFragmentShaderObjects[filename] = ret;
        }
        return ret;
    }

    //we can't have any lines longer than 1024 characters
    //or any shaders longer than 4096 lines... deal - DaveP
    GLchar buff[1024];
    GLchar *extra_code_text[1024];
    // <WolfViewer 2026-10-14> 8192 lines (was 4096): the WolfTk clouds program, assembled from its #wolf_include files,
    // reached 4066 lines plus the version and define lines, and the loader cut its end off - "unexpected $end", the
    // native clouds off (Paul's log 13:28:43Z, WolfTk Clouds (medium)). 9216 pointers on the stack, 72 KB.
    GLchar *shader_code_text[8192 + LL_ARRAY_SIZE(extra_code_text)] = { NULL };
    GLuint extra_code_count = 0, shader_code_count = 0;
    BOOST_STATIC_ASSERT(LL_ARRAY_SIZE(extra_code_text) < LL_ARRAY_SIZE(shader_code_text));


    S32 major_version = gGLManager.mGLSLVersionMajor;
    S32 minor_version = gGLManager.mGLSLVersionMinor;

    if (major_version == 1 && minor_version < 30)
    {
        llassert(false); // GL 3.1 or later required
    }
    else
    {
        if (major_version >= 4)
        {
            //set version to 400 or 420
            if (minor_version >= 20)
            {
                shader_code_text[shader_code_count++] = strdup("#version 420\n");
            }
            else
            {
                shader_code_text[shader_code_count++] = strdup("#version 400\n");
            }
        }
        else if (major_version == 3)
        {
            if (minor_version <= 29)
            {
                // OpenGL 3.2 had GLSL version 1.50.  anything after that the version numbers match.
                // https://www.khronos.org/opengl/wiki/Core_Language_(GLSL)#OpenGL_and_GLSL_versions
                shader_code_text[shader_code_count++] = strdup("#version 150\n");
            }
            else
            {
                shader_code_text[shader_code_count++] = strdup("#version 330\n");
            }
        }
        else
        {
            // OpenGL 3.2 had GLSL version 1.50.  anything after that the version numbers match.
            if (type == GL_GEOMETRY_SHADER || minor_version >= 50)
            {
                //set version to 1.50
                shader_code_text[shader_code_count++] = strdup("#version 150\n");
                //some implementations of GLSL 1.30 require integer precision be explicitly declared
                extra_code_text[extra_code_count++] = strdup("precision mediump int;\n");
                extra_code_text[extra_code_count++] = strdup("precision highp float;\n");
            }
            else
            {
                //set version to 1.40
                shader_code_text[shader_code_count++] = strdup("#version 140\n");
                //some implementations of GLSL 1.30 require integer precision be explicitly declared
                extra_code_text[extra_code_count++] = strdup("precision mediump int;\n");
                extra_code_text[extra_code_count++] = strdup("precision highp float;\n");
            }
        }
    }

    if (type == GL_FRAGMENT_SHADER)
    {
        extra_code_text[extra_code_count++] = strdup("#define FRAGMENT_SHADER 1\n");
    }
    else
    {
        extra_code_text[extra_code_count++] = strdup("#define VERTEX_SHADER 1\n");
    }

    // Use alpha float to store bit flags
    // See: C++: addDeferredAttachment(), shader: frag_data[2]
    extra_code_text[extra_code_count++] = strdup("#define GBUFFER_FLAG_SKIP_ATMOS   0.0 \n"); // atmo kill
    extra_code_text[extra_code_count++] = strdup("#define GBUFFER_FLAG_HAS_ATMOS    0.34\n"); // bit 0
    extra_code_text[extra_code_count++] = strdup("#define GBUFFER_FLAG_HAS_PBR      0.67\n"); // bit 1
    extra_code_text[extra_code_count++] = strdup("#define GBUFFER_FLAG_HAS_HDRI      1.0\n");  // bit 2
    extra_code_text[extra_code_count++] = strdup("#define GET_GBUFFER_FLAG(data, flag)    (abs(data-flag)< 0.1)\n");

    if (defines)
    {
        for (auto iter = defines->begin(); iter != defines->end(); ++iter)
        {
            std::string define = "#define " + iter->first + " " + iter->second + "\n";
            extra_code_text[extra_code_count++] = (GLchar *) strdup(define.c_str());
        }
    }

    if( gGLManager.mIsAMD )
    {
        extra_code_text[extra_code_count++] = strdup( "#define IS_AMD_CARD 1\n" );
    }

    if (texture_index_channels > 0 && type == GL_FRAGMENT_SHADER)
    {
        //use specified number of texture channels for indexed texture rendering

        /* prepend shader code that looks like this:

        uniform sampler2D tex0;
        uniform sampler2D tex1;
        uniform sampler2D tex2;
        .
        .
        .
        uniform sampler2D texN;

        flat in int vary_texture_index;

        vec4 ret = vec4(1,0,1,1);

        vec4 diffuseLookup(vec2 texcoord)
        {
            switch (vary_texture_index)
            {
                case 0: ret = texture(tex0, texcoord); break;
                case 1: ret = texture(tex1, texcoord); break;
                case 2: ret = texture(tex2, texcoord); break;
                .
                .
                .
                case N: return texture(texN, texcoord); break;
            }

            return ret;
        }
        */

        extra_code_text[extra_code_count++] = strdup("#define HAS_DIFFUSE_LOOKUP\n");

        //uniform declartion
        for (S32 i = 0; i < texture_index_channels; ++i)
        {
            std::string decl = llformat("uniform sampler2D tex%d;\n", i);
            extra_code_text[extra_code_count++] = strdup(decl.c_str());
        }

        if (texture_index_channels > 1)
        {
            extra_code_text[extra_code_count++] = strdup("flat in int vary_texture_index;\n");
        }

        extra_code_text[extra_code_count++] = strdup("vec4 diffuseLookup(vec2 texcoord)\n");
        extra_code_text[extra_code_count++] = strdup("{\n");


        if (texture_index_channels == 1)
        { //don't use flow control, that's silly
            extra_code_text[extra_code_count++] = strdup("return texture(tex0, texcoord);\n");
            extra_code_text[extra_code_count++] = strdup("}\n");
        }
        else if (major_version > 1 || minor_version >= 30)
        {  //switches are supported in GLSL 1.30 and later
            if (gGLManager.mIsNVIDIA)
            { //switches are unreliable on some NVIDIA drivers
                for (S32 i = 0; i < texture_index_channels; ++i)
                {
                    std::string if_string = llformat("\t%sif (vary_texture_index == %d) { return texture(tex%d, texcoord); }\n", i > 0 ? "else " : "", i, i);
                    extra_code_text[extra_code_count++] = strdup(if_string.c_str());
                }
                extra_code_text[extra_code_count++] = strdup("\treturn vec4(1,0,1,1);\n");
                extra_code_text[extra_code_count++] = strdup("}\n");
            }
            else
            {
                extra_code_text[extra_code_count++] = strdup("\tvec4 ret = vec4(1,0,1,1);\n");
                extra_code_text[extra_code_count++] = strdup("\tswitch (vary_texture_index)\n");
                extra_code_text[extra_code_count++] = strdup("\t{\n");

                //switch body
                for (S32 i = 0; i < texture_index_channels; ++i)
                {
                    std::string case_str = llformat("\t\tcase %d: return texture(tex%d, texcoord);\n", i, i);
                    extra_code_text[extra_code_count++] = strdup(case_str.c_str());
                }

                extra_code_text[extra_code_count++] = strdup("\t}\n");
                extra_code_text[extra_code_count++] = strdup("\treturn ret;\n");
                extra_code_text[extra_code_count++] = strdup("}\n");
            }
        }
        else
        { //should never get here.  Indexed texture rendering requires GLSL 1.30 or later
            // (for passing integers between vertex and fragment shaders)
            LL_ERRS() << "Indexed texture rendering requires GLSL 1.30 or later." << LL_ENDL;
        }
    }

    // Master definition can be found in deferredUtil.glsl
    extra_code_text[extra_code_count++] = strdup("struct GBufferInfo { vec4 albedo; vec4 specular; vec3 normal; vec4 emissive; float gbufferFlag; float envIntensity; };\n");

    //copy file into memory
    enum {
          flag_write_to_out_of_extra_block_area = 0x01
        , flag_extra_block_marker_was_found = 0x02
    };

    unsigned char flags = flag_write_to_out_of_extra_block_area;

    GLuint out_of_extra_block_counter = 0, start_shader_code = shader_code_count, file_lines_count = 0;

#define TOUCH_SHADERS 0

#if TOUCH_SHADERS
    const char* marker = "// touched";
    bool touched = false;
#endif

    // [WOLF ENV 2026-10-12] `#wolf_include "path"` (a line of its own; the path relative to the class 1
    // shader folder, e.g. "wolftk/brunetonCommon.glsl") is replaced by that file's lines, recursively.
    // Source: three-geospatial packages/core/src/resolveIncludes.ts:1-22 resolveIncludes (MIT), which
    // assembles takram's shaders the same way from their `#include "..."` lines. A distinct keyword, so no
    // stock shader's `#include` (fxaaF.glsl:83, inside a comment) is touched; anything else reads as before
    // (fgets in 1024-byte pieces).
    std::vector<std::string> wolf_lines;
    wolfExpandLines(getShaderDirPrefix(), raw_shader_source, 0, wolf_lines, open_file_name);
    size_t wolf_next = 0;

    while(wolf_next < wolf_lines.size()
          && shader_code_count < (LL_ARRAY_SIZE(shader_code_text) - LL_ARRAY_SIZE(extra_code_text)))
    {
        strncpy((char*)buff, wolf_lines[wolf_next++].c_str(), 1023);
        buff[1023] = 0;
        file_lines_count++;

        bool extra_block_area_found = NULL != strstr((const char*)buff, "[EXTRA_CODE_HERE]");

#if TOUCH_SHADERS
        if (NULL != strstr((const char*)buff, marker))
        {
            touched = true;
        }
#endif

        if(extra_block_area_found && !(flag_extra_block_marker_was_found & flags))
        {
            if(!(flag_write_to_out_of_extra_block_area & flags))
            {
                //shift
                for(GLuint to = start_shader_code, from = extra_code_count + start_shader_code;
                    from < shader_code_count; ++to, ++from)
                {
                    shader_code_text[to] = shader_code_text[from];
                }

                shader_code_count -= extra_code_count;
            }

            //copy extra code
            for(GLuint n = 0; n < extra_code_count
                && shader_code_count < (LL_ARRAY_SIZE(shader_code_text) - LL_ARRAY_SIZE(extra_code_text)); ++n)
            {
                shader_code_text[shader_code_count++] = extra_code_text[n];
            }

            extra_code_count = 0;

            flags &= ~flag_write_to_out_of_extra_block_area;
            flags |= flag_extra_block_marker_was_found;
        }
        else
        {
            shader_code_text[shader_code_count] = (GLchar *)strdup((char *)buff);

            if(flag_write_to_out_of_extra_block_area & flags)
            {
                shader_code_text[extra_code_count + start_shader_code + out_of_extra_block_counter]
                    = shader_code_text[shader_code_count];
                out_of_extra_block_counter++;

                if(out_of_extra_block_counter == extra_code_count)
                {
                    shader_code_count += extra_code_count;
                    flags &= ~flag_write_to_out_of_extra_block_area;
                }
            }

            ++shader_code_count;
        }
    } //while
    if (wolf_next < wolf_lines.size())
    {
        // [WOLF ENV TAKRAM 2026-10-12] the line table is full (stock limit, 4096): say so rather than compile a cut file
        // <WolfViewer 2026-10-14> untagged: "ShaderLoading" is ERROR-only in app_settings/logcontrol.xml, so this warning
        // never reached the log when it mattered
        LL_WARNS() << filename << ": " << wolf_lines.size() << " lines after #wolf_include, more than the shader loader holds; truncated" << LL_ENDL;
    }

    if(!(flag_extra_block_marker_was_found & flags))
    {
        for(GLuint n = start_shader_code; n < extra_code_count + start_shader_code; ++n)
        {
            shader_code_text[n] = extra_code_text[n - start_shader_code];
        }

        if (file_lines_count < extra_code_count)
        {
            shader_code_count += extra_code_count;
        }

        extra_code_count = 0;
    }

    //create shader object
    GLuint ret = glCreateShader(type);

    error = glGetError();
    if (error != GL_NO_ERROR)
    {
        LL_WARNS("ShaderLoading") << "GL ERROR in glCreateShader: " << error << " for file: " << open_file_name << LL_ENDL;
        if (ret)
        {
            glDeleteShader(ret); //no longer need handle
            ret = 0;
        }
    }

    //load source
    if (ret)
    {
        LL_DEBUGS("ShaderLoading") << "glCreateShader done" << LL_ENDL;
        glShaderSource(ret, shader_code_count, (const GLchar**)shader_code_text, NULL);

        error = glGetError();
        if (error != GL_NO_ERROR)
        {
            LL_WARNS("ShaderLoading") << "GL ERROR in glShaderSource: " << error << " for file: " << open_file_name << LL_ENDL;
            glDeleteShader(ret); //no longer need handle
            ret = 0;
        }
    }

    //compile source
    if (ret)
    {
        LL_DEBUGS("ShaderLoading") << "glShaderSource done" << U32(ret) << LL_ENDL;
        glCompileShader(ret);

        error = glGetError();
        if (error != GL_NO_ERROR)
        {
            LL_WARNS("ShaderLoading") << "GL ERROR in glCompileShader: " << error << " for file: " << open_file_name << LL_ENDL;
            glDeleteShader(ret); //no longer need handle
            ret = 0;
        }
    }

    if (error == GL_NO_ERROR)
    {
        //check for errors
        LL_DEBUGS("ShaderLoading") << "glCompileShader done" << U32(ret) << LL_ENDL;
        GLint success = GL_TRUE;
        glGetShaderiv(ret, GL_COMPILE_STATUS, &success);

        error = glGetError();
        if (error != GL_NO_ERROR || success == GL_FALSE)
        {
            //an error occured, print log
            LL_WARNS("ShaderLoading") << "GLSL Compilation Error:" << LL_ENDL;
            dumpObjectLog(ret, true, open_file_name);
            dumpShaderSource(shader_code_count, shader_code_text);
            glDeleteShader(ret); //no longer need handle
            ret = 0;
        }
    }
    else
    {
        LL_DEBUGS("ShaderLoading") << "loadShaderFile() completed, ret: " << U32(ret) << LL_ENDL;
        ret = 0;
    }
    stop_glerror();

    //free memory
    for (GLuint i = 0; i < shader_code_count; i++)
    {
        free(shader_code_text[i]);
    }

    //successfully loaded, save results
    if (ret)
    {
        // Add shader file to map
        if (type == GL_VERTEX_SHADER) {
            mVertexShaderObjects[filename] = ret;
        }
        else if (type == GL_FRAGMENT_SHADER) {
            mFragmentShaderObjects[filename] = ret;
        }
        shader_level = try_gpu_class;
    }
    else
    {
        if (shader_level > 1)
        {
            shader_level--;
            return loadShaderFile(filename, shader_level, type, defines, texture_index_channels);
        }
        LL_WARNS("ShaderLoading") << "Failed to load " << filename << LL_ENDL;
    }

    LL_DEBUGS("ShaderLoading") << "loadShaderFile() completed, ret: " << U32(ret) << LL_ENDL;
    return ret;
}

bool LLShaderMgr::linkProgramObject(GLuint obj, bool suppress_errors)
{
    //check for errors
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_SHADER("glLinkProgram");
        glLinkProgram(obj);
    }

    GLint success = GL_TRUE;

    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_SHADER("glsl check link status");
        glGetProgramiv(obj, GL_LINK_STATUS, &success);
        if (!suppress_errors && success == GL_FALSE)
        {
            //an error occured, print log
            LL_SHADER_LOADING_WARNS() << "GLSL Linker Error:" << LL_ENDL;
            dumpObjectLog(obj, true, "linker");
            return success;
        }
    }

    std::string log = get_program_log(obj);
    LLStringUtil::toLower(log);
    if (log.find("software") != std::string::npos)
    {
        LL_SHADER_LOADING_WARNS() << "GLSL Linker: Running in Software:" << LL_ENDL;
        success = GL_FALSE;
        suppress_errors = false;
    }
    return success;
}

bool LLShaderMgr::validateProgramObject(GLuint obj)
{
    //check program validity against current GL
    glValidateProgram(obj);
    GLint success = GL_TRUE;
    glGetProgramiv(obj, GL_LINK_STATUS, &success);
    if (success == GL_FALSE)
    {
        LL_SHADER_LOADING_WARNS() << "GLSL program not valid: " << LL_ENDL;
        dumpObjectLog(obj);
    }
    else
    {
        dumpObjectLog(obj, false);
    }

    return success;
}

void LLShaderMgr::initShaderCache(bool enabled, const LLUUID& old_cache_version, const LLUUID& current_cache_version, bool second_instance)
{
    LL_PROFILE_ZONE_SCOPED;
    LL_INFOS("ShaderMgr") << "Initializing shader cache" << LL_ENDL;

    mShaderCacheEnabled = gGLManager.mGLVersion >= 4.09 && enabled;

    if(!mShaderCacheEnabled || mShaderCacheVersion.notNull())
        return;

    mShaderCacheVersion = current_cache_version;

    mShaderCacheDir = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "shader_cache");
    LLFile::mkdir(mShaderCacheDir);

    {
        std::string meta_out_path = gDirUtilp->add(mShaderCacheDir, "shaderdata.llsd");
        if (gDirUtilp->fileExists(meta_out_path))
        {
            LL_PROFILE_ZONE_NAMED("shader_cache");
            LL_INFOS("ShaderMgr") << "Loading shader cache metadata" << LL_ENDL;

            llifstream instream(meta_out_path, std::ifstream::in | std::ifstream::binary);
            LLSD in_data;
            try
            {
                LLSDSerialize::fromBinary(in_data, instream, LLSDSerialize::SIZE_UNLIMITED);
            }
            catch( std::bad_alloc& )
            {
                // Try to get a bit more memory back before we try to clear the cache.
                in_data.clear();
                // Just in case it was somehow the cause, clear cache.
                clearShaderCache();
                // If user run out of memory this early in init,
                // we don't want to keep going just to crash again.
                // Notify user and close.
                LLError::LLUserWarningMsg::showOutOfMemory();
                LL_ERRS("ShaderMgr") << "Failed to parse shader cache metadata, potentially due to size. Purged cache." << LL_ENDL;
                return;
            }
            instream.close();

            if (old_cache_version == current_cache_version
                && in_data["version"].asUUID() == current_cache_version)
            {
                for (const auto& data_pair : llsd::inMap(in_data["shaders"]))
                {
                    ProgramBinaryData binary_info = ProgramBinaryData();
                    binary_info.mBinaryFormat = data_pair.second["binary_format"].asInteger();
                    binary_info.mBinaryLength = data_pair.second["binary_size"].asInteger();
                    binary_info.mLastUsedTime = (F32)data_pair.second["last_used"].asReal();
                    mShaderBinaryCache.insert_or_assign(LLUUID(data_pair.first), binary_info);
                }
            }
            else if (!second_instance)
            {
                LL_INFOS("ShaderMgr") << "Shader cache version mismatch detected. Purging." << LL_ENDL;
                clearShaderCache();
            }
            else
            {
                LL_INFOS("ShaderMgr") << "Shader cache version mismatch detected." << LL_ENDL;
            }
        }
    }
}

void LLShaderMgr::clearShaderCache()
{
    std::string shader_cache = gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "shader_cache");
    LL_INFOS("ShaderMgr") << "Removing shader cache at " << shader_cache << LL_ENDL;
    const std::string mask = "*";
    gDirUtilp->deleteFilesInDir(shader_cache, mask);
    LLFile::rmdir(shader_cache);
    mShaderBinaryCache.clear();
}

void LLShaderMgr::persistShaderCacheMetadata()
{
    if(!mShaderCacheEnabled) return;
    if (mShaderCacheVersion.isNull())
    {
        LL_WARNS("ShaderMgr") << "Attempted to save shader cache with no version set" << LL_ENDL;
        return;
    }

    LL_INFOS("ShaderMgr") << "Persisting shader cache metadata to disk" << LL_ENDL;

    LLSD out;
    // Settings and shader cache get saved at different time, thus making
    // RenderShaderCacheVersion unreliable when running multiple viewer
    // instances, or for cases where viewer crashes before saving settings.
    // Dupplicate version to the cache itself.
    out["version"] = mShaderCacheVersion;
    out["shaders"] = LLSD::emptyMap();
    LLSD &shaders = out["shaders"];

    static const F32 LRU_TIME = (60.f * 60.f) * 24.f * 7.f; // 14 days
    const F32 current_time = (F32)LLTimer::getTotalSeconds();
    for (auto it = mShaderBinaryCache.begin(); it != mShaderBinaryCache.end();)
    {
        const ProgramBinaryData& shader_metadata = it->second;
        if ((shader_metadata.mLastUsedTime + LRU_TIME) < current_time)
        {
            std::string shader_path = gDirUtilp->add(mShaderCacheDir, it->first.asString() + ".shaderbin");
            LLFile::remove(shader_path);
            it = mShaderBinaryCache.erase(it);
        }
        else
        {
            LLSD data = LLSD::emptyMap();
            data["binary_format"] = LLSD::Integer(shader_metadata.mBinaryFormat);
            data["binary_size"] = LLSD::Integer(shader_metadata.mBinaryLength);
            data["last_used"] = LLSD::Real(shader_metadata.mLastUsedTime);
            shaders[it->first.asString()] = data;
            ++it;
        }
    }

    std::string meta_out_path = gDirUtilp->add(mShaderCacheDir, "shaderdata.llsd");
    // [WolfViewer 2026-10-15] clearShaderCache() rmdirs the folder and nothing made it again until the next
    // initShaderCache, so every save failed ("Unable to save shader cache", wolfdisplay 10-15) and every start and every
    // graphics change compiled every shader from nothing - minutes on a weak GPU. Make it before writing.
    LLFile::mkdir(mShaderCacheDir);
    llofstream outstream(meta_out_path, std::ios_base::out | std::ios_base::binary);
    if (!outstream.is_open())
    {
        LL_WARNS("ShaderMgr") << "Failed to open file. Unable to save shader cache to: " << mShaderCacheDir << LL_ENDL;
        return;
    }
    LLSDSerialize::toBinary(out, outstream);
    outstream.close();
}

bool LLShaderMgr::loadCachedProgramBinary(LLGLSLShader* shader)
{
    if (!mShaderCacheEnabled) return false;

    glProgramParameteri(shader->mProgramObject, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);

    auto binary_iter = mShaderBinaryCache.find(shader->mShaderHash);
    if (binary_iter != mShaderBinaryCache.end())
    {
        std::string in_path = gDirUtilp->add(mShaderCacheDir, shader->mShaderHash.asString() + ".shaderbin");
        auto& shader_info = binary_iter->second;
        if (shader_info.mBinaryLength > 0)
        {
            std::vector<U8> in_data;
            in_data.resize(shader_info.mBinaryLength);

            LLUniqueFile filep = LLFile::fopen(in_path, "rb");
            if (filep)
            {
                size_t result = fread(in_data.data(), sizeof(U8), in_data.size(), filep);
                filep.close();

                if (result == in_data.size())
                {
                    GLenum error = glGetError(); // Clear current error
                    glProgramBinary(shader->mProgramObject, shader_info.mBinaryFormat, in_data.data(), shader_info.mBinaryLength);

                    error = glGetError();
                    GLint success = GL_TRUE;
                    glGetProgramiv(shader->mProgramObject, GL_LINK_STATUS, &success);
                    if (error == GL_NO_ERROR && success == GL_TRUE)
                    {
                        binary_iter->second.mLastUsedTime = (F32)LLTimer::getTotalSeconds();
                        LL_INFOS() << "Loaded cached binary for shader: " << shader->mName << LL_ENDL;
                        return true;
                    }
                }
            }
        }
        //an error occured, normally we would print log but in this case it means the shader needs recompiling.
        LL_INFOS() << "Failed to load cached binary for shader: " << shader->mName << " falling back to compilation" << LL_ENDL;
        LLFile::remove(in_path);
        mShaderBinaryCache.erase(binary_iter);
    }
    return false;
}

bool LLShaderMgr::saveCachedProgramBinary(LLGLSLShader* shader)
{
    if (!mShaderCacheEnabled) return true;

    ProgramBinaryData binary_info = ProgramBinaryData();
    glGetProgramiv(shader->mProgramObject, GL_PROGRAM_BINARY_LENGTH, &binary_info.mBinaryLength);
    if (binary_info.mBinaryLength > 0)
    {
        std::vector<U8> program_binary;
        program_binary.resize(binary_info.mBinaryLength);

        GLenum error = glGetError(); // Clear current error
        glGetProgramBinary(shader->mProgramObject, static_cast<GLsizei>(program_binary.size() * sizeof(U8)), nullptr, &binary_info.mBinaryFormat, program_binary.data());
        error = glGetError();
        if (error == GL_NO_ERROR)
        {
            std::string out_path = gDirUtilp->add(mShaderCacheDir, shader->mShaderHash.asString() + ".shaderbin");
            LLFile::mkdir(mShaderCacheDir);   // [WolfViewer 2026-10-15/] see persistShaderCacheMetadata
            LLUniqueFile outfile = LLFile::fopen(out_path, "wb");
            if (outfile)
            {
                fwrite(program_binary.data(), sizeof(U8), program_binary.size(), outfile);
                outfile.close();

                binary_info.mLastUsedTime = (F32)LLTimer::getTotalSeconds();

                mShaderBinaryCache.insert_or_assign(shader->mShaderHash, binary_info);
                return true;
            }
        }
    }
    return false;
}

//virtual
void LLShaderMgr::initAttribsAndUniforms()
{
    //MUST match order of enum in LLVertexBuffer.h
    mReservedAttribs.push_back("position");
    mReservedAttribs.push_back("normal");
    mReservedAttribs.push_back("texcoord0");
    mReservedAttribs.push_back("texcoord1");
    mReservedAttribs.push_back("texcoord2");
    mReservedAttribs.push_back("texcoord3");
    mReservedAttribs.push_back("diffuse_color");
    mReservedAttribs.push_back("emissive");
    mReservedAttribs.push_back("tangent");
    mReservedAttribs.push_back("weight");
    mReservedAttribs.push_back("weight4");
    mReservedAttribs.push_back("clothing");
    mReservedAttribs.push_back("joint");
    mReservedAttribs.push_back("texture_index");

    //matrix state
    mReservedUniforms.push_back("modelview_matrix");
    mReservedUniforms.push_back("projection_matrix");
    mReservedUniforms.push_back("inv_proj");
    mReservedUniforms.push_back("modelview_projection_matrix");
    mReservedUniforms.push_back("inv_modelview");
    mReservedUniforms.push_back("identity_matrix");
    mReservedUniforms.push_back("normal_matrix");
    mReservedUniforms.push_back("texture_matrix0");
    mReservedUniforms.push_back("texture_matrix1");
    mReservedUniforms.push_back("texture_matrix2");
    mReservedUniforms.push_back("texture_matrix3");
    mReservedUniforms.push_back("object_plane_s");
    mReservedUniforms.push_back("object_plane_t");

    mReservedUniforms.push_back("texture_base_color_transform"); // (GLTF)
    mReservedUniforms.push_back("texture_normal_transform"); // (GLTF)
    mReservedUniforms.push_back("texture_metallic_roughness_transform"); // (GLTF)
    mReservedUniforms.push_back("texture_occlusion_transform"); // (GLTF)
    mReservedUniforms.push_back("texture_emissive_transform"); // (GLTF)
    mReservedUniforms.push_back("base_color_texcoord"); // (GLTF)
    mReservedUniforms.push_back("emissive_texcoord"); // (GLTF)
    mReservedUniforms.push_back("normal_texcoord"); // (GLTF)
    mReservedUniforms.push_back("metallic_roughness_texcoord"); // (GLTF)
    mReservedUniforms.push_back("occlusion_texcoord"); // (GLTF)
    mReservedUniforms.push_back("gltf_node_id"); // (GLTF)
    mReservedUniforms.push_back("gltf_material_id"); // (GLTF)

    mReservedUniforms.push_back("terrain_texture_transforms"); // (GLTF)

    llassert(mReservedUniforms.size() == LLShaderMgr::TERRAIN_TEXTURE_TRANSFORMS +1);

    mReservedUniforms.push_back("viewport");

    mReservedUniforms.push_back("light_position");
    mReservedUniforms.push_back("light_direction");
    mReservedUniforms.push_back("light_attenuation");
    mReservedUniforms.push_back("light_deferred_attenuation");
    mReservedUniforms.push_back("light_diffuse");
    mReservedUniforms.push_back("light_ambient");
    mReservedUniforms.push_back("light_count");
    mReservedUniforms.push_back("light");
    mReservedUniforms.push_back("light_col");
    mReservedUniforms.push_back("far_z");

    llassert(mReservedUniforms.size() == LLShaderMgr::MULTI_LIGHT_FAR_Z+1);

    //NOTE: MUST match order in eGLSLReservedUniforms
    mReservedUniforms.push_back("proj_mat");
    mReservedUniforms.push_back("proj_near");
    mReservedUniforms.push_back("proj_p");
    mReservedUniforms.push_back("proj_n");
    mReservedUniforms.push_back("proj_origin");
    mReservedUniforms.push_back("proj_range");
    mReservedUniforms.push_back("proj_ambiance");
    mReservedUniforms.push_back("proj_shadow_idx");
    mReservedUniforms.push_back("shadow_fade");
    mReservedUniforms.push_back("proj_focus");
    mReservedUniforms.push_back("proj_lod");
    mReservedUniforms.push_back("proj_ambient_lod");

    llassert(mReservedUniforms.size() == LLShaderMgr::PROJECTOR_AMBIENT_LOD+1);

    mReservedUniforms.push_back("color");
    mReservedUniforms.push_back("emissiveColor");
    mReservedUniforms.push_back("metallicFactor");
    mReservedUniforms.push_back("roughnessFactor");
    mReservedUniforms.push_back("mirror_flag");
    mReservedUniforms.push_back("clipPlane");
    mReservedUniforms.push_back("clipSign");

    mReservedUniforms.push_back("diffuseMap");
    mReservedUniforms.push_back("altDiffuseMap");
    mReservedUniforms.push_back("specularMap");
    mReservedUniforms.push_back("metallicRoughnessMap");
    mReservedUniforms.push_back("normalMap");
    mReservedUniforms.push_back("occlusionMap");
    mReservedUniforms.push_back("emissiveMap");
    mReservedUniforms.push_back("bumpMap");
    mReservedUniforms.push_back("bumpMap2");
    mReservedUniforms.push_back("environmentMap");
    mReservedUniforms.push_back("sceneMap");
    mReservedUniforms.push_back("sceneDepth");
    mReservedUniforms.push_back("reflectionProbes");
    mReservedUniforms.push_back("irradianceProbes");
    mReservedUniforms.push_back("heroProbes");
    mReservedUniforms.push_back("cloud_noise_texture");
    mReservedUniforms.push_back("cloud_noise_texture_next");
    mReservedUniforms.push_back("lightnorm");
    mReservedUniforms.push_back("sunlight_color");
    mReservedUniforms.push_back("ambient_color");
    mReservedUniforms.push_back("sky_hdr_scale");
    mReservedUniforms.push_back("sky_sunlight_scale");
    mReservedUniforms.push_back("sky_ambient_scale");
    mReservedUniforms.push_back("classic_mode");
    mReservedUniforms.push_back("blue_horizon");
    mReservedUniforms.push_back("blue_density");
    mReservedUniforms.push_back("haze_horizon");
    mReservedUniforms.push_back("haze_density");
    mReservedUniforms.push_back("cloud_shadow");
    mReservedUniforms.push_back("density_multiplier");
    mReservedUniforms.push_back("distance_multiplier");
    mReservedUniforms.push_back("max_y");
    mReservedUniforms.push_back("glow");
    mReservedUniforms.push_back("cloud_color");
    mReservedUniforms.push_back("cloud_pos_density1");
    mReservedUniforms.push_back("cloud_pos_density2");
    mReservedUniforms.push_back("cloud_scale");
    mReservedUniforms.push_back("gamma");
    mReservedUniforms.push_back("scene_light_strength");

    llassert(mReservedUniforms.size() == LLShaderMgr::SCENE_LIGHT_STRENGTH+1);

    mReservedUniforms.push_back("center");
    mReservedUniforms.push_back("size");
    mReservedUniforms.push_back("falloff");

    mReservedUniforms.push_back("box_center");
    mReservedUniforms.push_back("box_size");


    mReservedUniforms.push_back("minLuminance");
    mReservedUniforms.push_back("maxExtractAlpha");
    mReservedUniforms.push_back("lumWeights");
    mReservedUniforms.push_back("warmthWeights");
    mReservedUniforms.push_back("warmthAmount");
    mReservedUniforms.push_back("glowStrength");
    mReservedUniforms.push_back("glowDelta");
    mReservedUniforms.push_back("glowNoiseMap");

    llassert(mReservedUniforms.size() == LLShaderMgr::GLOW_NOISE_MAP+1);


    mReservedUniforms.push_back("minimum_alpha");
    mReservedUniforms.push_back("emissive_brightness");

    // Deferred
    mReservedUniforms.push_back("shadow_matrix");
    mReservedUniforms.push_back("env_mat");
    mReservedUniforms.push_back("shadow_clip");
    mReservedUniforms.push_back("sun_wash");
    mReservedUniforms.push_back("shadow_noise");
    mReservedUniforms.push_back("blur_size");
    mReservedUniforms.push_back("ssao_radius");
    mReservedUniforms.push_back("ssao_max_radius");
    mReservedUniforms.push_back("ssao_factor");
    mReservedUniforms.push_back("ssao_factor_inv");
    mReservedUniforms.push_back("ssao_effect_mat");
    mReservedUniforms.push_back("screen_res");
    mReservedUniforms.push_back("near_clip");
    mReservedUniforms.push_back("shadow_offset");
    mReservedUniforms.push_back("shadow_bias");
    mReservedUniforms.push_back("spot_shadow_bias");
    mReservedUniforms.push_back("spot_shadow_offset");
    mReservedUniforms.push_back("sun_dir");
    mReservedUniforms.push_back("moon_dir");
    mReservedUniforms.push_back("shadow_res");
    mReservedUniforms.push_back("proj_shadow_res");
    mReservedUniforms.push_back("depth_cutoff");
    mReservedUniforms.push_back("norm_cutoff");
    mReservedUniforms.push_back("shadow_target_width");

    llassert(mReservedUniforms.size() == LLShaderMgr::DEFERRED_SHADOW_TARGET_WIDTH + 1);

    mReservedUniforms.push_back("iterationCount");
    mReservedUniforms.push_back("rayStep");
    mReservedUniforms.push_back("distanceBias");
    mReservedUniforms.push_back("depthRejectBias");
    mReservedUniforms.push_back("glossySampleCount");
    mReservedUniforms.push_back("noiseSine");
    mReservedUniforms.push_back("adaptiveStepMultiplier");

    mReservedUniforms.push_back("modelview_delta");
    mReservedUniforms.push_back("inv_modelview_delta");
    mReservedUniforms.push_back("cube_snapshot");

    mReservedUniforms.push_back("tc_scale");
    mReservedUniforms.push_back("rcp_screen_res");
    mReservedUniforms.push_back("rcp_frame_opt");
    mReservedUniforms.push_back("rcp_frame_opt2");

    mReservedUniforms.push_back("focal_distance");
    mReservedUniforms.push_back("blur_constant");
    mReservedUniforms.push_back("tan_pixel_angle");
    mReservedUniforms.push_back("magnification");
    mReservedUniforms.push_back("max_cof");
    mReservedUniforms.push_back("res_scale");
    mReservedUniforms.push_back("dof_width");
    mReservedUniforms.push_back("dof_height");

    mReservedUniforms.push_back("depthMap");
    mReservedUniforms.push_back("shadowMap0");
    mReservedUniforms.push_back("shadowMap1");
    mReservedUniforms.push_back("shadowMap2");
    mReservedUniforms.push_back("shadowMap3");
    mReservedUniforms.push_back("shadowMap4");
    mReservedUniforms.push_back("shadowMap5");

    llassert(mReservedUniforms.size() == LLShaderMgr::DEFERRED_SHADOW5+1);

    mReservedUniforms.push_back("positionMap");
    mReservedUniforms.push_back("diffuseRect");
    mReservedUniforms.push_back("specularRect");
    mReservedUniforms.push_back("emissiveRect");
    mReservedUniforms.push_back("exposureMap");
    mReservedUniforms.push_back("brdfLut");
    mReservedUniforms.push_back("noiseMap");
    mReservedUniforms.push_back("lightFunc");
    mReservedUniforms.push_back("lightMap");
    mReservedUniforms.push_back("bloomMap");
    mReservedUniforms.push_back("projectionMap");
    mReservedUniforms.push_back("norm_mat");

    mReservedUniforms.push_back("specular_color");
    mReservedUniforms.push_back("env_intensity");

    mReservedUniforms.push_back("matrixPalette");
    mReservedUniforms.push_back("translationPalette");

// <FS:CR> Import Vignette from Exodus
    mReservedUniforms.push_back("vignette");
// </FS:CR> Import Vignette from Exodus

    mReservedUniforms.push_back("screenTex");
    mReservedUniforms.push_back("screenDepth");
    mReservedUniforms.push_back("refTex");
    mReservedUniforms.push_back("exclusionTex");
    mReservedUniforms.push_back("eyeVec");
    mReservedUniforms.push_back("time");
    mReservedUniforms.push_back("waveDir1");
    mReservedUniforms.push_back("waveDir2");
    mReservedUniforms.push_back("lightDir");
    mReservedUniforms.push_back("specular");
    mReservedUniforms.push_back("lightExp");
    mReservedUniforms.push_back("waterFogColor");
    mReservedUniforms.push_back("waterFogColorLinear");
    mReservedUniforms.push_back("waterFogDensity");
    mReservedUniforms.push_back("waterFogKS");
    mReservedUniforms.push_back("refScale");
    mReservedUniforms.push_back("waterHeight");
    mReservedUniforms.push_back("waterPlane");
    mReservedUniforms.push_back("normScale");
    mReservedUniforms.push_back("fresnelScale");
    mReservedUniforms.push_back("fresnelOffset");
    mReservedUniforms.push_back("blurMultiplier");
    mReservedUniforms.push_back("sunAngle");
    mReservedUniforms.push_back("scaledAngle");
    mReservedUniforms.push_back("sunAngle2");

    mReservedUniforms.push_back("camPosLocal");
// [RLVa:KB] - @setsphere
    mReservedUniforms.push_back("rlvEffectMode");
    mReservedUniforms.push_back("rlvEffectParam1");
    mReservedUniforms.push_back("rlvEffectParam2");
    mReservedUniforms.push_back("rlvEffectParam3");
    mReservedUniforms.push_back("rlvEffectParam4");
    mReservedUniforms.push_back("rlvEffectParam5");
// [/RLV:KB]

    mReservedUniforms.push_back("gWindDir");
    mReservedUniforms.push_back("gSinWaveParams");
    mReservedUniforms.push_back("gGravity");

    mReservedUniforms.push_back("detail_0");
    mReservedUniforms.push_back("detail_1");
    mReservedUniforms.push_back("detail_2");
    mReservedUniforms.push_back("detail_3");

    mReservedUniforms.push_back("alpha_ramp");
    mReservedUniforms.push_back("paint_map");

    mReservedUniforms.push_back("detail_0_base_color");
    mReservedUniforms.push_back("detail_1_base_color");
    mReservedUniforms.push_back("detail_2_base_color");
    mReservedUniforms.push_back("detail_3_base_color");
    mReservedUniforms.push_back("detail_0_normal");
    mReservedUniforms.push_back("detail_1_normal");
    mReservedUniforms.push_back("detail_2_normal");
    mReservedUniforms.push_back("detail_3_normal");
    mReservedUniforms.push_back("detail_0_metallic_roughness");
    mReservedUniforms.push_back("detail_1_metallic_roughness");
    mReservedUniforms.push_back("detail_2_metallic_roughness");
    mReservedUniforms.push_back("detail_3_metallic_roughness");
    mReservedUniforms.push_back("detail_0_emissive");
    mReservedUniforms.push_back("detail_1_emissive");
    mReservedUniforms.push_back("detail_2_emissive");
    mReservedUniforms.push_back("detail_3_emissive");

    mReservedUniforms.push_back("baseColorFactors");
    mReservedUniforms.push_back("metallicFactors");
    mReservedUniforms.push_back("roughnessFactors");
    mReservedUniforms.push_back("emissiveColors");
    mReservedUniforms.push_back("minimum_alphas");

    mReservedUniforms.push_back("region_scale");

    mReservedUniforms.push_back("origin");
    mReservedUniforms.push_back("display_gamma");

    mReservedUniforms.push_back("inscatter");
    mReservedUniforms.push_back("sun_size");
    mReservedUniforms.push_back("fog_color");

    mReservedUniforms.push_back("transmittance_texture");
    mReservedUniforms.push_back("scattering_texture");
    mReservedUniforms.push_back("single_mie_scattering_texture");
    mReservedUniforms.push_back("irradiance_texture");
    mReservedUniforms.push_back("blend_factor");
    mReservedUniforms.push_back("moisture_level");
    mReservedUniforms.push_back("droplet_radius");
    mReservedUniforms.push_back("ice_level");
    mReservedUniforms.push_back("rainbow_map");
    mReservedUniforms.push_back("halo_map");
    mReservedUniforms.push_back("moon_brightness");
    mReservedUniforms.push_back("cloud_variance");
    mReservedUniforms.push_back("reflection_probe_ambiance");
    mReservedUniforms.push_back("max_probe_lod");
    mReservedUniforms.push_back("probe_strength");

    mReservedUniforms.push_back("sh_input_r");
    mReservedUniforms.push_back("sh_input_g");
    mReservedUniforms.push_back("sh_input_b");

    mReservedUniforms.push_back("sun_moon_glow_factor");
    mReservedUniforms.push_back("water_edge");
    mReservedUniforms.push_back("sun_up_factor");
    mReservedUniforms.push_back("moonlight_color");

    mReservedUniforms.push_back("debug_normal_draw_length");

    mReservedUniforms.push_back("edgesTex");
    mReservedUniforms.push_back("areaTex");
    mReservedUniforms.push_back("searchTex");
    mReservedUniforms.push_back("blendTex");
    // <FS:Beq> reserved uniforms for snapshot frame
    mReservedUniforms.push_back("border_color");
    mReservedUniforms.push_back("border_thickness");
    mReservedUniforms.push_back("frame_rect");
    // </FS:Beq>

    // <FS:WolfViewer> Gerstner swell — must stay in the same order as the enum tail.
    mReservedUniforms.push_back("waveAmplitude");
    mReservedUniforms.push_back("waveFrequency");
    mReservedUniforms.push_back("waveSpeed");
    mReservedUniforms.push_back("waveFade");
    mReservedUniforms.push_back("boundedWaterDepth");
    // </FS:WolfViewer>
    // <WolfViewer 2026-09-06> — must stay in the same order as the enum tail.
    mReservedUniforms.push_back("uH0");
    mReservedUniforms.push_back("uIn0");
    mReservedUniforms.push_back("uIn1");
    mReservedUniforms.push_back("uPrev");
    mReservedUniforms.push_back("fftDisp0");
    mReservedUniforms.push_back("fftDisp1");
    mReservedUniforms.push_back("fftDeriv0");
    mReservedUniforms.push_back("fftDeriv1");
    mReservedUniforms.push_back("wakeSampler");
    mReservedUniforms.push_back("wolfDepthField");
    mReservedUniforms.push_back("wolfExposureField");
    mReservedUniforms.push_back("wolfZoneField");   // [WAVES 2026-09-07] wolfwavezones.cpp
    mReservedUniforms.push_back("wolfCausticTex0");
    mReservedUniforms.push_back("wolfCausticTex1");
    mReservedUniforms.push_back("terrain_patch_origin");   // [HUGE REGIONS 2026-09-20] lldrawpoolterrain.cpp
    mReservedUniforms.push_back("wolfPaintMap");    // [TERRAIN PAINT 2026-09-10] wolfterrainpaint.cpp
    mReservedUniforms.push_back("wolfPaintTex0");
    mReservedUniforms.push_back("wolfPaintTex1");
    mReservedUniforms.push_back("wolfPaintTex2");
    mReservedUniforms.push_back("wolfPaintTex3");
    mReservedUniforms.push_back("wolfPaintTex4");   // [6 SLOTS 2026-09-19] WolfTerrainPaint::SLOTS = 6
    mReservedUniforms.push_back("wolfPaintTex5");
    mReservedUniforms.push_back("wolfShelterMap");  // [SNOW COVER 2026-09-18] wolfweather.cpp
    mReservedUniforms.push_back("wolfAuroraLUT");   // [WOLF AURORA 2026-10-12] wolfaurora.cpp
    mReservedUniforms.push_back("wolf_phys");   // [WOLF ENV 2026-10-12 physical]
    mReservedUniforms.push_back("wolf_sunlit");
    mReservedUniforms.push_back("wolf_amb_up");
    mReservedUniforms.push_back("wolf_amb_down");
    mReservedUniforms.push_back("wolf_up");
    mReservedUniforms.push_back("wolf_fullbright");
    mReservedUniforms.push_back("wolf_emissive");
    mReservedUniforms.push_back("wolf_light_h");
    mReservedUniforms.push_back("higher_order_scattering_texture");   // [WOLF ENV TAKRAM 2026-10-12]
    mReservedUniforms.push_back("shadowBuffer");
    mReservedUniforms.push_back("wolfTerrainLayers");   // [WOLF TERRAIN TEXTURES 2026-10-16] wolfterrainlayers.cpp
    mReservedUniforms.push_back("wolfDry");             // [WOLF SEA TUNNEL 2026-10-28] waterFogF.glsl, wolfdryvolumes.cpp
    mReservedUniforms.push_back("wolfDryCount");
    mReservedUniforms.push_back("wolfHull");            // [WOLF DRY HULLS 2026-10-28] waterFogF.glsl, wolfdryvolumes.cpp
    mReservedUniforms.push_back("wolfFogOverlay");      // [WolfViewer 2026-10-29 ticket 349] wolftk/atmosphereLibF.glsl wolfTkNativeFog
    mReservedUniforms.push_back("wolfFogSigma");
    mReservedUniforms.push_back("wolfSnowTrackMap");
    // </WolfViewer>

    llassert(mReservedUniforms.size() == END_RESERVED_UNIFORMS);

    std::set<std::string> dupe_check;

    for (U32 i = 0; i < mReservedUniforms.size(); ++i)
    {
        if (dupe_check.find(mReservedUniforms[i]) != dupe_check.end())
        {
            LL_ERRS() << "Duplicate reserved uniform name found: " << mReservedUniforms[i] << LL_ENDL;
        }
        dupe_check.insert(mReservedUniforms[i]);
    }
}

// [VULKAN BACKEND 2026-11-08] The same search loadShaderFile does (:600-627): class shader_level down to 1, the first file that exists.
const std::set<std::string>* LLShaderMgr::wolfVkFileWords(const std::string& filename, S32 found_level)
{
    const std::string key = std::to_string(found_level) + "|" + filename;
    auto it = mWolfVkFileWords.find(key);
    if (it != mWolfVkFileWords.end()) return &it->second;
    std::stringstream fname;
    fname << getShaderDirPrefix() << found_level << gDirUtilp->getDirDelimiter() << filename;   // as loadShaderFile opens it
    std::string raw;
    if (!wolfReadDiskFileText(fname.str(), raw))
    {
        if (found_level != 1 || (!WolfCoreLoader::readVaultShader(filename, raw) && !wolfOpenSourceShaderStub(filename, raw)))
        {
            return nullptr;
        }
    }
    std::vector<std::string> lines;
    wolfExpandLines(getShaderDirPrefix(), raw, 0, lines, fname.str());
    std::string body;
    for (const std::string& l : lines)
    {
        body += l;
    }
    // shader_check.py _name_in: a name is used when it is not preceded or followed by [A-Za-z0-9_], i.e. it is one of
    // the maximal runs of those characters
    std::set<std::string> words;
    size_t i = 0;
    while (i < body.size())
    {
        size_t j = i;
        while (j < body.size() && WolfVkShaderMirror::isWordChar(body[j])) ++j;
        if (j > i)
        {
            words.insert(body.substr(i, j - i));
            i = j;
        }
        else
        {
            ++i;
        }
    }
    return &(mWolfVkFileWords[key] = std::move(words));
}

bool LLShaderMgr::wolfVkFindShaderClass(const std::string& filename, S32 shader_level, S32& found_level)
{
    for (S32 gpu_class = shader_level; gpu_class > 0; gpu_class--)
    {
        std::stringstream fname;
        fname << getShaderDirPrefix();
        fname << gpu_class << gDirUtilp->getDirDelimiter() << filename;
        if (gDirUtilp->fileExists(fname.str()))
        {
            found_level = gpu_class;
            return true;
        }
    }
    std::string tmp;
    if (WolfCoreLoader::readVaultShader(filename, tmp) || wolfOpenSourceShaderStub(filename, tmp))
    {
        found_level = 1;
        return true;
    }
    found_level = 0;
    return false;
}
