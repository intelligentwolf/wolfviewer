# -*- cmake -*-
# [VULKAN BACKEND 2026-11-08] SPIR-V for the native Vulkan renderer (indra/llrender/vk, docs/VULKAN_BACKEND.md).
#
# Every GLSL program variant the viewer can load is stitched as LLShaderMgr::loadShaderFile stitches it, turned into
# Vulkan GLSL (scripts/shader_vulkan.py: loose uniforms into one std140 block per stage, sampler and varying layouts)
# and compiled with glslang -V into app_settings/shaders/spv/<key>.{vert,frag}.spv plus manifest.json, where <key> is
# the MD5 of the program's recipe that the viewer recomputes at run time (WolfVkShaderMirror). The folder lives in the
# source tree beside the .glsl files (git-ignored) so the ordinary packaging of app_settings/shaders ships it.
# The backend's own Vulkan GLSL (class1/wolfvk/*.glsl: the composite pass) is compiled the same way to spv/wolfvk_*.spv.
#
# glslang: the same binary ShaderCheck.cmake finds (GLSLANG_VALIDATOR; PATH, $VULKAN_SDK/bin, the CI's pinned install
# from .github/scripts/install-glslang.sh). Without it a local build skips the step with a warning, a CI build stops
# (2026-11-10), and a viewer packaged without the SPIR-V cannot start Vulkan at all (wolfvkscene.cpp WolfVkScene::init
# needs wolfvk_composite.*.spv), so viewer_manifest.py refuses to package one.
#
#   WOLF_VULKAN_SHADERS    ON   build the SPIR-V as part of the viewer build (target wolfvk_shaders)
#   WOLF_VULKAN_SHADERS_QUICK  OFF  the quick scenario set only (development)

include(Python)
include(ShaderCheck)   # GLSLANG_VALIDATOR lookup lives there

set(WOLF_VULKAN_SHADERS ON CACHE BOOL "Compile every shader program variant to Vulkan SPIR-V for the Vulkan renderer")
set(WOLF_VULKAN_SHADERS_QUICK OFF CACHE BOOL "Vulkan SPIR-V: the quick scenario set only")

