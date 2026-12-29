/**
 * @file wolfcore_api.h
 * @brief Public C ABI between WolfViewer (LGPL v2.1) and the optional WolfCore runtime library.
 *
 * Copyright (C) 2026 IntelligentWolf Ltd
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this interface header file (`wolfcore_api.h`) to use, copy, modify, merge,
 * publish, and distribute it under the terms of the MIT License or the GNU Lesser
 * General Public License version 2.1, so that open-source builds of WolfViewer
 * compile without requiring the proprietary WolfCore implementation.
 */

#ifndef WOLFCORE_API_H
#define WOLFCORE_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WOLFCORE_ABI_VERSION       1u
#define WOLFCORE_VK_ABI_VERSION    1u
#define WOLFCORE_WATER_ABI_VERSION 1u
#define WOLFCORE_MAP_ABI_VERSION   1u
#define WOLFCORE_TERRAFORM_ABI_VERSION 1u
#define WOLFCORE_ROADS_ABI_VERSION     1u
#define WOLFCORE_FLOORPLAN_ABI_VERSION 1u
#define WOLFCORE_TRANSIT_ABI_VERSION   1u
#define WOLFCORE_WORLDMESH_ABI_VERSION 1u

#if defined(_WIN32)
#  if defined(WOLFCORE_BUILDING_DLL)
#    define WOLFCORE_API __declspec(dllexport)
#  else
#    define WOLFCORE_API
#  endif
#  define WOLFCORE_CALL __cdecl
#else
#  if defined(WOLFCORE_BUILDING_DLL)
#    define WOLFCORE_API __attribute__((visibility("default")))
#  else
#    define WOLFCORE_API
#  endif
#  define WOLFCORE_CALL
#endif

/** Uniform value kinds passed to pack_uniform_member. */
enum WolfCoreUniformKind
{
    WC_UNIFORM_F1   = 0,
    WC_UNIFORM_F2   = 1,
    WC_UNIFORM_F3   = 2,
    WC_UNIFORM_F4   = 3,
    WC_UNIFORM_I1   = 4,
    WC_UNIFORM_I2   = 5,
    WC_UNIFORM_I4   = 6,
    WC_UNIFORM_U4   = 7,
    WC_UNIFORM_M2   = 8,
    WC_UNIFORM_M3   = 9,
    WC_UNIFORM_M3X4 = 10,
    WC_UNIFORM_M4   = 11
};

/** Reflected std140/std430 layout of a single uniform block member. */
struct WolfCoreMemberLayout
{
    uint32_t columns;        /* 1 for scalars/vectors, 2..4 for matrices */
    uint32_t rows;           /* 1..4 */
    uint32_t array_size;     /* 1 when not an array */
    uint32_t offset;         /* byte offset from start of uniform block */
    uint32_t array_stride;   /* byte stride between array elements (0 if not array) */
    uint32_t matrix_stride;  /* byte stride between matrix columns/rows (0 if non-matrix) */
    uint8_t  row_major;      /* 1 if RowMajor decorated, 0 if ColMajor */
    uint8_t  reserved[3];
};

/** Per-frame telemetry inputs for WolfCore's adaptive frame-pacing scheduler. */
struct WolfCoreFrameInputs
{
    float    last_frame_dt_sec;      /* duration of the previous rendered frame in seconds */
    uint32_t probe_frame_counter;    /* monotonic reflection-probe tick counter */
    uint32_t probe_interval_setting; /* user/configured interval (e.g. 3) */
    uint8_t  atmos_tables_ready;     /* 1 once initial sky LUT set is complete, 0 during login build */
    uint8_t  is_native_vulkan;       /* 1 when running on native Vulkan backend */
    uint8_t  reserved[2];
};

/** Frame-budget decisions computed by plan_frame_pacing. */
struct WolfCoreFramePlan
{
    uint32_t max_atmos_lut_steps;        /* max sky precompute slices to submit this frame */
    uint32_t probe_cloud_divisor;        /* resolution divisor for probe cloud raymarch (1 or 4) */
    double   undersea_scan_cooldown_sec; /* pause after a full obstacle scan pass */
    uint8_t  refresh_complete_probe;     /* 1 if already-complete probes may refresh a face this frame */
    uint8_t  reserved[7];
};

typedef struct WolfCoreGames WolfCoreGames;

enum WolfCoreGameId
{
    WC_GAME_DEFENDER  = 0,
    WC_GAME_GALAXIAN  = 1,
    WC_GAME_INVADERS  = 2,
    WC_GAME_CHOMP     = 3,
    WC_GAME_ASTEROIDS = 4,
    WC_GAME_PINBALL   = 5,
    WC_GAME_LUDO      = 6,
    WC_GAME_SOLITAIRE = 7,
    WC_GAME_WORDTILES = 8,
    WC_GAME_MARBLE    = 9,
    WC_GAME_CHESS     = 10,
    WC_GAME_DRAUGHTS  = 11,
    WC_GAME_SCORES    = 12,
    WC_GAME_COUNT     = 13
};

enum WolfCoreInputBits
{
    WC_IN_LEFT   = 1u << 0,
    WC_IN_RIGHT  = 1u << 1,
    WC_IN_UP     = 1u << 2,
    WC_IN_DOWN   = 1u << 3,
    WC_IN_FIRE   = 1u << 4,
    WC_IN_BOMB   = 1u << 5,
    WC_IN_HYPER  = 1u << 6,
    WC_IN_START  = 1u << 7,
    WC_IN_FLIP_L = 1u << 8,
    WC_IN_FLIP_R = 1u << 9
};

enum WolfCoreGameAction
{
    WC_ACT_RESET_ATTRACT     = 0,
    WC_ACT_START_OR_RESET    = 1,
    WC_ACT_SELECT_GAME       = 2,
    WC_ACT_BOARD_CLICK       = 3,
    WC_ACT_HUD_BTN           = 4,
    WC_ACT_LUDO_SERVER_ROLL  = 5,
    WC_ACT_LUDO_TRY_ROLL     = 6,
    WC_ACT_APPLY_BOARD_STATE = 7,
    WC_ACT_ENCODE_PIECES     = 8,
    WC_ACT_MP_GET_LUDO       = 9,
    WC_ACT_MP_SET_LUDO       = 10,
    WC_ACT_MP_GET_WT         = 11,
    WC_ACT_MP_SET_WT         = 12,
    WC_ACT_PINBALL_IN_LANE   = 13,
    WC_ACT_IS_PLAYING        = 14,
    WC_ACT_LAST_SCORE        = 15
};

enum WolfCoreActionFlags
{
    WC_RES_OK           = 1 << 0,
    WC_RES_PUSH_PIECES  = 1 << 1,
    WC_RES_GAME_OVER    = 1 << 2,
    WC_RES_WON          = 1 << 3,
    WC_RES_MP_PUSH      = 1 << 4,
    WC_RES_ERROR_STATUS = 1 << 5
};

#define WC_SFX_DICE_ROLL 100u

struct WolfCoreHudBtn
{
    float   width;
    int32_t hit_id;
    char    label[32];
    uint8_t lit;
    uint8_t reserved[3];
};

struct WolfCoreRackTile
{
    char    letter;
    uint8_t used;
    uint8_t selected;
    int8_t  points;
};

struct WolfCoreGamesView
{
    const uint8_t* main_upload_rgba;
    int32_t        main_w;
    int32_t        main_h;
    int32_t        main_tex_w;
    int32_t        main_tex_h;
    uint8_t        main_dirty;

    const uint8_t* backbox_upload_rgba;
    int32_t        backbox_w;
    int32_t        backbox_h;
    int32_t        backbox_tex_w;
    int32_t        backbox_tex_h;
    uint8_t        backbox_dirty;

    int32_t        score;
    int32_t        wave;
    int32_t        lives;
    uint8_t        playing;
    uint8_t        game_over;
    uint8_t        score_event_over;
    uint8_t        score_event_won;
    int32_t        score_event_final;

    char           status_text[160];
    uint8_t        status_is_error;
    uint8_t        status_changed;
    uint8_t        need_push_pieces;
    uint8_t        need_mp_poll;

    int32_t        ludo_pip;
    uint8_t        ludo_rolled;
    uint8_t        ludo_rolling;
    uint8_t        ludo_my_turn;
    uint8_t        ludo_online;
    int32_t        ludo_turn;
    int32_t        ludo_done[4];

    struct WolfCoreRackTile wt_rack[7];
    int32_t                 wt_rack_count;
    int32_t                 wt_staged_count;

    struct WolfCoreHudBtn row3_btns[6];
    int32_t               row3_btn_count;
    char                  row3_note[160];

    char                  banner[128];
};

typedef void (WOLFCORE_CALL *PFN_wolfcore_play_sfx)(void* user_data, uint32_t sfx_id, float gain);

typedef struct WolfCoreTaaFrameIn
{
    float    unjittered_proj[16];  /* column-major 4x4 current unjittered projection */
    float    cur_modelview[16];    /* column-major 4x4 current modelview */
    uint32_t width;                /* render target width in pixels */
    uint32_t height;               /* render target height in pixels */
    uint8_t  taa_enabled;          /* 1 when TAA is selected for main 3D view */
    uint8_t  is_aux_pass;          /* 1 for snapshot / cube_snapshot / VR / pick */
    uint8_t  quality_tier;         /* 0..3 from RenderFSAASamples */
    uint8_t  reserved;
} WolfCoreTaaFrameIn;

typedef struct WolfCoreTaaFrameOut
{
    float    jittered_proj[16];            /* column-major 4x4 jittered projection */
    float    cur_inv_proj_unjit[16];       /* inv(unjittered_proj) */
    float    reproj_curr_to_prev_clip[16]; /* P_prev_unjit * MV_prev * inv(MV_curr) */
    float    jitter_uv[2];                 /* current sub-pixel UV offset (0.5 * jitter_ndc) */
    float    prev_jitter_uv[2];            /* previous sub-pixel UV offset */
    float    blend_alpha;                  /* base temporal feedback weight (0.075..0.11) */
    float    rcas_sharpness;               /* RCAS contrast-adaptive sharpening (0.28..0.44) */
    uint8_t  history_valid;                /* 1 if previous history frame is valid, 0 on cut/resize/first frame */
    uint8_t  history_write_index;          /* 0 or 1 ping-pong target index to write this frame */
    uint8_t  active;                       /* 1 if jitter + TAA resolve should run this frame */
    uint8_t  reserved;
} WolfCoreTaaFrameOut;

#define WOLFCORE_MAX_VOL_LIGHTS 8

typedef struct WolfCoreVolLightCandidate
{
    float    pos_view[3];
    float    radius;
    float    color_lin[3];
    float    falloff;
    float    dir_view[3];
    float    cos_half_angle;
    uint8_t  is_spot;
    uint8_t  _pad[3];
} WolfCoreVolLightCandidate;

typedef struct WolfCoreVolFrameIn
{
    uint32_t                         frame_index;
    float                            sun_dir_view[3];
    float                            sun_dir_world_z;
    float                            sun_color_lin[3];
    float                            sky_ambient_lin[3];
    float                            rain_intensity;
    float                            snow_intensity;
    float                            fog_density_hint;
    uint8_t                          sun_up;
    uint8_t                          camera_underwater;
    uint8_t                          has_sun_shadows;
    uint8_t                          _pad;
    const WolfCoreVolLightCandidate* candidates;
    uint32_t                         candidate_count;
} WolfCoreVolFrameIn;

typedef struct WolfCoreVolFrameOut
{
    uint8_t  active;
    uint8_t  use_sun_shafts;
    uint8_t  packed_light_count;
    uint8_t  _pad;
    float    ray_max_dist;
    float    mie_g;
    float    temporal_phase;
    float    sun_shaft_density;
    float    local_fog_density;
    float    sun_color_scaled[3];
    float    light_pos_rad[WOLFCORE_MAX_VOL_LIGHTS * 4];
    float    light_col_fall[WOLFCORE_MAX_VOL_LIGHTS * 4];
    float    light_dir_cone[WOLFCORE_MAX_VOL_LIGHTS * 4];
} WolfCoreVolFrameOut;

/**
 * Function table returned by wolfcore_get_api(WOLFCORE_ABI_VERSION).
 * New functions in future revisions MUST be appended at the end; check struct_size before calling
 * fields added after ABI v1.
 */
struct WolfCoreApi
{
    uint32_t    abi_version;
    uint32_t    struct_size;
    const char* version_string;

    /**
     * Pack uniform values into a CPU-side uniform block mirror with dirty detection.
     * Returns:
     *   1 if one or more bytes in [dst_image, dst_image + dst_size) changed,
     *   0 if the destination already held identical bytes (no GPU UBO upload needed),
     *  -1 if kind dimensions mismatch layout (columns/rows) or the write would exceed dst_size.
     */
    int32_t (WOLFCORE_CALL *pack_uniform_member)(
        uint8_t*                    dst_image,
        size_t                      dst_size,
        const WolfCoreMemberLayout* layout,
        uint32_t                    kind,
        uint32_t                    count,
        const void*                 src_data,
        uint8_t                     transpose);

    /**
     * Inspect a SPIR-V 1.0..1.6 binary module and collect sorted unique result IDs that are
     * statically used by the entry point's interface or by memory/call instructions.
     *
     * If out_ids is NULL or capacity is smaller than the number of used IDs, nothing is written
     * beyond capacity and the total count of statically-used IDs is returned so the caller can
     * allocate and call again. Returns UINT32_MAX if spv_words is not a valid SPIR-V module.
     */
    uint32_t (WOLFCORE_CALL *spv_collect_used_ids)(
        const uint32_t* spv_words,
        size_t          word_count,
        uint32_t*       out_ids,
        uint32_t        capacity);

    /**
     * Compute adaptive per-frame work budgets for native Vulkan & atmosphere/probe/world systems.
     */
    void (WOLFCORE_CALL *plan_frame_pacing)(
        const WolfCoreFrameInputs* inputs,
        WolfCoreFramePlan*         out_plan);

