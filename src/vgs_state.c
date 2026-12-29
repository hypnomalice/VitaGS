/* SPDX-License-Identifier: MIT */
#include "vgs_internal.h"
#include <stdlib.h>
#include <string.h>

VgsGlobal g_vgs;

void vgs_desc_defaults(VgsDesc *desc) {
    if (!desc) return;
    memset(desc, 0, sizeof(*desc));
    desc->display_width      = 640u;
    desc->display_height     = 448u;
    desc->max_tex_cache      = 96u;
    desc->max_targets        = 8u;
    desc->max_batch_verts    = 4096u;
    desc->offscreen_scale    = 1.0f;
    desc->preserve_aspect    = false;
    desc->use_lpddr_textures = false;
}

static void update_ctx_z_recip(VgsContextState *c) {
    switch (c->zbuf.psm) {
        case VGS_PSM_Z16:
        case VGS_PSM_Z16S:
            c->z_mask    = 0xFFFFu;
            c->inv_z_max = 1.0f / 65535.0f;
            break;
        case VGS_PSM_Z24:
            c->z_mask    = 0xFFFFFFu;
            c->inv_z_max = 1.0f / 16777215.0f;
            break;
        case VGS_PSM_Z32:
        default:
            c->z_mask    = 0xFFFFFFFFu;
            c->inv_z_max = 1.0f / 4294967295.0f;
            break;
    }
}

static void update_ctx_tex_recip(VgsContextState *c) {
    c->inv_tex_w = 1.0f / (float)(1u << (c->tex0.tw > 10u ? 10u : c->tex0.tw));
    c->inv_tex_h = 1.0f / (float)(1u << (c->tex0.th > 10u ? 10u : c->tex0.th));
}

void vgs_state_reset(void) {
    for (int i = 0; i < 2; ++i) {
        VgsContextState *c = &g_vgs.ctx[i];
        memset(c, 0, sizeof(*c));
        c->frame.fbp    = 0u;
        c->frame.fbw    = (uint8_t)((g_vgs.desc.display_width + 63u) / 64u);
        c->frame.psm    = VGS_PSM_CT32;
        c->frame.fbmsk  = 0u;
        c->zbuf.zbp     = 140u;
        c->zbuf.psm     = VGS_PSM_Z24;
        c->zbuf.zmsk    = false;
        c->tex0.tw      = 6u;
        c->tex0.th      = 6u;
        c->tex0.tcc     = VGS_TCC_RGBA;
        c->tex0.tfx     = VGS_TFX_MODULATE;
        c->tex1.mmag    = true;
        c->tex1.mmin    = 1u;
        c->clamp.wms    = VGS_CLAMP_REPEAT;
        c->clamp.wmt    = VGS_CLAMP_REPEAT;
        c->alpha.a      = VGS_BLEND_CS;
        c->alpha.b      = VGS_BLEND_CD;
        c->alpha.c      = VGS_BLEND_AS;
        c->alpha.d      = VGS_BLEND_CD;
        c->alpha.fix    = 0x80u;
        c->test.ate     = false;
        c->test.atst    = VGS_ATST_ALWAYS;
        c->test.aref    = 0u;
        c->test.afail   = VGS_AFAIL_KEEP;
        c->test.zte     = true;
        c->test.ztst    = VGS_ZTST_GEQUAL;
        c->scissor.x0   = 0u;
        c->scissor.x1   = (uint16_t)(g_vgs.desc.display_width > 0u ? g_vgs.desc.display_width - 1u : 639u);
        c->scissor.y0   = 0u;
        c->scissor.y1   = (uint16_t)(g_vgs.desc.display_height > 0u ? g_vgs.desc.display_height - 1u : 447u);
        c->xyoffset.ofx = 0u;
        c->xyoffset.ofy = 0u;
        update_ctx_z_recip(c);
        update_ctx_tex_recip(c);
    }
    memset(&g_vgs.prim_reg, 0, sizeof(g_vgs.prim_reg));
    g_vgs.prim_reg.prim = VGS_PRIM_TRIANGLE;
    g_vgs.prim_reg.iip  = true;
    g_vgs.prmode_reg    = g_vgs.prim_reg;
    g_vgs.prmodecont    = true;

    g_vgs.fog_r = 0u;
    g_vgs.fog_g = 0u;
    g_vgs.fog_b = 0u;
    g_vgs.texa.ta0 = 0x00u;
    g_vgs.texa.aem = false;
    g_vgs.texa.ta1 = 0x80u;
    g_vgs.pabe     = false;
    g_vgs.colclamp = true;
    g_vgs.primary_fbp = 0u;

    g_vgs.cur_r = 0x80u;
    g_vgs.cur_g = 0x80u;
    g_vgs.cur_b = 0x80u;
    g_vgs.cur_a = 0x80u;
    g_vgs.cur_s = 0.0f;
    g_vgs.cur_t = 0.0f;
    g_vgs.cur_q = 1.0f;
    g_vgs.cur_u = 0u;
    g_vgs.cur_v = 0u;
    g_vgs.cur_fog = 255u;
    g_vgs.vqueue_count = 0u;
    g_vgs.strip_parity = 0u;
    g_vgs.batch_count  = 0u;
    g_vgs.state_dirty  = true;
}

