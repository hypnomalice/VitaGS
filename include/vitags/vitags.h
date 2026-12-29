/* SPDX-License-Identifier: MIT */
#ifndef VITAGS_H
#define VITAGS_H

#include "vitags_types.h"
#include "vitags_vram.h"
#include "vitags_gif.h"
#include "vitags_vu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Lifecycle & Frame Boundaries
 * ========================================================================= */

/** Populate VgsDesc with balanced PS2-on-Vita defaults (640x448 logical display). */
void vgs_desc_defaults(VgsDesc *desc);

/** Initialize VitaGS (allocates 4 MiB GS VRAM mirror + VitaGXM shader bank & caches). */
VgsResult vgs_init(const VgsDesc *desc);

/** Release all GPU targets, textures, pipelines, and GS VRAM memory. */
void vgs_shutdown(void);

/** Begin a PS2 frame (resets per-frame telemetry and binds the main VitaGXM pass). */
VgsResult vgs_begin_frame(bool clear_color, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                          bool clear_depth, float depth_z);

/** Flush pending PS2 draws, close any active pass, and finalize the frame. */
VgsResult vgs_end_frame(void);

/** Flush the currently queued GS vertex batch immediately. */
void vgs_flush(void);

/** Configure logical PS2 display dimensions (e.g. 640x448, 512x448, 640x224). */
void vgs_set_display_size(uint32_t width, uint32_t height);

/** Set the resolution scale for offscreen FBP targets (e.g. 0.5f for half-res PS2 bloom). */
void vgs_set_offscreen_scale(float scale);

/** Declare which FBP page corresponds to the primary display framebuffer (default: 0). */
void vgs_set_primary_fbp(uint16_t fbp);

/** Register an explicit logical render target size hint for an offscreen FBP page. */
VgsResult vgs_register_target_hint(uint16_t fbp, uint32_t width, uint32_t height);

/** Copy the latest frame statistics. */
void vgs_get_stats(VgsStats *out_stats);

/** Reset frame statistics manually (useful in host unit tests). */
void vgs_reset_stats(void);

/* =========================================================================
 * GS Register Interface (Raw 64-bit & Typed Setters)
 * ========================================================================= */

/** Write a raw 64-bit PS2 GS register value by register address (VgsReg). */
void vgs_write_reg(uint8_t reg, uint64_t val);

void vgs_set_prim(const VgsPrim *prim);
void vgs_set_prmodecont(bool use_prim_reg);
void vgs_set_prmode(const VgsPrim *prmode);
void vgs_set_frame(uint8_t ctx, const VgsFrame *frame);
void vgs_set_zbuf(uint8_t ctx, const VgsZbuf *zbuf);
void vgs_set_tex0(uint8_t ctx, const VgsTex0 *tex0);
void vgs_set_tex1(uint8_t ctx, const VgsTex1 *tex1);
void vgs_set_clamp(uint8_t ctx, const VgsClamp *clamp);
void vgs_set_alpha(uint8_t ctx, const VgsAlpha *alpha);
void vgs_set_test(uint8_t ctx, const VgsTest *test);
void vgs_set_scissor(uint8_t ctx, const VgsScissor *scissor);
void vgs_set_xyoffset(uint8_t ctx, const VgsXyOffset *xyoffset);
void vgs_set_fogcol(uint8_t r, uint8_t g, uint8_t b);
void vgs_set_texa(const VgsTexa *texa);
void vgs_set_pabe(bool enabled);
void vgs_set_fba(uint8_t ctx, bool fba);
void vgs_set_colclamp(bool enabled);
void vgs_texflush(void);

/* =========================================================================
 * Direct Vertex Attribute & Kick Interface
 * ========================================================================= */

void vgs_set_rgbaq(uint8_t r, uint8_t g, uint8_t b, uint8_t a, float q);
void vgs_set_st(float s, float t);
void vgs_set_uv(uint16_t u_10_4, uint16_t v_10_4);
void vgs_set_fog(uint8_t f);

/** Submit a vertex with drawing kick (XYZ2 / XYZF2). Coords are 12.4 fixed-point GS coords. */
void vgs_kick_xyz2(uint16_t x_12_4, uint16_t y_12_4, uint32_t z);
void vgs_kick_xyzf2(uint16_t x_12_4, uint16_t y_12_4, uint32_t z24, uint8_t fog);

/** Submit a vertex with ADC=1 (drawing kick suppressed: XYZ3 / XYZF3). */
void vgs_kick_xyz3(uint16_t x_12_4, uint16_t y_12_4, uint32_t z);
void vgs_kick_xyzf3(uint16_t x_12_4, uint16_t y_12_4, uint32_t z24, uint8_t fog);

/* =========================================================================
 * State Inspection & Host-Mode Testing Helpers
 * ========================================================================= */