    /**
     * [#817] Evaluate a centripetal Catmull-Rom spline (alpha = 0.5) through 2D (x, y) waypoints.
     * Returns total output pair count. If out_xy is non-NULL, writes up to out_pair_cap pairs.
     */
    uint32_t (WOLFCORE_CALL *eval_catmull_rom_2d)(
        const float* in_xy,
        uint32_t     in_pairs,
        float*       out_xy,
        uint32_t     out_pair_cap);

    /**
     * [#1078] Advance normalized ground snow cover in [0, 1] using cold-temperature persistence
     * and above-freezing linear melt scaling. If out_hold_cold is non-NULL, stores 1 when holding.
     */
    float (WOLFCORE_CALL *eval_snow_cover_step)(
        float    cover,
        uint8_t  snowing,
        int32_t  level,
        float    dt,
        float    eff_temp_c,
        uint8_t  has_temp,
        uint8_t  snow_persist,
        float    melt_scale_override,
        uint8_t* out_hold_cold);

    /**
     * Synthesize an arcade 16-bit mono WAV SFX (0..9). Returns full WAV byte length; if out_wav
     * is non-NULL and wav_cap >= length, writes the RIFF/WAVE bytes. out_uuid receives static UUID.
     */
    size_t (WOLFCORE_CALL *games_synth_sfx_wav)(
        uint32_t     sfx_id,
        uint8_t*     out_wav,
        size_t       wav_cap,
        const char** out_uuid);

    WolfCoreGames* (WOLFCORE_CALL *games_create)(
        PFN_wolfcore_play_sfx sfx_cb,
        void*                 user_data);

    void (WOLFCORE_CALL *games_destroy)(WolfCoreGames* g);

    /** Upload decoded RGBA texture bytes (slot 0 = pinball playfield, 1 = pinball backbox). */
    void (WOLFCORE_CALL *games_set_skin_image)(
        WolfCoreGames*  g,
        uint32_t        slot,
        const uint32_t* rgba,
        int32_t         w,
        int32_t         h);

    /** Execute a game/board/HUD/multiplayer action. Returns bitmask of WolfCoreActionFlags (or boolean/score). */
    int32_t (WOLFCORE_CALL *games_action)(
        WolfCoreGames* g,
        int32_t        action,
        int32_t        game_id,
        int32_t        arg1,
        int32_t        arg2,
        const char*    str_arg,
        char*          out_buf,
        size_t         out_cap);

    /** Step simulation and render current framebuffer(s) + HUD snapshot into out_view. */
    void (WOLFCORE_CALL *games_step_and_render)(
        WolfCoreGames*     g,
        int32_t            game_id,
        double             now_sec,
        float              dt_sec,
        uint32_t           input_bits,
        uint32_t           pressed_bits,
        int32_t            high_score,
        uint8_t            paused,
        uint8_t            sfx_enabled,
        uint8_t            reduce_motion,
        WolfCoreGamesView* out_view);

    /** Render an in-world spectator CRT/backbox framebuffer (RGBA, out_w x out_h). */
    void (WOLFCORE_CALL *games_render_watch)(
        WolfCoreGames* g,
        const char*    game_key,
        const char*    title,
        int32_t        score,
        int32_t        hi,
        int32_t        wave,
        int32_t        lives,
        double         clock_sec,
        uint8_t*       out_rgba,
        int32_t        out_w,
        int32_t        out_h);

    /** Number of protected shaders embedded in WolfCore's vault. */
    uint32_t (WOLFCORE_CALL *shader_count)(void);

    /** Copy the relative class-1 shader path at `index` into `out_buf`. Returns length or -1. */
    int32_t (WOLFCORE_CALL *shader_name_at)(
        uint32_t index,
        char*    out_buf,
        size_t   out_cap);

    /**
     * Retrieve a protected shader's GLSL source by relative path (e.g. "wolftk/skyF.glsl").
     * Returns byte length on success, or -1 if absent. When out_buf != NULL and out_cap > length,
     * writes the decoded bytes plus a trailing NUL terminator.
     */
    int32_t (WOLFCORE_CALL *shader_get_source)(
        const char* rel_path,
        char*       out_buf,
        size_t      out_cap);

    /**
     * Return the WolfCore Vulkan RHI C ABI table (v1.3.0+), or NULL if unavailable.
     */
    const struct WolfCoreVkApi* (WOLFCORE_CALL *vk_api)(void);

    /**
     * Return the WolfCore ocean/surf/clearance physics C ABI table (v1.4.0+), or NULL if unavailable.
     */
    const struct WolfCoreWaterApi* (WOLFCORE_CALL *water_api)(void);

    /**
     * Return the WolfCore Planetary & Orbital World Map C ABI table (v1.5.0+), or NULL if unavailable.
     */
    const struct WolfCoreMapApi* (WOLFCORE_CALL *map_api)(void);

    /**
     * Return the WolfCore Smart Terraforming C ABI table (v1.6.0+), or NULL if unavailable.
     */
    const struct WolfCoreTerraformApi* (WOLFCORE_CALL *terraform_api)(void);

    /**
     * Return the WolfCore Roads, Bridges & Tunnels C ABI table (v1.6.0+), or NULL if unavailable.
     */
    const struct WolfCoreRoadsApi* (WOLFCORE_CALL *roads_api)(void);

    /**
     * Return the WolfCore Building Generator Studio v2 C ABI table (v1.6.0+), or NULL if unavailable.
     */
    const struct WolfCoreFloorPlanApi* (WOLFCORE_CALL *floorplan_api)(void);

    /**
     * Return the WolfCore Transit Route Solvers C ABI table (v1.6.0+), or NULL if unavailable.
     */
    const struct WolfCoreTransitApi* (WOLFCORE_CALL *transit_api)(void);

    /**
     * Return the WolfCore World Meshes & Space Procedural Builders C ABI table (v1.6.0+), or NULL if unavailable.
     */
    const struct WolfCoreWorldMeshApi* (WOLFCORE_CALL *worldmesh_api)(void);

    /**
     * Advance Halton sub-pixel jitter and compute temporal camera reprojection matrices for TAA.
     */
    void (WOLFCORE_CALL *taa_begin_frame)(
        const WolfCoreTaaFrameIn* in,
        WolfCoreTaaFrameOut*      out);

    /**
     * Rank and pack visible atmospheric sun shafts and local volumetric light cones for deferred raymarching.
     */
    void (WOLFCORE_CALL *pack_volumetric_lights)(
        const WolfCoreVolFrameIn* in,
        WolfCoreVolFrameOut*      out);
};

/* ============================================================================
 * Vulkan RHI C ABI (v1.3.0+)
 *
 * Pure C types — never pulls <vulkan/vulkan.h>. Dispatchable Vulkan handles are
 * passed as void*; non-dispatchable Vulkan handles as uint64_t.
 * ========================================================================== */

typedef struct WolfCoreVkDevice        WolfCoreVkDevice;
typedef struct WolfCoreVkAllocator     WolfCoreVkAllocator;
typedef struct WolfCoreVkBuffer        WolfCoreVkBuffer;
typedef struct WolfCoreVkStagingRing   WolfCoreVkStagingRing;
typedef struct WolfCoreVkVertexBuffer  WolfCoreVkVertexBuffer;
typedef struct WolfCoreVkImage         WolfCoreVkImage;
typedef struct WolfCoreVkSamplerCache  WolfCoreVkSamplerCache;
typedef struct WolfCoreVkRenderTarget  WolfCoreVkRenderTarget;
typedef struct WolfCoreVkSwapchain     WolfCoreVkSwapchain;
typedef struct WolfCoreVkSpirvModule   WolfCoreVkSpirvModule;
typedef struct WolfCoreVkProgram       WolfCoreVkProgram;
typedef struct WolfCoreVkPipelineCache WolfCoreVkPipelineCache;
typedef struct WolfCoreVkFrameUniforms WolfCoreVkFrameUniforms;
typedef struct WolfCoreVkShaderMirror  WolfCoreVkShaderMirror;
typedef struct WolfCoreVkRayTracer     WolfCoreVkRayTracer;

typedef struct WolfCoreVkRtInstance
{
    uint64_t mesh_key;
    uint32_t geom_version;
    uint32_t flags;
    float    transform_3x4[12];
    float    albedo_lin[3];
    float    roughness;
} WolfCoreVkRtInstance;

typedef struct WolfCoreVkRtFrameParams
{
    float    inv_proj[16];
    float    view_to_world[16];
    float    world_to_clip[16];
    float    sun_dir_world[3];
    float    gi_max_dist;
    float    sun_color_lin[3];
    float    refl_max_dist;
    float    sky_zenith_lin[3];
    float    gi_strength;
    float    sky_horizon_lin[3];
    float    refl_strength;
    uint32_t frame_index;
    uint8_t  ssr_enabled;
    uint8_t  reserved[3];
} WolfCoreVkRtFrameParams;

typedef void (WOLFCORE_CALL *PFN_wolfcore_vk_log_cb)(
    int32_t     level,
    const char* tag,
    const char* message,
    void*       user_data);

typedef void (WOLFCORE_CALL *PFN_wolfcore_vk_deferred_cb)(
    void*   user_data,
    uint8_t invoke_vk);

typedef void (WOLFCORE_CALL *PFN_wolfcore_vk_bytes_sink)(
    const uint8_t* data,
    size_t         size,
    void*          user_data);

typedef struct WolfCoreVkAllocation
{
    uint64_t memory;
    uint64_t offset;
    uint64_t size;
    uint8_t* mapped;
    uint32_t memory_type;
    uint32_t block;
    uint8_t  dedicated;
    uint8_t  coherent;
} WolfCoreVkAllocation;

typedef struct WolfCoreVkDeviceConfig
{
    uint8_t     validation;
    const char* device_override;
    uint8_t     have_gl_device_uuid;
    uint8_t     gl_device_uuid[16];
    uint32_t    gl_vendor_id;
    const char* gl_renderer;
    uint32_t    frames_in_flight;
    const char* application_name;
    uint32_t    application_version;
} WolfCoreVkDeviceConfig;

typedef struct WolfCoreVkPhysicalDeviceInfo
{
    void*    handle;
    uint32_t graphics_present_family;
    uint32_t vendor_id;
    uint32_t device_id;
    uint32_t device_type;
    uint32_t api_version;
    uint32_t driver_id;
    uint8_t  device_uuid[16];
    uint8_t  is_integrated;
    uint8_t  is_legacy_intel_integrated;
    uint8_t  has_swapchain;
    uint8_t  has_timeline_semaphore;
    uint8_t  has_portability_subset;
    uint8_t  has_driver_properties;
    uint8_t  has_dedicated_allocation;
    uint8_t  has_external_sharing;
    uint8_t  has_depth_clip_control;
    uint8_t  has_image_compression_control;
    uint8_t  image_compression_control_feature;
    uint8_t  triangle_fans;
    uint32_t min_vertex_stride_alignment;
    uint8_t  has_host_query_reset;
    uint8_t  has_update_after_bind_samplers;
    uint32_t max_update_after_bind_per_stage_samplers;
    uint32_t max_update_after_bind_per_stage_sampled_images;
    uint32_t max_update_after_bind_per_stage_resources;
    uint32_t max_update_after_bind_descriptor_set_samplers;
    uint32_t max_update_after_bind_descriptor_set_sampled_images;
    float    max_sampler_anisotropy;
    float    timestamp_period;
    uint64_t min_uniform_buffer_offset_alignment;
    char     name[256];
    char     driver_string[128];
    char     api_version_string[32];
    char     type_string[32];
    char     swapchain_maintenance1[64];
} WolfCoreVkPhysicalDeviceInfo;

typedef struct WolfCoreVkDeviceCaps
{
    uint8_t  has_instance;
    uint8_t  has_device;
    void*    instance;
    void*    physical;
    void*    device;
    void*    queue;
    uint32_t queue_family;
    uint32_t api_version;
    uint8_t  has_timeline;
    uint8_t  cube_arrays;
    uint8_t  depth_clamp;
    uint8_t  multi_draw_indirect;
    uint8_t  host_query_reset;
    uint8_t  update_after_bind_samplers;
    uint32_t max_per_stage_samplers;
    uint32_t max_per_stage_sampled_images;
    uint32_t max_per_stage_resources;
    uint32_t max_descriptor_set_samplers;
    uint32_t max_descriptor_set_sampled_images;
    uint8_t  triangle_fans;
    uint32_t min_vertex_stride_alignment;
    uint8_t  validation_enabled;
    uint32_t frames_in_flight;
    uint32_t frame_index;
    uint64_t frame_counter;
    uint64_t last_timeline_value;
    uint8_t  external_sharing;
    uint32_t external_handle_type;
    uint8_t  present_fences;
    uint8_t  gl_depth_range;
    uint8_t  geometry_shaders;
    uint8_t  compression_query;
    uint8_t  hung;
    uint8_t  no_candidates;
    uint32_t validation_messages;
} WolfCoreVkDeviceCaps;

typedef struct WolfCoreVkFrameInfo
{
    uint64_t cmd_pool;
    void*    cmd;
    void*    pre_cmd;
    uint8_t  pre_cmd_active;
    uint64_t fence;
    uint64_t acquire_semaphore;
    uint64_t timeline_value;
    uint8_t  submitted;
    uint8_t  fence_submitted;
} WolfCoreVkFrameInfo;

typedef struct WolfCoreVkExtraSync
{
    const uint64_t* waits;
    uint32_t        wait_count;
    const uint32_t* wait_stages;
    uint32_t        wait_stage_count;
    const uint64_t* signals;
    uint32_t        signal_count;
} WolfCoreVkExtraSync;

typedef struct WolfCoreVkExternalHandle
{
    int32_t fd;
    void*   win32;
} WolfCoreVkExternalHandle;

typedef struct WolfCoreVkImageFormat
{
    uint32_t vk_format;
    uint32_t texel_bytes;
    uint32_t block_bytes;
    uint32_t source_channels;
    uint32_t source_bytes_per_channel;
    uint8_t  expand_rgb;
    uint8_t  depth;
    uint8_t  stencil;
    uint32_t swizzle[4];
} WolfCoreVkImageFormat;