VgsResult vgs_init(const VgsDesc *desc) {
    if (g_vgs.initialized) return VGS_ERR_ALREADY_INIT;
    memset(&g_vgs, 0, sizeof(g_vgs));
    if (desc) {
        g_vgs.desc = *desc;
    } else {
        vgs_desc_defaults(&g_vgs.desc);
    }
    if (g_vgs.desc.display_width == 0u)  g_vgs.desc.display_width  = 640u;
    if (g_vgs.desc.display_height == 0u) g_vgs.desc.display_height = 448u;
    if (g_vgs.desc.max_tex_cache == 0u || g_vgs.desc.max_tex_cache > VGS_MAX_TEX_CACHE) {
        g_vgs.desc.max_tex_cache = 96u;
    }
    if (g_vgs.desc.max_targets == 0u || g_vgs.desc.max_targets > VGS_MAX_TARGETS) {
        g_vgs.desc.max_targets = 8u;
    }
    if (g_vgs.desc.max_batch_verts < 64u) {
        g_vgs.desc.max_batch_verts = 4096u;
    }
    if (g_vgs.desc.offscreen_scale <= 0.0f || g_vgs.desc.offscreen_scale > 2.0f) {
        g_vgs.desc.offscreen_scale = 1.0f;
    }

    g_vgs.vram = (uint8_t *)calloc(1u, VGS_VRAM_BYTES);
    if (!g_vgs.vram) return VGS_ERR_OUT_OF_MEMORY;

    g_vgs.batch_cap = g_vgs.desc.max_batch_verts;
    g_vgs.cpu_batch_verts = (VgsGpuVertex *)malloc(sizeof(VgsGpuVertex) * g_vgs.batch_cap);
    if (!g_vgs.cpu_batch_verts) {
        free(g_vgs.vram);
        g_vgs.vram = NULL;
        return VGS_ERR_OUT_OF_MEMORY;
    }
    g_vgs.batch_verts = g_vgs.cpu_batch_verts;

    vgs_vram_reset_caches();
    vgs_state_reset();
    VgsResult r = vgs_backend_init();
    if (r != VGS_OK) {
        free(g_vgs.cpu_batch_verts);
        free(g_vgs.vram);
        memset(&g_vgs, 0, sizeof(g_vgs));
        return r;
    }

    g_vgs.initialized = true;
    return VGS_OK;
}

void vgs_shutdown(void) {
    if (!g_vgs.initialized) return;
    g_vgs.active_cmdlist = NULL;
    vgs_flush();
    vgs_backend_shutdown();
    vgs_vram_reset_caches();
    free(g_vgs.cpu_batch_verts);
    free(g_vgs.vram);
    memset(&g_vgs, 0, sizeof(g_vgs));
}

VgsResult vgs_begin_frame(bool clear_color, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                          bool clear_depth, float depth_z) {
    if (!g_vgs.initialized) return VGS_ERR_NOT_INIT;
    memset(&g_vgs.stats, 0, sizeof(g_vgs.stats));
    g_vgs.batch_count    = 0u;
    g_vgs.batch_is_quads = false;
    g_vgs.vqueue_count   = 0u;
    VgsResult res = vgs_backend_begin_frame(clear_color, r, g, b, a, clear_depth, depth_z);
    if (res == VGS_OK) g_vgs.in_frame = true;
    return res;
}

VgsResult vgs_end_frame(void) {
    if (!g_vgs.initialized) return VGS_ERR_NOT_INIT;
    vgs_flush();
    g_vgs.in_frame = false;
    return vgs_backend_end_frame();
}

void vgs_flush(void) {
    if (!g_vgs.initialized || g_vgs.batch_count == 0u) return;
    uint32_t n = g_vgs.batch_count;
    bool is_quads = g_vgs.batch_is_quads;
    g_vgs.batch_count    = 0u;
    g_vgs.batch_is_quads = false;
    vgs_backend_flush_batch(g_vgs.batch_verts, n, is_quads);
}

void vgs_set_display_size(uint32_t width, uint32_t height) {
    if (width == 0u || height == 0u) return;
    vgs_flush();
    g_vgs.desc.display_width  = width;
    g_vgs.desc.display_height = height;
    g_vgs.state_dirty = true;
}

void vgs_set_offscreen_scale(float scale) {
    if (scale <= 0.0f || scale > 2.0f) return;
    vgs_flush();
    g_vgs.desc.offscreen_scale = scale;
}

void vgs_set_primary_fbp(uint16_t fbp) {
    vgs_flush();
    g_vgs.primary_fbp = (uint16_t)(fbp & 0x1FFu);
}