macro (wolfvk_compile_shaders _target)
  if (WOLF_VULKAN_SHADERS)
    if (DEFINED ENV{GLSLANG_VALIDATOR} AND NOT GLSLANG_VALIDATOR)
      set(GLSLANG_VALIDATOR "$ENV{GLSLANG_VALIDATOR}" CACHE FILEPATH "glslangValidator")
    endif ()
    find_program(GLSLANG_VALIDATOR NAMES glslangValidator glslang PATHS "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin" DOC "glslangValidator")
    if (NOT GLSLANG_VALIDATOR)
      # [2026-11-10] On CI this is an error, not a warning: W101 was built and released with this warning in every
      # job's log (run 42727291379) and no SPIR-V in any download, so every resident's Vulkan start fell back to
      # OpenGL. GitHub Actions sets CI and GITHUB_ACTIONS on every runner; a local build keeps the warning.
      if (DEFINED ENV{CI} OR DEFINED ENV{GITHUB_ACTIONS})
        message(FATAL_ERROR "glslangValidator not found on a CI build: the Vulkan renderer's SPIR-V (app_settings/shaders/spv) "
                            "cannot be built, and a viewer without it cannot start Vulkan. Run .github/scripts/install-glslang.sh "
                            "before the configure (it exports GLSLANG_VALIDATOR).")
      endif ()
      message(WARNING "glslangValidator not found: no Vulkan SPIR-V is built (the Vulkan renderer will report missing shaders)")
    else ()
      set(WOLFVK_WOLFCORE_DIR "" CACHE PATH "Optional WolfCore distribution directory containing tools/shader_vulkan.py")
      set(_WOLFVK_WC_DIR "")
      if (WOLFVK_WOLFCORE_DIR AND EXISTS "${WOLFVK_WOLFCORE_DIR}/tools/shader_vulkan.py")
        set(_WOLFVK_WC_DIR "${WOLFVK_WOLFCORE_DIR}")
      elseif (DEFINED ENV{WOLF_WOLFCORE_DIR} AND NOT "$ENV{WOLF_WOLFCORE_DIR}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{WOLF_WOLFCORE_DIR}" _WOLFVK_ENV_WC_DIR)
        if (EXISTS "${_WOLFVK_ENV_WC_DIR}/tools/shader_vulkan.py")
          set(_WOLFVK_WC_DIR "${_WOLFVK_ENV_WC_DIR}")
        endif ()
      else ()
        foreach (_wc_cand "${CMAKE_SOURCE_DIR}/../../wolfcore/dist" "${CMAKE_SOURCE_DIR}/../../../../wolfcore/dist")
          get_filename_component(_wc_abs "${_wc_cand}" ABSOLUTE)
          if (EXISTS "${_wc_abs}/tools/shader_vulkan.py")
            set(_WOLFVK_WC_DIR "${_wc_abs}")
            break ()
          endif ()
        endforeach ()
      endif ()

      if (NOT _WOLFVK_WC_DIR)
        message(STATUS "WolfCore not found: skipping proprietary Vulkan SPIR-V build (open-source OpenGL fallback active)")
      else ()
        message(STATUS "Vulkan shaders: using WolfCore tools from ${_WOLFVK_WC_DIR}")
        set(WOLFVK_SHADERS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/app_settings/shaders")
        set(WOLFVK_SPV_DIR "${WOLFVK_SHADERS_DIR}/spv")
        # The running viewer compares this fingerprint with stamp.json before it accepts the
        # generated store. Keep it derived from shader_vulkan.py itself so its input list and
        # line-ending normalisation exactly match the store writer.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${SCRIPTS_DIR}/shader_check.py"
            "${_WOLFVK_WC_DIR}/tools/shader_vulkan.py"
            "${_WOLFVK_WC_DIR}/tools/spv_reflect.py")
        execute_process(
            COMMAND "${PYTHON_EXECUTABLE}" "${_WOLFVK_WC_DIR}/tools/shader_vulkan.py"
                    --transform-md5 --shader-check "${SCRIPTS_DIR}/shader_check.py"
            RESULT_VARIABLE WOLFVK_TRANSFORM_MD5_RESULT
            OUTPUT_VARIABLE WOLFVK_TRANSFORM_MD5
            OUTPUT_STRIP_TRAILING_WHITESPACE
            )
        string(LENGTH "${WOLFVK_TRANSFORM_MD5}" WOLFVK_TRANSFORM_MD5_LENGTH)
        if (NOT WOLFVK_TRANSFORM_MD5_RESULT EQUAL 0 OR NOT WOLFVK_TRANSFORM_MD5_LENGTH EQUAL 32 OR NOT WOLFVK_TRANSFORM_MD5 MATCHES "^[0-9a-f]+$")
          message(FATAL_ERROR "Cannot calculate the Vulkan shader-transform fingerprint: ${WOLFVK_TRANSFORM_MD5}")
        endif ()
        target_compile_definitions(llrender PRIVATE WOLFVK_TRANSFORM_MD5=\"${WOLFVK_TRANSFORM_MD5}\")
        file(GLOB _WOLFVK_WC_LIBS CONFIGURE_DEPENDS "${_WOLFVK_WC_DIR}/*wolfcore*")
        file(GLOB_RECURSE WOLFVK_GLSL_INPUTS CONFIGURE_DEPENDS "${WOLFVK_SHADERS_DIR}/*.glsl")
        set(WOLFVK_STAMP "${CMAKE_CURRENT_BINARY_DIR}/wolfvk_shaders.stamp")
        set(WOLFVK_SHADER_JOBS "6" CACHE STRING "Max parallel glslangValidator workers for wolfvk_shaders")
        set(WOLFVK_CACHE_DIR "${CMAKE_CURRENT_BINARY_DIR}/wolfvk_shader_cache")
        # --no-fail: GL compile failures are the check_shaders target's to report (ShaderCheck.cmake, which fails the build on
        # any outside scripts/shader_check_known.txt). [G7 2026-11-11] --vulkan-min-ratio fails THIS step, whatever --no-fail
        # says, when the SPIR-V store would be mostly missing (scripts/spv_store_check.py MIN_RATIO, the packaging check).
        set(WOLFVK_ARGS --glslang "${GLSLANG_VALIDATOR}" --shaders "${WOLFVK_SHADERS_DIR}" --vulkan-out "${WOLFVK_SPV_DIR}"
            --wolfcore-dir "${_WOLFVK_WC_DIR}"
            --jobs "${WOLFVK_SHADER_JOBS}"
            --cache "${WOLFVK_CACHE_DIR}"
            --vulkan-min-ratio 0.6
            --vulkan-reuse-if-fresh
            --json "${CMAKE_CURRENT_BINARY_DIR}/wolfvk_shaders.json")
        if (SHADER_CHECK)
          list(APPEND WOLFVK_ARGS --no-fail)
        endif ()
        if (APPLE AND NOT WOLF_VULKAN_SHADERS_QUICK)
          list(APPEND WOLFVK_ARGS --profile apple-gl41 --profile apple-vk41 --profile intelmac-gl41 --profile intelmac-vk41)
        endif ()
        if (WOLF_VULKAN_SHADERS_QUICK)
          list(APPEND WOLFVK_ARGS --quick)
        endif ()
        add_custom_command(
            OUTPUT "${WOLFVK_STAMP}"
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${WOLFVK_CACHE_DIR}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${WOLFVK_SPV_DIR}" "${WOLFVK_CACHE_DIR}"
            COMMAND ${PYTHON_EXECUTABLE} "${SCRIPTS_DIR}/shader_check.py" ${WOLFVK_ARGS}
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${WOLFVK_CACHE_DIR}"
            COMMAND ${CMAKE_COMMAND} -E touch "${WOLFVK_STAMP}"
            DEPENDS "${SCRIPTS_DIR}/shader_check.py" "${_WOLFVK_WC_DIR}/tools/shader_vulkan.py" "${_WOLFVK_WC_DIR}/tools/spv_reflect.py" ${_WOLFVK_WC_LIBS} ${WOLFVK_GLSL_INPUTS}
            COMMENT "Compiling every shader program variant to Vulkan SPIR-V (scripts/shader_check.py --vulkan-out)"
            VERBATIM
            )
        add_custom_target(wolfvk_shaders ALL DEPENDS "${WOLFVK_STAMP}")
        if (TARGET check_shaders)
          add_dependencies(wolfvk_shaders check_shaders)
        endif ()
        add_dependencies(${_target} wolfvk_shaders)
      endif ()
    endif ()
  endif ()
endmacro (wolfvk_compile_shaders)