typedef struct WolfCoreVkImageInfo
{
    uint64_t              image;
    uint64_t              view;
    uint32_t              usage;
    WolfCoreVkImageFormat format;
    uint32_t              width;
    uint32_t              height;
    uint32_t              layers;
    uint32_t              mip_levels;
    uint32_t              kind;
    uint32_t              aspect;
    uint32_t              layout;
    WolfCoreVkAllocation  allocation;
    uint8_t               dedicated_allocation;
} WolfCoreVkImageInfo;

typedef struct WolfCoreVkRenderTargetInfo
{
    uint8_t  is_complete;
    uint32_t width;
    uint32_t height;
    uint32_t num_textures;
    uint32_t color_layout;
    uint64_t render_pass_rw;
    uint64_t render_pass_ro;
    uint64_t framebuffer;
    uint8_t  has_depth;
} WolfCoreVkRenderTargetInfo;

typedef struct WolfCoreVkSwapchainInfo
{
    uint8_t  is_valid;
    uint8_t  no_size;
    uint32_t format;
    uint32_t usage;
    uint8_t  is_srgb;
    uint32_t extent_w;
    uint32_t extent_h;
    uint32_t image_count;
    uint32_t present_mode;
} WolfCoreVkSwapchainInfo;

typedef struct WolfCoreVkPipelineState
{
    uint8_t  blend_src_color;
    uint8_t  blend_dst_color;
    uint8_t  blend_src_alpha;
    uint8_t  blend_dst_alpha;
    uint8_t  blend_enable;
    uint8_t  color_mask[4];
    uint8_t  depth_test;
    uint8_t  depth_write;
    uint32_t depth_func;
    uint8_t  cull_face;
    uint8_t  cull_front;
    uint8_t  wireframe;
    uint8_t  topology;
    uint32_t attribute_mask;
    uint32_t zero_instance_mask;
    uint32_t color_attachments;
    uint8_t  coverage_attachment;
    float    depth_bias_constant;
    float    depth_bias_slope;
    uint8_t  depth_clamp;
} WolfCoreVkPipelineState;

typedef struct WolfCoreVkSamplerSlot
{
    uint32_t binding;
    uint32_t count;
    uint32_t stages;
} WolfCoreVkSamplerSlot;

typedef struct WolfCoreVkBlockBinding
{
    char     name[128];
    uint32_t binding;
    uint32_t size;
    uint8_t  used;
} WolfCoreVkBlockBinding;

typedef struct WolfCoreVkResolvedSampler
{
    uint32_t binding;
    uint32_t array_size;
    uint32_t dim;
    uint8_t  arrayed;
    uint8_t  shadow;
    uint8_t  reserved[2];
    int32_t  channel;
} WolfCoreVkResolvedSampler;

typedef struct WolfCoreVkDescriptorImageInfo
{
    uint64_t sampler;
    uint64_t image_view;
    uint32_t image_layout;
    uint32_t reserved;
} WolfCoreVkDescriptorImageInfo;