VgsResult vgs_register_target_hint(uint16_t fbp, uint32_t width, uint32_t height) {
    if (width == 0u || height == 0u) return VGS_ERR_INVALID_ARG;
    uint16_t key = (uint16_t)(fbp & 0x1FFu);
    int free_idx = -1;
    for (uint32_t i = 0; i < VGS_MAX_TARGETS; ++i) {
        if (g_vgs.target_hints[i].used && g_vgs.target_hints[i].fbp == key) {
            g_vgs.target_hints[i].width  = width;
            g_vgs.target_hints[i].height = height;
            return VGS_OK;
        }
        if (!g_vgs.target_hints[i].used && free_idx < 0) free_idx = (int)i;
    }
    if (free_idx < 0) return VGS_ERR_OUT_OF_MEMORY;
    g_vgs.target_hints[free_idx].used   = true;
    g_vgs.target_hints[free_idx].fbp    = key;
    g_vgs.target_hints[free_idx].width  = width;
    g_vgs.target_hints[free_idx].height = height;
    return VGS_OK;
}

void vgs_get_stats(VgsStats *out_stats) {
    if (out_stats) *out_stats = g_vgs.stats;
}

void vgs_reset_stats(void) {
    memset(&g_vgs.stats, 0, sizeof(g_vgs.stats));
}

const VgsPrim *vgs_effective_prim(void) {
    if (g_vgs.prmodecont) {
        return &g_vgs.prim_reg;
    }
    /* PRMODECONT == 0: primitive type comes from PRIM, attribute flags from PRMODE */
    static VgsPrim combined;
    combined = g_vgs.prmode_reg;
    combined.prim = g_vgs.prim_reg.prim;
    return &combined;
}

VgsShaderTier vgs_select_shader_tier(void) {
    const VgsPrim *p = vgs_effective_prim();
    const VgsContextState *c = &g_vgs.ctx[p->ctxt & 1u];

    /* Only enable discard shader when ATE is on and ATST is not ALWAYS (and not NEVER-only no-op) */
    bool needs_atest = c->test.ate && (c->test.atst != VGS_ATST_ALWAYS);

    if (!p->tme) {
        return needs_atest ? VGS_SHADER_UNTEX_ATEST : VGS_SHADER_UNTEX_OPAQUE;
    }

    bool region_clamp = (c->clamp.wms >= VGS_CLAMP_REGION_CLAMP) ||
                        (c->clamp.wmt >= VGS_CLAMP_REGION_CLAMP);
    bool simple_mod = (c->tex0.tfx == VGS_TFX_MODULATE) && !region_clamp;

    if (simple_mod) {
        return needs_atest ? VGS_SHADER_MOD_ATEST : VGS_SHADER_MOD_OPAQUE;
    }
    return needs_atest ? VGS_SHADER_FULL_ATEST : VGS_SHADER_FULL_OPAQUE;
}

/* =========================================================================
 * Typed State Setters & Raw Register Dispatch
 * ========================================================================= */

static bool prim_equal(const VgsPrim *a, const VgsPrim *b) {
    return a->prim == b->prim && a->iip == b->iip && a->tme == b->tme &&
           a->fge == b->fge && a->abe == b->abe && a->aa1 == b->aa1 &&
           a->fst == b->fst && a->ctxt == b->ctxt && a->fix == b->fix;
}

static bool frame_equal(const VgsFrame *a, const VgsFrame *b) {
    return a->fbp == b->fbp && a->fbw == b->fbw && a->psm == b->psm && a->fbmsk == b->fbmsk;
}

static bool zbuf_equal(const VgsZbuf *a, const VgsZbuf *b) {
    return a->zbp == b->zbp && a->psm == b->psm && a->zmsk == b->zmsk;
}

static bool tex0_equal(const VgsTex0 *a, const VgsTex0 *b) {
    return a->tbp0 == b->tbp0 && a->tbw == b->tbw && a->psm == b->psm &&
           a->tw == b->tw && a->th == b->th && a->tcc == b->tcc && a->tfx == b->tfx &&
           a->cbp == b->cbp && a->cpsm == b->cpsm && a->csm == b->csm &&
           a->csa == b->csa && a->cld == b->cld;
}

static bool tex1_equal(const VgsTex1 *a, const VgsTex1 *b) {
    return a->lcm == b->lcm && a->mxl == b->mxl && a->mmag == b->mmag &&
           a->mmin == b->mmin && a->mtba == b->mtba && a->l == b->l && a->k == b->k;
}

static bool clamp_equal(const VgsClamp *a, const VgsClamp *b) {
    return a->wms == b->wms && a->wmt == b->wmt &&
           a->minu == b->minu && a->maxu == b->maxu &&
           a->minv == b->minv && a->maxv == b->maxv;
}

static bool alpha_equal(const VgsAlpha *a, const VgsAlpha *b) {
    return a->a == b->a && a->b == b->b && a->c == b->c && a->d == b->d && a->fix == b->fix;
}

