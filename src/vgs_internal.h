/* SPDX-License-Identifier: MIT */
#ifndef VGS_INTERNAL_H
#define VGS_INTERNAL_H

#include "vitags/vitags.h"
#ifndef VITAGS_HOST_ONLY
#include <vitagxm/vitagxm.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VGS_VRAM_PAGES 512u /* 4 MiB GS VRAM / 8 KiB per page */

typedef struct {
    VgsFrame    frame;
    VgsZbuf     zbuf;
    VgsTex0     tex0;
    VgsTex1     tex1;
    VgsClamp    clamp;
    VgsAlpha    alpha;
    VgsTest     test;
    VgsScissor  scissor;
    VgsXyOffset xyoffset;
    bool        fba;
    /* Cached reciprocals updated on TEX0/ZBUF change (eliminates 3 FP32 divides per vertex) */
    float       inv_tex_w;
    float       inv_tex_h;
    float       inv_z_max;
    uint32_t    z_mask;
} VgsContextState;

typedef struct {
    bool        active;
    uint32_t    cur_x;
    uint32_t    cur_y;
    uint8_t     carry[8];
    uint32_t    carry_len;
} VgsHwTransfer;

typedef struct {
    float   x, y, z;
    float   s, t, q;
    uint8_t r, g, b, a;
    float   fog;
} VgsVertLatch;

typedef struct {
    bool            initialized;
    bool            in_frame;
    VgsCmdList     *active_cmdlist;
    VgsDesc         desc;
    VgsStats        stats;

    /* 4 MiB local GS VRAM mirror + per-page 8 KiB dirty generation tracking */
    uint8_t        *vram;
    uint32_t        vram_gen;
    uint32_t        page_gen[VGS_VRAM_PAGES];

    /* Dual GS drawing contexts (CONTEXT_1 = 0, CONTEXT_2 = 1) */
    VgsContextState ctx[2];
    VgsPrim         prim_reg;
    VgsPrim         prmode_reg;
    bool            prmodecont; /* true = use PRIM, false = use PRMODE attrs + PRIM.prim */

    /* Global GS registers */
    uint8_t         fog_r, fog_g, fog_b;
    VgsTexa         texa;
    bool            pabe;
    bool            colclamp;
    uint16_t        primary_fbp;

    /* VRAM transfer state (BITBLTBUF / TRXPOS / TRXREG / TRXDIR / HWREG) */
    VgsBitbltbuf    bitbltbuf;
    VgsTrxpos       trxpos;
    VgsTrxreg       trxreg;
    VgsHwTransfer   hwxfer;

    /* Current vertex attribute latches */
    uint8_t         cur_r, cur_g, cur_b, cur_a;
    float           cur_s, cur_t, cur_q;
    uint16_t        cur_u, cur_v;
    uint8_t         cur_fog;

    /* Primitive assembler queue (up to 3 verts for strip/fan/triangle/sprite) */
    VgsVertLatch    vqueue[3];
    uint32_t        vqueue_count;
    uint32_t        strip_parity;

    /* Vertex batching buffer (points directly into VitaGXM transient slice on Vita) */
    VgsGpuVertex   *cpu_batch_verts;
    VgsGpuVertex   *batch_verts;
    uint32_t        batch_count;
    uint32_t        batch_cap;
    bool            batch_is_quads;
    bool            state_dirty;

    /* Logical target size hints (keyed by FBP) */
    struct {
        bool     used;
        uint16_t fbp;
        uint32_t width;
        uint32_t height;
    } target_hints[VGS_MAX_TARGETS];

#ifdef VITAGS_HOST_ONLY
    VgsHostDrawCallback host_draw_cb;
    void               *host_draw_user;
#endif
} VgsGlobal;

extern VgsGlobal g_vgs;

/* Internal helpers */
const VgsPrim *vgs_effective_prim(void);
void           vgs_state_reset(void);
void           vgs_kick_vertex_internal(uint16_t x_12_4, uint16_t y_12_4,
                                        uint32_t z_raw, bool has_fog,
                                        uint8_t fog, bool adc);
void           vgs_hwreg_write(uint64_t val);
void           vgs_vram_reset_caches(void);
void           vgs_vram_dirty_rect(uint32_t bp, uint32_t bw, VgsPsm psm,
                                   uint32_t x, uint32_t y, uint32_t w, uint32_t h);
uint64_t       vgs_vram_clut_page_sig(const VgsTex0 *tex0);
uint64_t       vgs_vram_tex_page_sig(const VgsTex0 *tex0);

/* Backend hooks (implemented in vgs_render.c) */
VgsResult      vgs_backend_init(void);
void           vgs_backend_shutdown(void);
VgsResult      vgs_backend_begin_frame(bool clear_color, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                                       bool clear_depth, float depth_z);
VgsResult      vgs_backend_end_frame(void);
void           vgs_backend_ensure_batch_space(uint32_t needed_verts);
void           vgs_backend_flush_batch(const VgsGpuVertex *verts, uint32_t vert_count, bool is_quads);
void           vgs_backend_texflush(void);

/* Deferred command list internal bridges */
void           vgs_cmdlist_record_from_flush(VgsCmdList *cl, const VgsGpuVertex *verts,
                                             uint32_t vert_count, bool is_quads);
#ifndef VITAGS_HOST_ONLY
uint32_t       vgs_backend_record_batch(VgxmDeferredCtx *dctx, const VgsGpuVertex *verts,
                                        uint32_t vert_count, bool is_quads, bool *out_is_atest);
VgsResult      vgs_backend_execute_cmdlist(const VgxmCmdList *gxm_cl);
#endif

#ifdef __cplusplus
}
#endif

#endif /* VGS_INTERNAL_H */