typedef struct WolfCoreVkApi
{
    uint32_t abi_version;
    uint32_t struct_size;

    void (WOLFCORE_CALL *set_log_callback)(PFN_wolfcore_vk_log_cb cb, void* user_data);

    /* Loader */
    uint8_t     (WOLFCORE_CALL *loader_load_library)(uint8_t for_validation, char* err, size_t err_cap);
    uint8_t     (WOLFCORE_CALL *loader_is_loaded)(void);
    uint8_t     (WOLFCORE_CALL *loader_load_instance_functions)(void* instance, char* err, size_t err_cap);
    uint8_t     (WOLFCORE_CALL *loader_load_device_functions)(void* vk_device, char* err, size_t err_cap);
    void        (WOLFCORE_CALL *loader_unload_library)(void);
    const char* (WOLFCORE_CALL *loader_library_name)(void);
    const char* (WOLFCORE_CALL *loader_result_string)(int32_t vk_result);
    int32_t     (WOLFCORE_CALL *loader_version_string)(uint32_t packed, char* out_buf, size_t out_cap);
    uint32_t    (WOLFCORE_CALL *loader_copy_functions)(void** out_ptrs, uint32_t ptr_count);

    /* Allocator */
    uint8_t  (WOLFCORE_CALL *allocator_allocate)(WolfCoreVkAllocator* a, uint64_t req_size, uint64_t req_alignment, uint32_t req_memory_type_bits, uint32_t required, uint32_t preferred, uint8_t linear, uint8_t dedicated, uint64_t dedicated_buffer, uint64_t dedicated_image, uint32_t export_types, WolfCoreVkAllocation* out, char* err, size_t err_cap);
    void     (WOLFCORE_CALL *allocator_free)(WolfCoreVkAllocator* a, WolfCoreVkAllocation* alloc);
    void     (WOLFCORE_CALL *allocator_abandon)(WolfCoreVkAllocator* a);
    uint64_t (WOLFCORE_CALL *allocator_bytes_allocated)(WolfCoreVkAllocator* a);
    uint64_t (WOLFCORE_CALL *allocator_bytes_used)(WolfCoreVkAllocator* a);
    uint32_t (WOLFCORE_CALL *allocator_allocation_count)(WolfCoreVkAllocator* a);
    uint32_t (WOLFCORE_CALL *allocator_max_allocation_count)(WolfCoreVkAllocator* a);
    uint64_t (WOLFCORE_CALL *allocator_buffer_image_granularity)(WolfCoreVkAllocator* a);
    uint32_t (WOLFCORE_CALL *allocator_find_memory_type)(WolfCoreVkAllocator* a, uint32_t type_bits, uint32_t required, uint32_t preferred);
    void     (WOLFCORE_CALL *allocator_flush)(WolfCoreVkAllocator* a, const WolfCoreVkAllocation* alloc, uint64_t offset, uint64_t size);
    void     (WOLFCORE_CALL *allocator_invalidate)(WolfCoreVkAllocator* a, const WolfCoreVkAllocation* alloc, uint64_t offset, uint64_t size);

    /* Device */
    WolfCoreVkDevice*    (WOLFCORE_CALL *device_create)(void);
    void                 (WOLFCORE_CALL *device_destroy_handle)(WolfCoreVkDevice* d);
    void                 (WOLFCORE_CALL *device_set_compression_query_wanted)(uint8_t on);
    uint8_t              (WOLFCORE_CALL *device_create_instance)(WolfCoreVkDevice* d, const WolfCoreVkDeviceConfig* cfg, char* err, size_t err_cap);
    uint8_t              (WOLFCORE_CALL *device_choose_only)(WolfCoreVkDevice* d, uint64_t surface, char* err, size_t err_cap);
    uint8_t              (WOLFCORE_CALL *device_create_device)(WolfCoreVkDevice* d, uint64_t surface, char* err, size_t err_cap);
    void                 (WOLFCORE_CALL *device_destroy)(WolfCoreVkDevice* d);
    void                 (WOLFCORE_CALL *device_abandon)(WolfCoreVkDevice* d, const char* why);
    void                 (WOLFCORE_CALL *device_set_frames_in_flight)(WolfCoreVkDevice* d, uint32_t count);
    void                 (WOLFCORE_CALL *device_set_staging_ring)(WolfCoreVkDevice* d, WolfCoreVkStagingRing* ring);
    WolfCoreVkAllocator* (WOLFCORE_CALL *device_get_allocator)(WolfCoreVkDevice* d);
    void                 (WOLFCORE_CALL *device_get_caps)(WolfCoreVkDevice* d, WolfCoreVkDeviceCaps* out);
    void                 (WOLFCORE_CALL *device_get_chosen_info)(WolfCoreVkDevice* d, WolfCoreVkPhysicalDeviceInfo* out);
    uint32_t             (WOLFCORE_CALL *device_get_physical_device_count)(WolfCoreVkDevice* d);
    uint8_t              (WOLFCORE_CALL *device_get_physical_device_info)(WolfCoreVkDevice* d, uint32_t index, WolfCoreVkPhysicalDeviceInfo* out);
    int32_t              (WOLFCORE_CALL *device_get_about_line)(WolfCoreVkDevice* d, char* out_buf, size_t out_cap);
    int32_t              (WOLFCORE_CALL *device_get_hung_reason)(WolfCoreVkDevice* d, char* out_buf, size_t out_cap);
    int32_t              (WOLFCORE_CALL *device_get_last_validation_message)(WolfCoreVkDevice* d, char* out_buf, size_t out_cap);
    void                 (WOLFCORE_CALL *device_begin_frame)(WolfCoreVkDevice* d, WolfCoreVkFrameInfo* out);
    void                 (WOLFCORE_CALL *device_current_frame)(WolfCoreVkDevice* d, WolfCoreVkFrameInfo* out);
    void                 (WOLFCORE_CALL *device_flush_deferred)(WolfCoreVkDevice* d);
    uint8_t              (WOLFCORE_CALL *device_end_frame)(WolfCoreVkDevice* d, uint8_t wait_acquire, uint64_t render_done, const WolfCoreVkExtraSync* extra, char* err, size_t err_cap);
    uint8_t              (WOLFCORE_CALL *device_check_or_wait_frame_submit)(WolfCoreVkDevice* d, uint64_t submit_frame_counter, uint64_t timeline_value, uint32_t frame_slot, uint64_t timeout_ns, uint8_t* out_done);
    void                 (WOLFCORE_CALL *device_defer_destroy)(WolfCoreVkDevice* d, PFN_wolfcore_vk_deferred_cb cb, void* user_data);
    void*                (WOLFCORE_CALL *device_begin_one_time)(WolfCoreVkDevice* d);
    uint8_t              (WOLFCORE_CALL *device_end_one_time_and_wait)(WolfCoreVkDevice* d, void* cmd, char* err, size_t err_cap);
    void                 (WOLFCORE_CALL *device_take_one_time_stats)(WolfCoreVkDevice* d, uint32_t* count, double* ms);
    uint8_t              (WOLFCORE_CALL *device_export_memory)(WolfCoreVkDevice* d, uint64_t memory, WolfCoreVkExternalHandle* out, char* err, size_t err_cap);
    uint8_t              (WOLFCORE_CALL *device_create_exported_semaphore)(WolfCoreVkDevice* d, uint64_t* out_sem, WolfCoreVkExternalHandle* out_handle, char* err, size_t err_cap);
    void                 (WOLFCORE_CALL *device_close_external_handle)(WolfCoreVkDevice* d, WolfCoreVkExternalHandle* handle);
    void*                (WOLFCORE_CALL *device_begin_mid_frame)(WolfCoreVkDevice* d);
    void*                (WOLFCORE_CALL *device_pre_pass_transfer_cmd)(WolfCoreVkDevice* d);
    uint8_t              (WOLFCORE_CALL *device_submit_mid_frame)(WolfCoreVkDevice* d, void* cmd, const WolfCoreVkExtraSync* extra, char* err, size_t err_cap);
    void                 (WOLFCORE_CALL *device_discard_mid_frame)(WolfCoreVkDevice* d, void* cmd);
    uint8_t              (WOLFCORE_CALL *device_submit_sync)(WolfCoreVkDevice* d, void* cmd, const WolfCoreVkExtraSync* extra, uint8_t wait, char* err, size_t err_cap);
    uint8_t              (WOLFCORE_CALL *device_submit_tracked)(WolfCoreVkDevice* d, void* cmd, const WolfCoreVkExtraSync* extra, uint64_t fence, char* err, size_t err_cap);
    void                 (WOLFCORE_CALL *device_wait_idle_and_flush_deferred)(WolfCoreVkDevice* d);
    uint8_t              (WOLFCORE_CALL *device_wait_idle)(WolfCoreVkDevice* d);
    uint8_t              (WOLFCORE_CALL *device_queue_wait_idle_bounded)(WolfCoreVkDevice* d, const char* what);
    void                 (WOLFCORE_CALL *device_declare_hung)(WolfCoreVkDevice* d, const char* reason);
    uint8_t              (WOLFCORE_CALL *device_lost)(WolfCoreVkDevice* d, int32_t vk_result, const char* what);
    void                 (WOLFCORE_CALL *device_on_validation_message)(WolfCoreVkDevice* d, uint32_t severity, uint32_t types, const char* id, const char* message);

    /* Buffer */
    WolfCoreVkBuffer* (WOLFCORE_CALL *buffer_create_handle)(void);
    void              (WOLFCORE_CALL *buffer_destroy_handle)(WolfCoreVkBuffer* b);
    uint8_t           (WOLFCORE_CALL *buffer_create)(WolfCoreVkBuffer* b, WolfCoreVkDevice* d, uint64_t size, uint32_t usage, uint8_t host_only, char* err, size_t err_cap);
    void              (WOLFCORE_CALL *buffer_destroy)(WolfCoreVkBuffer* b);
    uint8_t           (WOLFCORE_CALL *buffer_is_valid)(WolfCoreVkBuffer* b);
    uint64_t          (WOLFCORE_CALL *buffer_vk_handle)(WolfCoreVkBuffer* b);
    uint64_t          (WOLFCORE_CALL *buffer_size)(WolfCoreVkBuffer* b);
    uint8_t*          (WOLFCORE_CALL *buffer_host_data)(WolfCoreVkBuffer* b);
    void              (WOLFCORE_CALL *buffer_invalidate_for_read)(WolfCoreVkBuffer* b);
    void              (WOLFCORE_CALL *buffer_write)(WolfCoreVkBuffer* b, uint64_t offset, const void* data, uint64_t size);
    void              (WOLFCORE_CALL *buffer_mark_dirty)(WolfCoreVkBuffer* b, uint64_t offset, uint64_t size);
    uint8_t           (WOLFCORE_CALL *buffer_has_pending_uploads)(WolfCoreVkBuffer* b);
    void              (WOLFCORE_CALL *buffer_record_uploads)(WolfCoreVkBuffer* b, void* cmd, uint32_t dst_stages, uint32_t dst_access, WolfCoreVkStagingRing* ring);
    uint8_t           (WOLFCORE_CALL *buffer_upload_now)(WolfCoreVkBuffer* b, uint32_t dst_stages, uint32_t dst_access, char* err, size_t err_cap);

    /* Staging ring */
    WolfCoreVkStagingRing* (WOLFCORE_CALL *staging_ring_create_handle)(void);
    void                   (WOLFCORE_CALL *staging_ring_destroy_handle)(WolfCoreVkStagingRing* r);
    uint8_t                (WOLFCORE_CALL *staging_ring_init)(WolfCoreVkStagingRing* r, WolfCoreVkDevice* d, uint64_t bytes_per_frame, char* err, size_t err_cap);
    void                   (WOLFCORE_CALL *staging_ring_destroy)(WolfCoreVkStagingRing* r);
    void                   (WOLFCORE_CALL *staging_ring_begin_frame)(WolfCoreVkStagingRing* r, uint32_t frame_index);
    uint8_t                (WOLFCORE_CALL *staging_ring_allocate)(WolfCoreVkStagingRing* r, uint64_t size, uint64_t* out_buf, uint64_t* out_offset, uint8_t** out_host);
    void                   (WOLFCORE_CALL *staging_ring_flush)(WolfCoreVkStagingRing* r, uint64_t offset, uint64_t size);
    uint64_t               (WOLFCORE_CALL *staging_ring_used)(WolfCoreVkStagingRing* r);
    uint64_t               (WOLFCORE_CALL *staging_ring_bytes_per_frame)(WolfCoreVkStagingRing* r);

    /* Vertex buffer */
    WolfCoreVkVertexBuffer* (WOLFCORE_CALL *vbuf_create_handle)(void);
    void                    (WOLFCORE_CALL *vbuf_destroy_handle)(WolfCoreVkVertexBuffer* vb);
    void                    (WOLFCORE_CALL *vbuf_init)(WolfCoreVkVertexBuffer* vb, WolfCoreVkDevice* d, uint32_t typemask);
    void                    (WOLFCORE_CALL *vbuf_init_external)(WolfCoreVkVertexBuffer* vb, uint32_t typemask, uint32_t nverts, uint32_t nindices, uint64_t vbuf, uint64_t voff, uint64_t ibuf, uint64_t ioff, uint32_t index_type);
    uint8_t                 (WOLFCORE_CALL *vbuf_allocate)(WolfCoreVkVertexBuffer* vb, uint32_t nverts, uint32_t nindices, char* err, size_t err_cap);
    void                    (WOLFCORE_CALL *vbuf_destroy)(WolfCoreVkVertexBuffer* vb);
    uint8_t*                (WOLFCORE_CALL *vbuf_map_vertex)(WolfCoreVkVertexBuffer* vb, uint32_t attr_type, uint32_t index, int32_t count);
    uint8_t*                (WOLFCORE_CALL *vbuf_map_index)(WolfCoreVkVertexBuffer* vb, uint32_t index, int32_t count);
    void                    (WOLFCORE_CALL *vbuf_unmap)(WolfCoreVkVertexBuffer* vb);
    uint8_t                 (WOLFCORE_CALL *vbuf_has_pending_uploads)(WolfCoreVkVertexBuffer* vb);
    void                    (WOLFCORE_CALL *vbuf_record_uploads)(WolfCoreVkVertexBuffer* vb, void* cmd, WolfCoreVkStagingRing* ring);
    void                    (WOLFCORE_CALL *vbuf_bind)(WolfCoreVkVertexBuffer* vb, void* cmd, uint32_t attrib_mask);
    void                    (WOLFCORE_CALL *vbuf_draw_range)(WolfCoreVkVertexBuffer* vb, void* cmd, uint32_t count, uint32_t indices_offset);
    void                    (WOLFCORE_CALL *vbuf_draw_arrays)(WolfCoreVkVertexBuffer* vb, void* cmd, uint32_t first, uint32_t count);
    uint32_t                (WOLFCORE_CALL *vbuf_calc_offsets)(uint32_t typemask, uint32_t* offsets_out, uint32_t num_vertices);
    void                    (WOLFCORE_CALL *vbuf_attrib_format)(uint32_t attr_type, uint32_t* out_vk_format, uint32_t* out_size, uint8_t* out_integer);
    void                    (WOLFCORE_CALL *vbuf_get_stats)(WolfCoreVkVertexBuffer* vb, uint32_t* out_nverts, uint32_t* out_nindices, uint32_t* out_typemask, uint32_t* out_vsize, uint32_t* out_isize, uint8_t* out_external, uint64_t* out_vbuf, uint64_t* out_ibuf, uint8_t** out_mapped_data, uint8_t** out_mapped_indices);
    uint32_t                (WOLFCORE_CALL *vbuf_get_offset)(WolfCoreVkVertexBuffer* vb, uint32_t attr_type);

    /* Image & SamplerCache */
    uint8_t         (WOLFCORE_CALL *image_format_for)(uint32_t gl_internal_fmt, uint32_t gl_pixel_type, WolfCoreVkImageFormat* out);
    const char*     (WOLFCORE_CALL *image_format_name)(uint32_t vk_format);
    void            (WOLFCORE_CALL *image_shared_depth_format)(WolfCoreVkDevice* d, uint32_t kind, uint32_t usage, WolfCoreVkImageFormat* out_fmt, uint32_t* out_gl_internal_fmt, uint8_t* out_is_d24);
    uint8_t         (WOLFCORE_CALL *image_external_format_supported)(WolfCoreVkDevice* d, uint32_t kind, const WolfCoreVkImageFormat* fmt, uint32_t usage, uint8_t* out_dedicated_only, char* err, size_t err_cap);
    WolfCoreVkImage*(WOLFCORE_CALL *image_create_handle)(void);
    void            (WOLFCORE_CALL *image_destroy_handle)(WolfCoreVkImage* img);
    uint8_t         (WOLFCORE_CALL *image_create)(WolfCoreVkImage* img, WolfCoreVkDevice* d, uint32_t kind, const WolfCoreVkImageFormat* fmt, uint32_t w, uint32_t h, uint32_t layers, uint32_t mips, uint32_t usage, uint8_t dedicated, char* err, size_t err_cap);
    uint8_t         (WOLFCORE_CALL *image_create_external)(WolfCoreVkImage* img, WolfCoreVkDevice* d, uint32_t kind, const WolfCoreVkImageFormat* fmt, uint32_t w, uint32_t h, uint32_t layers, uint32_t mips, uint32_t usage, char* err, size_t err_cap);
    uint64_t        (WOLFCORE_CALL *image_create_view)(WolfCoreVkImage* img, uint32_t view_type, uint32_t base_mip, uint32_t mip_count, uint32_t base_layer, uint32_t layer_count, uint8_t attachment, char* err, size_t err_cap);
    uint8_t         (WOLFCORE_CALL *image_export_memory)(WolfCoreVkImage* img, WolfCoreVkExternalHandle* out, char* err, size_t err_cap);
    void            (WOLFCORE_CALL *image_destroy)(WolfCoreVkImage* img);
    uint8_t         (WOLFCORE_CALL *image_upload)(WolfCoreVkImage* img, void* cmd, uint32_t mip, uint32_t layer, uint32_t w, uint32_t h, const void* data, uint32_t gl_pixel_type, uint8_t swap_bytes, char* err, size_t err_cap);
    uint8_t         (WOLFCORE_CALL *image_upload_sub_rect)(WolfCoreVkImage* img, void* cmd, uint32_t mip, uint32_t layer, uint32_t x_off, uint32_t y_off, uint32_t w, uint32_t h, uint32_t src_row_pixels, const void* data, uint32_t gl_pixel_fmt, uint32_t gl_pixel_type, uint8_t swap_bytes, char* err, size_t err_cap);
    void            (WOLFCORE_CALL *image_generate_mipmaps)(WolfCoreVkImage* img, void* cmd);
    void            (WOLFCORE_CALL *image_transition)(WolfCoreVkImage* img, void* cmd, uint32_t new_layout, uint32_t dst_stages, uint32_t dst_access);
    void            (WOLFCORE_CALL *image_note_layout)(WolfCoreVkImage* img, uint32_t layout, uint32_t stages, uint32_t access);
    uint8_t         (WOLFCORE_CALL *image_read_back)(WolfCoreVkImage* img, PFN_wolfcore_vk_bytes_sink sink, void* user_data, char* err, size_t err_cap);
    void            (WOLFCORE_CALL *image_get_info)(WolfCoreVkImage* img, WolfCoreVkImageInfo* out);
    WolfCoreVkSamplerCache* (WOLFCORE_CALL *sampler_cache_create_handle)(void);
    void            (WOLFCORE_CALL *sampler_cache_destroy_handle)(WolfCoreVkSamplerCache* sc);
    void            (WOLFCORE_CALL *sampler_cache_init)(WolfCoreVkSamplerCache* sc, WolfCoreVkDevice* d, float max_anisotropy);
    void            (WOLFCORE_CALL *sampler_cache_destroy)(WolfCoreVkSamplerCache* sc);
    uint64_t        (WOLFCORE_CALL *sampler_cache_get)(WolfCoreVkSamplerCache* sc, uint32_t filter, uint32_t address, uint8_t has_mips, uint8_t shadow_compare);

    /* RenderTarget */
    WolfCoreVkRenderTarget* (WOLFCORE_CALL *rt_create_handle)(void);
    void     (WOLFCORE_CALL *rt_destroy_handle)(WolfCoreVkRenderTarget* rt);
    void     (WOLFCORE_CALL *rt_init)(WolfCoreVkRenderTarget* rt, WolfCoreVkDevice* d);
    uint8_t  (WOLFCORE_CALL *rt_allocate)(WolfCoreVkRenderTarget* rt, uint32_t resx, uint32_t resy, uint32_t gl_color_fmt, uint8_t depth, uint8_t shared, char* err, size_t err_cap);
    uint8_t  (WOLFCORE_CALL *rt_add_color_attachment)(WolfCoreVkRenderTarget* rt, uint32_t gl_color_fmt, char* err, size_t err_cap);
    uint8_t  (WOLFCORE_CALL *rt_allocate_depth)(WolfCoreVkRenderTarget* rt, char* err, size_t err_cap);
    void     (WOLFCORE_CALL *rt_set_external_depth)(WolfCoreVkRenderTarget* rt, WolfCoreVkImage* depth);
    void     (WOLFCORE_CALL *rt_release)(WolfCoreVkRenderTarget* rt);
    uint8_t  (WOLFCORE_CALL *rt_resize)(WolfCoreVkRenderTarget* rt, uint32_t resx, uint32_t resy, char* err, size_t err_cap);
    uint8_t  (WOLFCORE_CALL *rt_add_external_layer_attachment)(WolfCoreVkRenderTarget* rt, WolfCoreVkImage* img, uint32_t layer, char* err, size_t err_cap);
    void     (WOLFCORE_CALL *rt_set_color_layout)(WolfCoreVkRenderTarget* rt, uint32_t layout);
    uint8_t  (WOLFCORE_CALL *rt_ensure_pass)(WolfCoreVkRenderTarget* rt, char* err, size_t err_cap);
    void     (WOLFCORE_CALL *rt_begin)(WolfCoreVkRenderTarget* rt, void* cmd, uint8_t clear_color, uint8_t clear_depth, const float clear_rgba[4], float depth_value, uint8_t has_viewport, int32_t vx, int32_t vy, uint32_t vw, uint32_t vh, uint8_t secondary_contents, uint64_t* out_pass, uint64_t* out_fb, uint8_t depth_read_only);
    void     (WOLFCORE_CALL *rt_end)(WolfCoreVkRenderTarget* rt, void* cmd);
    uint8_t  (WOLFCORE_CALL *rt_read_pixels)(WolfCoreVkRenderTarget* rt, uint32_t attachment, PFN_wolfcore_vk_bytes_sink sink, void* user_data, char* err, size_t err_cap);
    void     (WOLFCORE_CALL *rt_get_info)(WolfCoreVkRenderTarget* rt, WolfCoreVkRenderTargetInfo* out);
    WolfCoreVkImage* (WOLFCORE_CALL *rt_get_image)(WolfCoreVkRenderTarget* rt, uint32_t i);
    WolfCoreVkImage* (WOLFCORE_CALL *rt_get_depth_image)(WolfCoreVkRenderTarget* rt);
    uint32_t (WOLFCORE_CALL *rt_color_format)(WolfCoreVkRenderTarget* rt, uint32_t i);

    /* Swapchain */
    WolfCoreVkSwapchain* (WOLFCORE_CALL *swapchain_create_handle)(void);
    void        (WOLFCORE_CALL *swapchain_destroy_handle)(WolfCoreVkSwapchain* s);
    uint8_t     (WOLFCORE_CALL *swapchain_create)(WolfCoreVkSwapchain* s, WolfCoreVkDevice* d, uint64_t surface, uint32_t w, uint32_t h, uint8_t vsync, char* err, size_t err_cap);
    uint8_t     (WOLFCORE_CALL *swapchain_recreate)(WolfCoreVkSwapchain* s, uint32_t w, uint32_t h, uint8_t vsync, char* err, size_t err_cap);
    void        (WOLFCORE_CALL *swapchain_set_present_mode_override)(WolfCoreVkSwapchain* s, uint32_t mode);
    uint8_t     (WOLFCORE_CALL *swapchain_destroy)(WolfCoreVkSwapchain* s);
    void        (WOLFCORE_CALL *swapchain_forget)(WolfCoreVkSwapchain* s);
    uint8_t     (WOLFCORE_CALL *swapchain_acquire)(WolfCoreVkSwapchain* s, uint64_t signal_sem, uint32_t* out_img_idx, uint8_t* out_of_date, uint8_t* out_timed_out, char* err, size_t err_cap);
    uint8_t     (WOLFCORE_CALL *swapchain_present)(WolfCoreVkSwapchain* s, void* queue, uint64_t render_done, uint32_t img_idx, uint8_t* out_of_date, char* err, size_t err_cap);
    void        (WOLFCORE_CALL *swapchain_get_info)(WolfCoreVkSwapchain* s, WolfCoreVkSwapchainInfo* out);
    uint64_t    (WOLFCORE_CALL *swapchain_get_image)(WolfCoreVkSwapchain* s, uint32_t i);
    uint64_t    (WOLFCORE_CALL *swapchain_get_view)(WolfCoreVkSwapchain* s, uint32_t i);
    uint64_t    (WOLFCORE_CALL *swapchain_get_render_done)(WolfCoreVkSwapchain* s, uint32_t i);
    const char* (WOLFCORE_CALL *swapchain_present_mode_string)(WolfCoreVkSwapchain* s);
    const char* (WOLFCORE_CALL *swapchain_format_string)(WolfCoreVkSwapchain* s);

    /* SPIR-V reflection */
    WolfCoreVkSpirvModule* (WOLFCORE_CALL *spirv_reflect_create)(const uint32_t* words, size_t word_count, char* err, size_t err_cap);
    void     (WOLFCORE_CALL *spirv_reflect_destroy)(WolfCoreVkSpirvModule* m);
    void     (WOLFCORE_CALL *spirv_module_info)(WolfCoreVkSpirvModule* m, uint32_t* out_exec_model, const char** out_entry, uint32_t* out_blocks, uint32_t* out_samplers, uint32_t* out_inputs, uint32_t* out_outputs);
    void     (WOLFCORE_CALL *spirv_get_block)(WolfCoreVkSpirvModule* m, uint32_t idx, const char** out_name, uint32_t* out_set, uint32_t* out_binding, uint32_t* out_size, uint8_t* out_push, uint8_t* out_used, uint32_t* out_member_count);
    void     (WOLFCORE_CALL *spirv_get_block_member)(WolfCoreVkSpirvModule* m, uint32_t block_idx, uint32_t member_idx, const char** out_name, uint32_t* out_base, uint32_t* out_cols, uint32_t* out_rows, uint32_t* out_arr_size, uint32_t* out_offset, uint32_t* out_arr_stride, uint32_t* out_mat_stride, uint8_t* out_row_major);
    void     (WOLFCORE_CALL *spirv_get_sampler)(WolfCoreVkSpirvModule* m, uint32_t idx, const char** out_name, uint32_t* out_set, uint32_t* out_binding, uint32_t* out_arr_size, uint32_t* out_dim, uint8_t* out_arrayed, uint8_t* out_shadow, uint8_t* out_ms, uint8_t* out_used);
    void     (WOLFCORE_CALL *spirv_get_input)(WolfCoreVkSpirvModule* m, uint32_t idx, const char** out_name, uint32_t* out_loc, uint32_t* out_base, uint32_t* out_comps, uint32_t* out_locs);
    void     (WOLFCORE_CALL *spirv_get_output)(WolfCoreVkSpirvModule* m, uint32_t idx, const char** out_name, uint32_t* out_loc, uint32_t* out_arr_size);
    uint32_t (WOLFCORE_CALL *spirv_member_element_size)(uint32_t base, uint32_t cols, uint32_t rows, uint32_t arr_stride, uint32_t mat_stride, uint8_t row_major);

    /* Topology, Program & PipelineCache */
    uint32_t (WOLFCORE_CALL *topology_fan_to_triangle_list_u16)(uint32_t first, uint32_t count, const uint16_t* indices, uint32_t* out_indices, uint32_t out_cap);
    uint32_t (WOLFCORE_CALL *topology_fan_to_triangle_list_u32)(uint32_t first, uint32_t count, const uint32_t* indices, uint32_t* out_indices, uint32_t out_cap);

    WolfCoreVkProgram* (WOLFCORE_CALL *program_create_handle)(void);
    void     (WOLFCORE_CALL *program_destroy_handle)(WolfCoreVkProgram* p);
    uint8_t  (WOLFCORE_CALL *program_create)(WolfCoreVkProgram* p, WolfCoreVkDevice* d, const char* name, const uint32_t* vert, size_t vert_words, const uint32_t* geom, size_t geom_words, const uint32_t* frag, size_t frag_words, char* err, size_t err_cap);
    void     (WOLFCORE_CALL *program_destroy)(WolfCoreVkProgram* p);
    uint8_t  (WOLFCORE_CALL *program_is_valid)(WolfCoreVkProgram* p);
    void     (WOLFCORE_CALL *program_set_spec_constant)(WolfCoreVkProgram* p, uint32_t id, float value);
    uint8_t  (WOLFCORE_CALL *program_has_spec_constant)(WolfCoreVkProgram* p, uint32_t id);
    uint64_t (WOLFCORE_CALL *program_pipeline_layout)(WolfCoreVkProgram* p);
    uint64_t (WOLFCORE_CALL *program_uniform_set_layout)(WolfCoreVkProgram* p);
    uint64_t (WOLFCORE_CALL *program_sampler_set_layout)(WolfCoreVkProgram* p);
    uint64_t (WOLFCORE_CALL *program_block_set_layout)(WolfCoreVkProgram* p);
    uint32_t (WOLFCORE_CALL *program_stage_resources)(WolfCoreVkProgram* p, uint32_t stage);
    int32_t  (WOLFCORE_CALL *program_input_location)(WolfCoreVkProgram* p, const char* attrib_name);
    uint32_t (WOLFCORE_CALL *program_attribute_mask)(WolfCoreVkProgram* p);
    int32_t  (WOLFCORE_CALL *program_sampler_binding)(WolfCoreVkProgram* p, const char* name);
    uint8_t  (WOLFCORE_CALL *program_sampler_in_layout)(WolfCoreVkProgram* p, uint32_t binding);
    uint32_t (WOLFCORE_CALL *program_sampler_slot_count)(WolfCoreVkProgram* p);
    void     (WOLFCORE_CALL *program_get_sampler_slot)(WolfCoreVkProgram* p, uint32_t idx, WolfCoreVkSamplerSlot* out);
    uint32_t (WOLFCORE_CALL *program_block_count)(WolfCoreVkProgram* p);
    void     (WOLFCORE_CALL *program_get_block)(WolfCoreVkProgram* p, uint32_t idx, WolfCoreVkBlockBinding* out);
    void     (WOLFCORE_CALL *program_get_stage_info)(WolfCoreVkProgram* p, uint32_t stage, uint64_t* out_module, int32_t* out_uniform_block_idx, int32_t* out_push_block_idx);
    WolfCoreVkSpirvModule* (WOLFCORE_CALL *program_copy_stage_spirv)(WolfCoreVkProgram* p, uint32_t stage);
    uint32_t (WOLFCORE_CALL *program_sampler_count)(WolfCoreVkProgram* p);
    void     (WOLFCORE_CALL *program_get_sampler)(WolfCoreVkProgram* p, uint32_t idx, const char** out_name, uint32_t* out_set, uint32_t* out_binding, uint32_t* out_arr_size, uint32_t* out_dim, uint8_t* out_arrayed, uint8_t* out_shadow, uint8_t* out_ms, uint8_t* out_used);

    uint64_t (WOLFCORE_CALL *pipeline_state_hash)(const WolfCoreVkPipelineState* st);
    WolfCoreVkPipelineCache* (WOLFCORE_CALL *pipeline_cache_create_handle)(void);
    void     (WOLFCORE_CALL *pipeline_cache_destroy_handle)(WolfCoreVkPipelineCache* pc);
    void     (WOLFCORE_CALL *pipeline_cache_init)(WolfCoreVkPipelineCache* pc, WolfCoreVkDevice* d, const char* disk_file);
    void     (WOLFCORE_CALL *pipeline_cache_save_if_due)(WolfCoreVkPipelineCache* pc, double now_seconds);
    void     (WOLFCORE_CALL *pipeline_cache_destroy)(WolfCoreVkPipelineCache* pc);
    void     (WOLFCORE_CALL *pipeline_cache_abandon)(WolfCoreVkPipelineCache* pc);
    uint64_t (WOLFCORE_CALL *pipeline_cache_get)(WolfCoreVkPipelineCache* pc, WolfCoreVkProgram* prog, const WolfCoreVkPipelineState* st, uint64_t render_pass);
    uint32_t (WOLFCORE_CALL *pipeline_cache_count)(WolfCoreVkPipelineCache* pc);
    void     (WOLFCORE_CALL *pipeline_cache_forget_render_pass)(uint64_t pass);
    void     (WOLFCORE_CALL *pipeline_cache_forget_program)(WolfCoreVkProgram* prog);

    /* Frame uniforms */
    WolfCoreVkFrameUniforms* (WOLFCORE_CALL *frame_uniforms_create_handle)(void);
    void     (WOLFCORE_CALL *frame_uniforms_destroy_handle)(WolfCoreVkFrameUniforms* fu);
    uint8_t  (WOLFCORE_CALL *frame_uniforms_init)(WolfCoreVkFrameUniforms* fu, WolfCoreVkDevice* d, uint64_t bytes_per_frame, char* err, size_t err_cap);
    void     (WOLFCORE_CALL *frame_uniforms_destroy)(WolfCoreVkFrameUniforms* fu);
    void     (WOLFCORE_CALL *frame_uniforms_begin_frame)(WolfCoreVkFrameUniforms* fu, uint32_t frame_index);
    void     (WOLFCORE_CALL *frame_uniforms_reset_pools)(WolfCoreVkFrameUniforms* fu);
    uint8_t  (WOLFCORE_CALL *frame_uniforms_push)(WolfCoreVkFrameUniforms* fu, const void* data, uint64_t size, uint64_t* out_offset, uint8_t essential);
    uint64_t (WOLFCORE_CALL *frame_uniforms_buffer)(WolfCoreVkFrameUniforms* fu);
    uint64_t (WOLFCORE_CALL *frame_uniforms_allocate)(WolfCoreVkFrameUniforms* fu, uint64_t layout);
    uint64_t (WOLFCORE_CALL *frame_uniforms_used)(WolfCoreVkFrameUniforms* fu);
    uint64_t (WOLFCORE_CALL *frame_uniforms_capacity)(WolfCoreVkFrameUniforms* fu);
    uint64_t (WOLFCORE_CALL *frame_uniforms_epoch)(WolfCoreVkFrameUniforms* fu);
    uint8_t  (WOLFCORE_CALL *frame_uniforms_need_bind)(WolfCoreVkFrameUniforms* fu, void* cmd, uint32_t set_index, uint64_t layout, uint64_t set, const uint32_t* offsets, uint32_t offset_count);
    uint8_t  (WOLFCORE_CALL *frame_uniforms_need_push_constants)(WolfCoreVkFrameUniforms* fu, void* cmd, uint64_t layout);
    void     (WOLFCORE_CALL *frame_uniforms_forget_bound)(WolfCoreVkFrameUniforms* fu);

    /* Shader recipe keys, store stamp, and uniform/descriptor mirror (v1.4.0+) */
    int32_t  (WOLFCORE_CALL *shader_version_line)(int32_t glsl_major, int32_t glsl_minor, uint8_t geometry_shader, char* out_buf, size_t out_cap);
    uint8_t  (WOLFCORE_CALL *shader_spec_constant)(const char* define_name, uint32_t* out_id);
    size_t   (WOLFCORE_CALL *shader_used_defines)(const char* const* words, size_t word_count, const char* const* def_keys, const char* const* def_vals, size_t def_count, uint32_t* out_indices, size_t out_cap);
    int32_t  (WOLFCORE_CALL *shader_unit_recipe)(const char* stage, const char* filename, int32_t found_level, const char* version_line, const char* const* def_keys, const char* const* def_vals, size_t def_count, int32_t channels, uint8_t amd, uint8_t old_select, char* out_buf, size_t out_cap);
    int32_t  (WOLFCORE_CALL *shader_program_key)(const char* const* unit_recipes, size_t recipe_count, char* out_hex, size_t out_cap);
    int32_t  (WOLFCORE_CALL *shader_tree_md5)(const char* shaders_dir, char* out_hex, size_t out_cap);
    uint8_t  (WOLFCORE_CALL *shader_check_store)(const char* spv_dir, const char* transform_md5, char* out_line, size_t line_cap);

    WolfCoreVkShaderMirror* (WOLFCORE_CALL *shader_mirror_create)(WolfCoreVkDevice* dev, WolfCoreVkProgram* prog, const char* key, const char* name);
    void     (WOLFCORE_CALL *shader_mirror_destroy)(WolfCoreVkShaderMirror* m);
    uint8_t  (WOLFCORE_CALL *shader_mirror_set)(WolfCoreVkShaderMirror* m, const char* name, uint32_t kind, uint32_t count, const void* data, uint8_t transpose);
    uint8_t  (WOLFCORE_CALL *shader_mirror_set_reserved)(WolfCoreVkShaderMirror* m, uint32_t index, const char* name, uint32_t kind, uint32_t count, const void* data, uint8_t transpose);
    int32_t  (WOLFCORE_CALL *shader_mirror_sampler_channel)(WolfCoreVkShaderMirror* m, const char* sampler_name);
    uint32_t (WOLFCORE_CALL *shader_mirror_resolved_sampler_count)(WolfCoreVkShaderMirror* m, uint32_t* out_max_binding);
    void     (WOLFCORE_CALL *shader_mirror_get_resolved_sampler)(WolfCoreVkShaderMirror* m, uint32_t idx, WolfCoreVkResolvedSampler* out);
    uint8_t  (WOLFCORE_CALL *shader_mirror_debug_member)(WolfCoreVkShaderMirror* m, const char* name, float* out_floats, uint32_t float_cap, uint32_t* out_float_count, char* out_where, size_t where_cap);
    int32_t  (WOLFCORE_CALL *shader_mirror_describe_uniforms)(WolfCoreVkShaderMirror* m, char* out_buf, size_t out_cap);
    uint8_t  (WOLFCORE_CALL *shader_mirror_prepare_uniforms)(WolfCoreVkShaderMirror* m, WolfCoreVkFrameUniforms* ring, const uint8_t** out_push_data, uint32_t* out_push_size, uint64_t* out_set0, uint32_t out_offsets[2], uint32_t* out_offset_count);
    uint8_t  (WOLFCORE_CALL *shader_mirror_bind_uniforms)(WolfCoreVkShaderMirror* m, void* cmd, WolfCoreVkFrameUniforms* ring);
    uint8_t  (WOLFCORE_CALL *shader_mirror_prepare_samplers)(WolfCoreVkShaderMirror* m, WolfCoreVkFrameUniforms* ring, const WolfCoreVkDescriptorImageInfo* by_binding, uint32_t binding_count, const WolfCoreVkDescriptorImageInfo* fallback, uint64_t* out_set1);
    uint8_t  (WOLFCORE_CALL *shader_mirror_bind_samplers)(WolfCoreVkShaderMirror* m, void* cmd, WolfCoreVkFrameUniforms* ring, const WolfCoreVkDescriptorImageInfo* by_binding, uint32_t binding_count, const WolfCoreVkDescriptorImageInfo* fallback);
    uint8_t  (WOLFCORE_CALL *shader_mirror_prepare_blocks)(WolfCoreVkShaderMirror* m, WolfCoreVkFrameUniforms* ring, const uint32_t* offsets, uint32_t count, uint64_t* out_set2, uint32_t out_sorted[8], uint32_t* out_sorted_count);
    uint8_t  (WOLFCORE_CALL *shader_mirror_bind_blocks)(WolfCoreVkShaderMirror* m, void* cmd, WolfCoreVkFrameUniforms* ring, const uint32_t* offsets, uint32_t count);

    /* Hybrid VK_KHR_ray_query RTGI & Off-Screen RT Reflections (v1.6.0+) */
    uint8_t              (WOLFCORE_CALL *rt_supported)(WolfCoreVkDevice* d);
    WolfCoreVkRayTracer* (WOLFCORE_CALL *rt_create)(WolfCoreVkDevice* d);
    void                 (WOLFCORE_CALL *rt_destroy)(WolfCoreVkRayTracer* rt);
    uint8_t              (WOLFCORE_CALL *rt_has_mesh)(WolfCoreVkRayTracer* rt, uint64_t mesh_key, uint32_t geom_version);
    uint8_t              (WOLFCORE_CALL *rt_upload_mesh)(WolfCoreVkRayTracer* rt, uint64_t mesh_key, uint32_t geom_version, const float* positions_xyz, uint32_t vertex_count, const uint32_t* indices, uint32_t index_count);
    void                 (WOLFCORE_CALL *rt_drop_mesh)(WolfCoreVkRayTracer* rt, uint64_t mesh_key);
    uint8_t              (WOLFCORE_CALL *rt_render_frame)(WolfCoreVkRayTracer* rt, void* cmd, WolfCoreVkRenderTarget* deferred_rt, WolfCoreVkRenderTarget* screen_rt, const WolfCoreVkRtInstance* instances, uint32_t instance_count, const WolfCoreVkRtFrameParams* params);
} WolfCoreVkApi;