static bool test_equal(const VgsTest *a, const VgsTest *b) {
    return a->ate == b->ate && a->atst == b->atst && a->aref == b->aref &&
           a->afail == b->afail && a->date == b->date && a->datm == b->datm &&
           a->zte == b->zte && a->ztst == b->ztst;
}

static bool scissor_equal(const VgsScissor *a, const VgsScissor *b) {
    return a->x0 == b->x0 && a->x1 == b->x1 && a->y0 == b->y0 && a->y1 == b->y1;
}

static bool xyoffset_equal(const VgsXyOffset *a, const VgsXyOffset *b) {
    return a->ofx == b->ofx && a->ofy == b->ofy;
}

static bool texa_equal(const VgsTexa *a, const VgsTexa *b) {
    return a->ta0 == b->ta0 && a->aem == b->aem && a->ta1 == b->ta1;
}

void vgs_set_prim(const VgsPrim *prim) {
    if (!prim) return;
    /* Starting a new PRIM always resets primitive assembly queue */
    g_vgs.vqueue_count = 0u;
    g_vgs.strip_parity = 0u;
    if (prim_equal(&g_vgs.prim_reg, prim)) return;
    /* Only attribute differences require a GPU batch flush; primitive topology
     * expands to triangles in the CPU batch buffer. */
    bool attrs_differ = g_vgs.prim_reg.iip  != prim->iip  ||
                        g_vgs.prim_reg.tme  != prim->tme  ||
                        g_vgs.prim_reg.fge  != prim->fge  ||
                        g_vgs.prim_reg.abe  != prim->abe  ||
                        g_vgs.prim_reg.aa1  != prim->aa1  ||
                        g_vgs.prim_reg.fst  != prim->fst  ||
                        g_vgs.prim_reg.ctxt != prim->ctxt ||
                        g_vgs.prim_reg.fix  != prim->fix;
    if (attrs_differ) {
        vgs_flush();
    }
    g_vgs.prim_reg = *prim;
    g_vgs.state_dirty = true;
}

void vgs_set_prmodecont(bool use_prim_reg) {
    if (g_vgs.prmodecont == use_prim_reg) return;
    vgs_flush();
    g_vgs.prmodecont = use_prim_reg;
    g_vgs.state_dirty = true;
}

void vgs_set_prmode(const VgsPrim *prmode) {
    if (!prmode) return;
    if (prim_equal(&g_vgs.prmode_reg, prmode)) return;
    vgs_flush();
    g_vgs.prmode_reg = *prmode;
    g_vgs.state_dirty = true;
}

void vgs_set_frame(uint8_t ctx, const VgsFrame *frame) {
    if (!frame) return;
    VgsFrame *cur = &g_vgs.ctx[ctx & 1u].frame;
    if (frame_equal(cur, frame)) return;
    vgs_flush();
    *cur = *frame;
    g_vgs.state_dirty = true;
}

void vgs_set_zbuf(uint8_t ctx, const VgsZbuf *zbuf) {
    if (!zbuf) return;
    VgsContextState *cs = &g_vgs.ctx[ctx & 1u];
    if (zbuf_equal(&cs->zbuf, zbuf)) return;
    vgs_flush();
    cs->zbuf = *zbuf;
    update_ctx_z_recip(cs);
    g_vgs.state_dirty = true;
}

void vgs_set_tex0(uint8_t ctx, const VgsTex0 *tex0) {
    if (!tex0) return;
    VgsTex0 clamped = *tex0;
    if (clamped.tw > 10u) clamped.tw = 10u;
    if (clamped.th > 10u) clamped.th = 10u;
    VgsContextState *cs = &g_vgs.ctx[ctx & 1u];
    if (tex0_equal(&cs->tex0, &clamped)) return;
    vgs_flush();
    cs->tex0 = clamped;
    update_ctx_tex_recip(cs);
    g_vgs.state_dirty = true;
}

void vgs_set_tex1(uint8_t ctx, const VgsTex1 *tex1) {
    if (!tex1) return;
    VgsTex1 *cur = &g_vgs.ctx[ctx & 1u].tex1;
    if (tex1_equal(cur, tex1)) return;
    vgs_flush();
    *cur = *tex1;
    g_vgs.state_dirty = true;
}

void vgs_set_clamp(uint8_t ctx, const VgsClamp *clamp) {
    if (!clamp) return;
    VgsClamp *cur = &g_vgs.ctx[ctx & 1u].clamp;
    if (clamp_equal(cur, clamp)) return;
    vgs_flush();
    *cur = *clamp;
    g_vgs.state_dirty = true;
}

void vgs_set_alpha(uint8_t ctx, const VgsAlpha *alpha) {
    if (!alpha) return;
    VgsAlpha *cur = &g_vgs.ctx[ctx & 1u].alpha;
    if (alpha_equal(cur, alpha)) return;
    vgs_flush();
    *cur = *alpha;
    g_vgs.state_dirty = true;
}

