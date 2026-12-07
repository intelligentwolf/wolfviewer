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

#define WOLFCORE_ABI_VERSION 1u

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
};

typedef const WolfCoreApi* (WOLFCORE_CALL *PFN_wolfcore_get_api)(uint32_t requested_abi_version);

WOLFCORE_API const WolfCoreApi* WOLFCORE_CALL wolfcore_get_api(uint32_t requested_abi_version);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* WOLFCORE_API_H */