/* ============================================================================
 * Ocean / Surf / Eikonal / Waterline Clearance Solver C ABI (v1.4.0+)
 * ========================================================================== */

typedef struct WolfCoreWaterApi
{
    uint32_t abi_version;
    uint32_t struct_size;

    float   (WOLFCORE_CALL *surf_zone_of)(float w);
    float   (WOLFCORE_CALL *surf_weight_for)(float z);
    int32_t (WOLFCORE_CALL *surf_blur_radius)(float k0, float texel_m, int32_t max_texels);
    float   (WOLFCORE_CALL *surf_wavenumber)(float k0, float h);
    float   (WOLFCORE_CALL *surf_shoal_gain)(float k0, float k, float h);

    void (WOLFCORE_CALL *bake_depth_field)(
        int32_t res,
        float   ox,
        float   oy,
        float   sx,
        float   sy,
        float   water_level,
        const float* raw_h,
        uint8_t (WOLFCORE_CALL *sample_outside)(float px, float py, float* out_h, void* user),
        void*   user,
        float*  out_depth_rgba);

    void (WOLFCORE_CALL *bake_exposure_eikonal)(
        int32_t eres,
        float   esx,
        float   esy,
        float   k0,
        float   open_sea_m,
        float   surf_path_land_reach_m,
        float   reef_slope,
        const uint8_t* is_land,
        const float*   edepth,
        float*         out_expo_rgba);

    void (WOLFCORE_CALL *bake_surf_zones)(
        int32_t zw,
        int32_t zh,
        float   k0,
        float   texel_m,
        int32_t max_blur_texels,
        const float* zone_data,
        const float* surf_mask,
        const float* surf_scale,
        float*       out_surf_w,
        float*       out_zone_rg);

    void (WOLFCORE_CALL *clearance_classify_open)(
        int32_t n,
        float   t,
        float   big,
        float   open_fetch_m,
        float   open_near_m,
        float   open_far_m,
        float   open_onto_land_m,
        uint8_t is_coarsest,
        double  ox,
        double  oy,
        const float*   land,
        const uint8_t* void_mask,
        float          tc,
        double         cox,
        double         coy,
        const float*   coarse_land,
        const float*   coarse_open_dist,
        float*         out_open_dist,
        float*         out_open_w);

    void (WOLFCORE_CALL *clearance_solve)(
        int32_t      n,
        float        t,
        float        alpha,
        float        chamfer,
        float        big,
        const float* src,
        float*       out_s,
        float*       out_d);
} WolfCoreWaterApi;