void vgs_set_test(uint8_t ctx, const VgsTest *test) {
    if (!test) return;
    VgsTest *cur = &g_vgs.ctx[ctx & 1u].test;
    if (test_equal(cur, test)) return;
    vgs_flush();
    *cur = *test;
    g_vgs.state_dirty = true;
}

void vgs_set_scissor(uint8_t ctx, const VgsScissor *scissor) {
    if (!scissor) return;
    VgsScissor *cur = &g_vgs.ctx[ctx & 1u].scissor;
    if (scissor_equal(cur, scissor)) return;
    vgs_flush();
    *cur = *scissor;
    g_vgs.state_dirty = true;
}

void vgs_set_xyoffset(uint8_t ctx, const VgsXyOffset *xyoffset) {
    if (!xyoffset) return;
    VgsXyOffset *cur = &g_vgs.ctx[ctx & 1u].xyoffset;
    if (xyoffset_equal(cur, xyoffset)) return;
    vgs_flush();
    *cur = *xyoffset;
    g_vgs.state_dirty = true;
}

void vgs_set_fogcol(uint8_t r, uint8_t g, uint8_t b) {
    if (g_vgs.fog_r == r && g_vgs.fog_g == g && g_vgs.fog_b == b) return;
    vgs_flush();
    g_vgs.fog_r = r;
    g_vgs.fog_g = g;
    g_vgs.fog_b = b;
    g_vgs.state_dirty = true;
}

void vgs_set_texa(const VgsTexa *texa) {
    if (!texa) return;
    if (texa_equal(&g_vgs.texa, texa)) return;
    vgs_flush();
    g_vgs.texa = *texa;
    g_vgs.state_dirty = true;
}

void vgs_set_pabe(bool enabled) {
    if (g_vgs.pabe == enabled) return;
    vgs_flush();
    g_vgs.pabe = enabled;
    g_vgs.state_dirty = true;
}

void vgs_set_fba(uint8_t ctx, bool fba) {
    if (g_vgs.ctx[ctx & 1u].fba == fba) return;
    vgs_flush();
    g_vgs.ctx[ctx & 1u].fba = fba;
    g_vgs.state_dirty = true;
}

void vgs_set_colclamp(bool enabled) {
    if (g_vgs.colclamp == enabled) return;
    vgs_flush();
    g_vgs.colclamp = enabled;
    g_vgs.state_dirty = true;
}

void vgs_texflush(void) {
    vgs_flush();
    /* Per-page VRAM dirty tracking handles actual VRAM/CLUT modifications without
     * wiping unaffected cached textures on every PS2 TEXFLUSH register write. */
    g_vgs.vram_gen++;
    vgs_backend_texflush();
}

void vgs_set_rgbaq(uint8_t r, uint8_t g, uint8_t b, uint8_t a, float q) {
    g_vgs.cur_r = r;
    g_vgs.cur_g = g;
    g_vgs.cur_b = b;
    g_vgs.cur_a = a;
    g_vgs.cur_q = q;
}

void vgs_set_st(float s, float t) {
    g_vgs.cur_s = s;
    g_vgs.cur_t = t;
}

void vgs_set_uv(uint16_t u_10_4, uint16_t v_10_4) {
    g_vgs.cur_u = (uint16_t)(u_10_4 & 0x3FFFu);
    g_vgs.cur_v = (uint16_t)(v_10_4 & 0x3FFFu);
}

void vgs_set_fog(uint8_t f) {
    g_vgs.cur_fog = f;
}

void vgs_kick_xyz2(uint16_t x_12_4, uint16_t y_12_4, uint32_t z) {
    vgs_kick_vertex_internal(x_12_4, y_12_4, z, false, 0u, false);
}

void vgs_kick_xyzf2(uint16_t x_12_4, uint16_t y_12_4, uint32_t z24, uint8_t fog) {
    vgs_kick_vertex_internal(x_12_4, y_12_4, z24, true, fog, false);
}

void vgs_kick_xyz3(uint16_t x_12_4, uint16_t y_12_4, uint32_t z) {
    vgs_kick_vertex_internal(x_12_4, y_12_4, z, false, 0u, true);
}

void vgs_kick_xyzf3(uint16_t x_12_4, uint16_t y_12_4, uint32_t z24, uint8_t fog) {
    vgs_kick_vertex_internal(x_12_4, y_12_4, z24, true, fog, true);
}

