#!/usr/bin/env python3
"""Source-level regression guards for Native Vulkan (Verification Gate 1).

Verifies that when LLWindow::sWolfNativeVulkan / gGLManager.mIsNativeVulkan is active:
  1. LLWindowSDL creates an SDL_WINDOW_VULKAN window and does not call SDL_GL_CreateContext or SDL_GL_SwapWindow.
  2. LLViewerWindow initializes WolfVkNative::init() before LLViewerShaderMgr::setShaders().
  3. LLVertexBuffer::initClass() skips GL VBO pool & GL worker threads.
  4. LLImageGL::initClass() skips GL PBO & GL texture threads.
  5. LLRender::init() skips GL VAO / pixel store / glGetFloatv calls.
  6. WolfVkBridge::initAfterGL() returns immediately when WolfVkNative::isActive() (hybrid bridge unreachable).
"""

from pathlib import Path
import json
import os
import re
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[1]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def main() -> None:
    sdl = read("indra/llwindow/llwindowsdl2.cpp")
    assert "SDL_WINDOW_VULKAN" in sdl
    assert "SDL_Vulkan_GetDrawableSize" in sdl
    assert "if (LLWindow::sWolfNativeVulkan)" in sdl
    assert "if (mWindow && !LLWindow::sWolfNativeVulkan)" in sdl

    vw = read("indra/newview/llviewerwindow.cpp")
    assert "WolfVkNative::init(mWindow" in vw
    assert vw.index("WolfVkNative::init(mWindow") < vw.index("LLViewerShaderMgr::instance()->setShaders()")

    vb = read("indra/llrender/llvertexbuffer.cpp")
    vb_init = vb[vb.index("void LLVertexBuffer::initClass"):vb.index("void LLVertexBuffer::unbind")]
    assert "if (gGLManager.mIsNativeVulkan)" in vb_init
    assert vb_init.index("if (gGLManager.mIsNativeVulkan)") < vb_init.index("sVBOPool = new")

    img = read("indra/llrender/llimagegl.cpp")
    img_init = img[img.index("void LLImageGL::initClass"):img.index("void LLImageGL::allocateConversionBuffer")]
    assert "if (gGLManager.mIsNativeVulkan)" in img_init
    assert img_init.index("if (gGLManager.mIsNativeVulkan)") < img_init.index("glGenBuffers")

    ren = read("indra/llrender/llrender.cpp")
    ren_init = ren[ren.index("bool LLRender::init("):ren.index("void LLRender::initVertexBuffer")]
    assert "if (gGLManager.mIsNativeVulkan)" in ren_init
    assert ren_init.index("if (gGLManager.mIsNativeVulkan)") < ren_init.index("glGenVertexArrays")

    bridge = read("indra/newview/wolfvkbridge.cpp")
    init_after = bridge[bridge.index("void initAfterGL("):bridge.index("bool isActive()")]
    assert "if (WolfVkNative::isActive())" in init_after
    assert init_after.index("if (WolfVkNative::isActive())") < init_after.index("probeInfo(")

    cap = bridge[bridge.index("void captureWorld()"):bridge.index("void captureWorld()") + 200]
    assert "if (WolfVkNative::isActive()) return;" in cap or "if (::gSnapshot || WolfVkNative::isActive()) return;" in cap

    assert vb.count("if (!gGLManager.mIsApple || gGLManager.mIsNativeVulkan)") >= 2
    assert vb.count("if (gGLManager.mIsApple && !gGLManager.mIsNativeVulkan)") >= 2

    ren_create_vb = ren[ren.index("LLVertexBuffer* LLRender::genBuffer"):ren.index("void LLRender::drawBuffer")]
    assert "if (!gGLManager.mIsApple || gGLManager.mIsNativeVulkan)" in ren_create_vb

    macwin = read("indra/llwindow/llwindowmacosx.cpp")
    assert "createOpenGLView(mWindow, mFSAASamples, enable_vsync, false)" in macwin
    assert "mDummyVulkanGLContext" in macwin
    mac_mult_start = macwin.index("void LLWindowMacOSX::setUseMultGL")
    mac_mult_end = macwin.index("bool check_for_card(const char* RENDERER, const char* bad_card)\n{", mac_mult_start)
    mac_mult = macwin[mac_mult_start:mac_mult_end]
    assert "if (LLWindow::sWolfNativeVulkan || gGLManager.mIsNativeVulkan)" in mac_mult

    state_keys = bridge[bridge.index("VULKAN_STATE_KEYS[]"):bridge.index("restoreVulkanKeysFromFile")]
    assert "WolfVulkanMacEnableDone" in state_keys
    decide = bridge[bridge.index("void decideBackend()"):bridge.index("bool vulkanRequested()")]
    assert "macos_major > 0 && macos_major < 12" in decide
    assert "WolfVulkanMacEnableDone" in decide

    native_src = read("indra/newview/wolfvknative.cpp")
    assert "WolfVkSurface::resize(" in native_src
    assert "gGLManager.mGLVersion = 4.1f;" in native_src
    assert "std::min<uint32_t>(32u, sDevice.maxPerStageSamplers())" in native_src
    assert "uint8_t mPushBytes[WolfVkProgram::MAX_PROMOTED_PUSH_CONSTANT_BYTES]" in native_src
    assert "static_assert(sizeof(PassOp::mPushBytes) == WolfVkProgram::MAX_PROMOTED_PUSH_CONSTANT_BYTES" in native_src

    pipe_hdr = read("indra/llrender/vk/wolfvkpipeline.h")
    assert "static constexpr uint32_t MAX_PROMOTED_PUSH_CONSTANT_BYTES = 256u;" in pipe_hdr
    vk_src_candidates = [
        ROOT.parent / "wolfcore/src/vk",
        ROOT.parent.parent / "wolfcore/src/vk",
        ROOT / "indra/llrender/vk",
    ]
    vk_src_dir = next((p for p in vk_src_candidates if (p / "wolfvkpipeline.cpp").is_file() and (p / "wc_vk_compat.h").is_file()), None)
    if vk_src_dir is not None:
        pipe_src = (vk_src_dir / "wolfvkpipeline.cpp").read_text(encoding="utf-8")
        assert "std::min<uint32_t>(device.limits().maxPushConstantsSize, MAX_PROMOTED_PUSH_CONSTANT_BYTES)" in pipe_src
        assert "tryPromoteVertexUniformsToPushConstants(vert, max_pc_bytes, promoted_vert)" in pipe_src

    wc_env = os.environ.get("WOLF_WOLFCORE_DIR", "").strip()
    wc_cands = ([Path(wc_env) / "tools/shader_vulkan.py"] if wc_env else []) + [
        ROOT.parent / "wolfcore/tools/shader_vulkan.py",
        ROOT.parent.parent / "wolfcore/tools/shader_vulkan.py",
        ROOT.parent.parent / "wolfcore/dist/tools/shader_vulkan.py",
    ]
    sh_vk_path = next((p for p in wc_cands if p.is_file()), None)
    if sh_vk_path is not None:
        sh_vk = sh_vk_path.read_text(encoding="utf-8")
        assert "wolf_frag_out_%s_%d" in sh_vk
    sh_chk = read("scripts/shader_check.py")
    assert '"apple-vk41"' in sh_chk
    assert '"intelmac-vk41"' in sh_chk

    spirv_cross = shutil.which("spirv-cross")
    spv_dir = ROOT / "indra/newview/app_settings/shaders/spv"
    manifest_path = spv_dir / "manifest.json"
    if spirv_cross and manifest_path.is_file():
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        sky_spvs = sorted({v["spv"] for v in manifest.values() if "Wolf Env Sky Dome" in v.get("names", [])})
        assert sky_spvs, "Wolf Env Sky Dome missing from spv/manifest.json"
        frag_spv = spv_dir / f"{sky_spvs[0]}.frag.spv"
        msl = subprocess.check_output(
            [spirv_cross, "--msl", "--msl-version", "30100",
             "--msl-argument-buffers", "--msl-argument-buffer-tier", "1",
             "--msl-enable-frag-output-mask", "1", str(frag_spv)],
            text=True,
        )
        m = re.search(r"struct main0_out\s*\{(.*?)\};", msl, re.S)
        assert m, f"Missing struct main0_out in {frag_spv}"
        for line in m.group(1).splitlines():
            s = line.strip()
            if s:
                assert "[[" in s, f"Unattributed main0_out member in {frag_spv}: {s}"

        mac_keys = (
            "b2f45372a782c6f88734b9335755624b",  # Water Shader (#version 400, WOLF_WATER_FULL=1)
            "f72020eb49ee1e7ba49c6be54c3af6f8",  # Underwater Shader (#version 400, WOLF_WATER_FULL=1)
            "fb94ce56e473dea02cb1a56350594424",  # Deferred PBR Terrain Shader -1 heightmap-with-noise flat (WOLF_SNOW_TRACKS=1)
            "ea608986fb5bef416c75c99373f22b91",  # Deferred PBR Terrain Shader -1 paintmap flat (WOLF_SNOW_TRACKS=1)
            "ffdf6857000381ef2f42b2341968d9ee",  # Deferred PBR Terrain Shader 0 heightmap-with-noise triplanar (WOLF_SNOW_TRACKS=1)
            "c0f69cd46c5bf06dec339d02e2dd75c3",  # Deferred PBR Terrain Shader 0 paintmap triplanar (WOLF_SNOW_TRACKS=1)
        )
        for key in mac_keys:
            assert key in manifest, f"Missing macOS 32-unit SPIR-V key {key} in spv/manifest.json"

        trans_water = [
            v for v in manifest.values()
            if any("Water Shader" in n for n in v.get("names", []))
            and any("#version 400" in u and "WOLF_WATER_FULL=1" in u and "TRANSPARENT_WATER=1" in u for u in v.get("units", []))
        ]
        assert trans_water, "Missing transparent #version 400 WOLF_WATER_FULL=1 Water Shader in spv/manifest.json"
        w_frag_spv = spv_dir / f"{trans_water[0]['spv']}.frag.spv"
        w_msl = subprocess.check_output(
            [spirv_cross, "--msl", "--msl-version", "30100",
             "--msl-argument-buffers", "--msl-argument-buffer-tier", "1",
             "--msl-enable-frag-output-mask", "1", str(w_frag_spv)],
            text=True,
        )
        wm = re.search(r"struct main0_out\s*\{(.*?)\};", w_msl, re.S)
        assert wm, f"Missing struct main0_out in {w_frag_spv}"
        for line in wm.group(1).splitlines():
            s = line.strip()
            if s:
                assert "[[" in s, f"Unattributed main0_out member in {w_frag_spv}: {s}"

    img_gl = read("indra/llrender/llimagegl.cpp")
    assert "alloc_tex_image_by_name" in img_gl
    assert "if (!sWolfVkNativeStore->uploadImage2D(" in img_gl

    vk_native = read("indra/newview/wolfvknative.cpp")
    assert "ensureColorAttachment" in vk_native
    upload_fn = vk_native[vk_native.index("bool uploadImage2D("):vk_native.index("bool uploadSubImage2D(")]
    assert "isCubeFaceTarget" in upload_fn
    assert "WolfVkImage::Kind::TEXTURE_CUBE" in upload_fn

    cubemap = read("indra/llrender/llcubemap.cpp")
    assert cubemap.count("sWolfVkNativeStore->generateMipmaps(getGLName())") >= 2

    startup = read("indra/newview/llstartup.cpp")
    assert "LLFeatureManager::isSamePhysicalGPU" in vw
    assert "LLFeatureManager::isSamePhysicalGPU" in startup
    assert "WolfMacVulkanPresetMigrated" in vw

    fm = read("indra/newview/llfeaturemanager.cpp")
    assert "(gGLManager.mIsApple && !gGLManager.mIsNativeVulkan)" in fm

    if vk_src_dir is not None:
        vk_img = (vk_src_dir / "wolfvkimage.cpp").read_text(encoding="utf-8")
        assert "placed in shared host memory after device-local VRAM exhaustion" in vk_img
        assert "VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT" in vk_img[vk_img.index("shared host memory") - 600:vk_img.index("shared host memory")]
        vk_alloc = (vk_src_dir / "wolfvkallocator.cpp").read_text(encoding="utf-8")
        assert "linear && (mMemProps.memoryTypes[memory_type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)" in vk_alloc

    cur_tgt_start = vk_native.index("WolfVkRenderTarget* currentTarget()")
    cur_tgt_end = vk_native.index("bool ensureRenderPassOpen()", cur_tgt_start)
    cur_tgt = vk_native[cur_tgt_start:cur_tgt_end]
    assert "return (rt && rt->isComplete()) ? rt : nullptr;" in cur_tgt
    assert "return sBoundLayerTarget->isComplete() ? sBoundLayerTarget : nullptr;" in cur_tgt

    rt_src = read("indra/llrender/llrendertarget.cpp")
    rt_alloc = rt_src[rt_src.index("bool LLRenderTarget::allocate("):rt_src.index("void LLRenderTarget::setColorAttachment(")]
    assert "bool complete = isComplete();" in rt_alloc
    assert rt_alloc.count("release();") >= 4

    pipe_src = read("indra/newview/pipeline.cpp")
    rs_shadow = pipe_src[pipe_src.index("void LLPipeline::resizeShadowTexture()"):pipe_src.index("void LLPipeline::resizeScreenTexture()")]
    assert "WolfVkBridge::flushReleasedResources();" in rs_shadow
    assert rs_shadow.index("WolfVkBridge::flushReleasedResources();") < rs_shadow.index("allocateShadowBuffer(")
    rs_screen = pipe_src[pipe_src.index("void LLPipeline::resizeScreenTexture()"):pipe_src.index("bool LLPipeline::allocateScreenBuffer(")]
    assert "WolfVkBridge::flushReleasedResources();" in rs_screen
    assert rs_screen.index("WolfVkBridge::flushReleasedResources();") < rs_screen.index("allocateScreenBuffer(")

    assert "GL_POLYGON_OFFSET_LINE" in vk_native, "Native Vulkan must honour GL_POLYGON_OFFSET_LINE when wireframe is active"

    raw_gl_pat = re.compile(r"\b(glPolygonMode|glPolygonOffset|glCullFace|glPointSize)\s*\(")
    raw_gl_hits = []
    for p in sorted((ROOT / "indra/newview").rglob("*")):
        if p.suffix not in (".cpp", ".h", ".inl", ".mm"):
            continue
        for lineno, line in enumerate(p.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            stripped = line.lstrip()
            if stripped.startswith("//") or stripped.startswith("*"):
                continue
            code = line.split("//", 1)[0]
            if raw_gl_pat.search(code):
                raw_gl_hits.append(f"{p.relative_to(ROOT)}:{lineno}: {line.strip()}")
    assert not raw_gl_hits, "Raw GL fixed-function state calls bypass WolfVkState:\n" + "\n".join(raw_gl_hits)

    vk_shader = read("indra/llrender/vk/wolfvkshader.cpp")
    assert "resolveSpvKey(spv_dir, key)" in vk_shader
    assert '"aliases.txt"' in vk_shader

    if manifest_path.is_file():
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        t1468_keys = (
            "c8281e6960cd3e44e306c1972d6804ac",  # Deferred Soften Shader (SSR=1, Mirrors=0, ShadowDetail=1, ProbeLevel=1)
            "b046a61ae8914da7ae04356e98ecea33",  # Water Shader (SSR=1, Mirrors=0, ShadowDetail=1, ProbeLevel=1)
            "e90ffa4a828a466d12711638967c37f2",  # Deferred Avatar Alpha Shader
            "7d9090407066e42f33c107c3f89f6e5d",  # Haze Shader
            "a8991f9d70e0fa47e147ac5940370861",  # Water Haze Shader
        )
        for key in t1468_keys:
            assert key in manifest, f"Missing ticket #1468 SSR-without-Mirrors SPIR-V key {key} in spv/manifest.json"
        aliased = {k: v["spv"] for k, v in manifest.items() if v.get("spv") != k}
        if aliased:
            alias_path = spv_dir / "aliases.txt"
            assert alias_path.is_file(), "spv/aliases.txt must exist when manifest.json aliases recipes"
            alias_map = dict(line.split() for line in alias_path.read_text(encoding="utf-8").splitlines() if line.strip())
            for key in t1468_keys:
                canon = manifest[key]["spv"]
                if key != canon:
                    assert alias_map.get(key) == canon, f"Alias mismatch for {key}: {alias_map.get(key)} != {canon}"
                assert (spv_dir / f"{canon}.vert.spv").is_file()
                assert (spv_dir / f"{canon}.frag.spv").is_file()

    print("PASS: all native Vulkan source-level guards verified")


if __name__ == "__main__":
    main()