/* ============================================================================
 * Planetary & Orbital World Map Engine C ABI (v1.5.0+)
 *
 * Proprietary to IntelligentWolf Ltd — zero Linden Lab or Firestorm code.
 * ========================================================================== */

typedef struct WolfCoreMapView
{
    double centre_x;
    double centre_y;
    double radius;
    float  ppr;
    float  globe_t;
    float  view_w;
    float  view_h;
    double clock_sec;
} WolfCoreMapView;

typedef struct WolfCoreMapScreenPt
{
    float   x;
    float   y;
    float   shade;
    float   scale;
    uint8_t visible;
    uint8_t reserved[3];
} WolfCoreMapScreenPt;

typedef struct WolfCoreMapColorVert
{
    float x;
    float y;
    float r;
    float g;
    float b;
    float a;
} WolfCoreMapColorVert;

typedef struct WolfCoreMapWeatherCell
{
    double   gx;
    double   gy;
    float    size_m;
    uint8_t  kind;       /* 0=none, 1=rain, 2=snow, 3=thunder, 4=fog */
    uint8_t  level;      /* 1..4 */
    uint8_t  aurora;     /* 0..100 */
    uint8_t  reserved;
    float    snow_cover; /* 0..1 */
    uint32_t aurora_rgb; /* 0x00RRGGBB */
} WolfCoreMapWeatherCell;

typedef struct WolfCoreMapHurricane
{
    double  gx;
    double  gy;
    float   radius_m;
    float   eye_m;
    int32_t category;
    int32_t hemisphere; /* +1 northern, -1 southern */
    float   org;        /* 0..1 */
} WolfCoreMapHurricane;

typedef struct WolfCoreMapWormhole
{
    double  ax;
    double  ay;
    double  az;
    double  bx;
    double  by;
    double  bz;
    uint8_t large;
    uint8_t reserved[7];
} WolfCoreMapWormhole;

typedef struct WolfCoreMapApi
{
    uint32_t abi_version;
    uint32_t struct_size;

    void (WOLFCORE_CALL *bake_planetary_tile)(
        const uint8_t* src_pixels,
        int32_t        width,
        int32_t        height,
        int32_t        src_channels,
        uint8_t        relief_enabled,
        uint8_t*       out_rgba);

    uint8_t (WOLFCORE_CALL *project_elevated)(
        const WolfCoreMapView* view,
        double                 gx,
        double                 gy,
        double                 alt_m,
        WolfCoreMapScreenPt*   out_pt);

    uint32_t (WOLFCORE_CALL *build_weather_front_tris)(
        const WolfCoreMapView*        view,
        const WolfCoreMapWeatherCell* cells,
        uint32_t                      cell_count,
        const WolfCoreMapHurricane*   hurricanes,
        uint32_t                      hurricane_count,
        WolfCoreMapColorVert*         out_verts,
        uint32_t                      vert_cap);

    uint32_t (WOLFCORE_CALL *build_orbital_corridor_tris)(
        const WolfCoreMapView*     view,
        const WolfCoreMapWormhole* wormholes,
        uint32_t                   wormhole_count,
        WolfCoreMapColorVert*      out_verts,
        uint32_t                   vert_cap);
} WolfCoreMapApi;

/* ============================================================================
 * Smart Terraforming C ABI (v1.6.0+)
 *
 * Proprietary to IntelligentWolf Ltd — zero Linden Lab or Firestorm code.
 * ========================================================================== */

typedef struct WolfCoreTfPoint
{
    int32_t x;
    int32_t y;
    float   z;
} WolfCoreTfPoint;

typedef struct WolfCoreTfRun
{
    int32_t x0;
    int32_t x1;
    int32_t y0;
    int32_t y1;
    float   z;
} WolfCoreTfRun;

typedef struct WolfCoreTfFlood
{
    float west;
    float south;
    float east;
    float north;
    float height;
} WolfCoreTfFlood;

typedef struct WolfCoreTfBox
{
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;
} WolfCoreTfBox;

typedef struct WolfCoreTfOval
{
    float cx;
    float cy;
    float a;
    float b;
} WolfCoreTfOval;

typedef struct WolfCoreTfRamp
{
    float ax, ay, az;
    float bx, by, bz;
    float width;
    float shoulder;
} WolfCoreTfRamp;

typedef struct WolfCoreTfGridView
{
    int32_t      x0;
    int32_t      y0;
    int32_t      w;
    int32_t      h;
    const float* data;
} WolfCoreTfGridView;

typedef struct WolfCoreTfGridOut
{
    int32_t x0;
    int32_t y0;
    int32_t w;
    int32_t h;
    float*  data;
} WolfCoreTfGridOut;

typedef void (WOLFCORE_CALL *WolfCoreTfGridSink)(
    int32_t      x0,
    int32_t      y0,
    int32_t      w,
    int32_t      h,
    const float* data,
    void*        user);

typedef void (WOLFCORE_CALL *WolfCoreTfBatchSink)(
    int32_t                x0,
    int32_t                y0,
    int32_t                w,
    int32_t                h,
    const float*           heights,
    const WolfCoreTfPoint* pts,
    uint32_t               pt_count,
    void*                  user);

typedef struct WolfCoreTerraformApi
{
    uint32_t abi_version;
    uint32_t struct_size;

    int32_t (WOLFCORE_CALL *max_grid_side)(void);
    float   (WOLFCORE_CALL *fall)(float t);
    float   (WOLFCORE_CALL *slope_degrees)(float grade_ratio);
    void    (WOLFCORE_CALL *flood_of)(const WolfCoreTfRun* run, WolfCoreTfFlood* out_flood);
    void    (WOLFCORE_CALL *apply_flood)(WolfCoreTfGridOut* map, const WolfCoreTfRun* run);

    uint32_t (WOLFCORE_CALL *cave_runs)(
        const WolfCoreTfPoint* list,
        uint32_t               count,
        uint8_t                exact,
        float                  band,
        WolfCoreTfRun*         out_runs,
        uint32_t               out_cap);

    uint32_t (WOLFCORE_CALL *plan_runs)(
        const WolfCoreTfGridView* target,
        const WolfCoreTfGridView* current,
        float                     band,
        float                     skip,
        WolfCoreTfRun*            out_runs,
        uint32_t                  out_cap);

    float (WOLFCORE_CALL *sample_grid)(const WolfCoreTfGridView* g, float fx, float fy);
    void  (WOLFCORE_CALL *box_of)(float ax, float ay, float bx, float by, WolfCoreTfBox* out_box);
    float (WOLFCORE_CALL *outside)(const WolfCoreTfBox* b, int32_t x, int32_t y);
    int32_t (WOLFCORE_CALL *inward)(const WolfCoreTfBox* b, int32_t x, int32_t y);
    void  (WOLFCORE_CALL *oval_of)(const WolfCoreTfBox* b, WolfCoreTfOval* out_oval);
    float (WOLFCORE_CALL *oval_rho)(const WolfCoreTfOval* o, int32_t x, int32_t y);
    float (WOLFCORE_CALL *oval_radial)(const WolfCoreTfOval* o, int32_t x, int32_t y);
    float (WOLFCORE_CALL *oval_outside)(const WolfCoreTfOval* o, int32_t x, int32_t y);
    float (WOLFCORE_CALL *oval_inward)(const WolfCoreTfOval* o, int32_t x, int32_t y);
    float (WOLFCORE_CALL *oval_weight)(const WolfCoreTfOval* o, int32_t x, int32_t y, float soft);
    float (WOLFCORE_CALL *round_cell)(const WolfCoreTfOval* o, int32_t x, int32_t y, float g, float z, float soft, float edge);
    uint8_t (WOLFCORE_CALL *area_grid_bounds)(const WolfCoreTfBox* b, int32_t margin, int32_t region_w, int32_t* ox0, int32_t* oy0, int32_t* ow, int32_t* oh);

    void (WOLFCORE_CALL *level)(const WolfCoreTfGridView* ground, const WolfCoreTfBox* box, float height, float edge, int32_t region_w, uint8_t round, float soft, WolfCoreTfGridSink sink, void* user);
    float (WOLFCORE_CALL *grade)(float ax, float ay, float az, float bx, float by, float bz);
    uint8_t (WOLFCORE_CALL *ramp_at)(const WolfCoreTfRamp* r, float px, float py, float* out_z, float* out_d);
    void (WOLFCORE_CALL *ramp)(const WolfCoreTfGridView* ground, const WolfCoreTfRamp* r, int32_t region_w, WolfCoreTfGridSink sink, void* user);
    float (WOLFCORE_CALL *terraced)(float g, float step, float sharpness);
    void (WOLFCORE_CALL *terrace)(const WolfCoreTfGridView* ground, const WolfCoreTfBox* box, float step, float sharpness, float edge, int32_t region_w, uint8_t round, float soft, WolfCoreTfGridSink sink, void* user);
    void (WOLFCORE_CALL *smooth)(const WolfCoreTfGridView* ground, const WolfCoreTfBox* box, int32_t radius, float strength, int32_t region_w, uint8_t round, float soft, WolfCoreTfGridSink sink, void* user);

    uint32_t (WOLFCORE_CALL *route_build)(const float* in_xy, uint32_t in_pairs, float* out_x, float* out_y, float* out_cum, uint32_t out_cap, float* out_len);
    void (WOLFCORE_CALL *route_nearest)(const float* rx, const float* ry, const float* rcum, uint32_t rcount, float px, float py, float* out_dist, float* out_along);
    void (WOLFCORE_CALL *route_at)(const float* rx, const float* ry, const float* rcum, uint32_t rcount, float rlen, float s, float* out_x, float* out_y);
    void (WOLFCORE_CALL *route_bounds)(const float* rx, const float* ry, uint32_t rcount, float reach, WolfCoreTfBox* out_box);
    uint32_t (WOLFCORE_CALL *ground_profile)(const WolfCoreTfGridView* ground, const float* rx, const float* ry, const float* rcum, uint32_t rcount, float rlen, float* out_z, uint32_t out_cap, uint8_t* out_ok);
    void (WOLFCORE_CALL *smooth_profile)(const float* in_z, uint32_t count, float len, float sigma_m, float* out_z);
    void (WOLFCORE_CALL *limit_grade)(float* z, uint32_t count, float len, float max_grade);
    float (WOLFCORE_CALL *steepest)(const float* z, uint32_t count, float len);
    void (WOLFCORE_CALL *road_profile)(const float* in_z, uint32_t count, float len, float width, uint8_t follow, float max_grade, float* out_z);
    void (WOLFCORE_CALL *river_bed)(const float* in_z, uint32_t count, float len, float width, float depth, float sea_bed, float* out_z);
    void (WOLFCORE_CALL *road)(const WolfCoreTfGridView* ground, const float* rx, const float* ry, const float* rcum, uint32_t rcount, float rlen, const float* prof_z, uint32_t prof_count, float width, float shoulder, int32_t region_w, WolfCoreTfGridSink sink, void* user);
    void (WOLFCORE_CALL *ramp_route)(const WolfCoreTfGridView* ground, const float* rx, const float* ry, const float* rcum, uint32_t rcount, float rlen, float za, float zb, float width, float shoulder, int32_t region_w, WolfCoreTfGridSink sink, void* user);
    float (WOLFCORE_CALL *river_across)(float bed, float depth, float half, float banks, float d, float g);
    void (WOLFCORE_CALL *river)(const WolfCoreTfGridView* ground, const float* rx, const float* ry, const float* rcum, uint32_t rcount, float rlen, const float* bed_z, uint32_t bed_count, float width, float depth, float banks, int32_t region_w, WolfCoreTfGridSink sink, void* user);
    void (WOLFCORE_CALL *shore_distance)(const WolfCoreTfGridView* ground, float water, float* out_data);
    void (WOLFCORE_CALL *beach)(const WolfCoreTfGridView* ground, const WolfCoreTfBox* box, float water, float slope, float above, float below, float edge, int32_t region_w, uint8_t round, float soft, WolfCoreTfGridSink sink, void* user);

    uint32_t (WOLFCORE_CALL *cap_make_batches)(const WolfCoreTfPoint* pts, uint32_t pt_count, WolfCoreTfBatchSink sink, void* user);
    void     (WOLFCORE_CALL *cap_encode_f32_le)(const float* heights, uint32_t count, uint8_t* out_bytes);
    uint32_t (WOLFCORE_CALL *cap_not_set)(int32_t w, int32_t h, int32_t x0, int32_t y0, const WolfCoreTfPoint* pts, uint32_t pt_count, const uint8_t* cells, uint32_t cells_len, WolfCoreTfPoint* out_pts, uint8_t* out_codes, uint32_t out_cap);
} WolfCoreTerraformApi;