/** Shader tier chosen for a given GS drawing state (useful for diagnostics & tests). */
typedef enum {
    VGS_SHADER_UNTEX_OPAQUE = 0, /* Untextured, zero-discard (SGX543 Early-Z/HSR) */
    VGS_SHADER_UNTEX_ATEST  = 1, /* Untextured + GS alpha test */
    VGS_SHADER_MOD_OPAQUE   = 2, /* Textured MODULATE 2x, zero-discard (hottest 3D path) */
    VGS_SHADER_MOD_ATEST    = 3, /* Textured MODULATE 2x + GS alpha test */
    VGS_SHADER_FULL_OPAQUE  = 4, /* Full TFX + REGION_CLAMP/REPEAT, zero-discard */
    VGS_SHADER_FULL_ATEST   = 5  /* Full TFX + REGION_CLAMP/REPEAT + GS alpha test */
} VgsShaderTier;

/** Select the optimal zero-waste shader tier for the current active GS context. */
VgsShaderTier vgs_select_shader_tier(void);

/** Inspect active decoded GS context state (ctx = 0 or 1). */
const VgsPrim     *vgs_get_active_prim(void);
const VgsFrame    *vgs_get_frame(uint8_t ctx);
const VgsZbuf     *vgs_get_zbuf(uint8_t ctx);
const VgsTex0     *vgs_get_tex0(uint8_t ctx);
const VgsClamp    *vgs_get_clamp(uint8_t ctx);
const VgsAlpha    *vgs_get_alpha(uint8_t ctx);
const VgsTest     *vgs_get_test(uint8_t ctx);
const VgsScissor  *vgs_get_scissor(uint8_t ctx);
const VgsXyOffset *vgs_get_xyoffset(uint8_t ctx);

#ifdef VITAGS_HOST_ONLY
/** Host-only callback to inspect every triangulated draw batch produced by VitaGS. */
typedef void (*VgsHostDrawCallback)(const VgsGpuVertex *verts, uint32_t vert_count,
                                    VgsShaderTier tier, void *user_data);
void vgs_host_set_draw_callback(VgsHostDrawCallback cb, void *user_data);
#endif

/* =========================================================================
 * Deferred Hardware Command Lists (VgxmCmdList / SceGxmCommandList)
 * ========================================================================= */

/** Reusable hardware deferred command list backed by a VitaGXM VgxmDeferredCtx. */
typedef struct VgsCmdList VgsCmdList;

/**
 * Create a reusable deferred hardware command list for recording static VitaGS
 * passes or primitive batches.
 * `cmd_ring_bytes` configures the VDM/vertex/fragment ring budget (0 = balanced defaults).
 * `transient_bytes` configures per-list transient vertex storage (0 = balanced default).
 */
VgsCmdList *vgs_cmdlist_create(size_t cmd_ring_bytes, size_t transient_bytes);

/** Destroy a command list and release its underlying deferred context. */
void vgs_cmdlist_destroy(VgsCmdList *cl);

/**
 * Begin recording VitaGS draws into `cl`.
 * Flushes any pending immediate VitaGS vertex batch first, resets `cl`, and redirects
 * subsequent GS draws (normal kicks, GIF packets, VU batches, or `vgs_cmdlist_submit_batch`)
 * into `cl` until `vgs_cmdlist_end_record(cl)` is called.
 * May be invoked ahead of time (outside `vgs_begin_frame`) or inside an active frame.
 */
VgsResult vgs_cmdlist_begin_record(VgsCmdList *cl);

/**
 * Directly record a prebuilt primitive vertex batch into `cl` using the current GS register
 * state (triangles, or 4-vertex indexed quads when `is_quads` is true).
 */
VgsResult vgs_cmdlist_submit_batch(VgsCmdList *cl, const VgsGpuVertex *verts,
                                   uint32_t vert_count, bool is_quads);

/** Flush remaining captured vertices into `cl` and finalize it for hardware replay. */
VgsResult vgs_cmdlist_end_record(VgsCmdList *cl);

/** Reset `cl` to empty/invalid without destroying its backing deferred context. */
void vgs_cmdlist_reset(VgsCmdList *cl);

/**
 * Replay a finalized command list inside an active VitaGS frame via a single hardware
 * `vgxm_cmdlist_execute()` (`sceGxmExecuteCommandList`) call. Flushes any pending immediate
 * batch beforehand and synchronizes both VitaGXM and VitaGS state shadow caches afterwards.
 */
VgsResult vgs_cmdlist_execute(const VgsCmdList *cl);

/** Return true if `cl` holds a finalized, executable command list. */
bool vgs_cmdlist_is_valid(const VgsCmdList *cl);

/** Return the number of hardware draw passes recorded in `cl`. */
uint32_t vgs_cmdlist_draw_count(const VgsCmdList *cl);

#ifdef __cplusplus
}
#endif

#endif /* VITAGS_H */
