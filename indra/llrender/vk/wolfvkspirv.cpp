/**
 * @file wolfvkspirv.cpp
 * @brief Thin facade delegating SPIR-V reflection to WolfCore.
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
#include "wolfvkspirv.h"
#include "wolfcoreloader.h"
#include "wolfvkhandlecast.h"

namespace WolfVkSpirv
{
    void hydrateFromNative(const WolfCoreVkApi* vk, WolfCoreVkSpirvModule* native_mod, Module& out)
    {
        out = Module{};
        if (!vk || !native_mod) return;
        const char* entry = nullptr;
        uint32_t n_blocks = 0, n_samplers = 0, n_inputs = 0, n_outputs = 0;
        vk->spirv_module_info(native_mod, &out.mExecutionModel, &entry, &n_blocks, &n_samplers, &n_inputs, &n_outputs);
        out.mEntryPoint = entry ? entry : "";

        out.mBlocks.resize(n_blocks);
        for (uint32_t i = 0; i < n_blocks; ++i)
        {
            UniformBlock& b = out.mBlocks[i];
            const char* bname = nullptr;
            uint8_t is_push = 0, is_used = 0;
            uint32_t n_members = 0;
            vk->spirv_get_block(native_mod, i, &bname, &b.mSet, &b.mBinding, &b.mSize, &is_push, &is_used, &n_members);
            b.mName         = bname ? bname : "";
            b.mPushConstant = is_push != 0u;
            b.mUsed         = is_used != 0u;
            b.mMembers.resize(n_members);
            for (uint32_t j = 0; j < n_members; ++j)
            {
                BlockMember& m = b.mMembers[j];
                const char* mname = nullptr;
                uint32_t base = 0;
                uint8_t row_major = 0;
                vk->spirv_get_block_member(native_mod, i, j, &mname, &base, &m.mColumns, &m.mRows,
                                           &m.mArraySize, &m.mOffset, &m.mArrayStride, &m.mMatrixStride, &row_major);
                m.mName     = mname ? mname : "";
                m.mBase     = static_cast<BaseType>(base);
                m.mRowMajor = row_major != 0u;
            }
        }

        out.mSamplers.resize(n_samplers);
        for (uint32_t i = 0; i < n_samplers; ++i)
        {
            Sampler& s = out.mSamplers[i];
            const char* sname = nullptr;
            uint8_t arrayed = 0, shadow = 0, ms = 0, used = 0;
            vk->spirv_get_sampler(native_mod, i, &sname, &s.mSet, &s.mBinding, &s.mArraySize,
                                  &s.mDim, &arrayed, &shadow, &ms, &used);
            s.mName        = sname ? sname : "";
            s.mArrayed     = arrayed != 0u;
            s.mShadow      = shadow != 0u;
            s.mMultisampled = ms != 0u;
            s.mUsed        = used != 0u;
        }

        out.mInputs.resize(n_inputs);
        for (uint32_t i = 0; i < n_inputs; ++i)
        {
            Input& in = out.mInputs[i];
            const char* iname = nullptr;
            uint32_t base = 0;
            vk->spirv_get_input(native_mod, i, &iname, &in.mLocation, &base, &in.mComponents, &in.mLocations);
            in.mName = iname ? iname : "";
            in.mBase = static_cast<BaseType>(base);
        }

        out.mOutputs.resize(n_outputs);
        for (uint32_t i = 0; i < n_outputs; ++i)
        {
            Output& o = out.mOutputs[i];
            const char* oname = nullptr;
            vk->spirv_get_output(native_mod, i, &oname, &o.mLocation, &o.mArraySize);
            o.mName = oname ? oname : "";
        }
    }

    bool reflect(const uint32_t* words, size_t word_count, Module& out, std::string& error)
    {
        const WolfCoreVkApi* vk = WolfCoreLoader::vkApi();
        if (!vk)
        {
            error = "WolfCore runtime library is not available";
            return false;
        }
        char err[512] = {};
        WolfCoreVkSpirvModule* native_mod = vk->spirv_reflect_create(words, word_count, err, sizeof(err));
        if (!native_mod)
        {
            error = WolfVkCast::copyError(err, "SPIR-V reflection failed");
            return false;
        }
        hydrateFromNative(vk, native_mod, out);
        vk->spirv_reflect_destroy(native_mod);
        return true;
    }

    uint32_t memberElementSize(const BlockMember& m)
    {
        if (const WolfCoreVkApi* vk = WolfCoreLoader::vkApi())
        {
            return vk->spirv_member_element_size(
                static_cast<uint32_t>(m.mBase), m.mColumns, m.mRows, m.mArrayStride, m.mMatrixStride, m.mRowMajor ? 1u : 0u);
        }
        return 0u;
    }
}