void vgs_write_reg(uint8_t reg, uint64_t val) {
    switch (reg) {
        case VGS_REG_PRIM: {
            VgsPrim p;
            p.prim = (VgsPrimType)(val & 7u);
            p.iip  = ((val >> 3) & 1u) != 0u;
            p.tme  = ((val >> 4) & 1u) != 0u;
            p.fge  = ((val >> 5) & 1u) != 0u;
            p.abe  = ((val >> 6) & 1u) != 0u;
            p.aa1  = ((val >> 7) & 1u) != 0u;
            p.fst  = ((val >> 8) & 1u) != 0u;
            p.ctxt = (uint8_t)((val >> 9) & 1u);
            p.fix  = ((val >> 10) & 1u) != 0u;
            vgs_set_prim(&p);
            break;
        }
        case VGS_REG_PRMODECONT:
            vgs_set_prmodecont((val & 1u) != 0u);
            break;
        case VGS_REG_PRMODE: {
            VgsPrim p = g_vgs.prmode_reg;
            p.iip  = ((val >> 3) & 1u) != 0u;
            p.tme  = ((val >> 4) & 1u) != 0u;
            p.fge  = ((val >> 5) & 1u) != 0u;
            p.abe  = ((val >> 6) & 1u) != 0u;
            p.aa1  = ((val >> 7) & 1u) != 0u;
            p.fst  = ((val >> 8) & 1u) != 0u;
            p.ctxt = (uint8_t)((val >> 9) & 1u);
            p.fix  = ((val >> 10) & 1u) != 0u;
            vgs_set_prmode(&p);
            break;
        }
        case VGS_REG_RGBAQ: {
            union { uint32_t u; float f; } qconv;
            qconv.u = (uint32_t)(val >> 32);
            vgs_set_rgbaq((uint8_t)(val & 0xFFu),
                          (uint8_t)((val >> 8) & 0xFFu),
                          (uint8_t)((val >> 16) & 0xFFu),
                          (uint8_t)((val >> 24) & 0xFFu),
                          qconv.f);
            break;
        }
        case VGS_REG_ST: {
            union { uint32_t u; float f; } cs, ct;
            cs.u = (uint32_t)(val & 0xFFFFFFFFu);
            ct.u = (uint32_t)(val >> 32);
            vgs_set_st(cs.f, ct.f);
            break;
        }
        case VGS_REG_UV:
            vgs_set_uv((uint16_t)(val & 0x3FFFu), (uint16_t)((val >> 16) & 0x3FFFu));
            break;
        case VGS_REG_FOG:
            vgs_set_fog((uint8_t)((val >> 56) & 0xFFu));
            break;
        case VGS_REG_XYZF2:
            vgs_kick_xyzf2((uint16_t)(val & 0xFFFFu), (uint16_t)((val >> 16) & 0xFFFFu),
                           (uint32_t)((val >> 32) & 0xFFFFFFu), (uint8_t)((val >> 56) & 0xFFu));
            break;
        case VGS_REG_XYZ2:
            vgs_kick_xyz2((uint16_t)(val & 0xFFFFu), (uint16_t)((val >> 16) & 0xFFFFu),
                          (uint32_t)(val >> 32));
            break;
        case VGS_REG_XYZF3:
            vgs_kick_xyzf3((uint16_t)(val & 0xFFFFu), (uint16_t)((val >> 16) & 0xFFFFu),
                           (uint32_t)((val >> 32) & 0xFFFFFFu), (uint8_t)((val >> 56) & 0xFFu));
            break;
        case VGS_REG_XYZ3:
            vgs_kick_xyz3((uint16_t)(val & 0xFFFFu), (uint16_t)((val >> 16) & 0xFFFFu),
                          (uint32_t)(val >> 32));
            break;
        case VGS_REG_TEX0_1:
        case VGS_REG_TEX0_2: {
            VgsTex0 t;
            t.tbp0 = (uint16_t)(val & 0x3FFFu);
            t.tbw  = (uint8_t)((val >> 14) & 0x3Fu);
            t.psm  = (VgsPsm)((val >> 20) & 0x3Fu);
            t.tw   = (uint8_t)((val >> 26) & 0xFu);
            t.th   = (uint8_t)((val >> 30) & 0xFu);
            if (t.tw > 10u) t.tw = 10u;
            if (t.th > 10u) t.th = 10u;
            t.tcc  = (VgsTcc)((val >> 34) & 1u);
            t.tfx  = (VgsTfx)((val >> 35) & 3u);
            t.cbp  = (uint16_t)((val >> 37) & 0x3FFFu);
            t.cpsm = (VgsPsm)((val >> 51) & 0xFu);
            t.csm  = (uint8_t)((val >> 55) & 1u);
            t.csa  = (uint8_t)((val >> 56) & 0x1Fu);
            t.cld  = (uint8_t)((val >> 61) & 7u);
            vgs_set_tex0((uint8_t)(reg - VGS_REG_TEX0_1), &t);
            break;
        }
        case VGS_REG_TEX1_1:
        case VGS_REG_TEX1_2: {
            VgsTex1 t;
            t.lcm  = (val & 1u) != 0u;
            t.mxl  = (uint8_t)((val >> 2) & 7u);
            t.mmag = ((val >> 5) & 1u) != 0u;
            t.mmin = (uint8_t)((val >> 6) & 7u);
            t.mtba = ((val >> 9) & 1u) != 0u;
            t.l    = (uint8_t)((val >> 19) & 3u);
            int32_t kraw = (int32_t)((val >> 32) & 0xFFFu);
            if (kraw & 0x800) kraw |= ~0xFFF;
            t.k    = (int16_t)kraw;
            vgs_set_tex1((uint8_t)(reg - VGS_REG_TEX1_1), &t);
            break;
        }
        case VGS_REG_CLAMP_1:
        case VGS_REG_CLAMP_2: {
            VgsClamp c;
            c.wms  = (VgsClampMode)(val & 3u);
            c.wmt  = (VgsClampMode)((val >> 2) & 3u);
            c.minu = (uint16_t)((val >> 4) & 0x3FFu);
            c.maxu = (uint16_t)((val >> 14) & 0x3FFu);
            c.minv = (uint16_t)((val >> 24) & 0x3FFu);
            c.maxv = (uint16_t)((val >> 34) & 0x3FFu);
            vgs_set_clamp((uint8_t)(reg - VGS_REG_CLAMP_1), &c);
            break;
        }
        case VGS_REG_XYOFFSET_1:
        case VGS_REG_XYOFFSET_2: {
            VgsXyOffset o;
            o.ofx = (uint16_t)(val & 0xFFFFu);
            o.ofy = (uint16_t)((val >> 32) & 0xFFFFu);
            vgs_set_xyoffset((uint8_t)(reg - VGS_REG_XYOFFSET_1), &o);
            break;
        }
        case VGS_REG_SCISSOR_1:
        case VGS_REG_SCISSOR_2: {
            VgsScissor s;
            s.x0 = (uint16_t)(val & 0x7FFu);
            s.x1 = (uint16_t)((val >> 16) & 0x7FFu);
            s.y0 = (uint16_t)((val >> 32) & 0x7FFu);
            s.y1 = (uint16_t)((val >> 48) & 0x7FFu);
            vgs_set_scissor((uint8_t)(reg - VGS_REG_SCISSOR_1), &s);
            break;
        }
        case VGS_REG_ALPHA_1:
        case VGS_REG_ALPHA_2: {
            VgsAlpha a;
            a.a   = (VgsBlendColor)(val & 3u);
            a.b   = (VgsBlendColor)((val >> 2) & 3u);
            a.c   = (VgsBlendAlpha)((val >> 4) & 3u);
            a.d   = (VgsBlendColor)((val >> 6) & 3u);
            a.fix = (uint8_t)((val >> 32) & 0xFFu);
            vgs_set_alpha((uint8_t)(reg - VGS_REG_ALPHA_1), &a);
            break;
        }
        case VGS_REG_TEST_1:
        case VGS_REG_TEST_2: {
            VgsTest t;
            t.ate   = (val & 1u) != 0u;
            t.atst  = (VgsAlphaTest)((val >> 1) & 7u);
            t.aref  = (uint8_t)((val >> 4) & 0xFFu);
            t.afail = (VgsAlphaFail)((val >> 12) & 3u);
            t.date  = ((val >> 14) & 1u) != 0u;
            t.datm  = ((val >> 15) & 1u) != 0u;
            t.zte   = ((val >> 16) & 1u) != 0u;
            t.ztst  = (VgsDepthTest)((val >> 17) & 3u);
            vgs_set_test((uint8_t)(reg - VGS_REG_TEST_1), &t);
            break;
        }
        case VGS_REG_FRAME_1:
        case VGS_REG_FRAME_2: {
            VgsFrame f;
            f.fbp   = (uint16_t)(val & 0x1FFu);
            f.fbw   = (uint8_t)((val >> 16) & 0x3Fu);
            f.psm   = (VgsPsm)((val >> 24) & 0x3Fu);
            f.fbmsk = (uint32_t)(val >> 32);
            vgs_set_frame((uint8_t)(reg - VGS_REG_FRAME_1), &f);
            break;
        }
        case VGS_REG_ZBUF_1:
        case VGS_REG_ZBUF_2: {
            VgsZbuf z;
            z.zbp  = (uint16_t)(val & 0x1FFu);
            z.psm  = (VgsPsm)(0x30u | ((val >> 24) & 0xFu));
            z.zmsk = ((val >> 32) & 1u) != 0u;
            vgs_set_zbuf((uint8_t)(reg - VGS_REG_ZBUF_1), &z);
            break;
        }
        case VGS_REG_TEXA: {
            VgsTexa t;
            t.ta0 = (uint8_t)(val & 0xFFu);
            t.aem = ((val >> 15) & 1u) != 0u;
            t.ta1 = (uint8_t)((val >> 32) & 0xFFu);
            vgs_set_texa(&t);
            break;
        }
        case VGS_REG_FOGCOL:
            vgs_set_fogcol((uint8_t)(val & 0xFFu),
                           (uint8_t)((val >> 8) & 0xFFu),
                           (uint8_t)((val >> 16) & 0xFFu));
            break;
        case VGS_REG_TEXFLUSH:
            vgs_texflush();
            break;
        case VGS_REG_PABE:
            vgs_set_pabe((val & 1u) != 0u);
            break;
        case VGS_REG_FBA_1:
        case VGS_REG_FBA_2:
            vgs_set_fba((uint8_t)(reg - VGS_REG_FBA_1), (val & 1u) != 0u);
            break;
        case VGS_REG_COLCLAMP:
            vgs_set_colclamp((val & 1u) != 0u);
            break;
        case VGS_REG_BITBLTBUF:
            g_vgs.bitbltbuf.sbp  = (uint16_t)(val & 0x3FFFu);
            g_vgs.bitbltbuf.sbw  = (uint8_t)((val >> 16) & 0x3Fu);
            g_vgs.bitbltbuf.spsm = (VgsPsm)((val >> 24) & 0x3Fu);
            g_vgs.bitbltbuf.dbp  = (uint16_t)((val >> 32) & 0x3FFFu);
            g_vgs.bitbltbuf.dbw  = (uint8_t)((val >> 48) & 0x3Fu);
            g_vgs.bitbltbuf.dpsm = (VgsPsm)((val >> 56) & 0x3Fu);
            break;
        case VGS_REG_TRXPOS:
            g_vgs.trxpos.ssax = (uint16_t)(val & 0x7FFu);
            g_vgs.trxpos.ssay = (uint16_t)((val >> 16) & 0x7FFu);
            g_vgs.trxpos.dsax = (uint16_t)((val >> 32) & 0x7FFu);
            g_vgs.trxpos.dsay = (uint16_t)((val >> 48) & 0x7FFu);
            g_vgs.trxpos.dir  = (uint8_t)((val >> 59) & 3u);
            break;
        case VGS_REG_TRXREG:
            g_vgs.trxreg.rrw = (uint16_t)(val & 0xFFFu);
            g_vgs.trxreg.rrh = (uint16_t)((val >> 32) & 0xFFFu);
            break;
        case VGS_REG_TRXDIR: {
            VgsTrxDir dir = (VgsTrxDir)(val & 3u);
            if (dir == VGS_TRXDIR_HOST_TO_LOCAL && g_vgs.trxreg.rrw > 0u && g_vgs.trxreg.rrh > 0u) {
                g_vgs.hwxfer.active    = true;
                g_vgs.hwxfer.cur_x     = 0u;
                g_vgs.hwxfer.cur_y     = 0u;
                g_vgs.hwxfer.carry_len = 0u;
            } else if (dir == VGS_TRXDIR_LOCAL_TO_LOCAL && g_vgs.vram) {
                vgs_flush();
                vgs_vram_copy_local(g_vgs.vram,
                                    g_vgs.bitbltbuf.sbp, g_vgs.bitbltbuf.sbw, g_vgs.bitbltbuf.spsm,
                                    g_vgs.trxpos.ssax, g_vgs.trxpos.ssay,
                                    g_vgs.bitbltbuf.dbp, g_vgs.bitbltbuf.dbw, g_vgs.bitbltbuf.dpsm,
                                    g_vgs.trxpos.dsax, g_vgs.trxpos.dsay,
                                    g_vgs.trxreg.rrw, g_vgs.trxreg.rrh, g_vgs.trxpos.dir);
                g_vgs.vram_gen++;
                g_vgs.stats.vram_uploads++;
                g_vgs.hwxfer.active = false;
            } else {
                g_vgs.hwxfer.active = false;
            }
            break;
        }
        case VGS_REG_HWREG:
            vgs_hwreg_write(val);
            break;
        default:
            /* NOP / DIMX / DTHE / SIGNAL / FINISH / LABEL etc. */
            break;
    }
}

