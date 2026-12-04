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
    assert "if (WolfVkNative::isActive()) return;" in cap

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
    pipe_src = read("indra/llrender/vk/wolfvkpipeline.cpp")
    assert "std::min<uint32_t>(device.limits().maxPushConstantsSize, MAX_PROMOTED_PUSH_CONSTANT_BYTES)" in pipe_src
    assert "tryPromoteVertexUniformsToPushConstants(vert, max_pc_bytes, promoted_vert)" in pipe_src

    sh_vk = read("scripts/shader_vulkan.py")
    assert "wolf_frag_out_%s_%d" in sh_vk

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

    img_gl = read("indra/llrender/llimagegl.cpp")
    assert "alloc_tex_image_by_name" in img_gl
    assert "if (!sWolfVkNativeStore->uploadImage2D(" in img_gl

    vk_native = read("indra/newview/wolfvknative.cpp")
    assert "ensureColorAttachment" in vk_native

    vk_img = read("indra/llrender/vk/wolfvkimage.cpp")
    assert "placed in shared host memory after device-local VRAM exhaustion" in vk_img

    print("PASS: all native Vulkan source-level guards verified")


if __name__ == "__main__":
    main()