/* ============================================================================
 * Roads, Bridges, Tunnels & Elevated Space Roads C ABI (v1.6.0+)
 *
 * Proprietary to IntelligentWolf Ltd — zero Linden Lab or Firestorm code.
 * ========================================================================== */

typedef struct WolfCoreRoadParams
{
    int32_t mode;
    int32_t style;
    float   width_m;
    float   max_grade;
    float   air_altitude_m;
    float   bridge_water_clear_m;
    float   bridge_valley_drop_m;
    float   tunnel_hill_rise_m;
    float   tunnel_height_m;
    float   light_spacing_m;
    float   pier_spacing_m;
    uint8_t sidewalks;
    uint8_t street_lights;
    uint8_t terraform_ground;
    uint8_t reserved;
    float   region_size_m;
} WolfCoreRoadParams;

typedef struct WolfCoreRoadExistingSeg
{
    float   ax, ay, az;
    float   bx, by, bz;
    float   width_m;
    int32_t kind;
} WolfCoreRoadExistingSeg;

typedef struct WolfCoreRoadSample
{
    float   px, py, pz;
    float   ground_z;
    float   water_z;
    float   s;
    float   dx, dy;
    int32_t kind;
    uint8_t steep;
    uint8_t reserved[3];
} WolfCoreRoadSample;

typedef struct WolfCoreRoadSegment
{
    float   ax, ay, az;
    float   bx, by, bz;
    float   length_m;
    float   pad_start_m;
    float   pad_end_m;
    float   yaw_rad;
    float   pitch_rad;
    float   grade;
    float   mid_ground_z;
    int32_t kind;
    uint8_t steep;
    uint8_t needs_pier_end;
    uint8_t floating_pod;
    uint8_t needs_light;
    uint8_t tunnel_start_portal;
    uint8_t tunnel_end_portal;
    uint8_t needs_cliff_cut;
    uint8_t reserved;
    float   pier_bottom_z;
    float   max_deck_ground_z;
    float   portal_ext_start_m;
    float   portal_ext_end_m;
} WolfCoreRoadSegment;

typedef struct WolfCoreRoadJunction
{
    int32_t kind;
    float   px, py, pz;
    float   ex, ey, ez;
    float   cx, cy;
    float   ndx, ndy;
    float   cdx, cdy;
    float   new_w;
    float   cross_w;
    float   s_new;
    float   s_self_b;
    float   plateau_half_m;
    float   cross_slope;
    uint8_t at_start;
    uint8_t at_end;
    uint8_t from_self;
    uint8_t has_bridge;
} WolfCoreRoadJunction;

typedef struct WolfCoreRoadSubSpan
{
    float start_m;
    float end_m;
} WolfCoreRoadSubSpan;

typedef struct WolfCoreRoadPlanSummary
{
    uint8_t valid;
    uint8_t reserved[3];
    float   total_len_m;
    float   ground_len_m;
    float   bridge_len_m;
    float   tunnel_len_m;
    float   max_grade;
    int32_t steep_count;
    int32_t bridge_span_count;
    int32_t tunnel_span_count;
    int32_t tee_count;
    int32_t cross_count;
    int32_t est_prims;
    char    error[160];
} WolfCoreRoadPlanSummary;

typedef struct WolfCoreRoadPrim
{
    int32_t shape; /* 0=box, 1=arch, 2=cylinder, 3=disc_sector */
    float   cx, cy, cz;
    float   sx, sy, sz;
    float   qx, qy, qz, qw;
    uint8_t material;
    uint8_t shiny;
    uint8_t fullbright;
    uint8_t is_light;
    float   hollow;
    float   begin_s;
    float   end_s;
    float   ratio_x;
    float   ratio_y;
    float   cr, cg, cb, ca;
    int32_t tex_slot; /* 0=white, 1=farm_grass, 2=farm_gravel, 3=farm_wood, 4=farm_stone */
    float   glow;
    float   rep_x, rep_y;
    float   lcr, lcg, lcb, lca;
    float   light_radius;
    float   light_intensity;
    char    name[48];
} WolfCoreRoadPrim;

typedef struct WolfCoreRoadCutout
{
    float cx, cy, cz;
    float sx, sy, sz;
    float yaw_deg;
} WolfCoreRoadCutout;

typedef uint8_t (WOLFCORE_CALL *WolfCoreRoadHeightQueryFn)(float x, float y, float* out_gz, float* out_wz, void* user);

typedef void (WOLFCORE_CALL *WolfCoreRoadPlanSink)(
    const WolfCoreRoadPlanSummary* summary,
    const WolfCoreRoadSample*      samples,
    uint32_t                       sample_count,
    const WolfCoreRoadSegment*     segs,
    uint32_t                       seg_count,
    const WolfCoreRoadJunction*    juncs,
    uint32_t                       junc_count,
    void*                          user);

typedef void (WOLFCORE_CALL *WolfCoreRoadPrimSink)(const WolfCoreRoadPrim* prims, uint32_t count, void* user);
typedef void (WOLFCORE_CALL *WolfCoreRoadCutoutSink)(const WolfCoreRoadCutout* boxes, uint32_t count, void* user);
typedef void (WOLFCORE_CALL *WolfCoreRoadChunkSink)(const uint32_t* indices, uint32_t count, void* user);

typedef struct WolfCoreRoadsApi
{
    uint32_t abi_version;
    uint32_t struct_size;

    uint8_t (WOLFCORE_CALL *is_deck_name)(const char* name);
    uint8_t (WOLFCORE_CALL *is_trimmable_detail_name)(const char* name);
    void    (WOLFCORE_CALL *compute_corner_origin)(const WolfCoreRoadJunction* j, float* out_x, float* out_y);

    uint32_t (WOLFCORE_CALL *resample_spline)(
        const float* wp_xy,
        uint32_t     wp_count,
        float        step_m,
        float        region_size_m,
        float*       out_xy,
        uint32_t     out_cap);

    uint32_t (WOLFCORE_CALL *trim_interval_against_junctions)(
        float                       total_len_m,
        float                       sx, float sy,
        float                       ex, float ey,
        const WolfCoreRoadJunction* juncs,
        uint32_t                    junc_count,
        float                       clearance_m,
        float                       min_piece_m,
        float                       prim_half_width_m,
        WolfCoreRoadSubSpan*        out_spans,
        uint32_t                    out_cap);

    uint32_t (WOLFCORE_CALL *trim_kerb_outer_edge_against_junctions)(
        float                       total_len_m,
        float                       osx, float osy,
        float                       oex, float oey,
        float                       csx, float csy,
        float                       cex, float cey,
        float                       sw_width_m,
        const WolfCoreRoadJunction* juncs,
        uint32_t                    junc_count,
        uint8_t                     connect_curved_corners,
        float                       min_piece_m,
        WolfCoreRoadSubSpan*        out_spans,
        uint32_t                    out_cap);

    uint32_t (WOLFCORE_CALL *trim_curved_kerb_sector_against_junctions)(
        float                       begin_s,
        float                       end_s,
        float                       r_in,
        float                       r_out,
        float                       cx, float cy,
        float                       bxx, float bxy,
        float                       byx, float byy,
        const WolfCoreRoadJunction* juncs,
        uint32_t                    junc_count,
        uint8_t                     connect_curved_corners,
        WolfCoreRoadSubSpan*        out_spans,
        uint32_t                    out_cap);

    uint8_t (WOLFCORE_CALL *build_plan)(
        const float*                   waypoints_xy,
        uint32_t                       wp_count,
        const WolfCoreRoadParams*      params,
        WolfCoreRoadHeightQueryFn      query_fn,
        void*                          query_user,
        const WolfCoreRoadExistingSeg* existing,
        uint32_t                       existing_count,
        WolfCoreRoadPlanSink           sink,
        void*                          sink_user);

    uint32_t (WOLFCORE_CALL *generate_prims)(
        const WolfCoreRoadSample*      samples,
        uint32_t                       sample_count,
        const WolfCoreRoadSegment*     segs,
        uint32_t                       seg_count,
        const WolfCoreRoadJunction*    juncs,
        uint32_t                       junc_count,
        const WolfCoreRoadParams*      params,
        const WolfCoreRoadExistingSeg* existing,
        uint32_t                       existing_count,
        WolfCoreRoadPrimSink           sink,
        void*                          sink_user);

    uint32_t (WOLFCORE_CALL *collect_tunnel_cutouts)(
        const WolfCoreRoadSegment* segs,
        uint32_t                   seg_count,
        float                      width_m,
        float                      tunnel_h,
        WolfCoreRoadCutoutSink     sink,
        void*                      sink_user);

    uint32_t (WOLFCORE_CALL *partition_link_chunks)(
        const WolfCoreRoadPrim* prims,
        uint32_t                prim_count,
        WolfCoreRoadChunkSink   sink,
        void*                   sink_user);

    uint8_t (WOLFCORE_CALL *is_non_colliding_detail_name)(const char* name);
} WolfCoreRoadsApi;

/* ============================================================================
 * Building Generator 2D/3D Floor Plan Studio (Studio v2) C ABI (v1.6.0+)
 *
 * Proprietary to IntelligentWolf Ltd — zero Linden Lab or Firestorm code.
 * ========================================================================== */

typedef struct WolfCoreFpVert
{
    float px, py, pz;
    float nx, ny, nz;
    float r, g, b, a;
} WolfCoreFpVert;

typedef struct WolfCoreFpBounds
{
    float min_x, min_y, min_z;
    float max_x, max_y, max_z;
    float cx, cy, cz;
    float radius;
} WolfCoreFpBounds;

typedef struct WolfCoreFpCompSpec
{
    float   def_w, def_d;
    float   min_w, max_w;
    float   min_d, max_d;
    float   height_m;
    uint8_t resizable;
    uint8_t reserved[3];
} WolfCoreFpCompSpec;

typedef void (WOLFCORE_CALL *WolfCoreFpMeshSink)(
    const WolfCoreFpVert*   verts,
    uint32_t                vert_count,
    const WolfCoreFpBounds* bounds,
    void*                   user);

