/**
 * @file wolfvkshader.cpp
 * @brief LLGLSLShader's Vulkan side (facade delegating to WolfCore v1.4.0 C ABI).
 *
 * [VULKAN BACKEND 2026-11-08]
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer Source Code
 * Copyright (C) 2026, IntelligentWolf Ltd
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "linden_common.h"
#include "wolfvkshader.h"
#include "wolfcoreloader.h"
#include "wolfvkdevice.h"
#include "wolfvkhandlecast.h"
#include "llglslshader.h"
#include "llshadermgr.h"
#include "llgl.h"
#include "llfile.h"
#include "lldir.h"   // gDirUtilp

#include <cstring>
#include <locale>    // std::locale::classic (spec constants)
#include <mutex>
#include <sstream>
#include <unordered_map>

#ifndef WOLFVK_TRANSFORM_MD5
#define WOLFVK_TRANSFORM_MD5 ""
#endif

namespace
{
// Referenced directly by checkStore() below so compilers, LTO, and strip/strip -S
// cannot discard it; packaging and CI verify it matches app_settings/shaders/spv/stamp.json.
// Use an integer length (no separate prefix literal) so only this single tagged string exists in .rodata.
const char sWolfVkExpectedTransformTag[] = "WOLFVK_EXPECTED_TRANSFORM_MD5=" WOLFVK_TRANSFORM_MD5;
constexpr size_t WOLFVK_EXPECTED_TRANSFORM_PREFIX_LEN = 30u; // len("WOLFVK_EXPECTED_TRANSFORM_MD5=")
static_assert(sizeof(sWolfVkExpectedTransformTag) - 1u >= WOLFVK_EXPECTED_TRANSFORM_PREFIX_LEN, "prefix length");
}

// ---------------------------------------------------------------------------------------------------------------
// WolfVkFrameUniforms

WolfVkFrameUniforms::~WolfVkFrameUniforms()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->frame_uniforms_destroy_handle(mImpl);
        }
        mImpl = nullptr;
    }
}

bool WolfVkFrameUniforms::init(WolfVkDevice& device, VkDeviceSize bytes_per_frame, std::string& error)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle)
    {
        error = "WolfCore Vulkan runtime not available";
        return false;
    }
    if (!mImpl) mImpl = vk->frame_uniforms_create_handle();
    if (!mImpl)
    {
        error = "failed to allocate WolfCore frame uniforms handle";
        return false;
    }
    char err[512] = {};
    const bool ok = vk->frame_uniforms_init(mImpl, dev_handle, static_cast<uint64_t>(bytes_per_frame), err, sizeof(err)) != 0u;
    if (!ok) error = WolfVkCast::copyError(err, "frame uniforms init failed");
    return ok;
}

void WolfVkFrameUniforms::destroy()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->frame_uniforms_destroy(mImpl);
    }
}

void WolfVkFrameUniforms::beginFrame(uint32_t frame_index)
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->frame_uniforms_begin_frame(mImpl, frame_index);
    }
}

void WolfVkFrameUniforms::resetPools()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->frame_uniforms_reset_pools(mImpl);
    }
}

bool WolfVkFrameUniforms::needBind(VkCommandBuffer cmd, uint32_t set_index, VkPipelineLayout layout, VkDescriptorSet set, const uint32_t* offsets, uint32_t offset_count)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (!vk || !mImpl) || vk->frame_uniforms_need_bind(mImpl, static_cast<void*>(cmd), set_index, WolfVkCast::toU64(layout), WolfVkCast::toU64(set), offsets, offset_count) != 0u;
}

bool WolfVkFrameUniforms::needPushConstants(VkCommandBuffer cmd, VkPipelineLayout layout)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (!vk || !mImpl) || vk->frame_uniforms_need_push_constants(mImpl, static_cast<void*>(cmd), WolfVkCast::toU64(layout)) != 0u;
}

void WolfVkFrameUniforms::forgetBound()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi()) vk->frame_uniforms_forget_bound(mImpl);
    }
}

bool WolfVkFrameUniforms::push(const void* data, VkDeviceSize size, VkDeviceSize& offset, bool essential)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl) return false;
    uint64_t off_u64 = 0;
    const bool ok = vk->frame_uniforms_push(mImpl, data, static_cast<uint64_t>(size), &off_u64, essential ? 1u : 0u) != 0u;
    offset = static_cast<VkDeviceSize>(off_u64);
    return ok;
}

VkBuffer WolfVkFrameUniforms::buffer() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? WolfVkCast::fromU64<VkBuffer>(vk->frame_uniforms_buffer(mImpl)) : VK_NULL_HANDLE;
}

VkDescriptorSet WolfVkFrameUniforms::allocate(VkDescriptorSetLayout layout)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? WolfVkCast::fromU64<VkDescriptorSet>(vk->frame_uniforms_allocate(mImpl, WolfVkCast::toU64(layout))) : VK_NULL_HANDLE;
}

VkDeviceSize WolfVkFrameUniforms::used() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? static_cast<VkDeviceSize>(vk->frame_uniforms_used(mImpl)) : 0;
}

VkDeviceSize WolfVkFrameUniforms::capacity() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? static_cast<VkDeviceSize>(vk->frame_uniforms_capacity(mImpl)) : 0;
}

uint64_t WolfVkFrameUniforms::epoch() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->frame_uniforms_epoch(mImpl) : 0u;
}

// ---------------------------------------------------------------------------------------------------------------
// Recipe keys & SPIR-V file loading

namespace
{
    bool readSpv(const std::string& path, std::vector<uint32_t>& words)
    {
        llifstream in(path, std::ios::binary | std::ios::ate);
        if (!in.is_open()) return false;
        const std::streamsize size = in.tellg();
        if (size <= 0 || (size % 4) != 0) return false;
        words.resize(static_cast<size_t>(size) / 4);
        in.seekg(0);
        in.read(reinterpret_cast<char*>(words.data()), size);
        return in.good() || in.eof();
    }

    std::string resolveSpvKey(const std::string& spv_dir, const std::string& key)
    {
        static std::mutex sAliasMutex;
        static std::string sLoadedDir;
        static std::unordered_map<std::string, std::string> sAliases;

        std::lock_guard<std::mutex> lock(sAliasMutex);
        if (sLoadedDir != spv_dir)
        {
            sAliases.clear();
            sLoadedDir = spv_dir;
            const std::string alias_path = spv_dir + gDirUtilp->getDirDelimiter() + "aliases.txt";
            llifstream in(alias_path);
            std::string recipe_key, spv_key;
            while (in >> recipe_key >> spv_key)
            {
                sAliases.emplace(std::move(recipe_key), std::move(spv_key));
            }
        }
        const auto it = sAliases.find(key);
        return (it != sAliases.end()) ? it->second : key;
    }

    const WolfVkSpirv::BlockMember* findMemberInBlock(const WolfVkSpirv::UniformBlock* u, const std::string& name)
    {
        if (!u) return nullptr;
        for (const WolfVkSpirv::BlockMember& member : u->mMembers)
        {
            if (member.mName == name) return &member;
        }
        return nullptr;
    }

    void convertImageInfos(
        const VkDescriptorImageInfo*             src,
        uint32_t                                 count,
        WolfCoreVkDescriptorImageInfo            stack_dst[64],
        std::vector<WolfCoreVkDescriptorImageInfo>& heap_dst,
        const WolfCoreVkDescriptorImageInfo*&    out_ptr)
    {
        if (!src || count == 0u)
        {
            out_ptr = nullptr;
            return;
        }
        WolfCoreVkDescriptorImageInfo* dst = stack_dst;
        if (count > 64u)
        {
            heap_dst.resize(count);
            dst = heap_dst.data();
        }
        for (uint32_t i = 0u; i < count; ++i)
        {
            dst[i].sampler      = WolfVkCast::toU64(src[i].sampler);
            dst[i].image_view   = WolfVkCast::toU64(src[i].imageView);
            dst[i].image_layout = static_cast<uint32_t>(src[i].imageLayout);
            dst[i].reserved     = 0u;
        }
        out_ptr = dst;
    }

    WolfCoreVkDescriptorImageInfo toCoreImageInfo(const VkDescriptorImageInfo& info)
    {
        WolfCoreVkDescriptorImageInfo out{};
        out.sampler      = WolfVkCast::toU64(info.sampler);
        out.image_view   = WolfVkCast::toU64(info.imageView);
        out.image_layout = static_cast<uint32_t>(info.imageLayout);
        return out;
    }
} // namespace

std::string WolfVkShaderMirror::versionLine(bool geometry_shader)
{
    const S32 major_version = gGLManager.mGLSLVersionMajor;
    const S32 minor_version = gGLManager.mGLSLVersionMinor;
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        char buf[64] = {};
        const int32_t len = vk->shader_version_line(major_version, minor_version, geometry_shader ? 1u : 0u, buf, sizeof(buf));
        if (len > 0) return std::string(buf, static_cast<size_t>(len));
    }
    if (major_version >= 4)
    {
        return minor_version >= 20 ? "#version 420\n" : "#version 400\n";
    }
    if (major_version == 3)
    {
        return minor_version <= 29 ? "#version 150\n" : "#version 330\n";
    }
    return (geometry_shader || minor_version >= 50) ? "#version 150\n" : "#version 140\n";
}

std::map<std::string, std::string> WolfVkShaderMirror::usedDefines(const std::set<std::string>& words, const std::map<std::string, std::string>& defines)
{
    std::map<std::string, std::string> used;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || defines.empty()) return used;

    std::vector<const char*> word_ptrs;
    word_ptrs.reserve(words.size());
    for (const std::string& w : words) word_ptrs.push_back(w.c_str());

    std::vector<const char*> def_keys, def_vals;
    def_keys.reserve(defines.size());
    def_vals.reserve(defines.size());
    for (const auto& kv : defines)
    {
        def_keys.push_back(kv.first.c_str());
        def_vals.push_back(kv.second.c_str());
    }

    std::vector<uint32_t> idxs(defines.size(), 0u);
    const size_t n = vk->shader_used_defines(
        word_ptrs.data(), word_ptrs.size(),
        def_keys.data(), def_vals.data(), def_keys.size(),
        idxs.data(), idxs.size());
    const size_t cap = std::min(n, idxs.size());
    for (size_t i = 0u; i < cap; ++i)
    {
        const uint32_t idx = idxs[i];
        if (idx < def_keys.size())
        {
            used.emplace(def_keys[idx], def_vals[idx]);
        }
    }
    return used;
}

bool WolfVkShaderMirror::specConstant(const std::string& define_name, uint32_t& id)
{
    if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
    {
        return vk->shader_spec_constant(define_name.c_str(), &id) != 0u;
    }
    return false;
}

std::string WolfVkShaderMirror::unitRecipe(const std::string& stage, const std::string& filename, int found_level, const std::string& version_line,
                                           const std::map<std::string, std::string>* defines, int channels, bool amd, bool old_select)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return std::string();

    std::vector<const char*> def_keys, def_vals;
    if (defines)
    {
        def_keys.reserve(defines->size());
        def_vals.reserve(defines->size());
        for (const auto& kv : *defines)
        {
            def_keys.push_back(kv.first.c_str());
            def_vals.push_back(kv.second.c_str());
        }
    }

    const int32_t need = vk->shader_unit_recipe(
        stage.c_str(), filename.c_str(), found_level, version_line.c_str(),
        def_keys.empty() ? nullptr : def_keys.data(),
        def_vals.empty() ? nullptr : def_vals.data(),
        def_keys.size(), channels, amd ? 1u : 0u, old_select ? 1u : 0u, nullptr, 0u);
    if (need <= 0) return std::string();

    std::string out(static_cast<size_t>(need) + 1u, '\0');
    vk->shader_unit_recipe(
        stage.c_str(), filename.c_str(), found_level, version_line.c_str(),
        def_keys.empty() ? nullptr : def_keys.data(),
        def_vals.empty() ? nullptr : def_vals.data(),
        def_keys.size(), channels, amd ? 1u : 0u, old_select ? 1u : 0u, out.data(), out.size());
    out.resize(static_cast<size_t>(need));
    return out;
}

std::string WolfVkShaderMirror::programKey(const std::vector<std::string>& unit_recipes)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return std::string();

    std::vector<const char*> ptrs;
    ptrs.reserve(unit_recipes.size());
    for (const std::string& r : unit_recipes) ptrs.push_back(r.c_str());

    char hex[64] = {};
    const int32_t len = vk->shader_program_key(ptrs.empty() ? nullptr : ptrs.data(), ptrs.size(), hex, sizeof(hex));
    return len > 0 ? std::string(hex, static_cast<size_t>(len)) : std::string();
}

std::string WolfVkShaderMirror::shaderTreeMD5(const std::string& shaders_dir)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk) return std::string();

    char hex[64] = {};
    const int32_t len = vk->shader_tree_md5(shaders_dir.c_str(), hex, sizeof(hex));
    return len > 0 ? std::string(hex, static_cast<size_t>(len)) : std::string();
}

bool WolfVkShaderMirror::checkStore(const std::string& spv_dir, std::string& line)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk)
    {
        line = "WolfCore Vulkan runtime not available";
        return false;
    }
    char buf[2048] = {};
    const char* expected_transform = sWolfVkExpectedTransformTag + WOLFVK_EXPECTED_TRANSFORM_PREFIX_LEN;
    const bool ok = vk->shader_check_store(spv_dir.c_str(), expected_transform, buf, sizeof(buf)) != 0u;
    line = buf;
    return ok;
}

// ---------------------------------------------------------------------------------------------------------------
// WolfVkShaderMirror

void WolfVkShaderMirror::syncResolvedSamplers(const WolfCoreVkApi* vk)
{
    mResolvedSamplers.clear();
    mMaxSamplerBinding = 0u;
    if (!vk || !mImpl) return;

    const uint32_t n = vk->shader_mirror_resolved_sampler_count(mImpl, &mMaxSamplerBinding);
    mResolvedSamplers.reserve(n);
    for (uint32_t i = 0u; i < n; ++i)
    {
        WolfCoreVkResolvedSampler cs{};
        vk->shader_mirror_get_resolved_sampler(mImpl, i, &cs);
        ResolvedSampler rs{};
        rs.mBinding   = cs.binding;
        rs.mArraySize = cs.array_size;
        rs.mDim       = cs.dim;
        rs.mArrayed   = cs.arrayed != 0u;
        rs.mShadow    = cs.shadow != 0u;
        rs.mChannel   = cs.channel;
        mResolvedSamplers.push_back(rs);
    }
}

WolfVkShaderMirror* WolfVkShaderMirror::create(WolfVkDevice& device, LLGLSLShader* shader, const std::string& spv_dir, std::string& error)
{
    if (!shader)
    {
        error = "no shader";
        return nullptr;
    }
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    WolfCoreVkDevice* dev_handle = device.nativeHandle();
    if (!vk || !dev_handle)
    {
        error = "WolfCore Vulkan runtime not available";
        return nullptr;
    }
    {
        std::string store_line;
        if (!checkStore(spv_dir, store_line))
        {
            error = shader->mName + ": " + store_line;
            return nullptr;
        }
    }
    LLShaderMgr* mgr = LLShaderMgr::instance();
    const bool amd = gGLManager.mIsAMD;
#if LL_DARWIN
    const bool old_select = !gGLManager.mIsApple;
#else
    const bool old_select = false;
#endif
    std::vector<std::string> recipes;
    bool has_geometry = false;
    for (const auto& file : shader->mShaderFiles)
    {
        const bool wolf_unit = file.first.compare(0, 7, "wolftk/") == 0;
        const int channels = wolf_unit ? 0 : shader->mFeatures.mIndexedTextureChannels;
        const bool geometry = file.second == GL_GEOMETRY_SHADER;
        has_geometry = has_geometry || geometry;
        const std::string stage = (file.second == GL_VERTEX_SHADER) ? "vert" : (geometry ? "geom" : "frag");
        int found = 0;
        if (!mgr->wolfVkFindShaderClass(file.first, shader->mShaderLevel, found))
        {
            error = shader->mName + ": shader file " + file.first + " not found below class " + std::to_string(shader->mShaderLevel);
            return nullptr;
        }
        const std::set<std::string>* words = mgr->wolfVkFileWords(file.first, found);
        if (!words)
        {
            error = shader->mName + ": shader file " + file.first + " (class " + std::to_string(found) + ") could not be read for its recipe";
            return nullptr;
        }
        const std::map<std::string, std::string> used = usedDefines(*words, shader->mDefines);
        recipes.push_back(unitRecipe(stage, file.first, found, versionLine(geometry), &used, channels, amd, old_select));
    }
    for (const auto& feature : shader->mWolfVkFeatureObjects)
    {
        const std::string stage = (feature.second == GL_VERTEX_SHADER) ? "vert" : "frag";
        auto it = mgr->mWolfVkUnitRecipes.find(stage + "|" + feature.first);
        if (it == mgr->mWolfVkUnitRecipes.end())
        {
            error = shader->mName + ": no recipe recorded for the shared object " + feature.first + " (" + stage + ")";
            return nullptr;
        }
        recipes.push_back(it->second);
    }
    const std::string key = programKey(recipes);
    const std::string spv_key = resolveSpvKey(spv_dir, key);
    const std::string vert_path = spv_dir + gDirUtilp->getDirDelimiter() + spv_key + ".vert.spv";
    const std::string frag_path = spv_dir + gDirUtilp->getDirDelimiter() + spv_key + ".frag.spv";
    const std::string geom_path = spv_dir + gDirUtilp->getDirDelimiter() + spv_key + ".geom.spv";
    std::vector<uint32_t> vert, geom, frag;
    if (!readSpv(vert_path, vert) || !readSpv(frag_path, frag) || (has_geometry && !readSpv(geom_path, geom)))
    {
        error = "no SPIR-V for \"" + shader->mName + "\" (key " + key +
                (spv_key != key ? " -> " + spv_key : "") + ", " +
                (has_geometry ? geom_path : vert_path) + "); recipe:";
        for (const std::string& r : recipes) error += "\n    " + r;
        return nullptr;
    }

    WolfVkShaderMirror* m = new WolfVkShaderMirror();
    m->mKey = key;
    if (!m->mProgram.create(device, shader->mName, vert, geom, frag, error))
    {
        delete m;
        return nullptr;
    }
    for (const auto* table : { &shader->mDefines, &LLGLSLShader::sGlobalDefines })
    {
        for (const auto& kv : *table)
        {
            uint32_t spec_id = 0;
            if (!specConstant(kv.first, spec_id) || m->mProgram.hasSpecConstant(spec_id)) continue;
            std::istringstream in(kv.second);
            in.imbue(std::locale::classic());
            double value = 0.0;
            in >> value;
            if (in.fail())
            {
                error = shader->mName + ": specialization-constant define " + kv.first + " = \"" + kv.second + "\" is not a number";
                delete m;
                return nullptr;
            }
            m->mProgram.setSpecConstant(spec_id, static_cast<float>(value));
        }
    }

    m->mImpl = vk->shader_mirror_create(dev_handle, m->mProgram.nativeHandle(), key.c_str(), shader->mName.c_str());
    if (!m->mImpl)
    {
        error = shader->mName + ": failed to create WolfCore shader mirror";
        delete m;
        return nullptr;
    }
    m->syncResolvedSamplers(vk);
    LL_INFOS("Vulkan") << "Shader mirror for \"" << shader->mName << "\": key " << key << ", "
                       << m->mProgram.samplers().size() << " samplers declared, "
                       << m->mProgram.samplerSlots().size() << " used" << LL_ENDL;
    return m;
}

WolfVkShaderMirror::~WolfVkShaderMirror()
{
    if (mImpl)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            vk->shader_mirror_destroy(mImpl);
        }
        mImpl = nullptr;
    }
    mProgram.destroy();
}

void WolfVkShaderMirror::syncFromGL(uint32_t gl_program)
{
    if (!gl_program || !mImpl) return;
    GLint active = 0, max_len = 0;
    glGetProgramiv(gl_program, GL_ACTIVE_UNIFORMS, &active);
    glGetProgramiv(gl_program, GL_ACTIVE_UNIFORM_MAX_LENGTH, &max_len);
    if (active <= 0 || max_len <= 0) return;
    std::vector<char> buf(static_cast<size_t>(max_len) + 1, 0);
    std::vector<uint32_t> words;
    for (GLint i = 0; i < active; ++i)
    {
        GLint size = 0;
        GLenum type = 0;
        GLsizei len = 0;
        glGetActiveUniform(gl_program, static_cast<GLuint>(i), max_len, &len, &size, &type, buf.data());
        if (len <= 0 || size <= 0) continue;
        std::string name(buf.data(), static_cast<size_t>(len));
        if (name.compare(0, 3, "gl_") == 0) continue;
        const bool array = name.size() > 3 && name.compare(name.size() - 3, 3, "[0]") == 0;
        const std::string base = array ? name.substr(0, name.size() - 3) : name;
        Kind kind = Kind::F1;
        uint32_t comps = 1;
        bool integer = false;
        switch (type)
        {
        case GL_FLOAT: kind = Kind::F1; comps = 1; break;
        case GL_FLOAT_VEC2: kind = Kind::F2; comps = 2; break;
        case GL_FLOAT_VEC3: kind = Kind::F3; comps = 3; break;
        case GL_FLOAT_VEC4: kind = Kind::F4; comps = 4; break;
        case GL_INT: case GL_BOOL: kind = Kind::I1; comps = 1; integer = true; break;
        case GL_INT_VEC2: case GL_BOOL_VEC2: kind = Kind::I2; comps = 2; integer = true; break;
        case GL_INT_VEC4: case GL_BOOL_VEC4: kind = Kind::I4; comps = 4; integer = true; break;
        case GL_UNSIGNED_INT_VEC4: kind = Kind::U4; comps = 4; integer = true; break;
        case GL_FLOAT_MAT2: kind = Kind::M2; comps = 4; break;
        case GL_FLOAT_MAT3: kind = Kind::M3; comps = 9; break;
        case GL_FLOAT_MAT3x4: kind = Kind::M3x4; comps = 12; break;
        case GL_FLOAT_MAT4: kind = Kind::M4; comps = 16; break;
        case GL_SAMPLER_1D: case GL_SAMPLER_2D: case GL_SAMPLER_3D: case GL_SAMPLER_CUBE: case GL_SAMPLER_1D_SHADOW: case GL_SAMPLER_2D_SHADOW:
        case GL_SAMPLER_2D_RECT: case GL_SAMPLER_2D_RECT_SHADOW: case GL_SAMPLER_2D_ARRAY: case GL_SAMPLER_2D_ARRAY_SHADOW:
        case GL_SAMPLER_CUBE_MAP_ARRAY: case GL_SAMPLER_2D_MULTISAMPLE:
            kind = Kind::I1; comps = 1; integer = true; break;
        default:
            continue;
        }
        words.assign(static_cast<size_t>(size) * comps, 0u);
        bool any = false;
        for (GLint e = 0; e < size; ++e)
        {
            const std::string element = array ? base + "[" + std::to_string(e) + "]" : name;
            const GLint loc = glGetUniformLocation(gl_program, element.c_str());
            if (loc < 0) continue;
            if (integer) glGetUniformiv(gl_program, loc, reinterpret_cast<GLint*>(words.data() + static_cast<size_t>(e) * comps));
            else glGetUniformfv(gl_program, loc, reinterpret_cast<GLfloat*>(words.data() + static_cast<size_t>(e) * comps));
            any = true;
        }
        if (any) set(base, kind, static_cast<uint32_t>(size), words.data(), false);
    }
}

int32_t WolfVkShaderMirror::samplerChannel(const std::string& sampler_name) const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    return (vk && mImpl) ? vk->shader_mirror_sampler_channel(mImpl, sampler_name.c_str()) : -1;
}

const WolfVkSpirv::BlockMember* WolfVkShaderMirror::vertexMember(const std::string& name) const
{
    const WolfVkProgram::Stage& vs = mProgram.vertex();
    if (const auto* m = findMemberInBlock(vs.mUniforms, name)) return m;
    return findMemberInBlock(vs.mPushConstants, name);
}

bool WolfVkShaderMirror::debugMember(const std::string& name, std::vector<float>& out_floats, std::string& out_where) const
{
    out_floats.clear();
    out_where.clear();
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl) return false;

    float floats_buf[64] = {};
    uint32_t float_count = 0u;
    char where_buf[128] = {};
    if (vk->shader_mirror_debug_member(mImpl, name.c_str(), floats_buf, 64u, &float_count, where_buf, sizeof(where_buf)) == 0u)
    {
        return false;
    }
    const uint32_t n = std::min<uint32_t>(float_count, 64u);
    out_floats.assign(floats_buf, floats_buf + n);
    out_where = where_buf;
    return true;
}

std::string WolfVkShaderMirror::describeUniforms() const
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl) return std::string();

    const int32_t need = vk->shader_mirror_describe_uniforms(mImpl, nullptr, 0u);
    if (need <= 0) return std::string();

    std::string out(static_cast<size_t>(need) + 1u, '\0');
    vk->shader_mirror_describe_uniforms(mImpl, out.data(), out.size());
    out.resize(static_cast<size_t>(need));
    return out;
}

void WolfVkShaderMirror::set(const std::string& name, Kind kind, uint32_t count, const void* data, bool transpose)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !data || count == 0u) return;
    if (vk->shader_mirror_set(mImpl, name.c_str(), static_cast<uint32_t>(kind), count, data, transpose ? 1u : 0u) != 0u)
    {
        syncResolvedSamplers(vk);
    }
}

void WolfVkShaderMirror::setReserved(uint32_t index, const std::string& name, Kind kind, uint32_t count, const void* data, bool transpose)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !data || count == 0u) return;
    if (vk->shader_mirror_set_reserved(mImpl, index, name.c_str(), static_cast<uint32_t>(kind), count, data, transpose ? 1u : 0u) != 0u)
    {
        syncResolvedSamplers(vk);
    }
}

bool WolfVkShaderMirror::prepareUniforms(WolfVkFrameUniforms& ring, const uint8_t*& out_push_data, uint32_t& out_push_size,
                                         VkDescriptorSet& out_set0, uint32_t out_offsets[2], uint32_t& out_offset_count)
{
    out_push_data = nullptr;
    out_push_size = 0;
    out_set0 = VK_NULL_HANDLE;
    out_offsets[0] = out_offsets[1] = 0;
    out_offset_count = 0;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !ring.nativeHandle()) return false;

    uint64_t set0_u64 = 0u;
    const bool ok = vk->shader_mirror_prepare_uniforms(
        mImpl, ring.nativeHandle(), &out_push_data, &out_push_size, &set0_u64, out_offsets, &out_offset_count) != 0u;
    out_set0 = WolfVkCast::fromU64<VkDescriptorSet>(set0_u64);
    return ok;
}

bool WolfVkShaderMirror::bindUniforms(VkCommandBuffer cmd, WolfVkFrameUniforms& ring)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !ring.nativeHandle()) return false;
    return vk->shader_mirror_bind_uniforms(mImpl, static_cast<void*>(cmd), ring.nativeHandle()) != 0u;
}

bool WolfVkShaderMirror::prepareSamplers(WolfVkFrameUniforms& ring, const VkDescriptorImageInfo* by_binding, uint32_t binding_count,
                                         const VkDescriptorImageInfo& fallback, VkDescriptorSet& out_set1)
{
    out_set1 = VK_NULL_HANDLE;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !ring.nativeHandle()) return false;

    WolfCoreVkDescriptorImageInfo stack_infos[64];
    std::vector<WolfCoreVkDescriptorImageInfo> heap_infos;
    const WolfCoreVkDescriptorImageInfo* ptr = nullptr;
    convertImageInfos(by_binding, binding_count, stack_infos, heap_infos, ptr);
    const WolfCoreVkDescriptorImageInfo fb = toCoreImageInfo(fallback);
    uint64_t set1_u64 = 0u;
    const bool ok = vk->shader_mirror_prepare_samplers(mImpl, ring.nativeHandle(), ptr, binding_count, &fb, &set1_u64) != 0u;
    out_set1 = WolfVkCast::fromU64<VkDescriptorSet>(set1_u64);
    return ok;
}

bool WolfVkShaderMirror::bindSamplers(VkCommandBuffer cmd, WolfVkFrameUniforms& ring, const std::vector<VkDescriptorImageInfo>& by_binding, const VkDescriptorImageInfo& fallback)
{
    return bindSamplers(cmd, ring, by_binding.data(), static_cast<uint32_t>(by_binding.size()), fallback);
}

bool WolfVkShaderMirror::bindSamplers(VkCommandBuffer cmd, WolfVkFrameUniforms& ring, const VkDescriptorImageInfo* by_binding, uint32_t binding_count, const VkDescriptorImageInfo& fallback)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !ring.nativeHandle()) return false;

    WolfCoreVkDescriptorImageInfo stack_infos[64];
    std::vector<WolfCoreVkDescriptorImageInfo> heap_infos;
    const WolfCoreVkDescriptorImageInfo* ptr = nullptr;
    convertImageInfos(by_binding, binding_count, stack_infos, heap_infos, ptr);
    const WolfCoreVkDescriptorImageInfo fb = toCoreImageInfo(fallback);
    return vk->shader_mirror_bind_samplers(mImpl, static_cast<void*>(cmd), ring.nativeHandle(), ptr, binding_count, &fb) != 0u;
}

bool WolfVkShaderMirror::prepareBlocks(WolfVkFrameUniforms& ring, const uint32_t* offsets, uint32_t count,
                                       VkDescriptorSet& out_set2, uint32_t out_sorted[8], uint32_t& out_sorted_count)
{
    out_set2 = VK_NULL_HANDLE;
    out_sorted_count = 0;
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !ring.nativeHandle()) return false;

    uint64_t set2_u64 = 0u;
    const bool ok = vk->shader_mirror_prepare_blocks(
        mImpl, ring.nativeHandle(), offsets, count, &set2_u64, out_sorted, &out_sorted_count) != 0u;
    out_set2 = WolfVkCast::fromU64<VkDescriptorSet>(set2_u64);
    return ok;
}

bool WolfVkShaderMirror::bindBlocks(VkCommandBuffer cmd, WolfVkFrameUniforms& ring, const std::vector<uint32_t>& offsets)
{
    return bindBlocks(cmd, ring, offsets.data(), static_cast<uint32_t>(offsets.size()));
}

bool WolfVkShaderMirror::bindBlocks(VkCommandBuffer cmd, WolfVkFrameUniforms& ring, const uint32_t* offsets, uint32_t count)
{
    const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
    if (!vk || !mImpl || !ring.nativeHandle()) return false;
    return vk->shader_mirror_bind_blocks(mImpl, static_cast<void*>(cmd), ring.nativeHandle(), offsets, count) != 0u;
}