const VgsPrim     *vgs_get_active_prim(void)    { return vgs_effective_prim(); }
const VgsFrame    *vgs_get_frame(uint8_t ctx)   { return &g_vgs.ctx[ctx & 1u].frame; }
const VgsZbuf     *vgs_get_zbuf(uint8_t ctx)    { return &g_vgs.ctx[ctx & 1u].zbuf; }
const VgsTex0     *vgs_get_tex0(uint8_t ctx)    { return &g_vgs.ctx[ctx & 1u].tex0; }
const VgsClamp    *vgs_get_clamp(uint8_t ctx)   { return &g_vgs.ctx[ctx & 1u].clamp; }
const VgsAlpha    *vgs_get_alpha(uint8_t ctx)   { return &g_vgs.ctx[ctx & 1u].alpha; }
const VgsTest     *vgs_get_test(uint8_t ctx)    { return &g_vgs.ctx[ctx & 1u].test; }
const VgsScissor  *vgs_get_scissor(uint8_t ctx) { return &g_vgs.ctx[ctx & 1u].scissor; }
const VgsXyOffset *vgs_get_xyoffset(uint8_t ctx){ return &g_vgs.ctx[ctx & 1u].xyoffset; }

#ifdef VITAGS_HOST_ONLY
void vgs_host_set_draw_callback(VgsHostDrawCallback cb, void *user_data) {
    g_vgs.host_draw_cb   = cb;
    g_vgs.host_draw_user = user_data;
}
#endif