typedef struct WolfCoreFloorPlanApi
{
    uint32_t abi_version;
    uint32_t struct_size;

    uint32_t (WOLFCORE_CALL *template_count)(void);
    int32_t  (WOLFCORE_CALL *template_title_at)(uint32_t index, char* out_buf, size_t out_cap);
    int32_t  (WOLFCORE_CALL *template_plan_json)(int32_t index, char* out_buf, size_t out_cap);
    int32_t  (WOLFCORE_CALL *default_catalogue_json)(char* out_buf, size_t out_cap);

    void     (WOLFCORE_CALL *component_spec)(const char* kind, WolfCoreFpCompSpec* out_spec);
    void     (WOLFCORE_CALL *component_half_extents)(const char* kind, float* out_hx, float* out_hy, float* out_h);
    void     (WOLFCORE_CALL *stair_half_extents)(const char* kind, float width_m, float length_m, int32_t zone, float* out_hx, float* out_hy);
    uint8_t  (WOLFCORE_CALL *obb_overlap_2d)(float cx0, float cy0, float hx0, float hy0, float deg0,
                                             float cx1, float cy1, float hx1, float hy1, float deg1);

    int32_t  (WOLFCORE_CALL *compile_floor_json)(const char* floor_json, const char* ext_mat, const char* ext_color, char* out_buf, size_t out_cap);
    uint8_t  (WOLFCORE_CALL *build_3d_mesh_json)(const char* plan_json, uint8_t dollhouse, int32_t active_floor, WolfCoreFpMeshSink sink, void* user);
    uint8_t  (WOLFCORE_CALL *snap_teleporter_json)(const char* plan_json, int32_t floor_idx, float req_x, float req_y, float* out_x, float* out_y, float* out_yaw_deg);
    int32_t  (WOLFCORE_CALL *ensure_teleporters_json)(const char* plan_json, char* out_buf, size_t out_cap);
    int32_t  (WOLFCORE_CALL *check_pose_blocked_json)(const char* req_json, char* out_reason, size_t out_cap);
    int32_t  (WOLFCORE_CALL *resolve_clear_pose_json)(const char* req_json, char* out_json, size_t out_cap);
} WolfCoreFloorPlanApi;

/* ============================================================================
 * Railway Track & Cable Lift Route Solvers C ABI (v1.6.0+)
 *
 * Proprietary to IntelligentWolf Ltd — zero Linden Lab or Firestorm code.
 * ========================================================================== */

typedef struct WolfCoreTrPt2
{
    double x;
    double y;
} WolfCoreTrPt2;

typedef struct WolfCoreTrSeg3
{
    float x0, y0, z0;
    float x1, y1, z1;
    float r, g, b, a;
} WolfCoreTrSeg3;

typedef struct WolfCoreTrLineRef
{
    uint32_t pt_offset;
    uint32_t pt_count;
    uint8_t  closed;
    uint8_t  reserved[7];
} WolfCoreTrLineRef;

typedef struct WolfCoreTrStretch
{
    int32_t line_idx;
    double  a_m;
    double  b_m;
} WolfCoreTrStretch;

typedef struct WolfCoreTrGroundBox
{
    double  gx0;
    double  gy0;
    double  step;
    int32_t nx;
    int32_t ny;
} WolfCoreTrGroundBox;

typedef void (WOLFCORE_CALL *WolfCoreTrSegSink)(const WolfCoreTrSeg3* segs, uint32_t count, void* user);

typedef struct WolfCoreTransitApi
{
    uint32_t abi_version;
    uint32_t struct_size;

    uint8_t (WOLFCORE_CALL *track_on_line)(
        const WolfCoreTrPt2* all_pts,
        const WolfCoreTrLineRef* lines,
        uint32_t line_count,
        double qx, double qy,
        double max_dist_m,
        int32_t* out_line,
        double* out_x, double* out_y,
        double* out_chainage);

    uint8_t (WOLFCORE_CALL *track_line_end)(
        const WolfCoreTrPt2* all_pts,
        const WolfCoreTrLineRef* lines,
        uint32_t line_count,
        double qx, double qy,
        double max_dist_m,
        int32_t* out_line,
        uint8_t* out_at_end,
        double* out_x, double* out_y);

    int32_t (WOLFCORE_CALL *track_insert_click_near)(
        const WolfCoreTrPt2* pts,
        uint32_t pt_count,
        uint8_t closed,
        double qx, double qy,
        double max_dist_m,
        double min_gap_m);

    double (WOLFCORE_CALL *track_drawn_chainage)(
        const WolfCoreTrPt2* pts,
        uint32_t pt_count,
        uint8_t closed,
        double qx, double qy);

    uint8_t (WOLFCORE_CALL *track_stretches_overlap)(
        const WolfCoreTrStretch* a,
        const WolfCoreTrStretch* b,
        double min_gap_m);

    uint8_t (WOLFCORE_CALL *track_choose_ground_box)(
        double min_x, double min_y,
        double max_x, double max_y,
        double margin_m,
        int32_t max_side,
        WolfCoreTrGroundBox* out_box);

    void (WOLFCORE_CALL *track_encode_ground_u16_le)(
        const float*   heights,
        const uint8_t* known,
        uint32_t       count,
        float*         out_base,
        uint8_t*       out_bytes);

    int32_t (WOLFCORE_CALL *lift_insert_click_near)(
        const float* pts_xy,
        uint32_t pt_count,
        float qx, float qy,
        float max_dist_m,
        float min_gap_m);

    uint32_t (WOLFCORE_CALL *lift_build_wire_segs)(
        const float*   cable_xyz,
        const float*   ground_z,
        const uint8_t* is_tower,
        uint32_t       support_count,
        WolfCoreTrSegSink sink,
        void*          user);
} WolfCoreTransitApi;

/* ============================================================================
 * World Meshes, Water Ribbons, Foliage & Space Procedural Builders C ABI (v1.6.0+)
 *
 * Proprietary to IntelligentWolf Ltd — zero Linden Lab or Firestorm code.
 * ========================================================================== */

typedef struct WolfCoreWmWaterVert
{
    float   px, py, pz;
    float   nx, ny, nz;
    float   u, v;
    float   lift4, lift16;
    uint8_t cr, cg, cb, ca;
} WolfCoreWmWaterVert;

typedef struct WolfCoreWmWaterDesc
{
    float    min_x, min_y, min_z;
    float    max_x, max_y, max_z;
    uint32_t vert_count;
    uint32_t index_count;
} WolfCoreWmWaterDesc;

typedef float (WOLFCORE_CALL *WolfCoreWmHeightFn)(float x, float y, void* user);
typedef void  (WOLFCORE_CALL *WolfCoreWmWaterSink)(const WolfCoreWmWaterDesc* desc, const WolfCoreWmWaterVert* verts, const uint16_t* indices, void* user);

typedef struct WolfCoreWmTreeProtoVert
{
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz, tw;
    float u, v;
    float sway, tip;
} WolfCoreWmTreeProtoVert;

typedef struct WolfCoreWmTreeOutVert
{
    float   px, py, pz;
    float   nx, ny, nz;
    float   tx, ty, tz, tw;
    float   u, v;
    float   s0, s1;
    uint8_t r, g, b, a;
} WolfCoreWmTreeOutVert;

typedef struct WolfCoreWmTreeStroke
{
    const float* pts_xy;
    uint32_t     pt_count;
    float        width_m;
    float        opacity;
    float        height_m;
    int32_t      slot;
    int32_t      preset;
    uint8_t      is_water;
    uint8_t      is_square;
    uint8_t      reserved[2];
} WolfCoreWmTreeStroke;

typedef struct WolfCoreWmTreePlacement
{
    float   x, y, z;
    float   h;
    float   yaw;
    float   phase;
    float   shade;
    int32_t proto_id;
} WolfCoreWmTreePlacement;

typedef uint8_t (WOLFCORE_CALL *WolfCoreWmTerrainSampleFn)(float x, float y, float* out_z, float out_n[3], uint8_t* out_dry, void* user);
typedef void (WOLFCORE_CALL *WolfCoreWmTreePlacementSink)(const WolfCoreWmTreePlacement* items, uint32_t count, uint8_t incomplete, void* user);

typedef struct WolfCoreWmGrassProtoVert
{
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz, tw;
    float u, v;
} WolfCoreWmGrassProtoVert;

typedef struct WolfCoreWmGrassStroke
{
    const float* pts_xy;
    uint32_t     pt_count;
    float        width_m;
    float        opacity;
    float        height_m;
    float        density;
    int32_t      slot;
    int32_t      preset;
    uint8_t      is_square;
    uint8_t      reserved[3];
} WolfCoreWmGrassStroke;

typedef struct WolfCoreWmGrassPlacement
{
    float   px, py, pz;
    float   nx, ny, nz;
    float   yaw;
    float   xy_scale;
    float   draw_h;
    float   phase;
    float   base_rgb[3];
    float   tip_rgb[3];
    float   c_jitter;
    float   sway_scale;
    uint8_t gloss;
    uint8_t is_flower;
    int16_t group_id;
    int32_t variant_lo;
    int32_t variant_hi;
    float   proto_u;
} WolfCoreWmGrassPlacement;

typedef void (WOLFCORE_CALL *WolfCoreWmGrassPlacementSink)(const WolfCoreWmGrassPlacement* items, uint32_t count, void* user);
typedef void (WOLFCORE_CALL *WolfCoreWmGrassTurfSink)(const WolfCoreWmTreeOutVert* verts, uint32_t vert_count, const uint16_t* indices, uint32_t idx_count, void* user);

typedef struct WolfCoreWmPlanet
{
    uint32_t seed;
    float    dir[3];
    float    radius_rad;
    uint8_t  is_gas;
    uint8_t  has_rings;
    uint8_t  reserved[2];
    float    hue;
    float    nebula_hue;
} WolfCoreWmPlanet;

typedef struct WolfCoreWmRockVert
{
    float   px, py, pz;
    float   nx, ny, nz;
    float   u, v;
    uint8_t r, g, b, a;
} WolfCoreWmRockVert;

typedef struct WolfCoreWmSkyPoint
{
    float d[3];
    float size;
    float c[3];
    float a;
} WolfCoreWmSkyPoint;

typedef struct WolfCoreWmSkyView
{
    double yaw;
    double pitch;
    double lens;
    float  star_gain;
    float  cloud_gain;
    float  exposure;
} WolfCoreWmSkyView;

typedef struct WolfCoreWorldMeshApi
{
    uint32_t abi_version;
    uint32_t struct_size;

    uint32_t (WOLFCORE_CALL *water_simplify_stroke)(
        const float* in_xy,
        const float* in_z,
        uint32_t     in_count,
        float        tol,
        float*       out_xy,
        float*       out_z,
        uint32_t     out_cap);

    float (WOLFCORE_CALL *water_build_meshes)(
        const float*            pts_xy,
        const float*            pts_z,
        uint32_t                pt_count,
        float                   width_m,
        float                   z_bias,
        float                   meters_per_grid,
        WolfCoreWmHeightFn      height_fn,
        void*                   height_user,
        WolfCoreWmWaterSink     sink,
        void*                   sink_user);

    void (WOLFCORE_CALL *tree_scatter_chunk)(
        float                       rx0, float ry0,
        float                       chunk_m,
        float                       region_size_m,
        float                       water_h,
        float                       z_base,
        const WolfCoreWmTreeStroke* strokes,
        uint32_t                    stroke_count,
        const int32_t*              preset_protos, /* 13*3 or N*3 table */
        uint32_t                    preset_count,
        uint32_t                    proto_count,
        WolfCoreWmTerrainSampleFn   sample_fn,
        void*                       sample_user,
        WolfCoreWmTreePlacementSink sink,
        void*                       sink_user);

    void (WOLFCORE_CALL *tree_transform_submesh)(
        const WolfCoreWmTreeProtoVert* proto_verts,
        uint32_t                       proto_vert_count,
        const WolfCoreWmTreePlacement* placement,
        uint8_t                        is_leaf,
        WolfCoreWmTreeOutVert*         out_verts,
        float*                         io_zmin,
        float*                         io_zmax);

    void (WOLFCORE_CALL *grass_build_turf_chunk)(
        float                        rx0, float ry0,
        float                        chunk_m,
        float                        region_size_m,
        float                        water_h,
        float                        z_base,
        const WolfCoreWmGrassStroke* strokes,
        uint32_t                     stroke_count,
        WolfCoreWmTerrainSampleFn    sample_fn,
        void*                        sample_user,
        WolfCoreWmGrassTurfSink      sink,
        void*                        sink_user,
        uint8_t*                     out_incomplete);

    void (WOLFCORE_CALL *grass_scatter_chunk)(
        float                        rx0, float ry0,
        float                        chunk_m,
        float                        region_size_m,
        float                        water_h,
        float                        z_base,
        const WolfCoreWmGrassStroke* strokes,
        uint32_t                     stroke_count,
        WolfCoreWmTerrainSampleFn    sample_fn,
        void*                        sample_user,
        WolfCoreWmGrassPlacementSink sink,
        void*                        sink_user,
        uint8_t*                     out_incomplete);

    void (WOLFCORE_CALL *grass_transform_proto)(
        const WolfCoreWmGrassProtoVert* proto_verts,
        uint32_t                        proto_vert_count,
        const WolfCoreWmGrassPlacement* placement,
        WolfCoreWmTreeOutVert*          out_verts);

    void     (WOLFCORE_CALL *starbase_turn)(int32_t rot, const int32_t in_v[3], int32_t out_v[3]);
    void     (WOLFCORE_CALL *starbase_front)(int32_t rot, int32_t out_v[3]);
    uint32_t (WOLFCORE_CALL *starbase_footprint)(const int32_t size[3], const int32_t at[3], int32_t rot, int32_t* out_xyz, uint32_t out_cap);

    void     (WOLFCORE_CALL *starfold_planet_of)(uint32_t seed, WolfCoreWmPlanet* out_planet);
    void     (WOLFCORE_CALL *starfold_rock_tex_rgba)(int32_t ore, uint8_t dim, int32_t size, uint8_t* out_rgba);
    uint32_t (WOLFCORE_CALL *starfold_rock_mesh)(int32_t variant, uint8_t close_lod, WolfCoreWmRockVert* out_verts, uint32_t out_cap);

    void (WOLFCORE_CALL *spacesky_paint_rgb)(int32_t width, int32_t height, float scale, const WolfCoreWmSkyView* view, uint8_t* out_rgb, int32_t out_w, int32_t out_h);
    void (WOLFCORE_CALL *spacesky_paint_sphere_rgb)(int32_t width, uint8_t* out_rgb);
    uint32_t (WOLFCORE_CALL *spacesky_copy_points)(uint8_t dust_layer, WolfCoreWmSkyPoint* out_pts, uint32_t out_cap);
} WolfCoreWorldMeshApi;

typedef const WolfCoreApi* (WOLFCORE_CALL *PFN_wolfcore_get_api)(uint32_t requested_abi_version);

WOLFCORE_API const WolfCoreApi* WOLFCORE_CALL wolfcore_get_api(uint32_t requested_abi_version);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* WOLFCORE_API_H */
