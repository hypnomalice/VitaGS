/* SPDX-License-Identifier: MIT */
#include "vgs_internal.h"
#include <stdlib.h>
#include <string.h>

#ifdef VITAGS_HOST_ONLY

/* =========================================================================
 * Host-Only Backend (Unit Testing without VitaSDK / SceGxm)
 * ========================================================================= */

VgsResult vgs_backend_init(void) { return VGS_OK; }
void vgs_backend_shutdown(void) {}
VgsResult vgs_backend_begin_frame(bool clear_color, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                                  bool clear_depth, float depth_z) {
    (void)clear_color; (void)r; (void)g; (void)b; (void)a;
    (void)clear_depth; (void)depth_z;
    return VGS_OK;
}
VgsResult vgs_backend_end_frame(void) { return VGS_OK; }
void vgs_backend_texflush(void) {}

void vgs_backend_ensure_batch_space(uint32_t needed_verts) {
    if (g_vgs.batch_count + needed_verts > g_vgs.batch_cap) {
        vgs_flush();
    }
}

void vgs_backend_flush_batch(const VgsGpuVertex *verts, uint32_t vert_count, bool is_quads) {
    if (!verts || vert_count == 0u) return;
    if (g_vgs.active_cmdlist) {
        vgs_cmdlist_record_from_flush(g_vgs.active_cmdlist, verts, vert_count, is_quads);
        return;
    }
    (void)is_quads;
    VgsShaderTier tier = vgs_select_shader_tier();
    g_vgs.stats.draw_calls++;
    if (tier == VGS_SHADER_UNTEX_ATEST || tier == VGS_SHADER_MOD_ATEST || tier == VGS_SHADER_FULL_ATEST) {
        g_vgs.stats.alphatest_draws++;
    } else {
        g_vgs.stats.opaque_draws++;
    }
    if (g_vgs.host_draw_cb) {
        g_vgs.host_draw_cb(verts, vert_count, tier, g_vgs.host_draw_user);
    }
}

#else /* PS Vita Hardware Backend (VitaGXM) */

#include <vitagxm/vitagxm.h>
#include "vgs_shader_bank_data.h"

/* =========================================================================
 * Shader Bank, Pipeline Cache, Texture Cache & Logical FBP Target Pool
 * ========================================================================= */

typedef struct {
    VgxmShader *shader;
    VgxmUniform u_fog_col;    /* float4(fog_r, fog_g, fog_b, fog_enable) */
    VgxmUniform u_gs_params;  /* float4(tfx, tcc, alpha_scale, fix_alpha) */
    VgxmUniform u_atest;      /* float4(atst, aref_norm, 0, 0) */
    VgxmUniform u_clamp_mode; /* float4(wms, wmt, tex_w, tex_h) */
    VgxmUniform u_clamp_rect; /* float4(minu, maxu, minv, maxv) */
} VgsShaderProg;

#define VGS_PIPE_HT_SIZE 256u
#define VGS_TEX_HT_SIZE  256u

typedef struct {
    bool          used;
    uint32_t      key;
    uint32_t      last_used;
    VgxmPipeline *pipe;
} VgsPipeEntry;

typedef struct {
    bool              used;
    uint64_t          key_lo;
    uint64_t          key_hi;
    uint64_t          page_sig;
    uint32_t          last_used;
    uint32_t          last_frame;
    uint32_t          w, h;
    VgxmTextureFormat fmt;
    VgxmTexture      *tex;
} VgsTexEntry;

typedef struct {
    bool        used;
    uint16_t    fbp;
    uint32_t    logical_w;
    uint32_t    logical_h;
    uint32_t    target_w;
    uint32_t    target_h;
    uint32_t    last_cleared_frame;
    uint32_t    last_used;
    VgxmTarget *target;
} VgsTargetEntry;

static struct {
    VgxmBank      *bank;
    VgxmShader    *vert_shader;
    VgxmUniform    u_v_vp;
    VgsShaderProg  frag[6];

    VgsPipeEntry   pipes[VGS_MAX_PIPELINES];
    uint8_t        pipe_ht[VGS_PIPE_HT_SIZE]; /* slot+1, 0=empty */
    uint32_t       last_pipe_key;
    VgxmPipeline  *last_pipe;

    VgsTexEntry    tex_cache[VGS_MAX_TEX_CACHE];
    uint8_t        tex_ht[VGS_TEX_HT_SIZE];   /* slot+1, 0=empty */
    VgsTargetEntry targets[VGS_MAX_TARGETS];
    uint32_t       lru_clock;
    uint32_t       frame_id;

    bool           pass_active;
    bool           in_frame;
    uint16_t       active_fbp;
    VgxmTarget    *active_target;
    uint32_t       active_w;
    uint32_t       active_h;
    uint32_t       active_logical_w;
    uint32_t       active_logical_h;

    /* Dirty-tracked vertex uniform u_v_vp shadow cache */
    VgxmPipeline  *last_bound_pipe;
    uint32_t       last_vp_log_w;
    uint32_t       last_vp_log_h;

    /* Static CDRAM quad index buffer (0,1,2, 2,1,3, ...) for 4-vert indexed sprites/quads */
    VgxmBuffer    *quad_ibo;
    uint32_t       quad_ibo_max_quads;

    /* Direct-to-transient vertex ring slice (zero CPU->transient double copy) */
    VgsGpuVertex  *ring_base;
    uint32_t       ring_cap;
    uint32_t       ring_cursor;

    uint32_t      *decode_scratch;
    uint32_t       decode_scratch_pixels;
} s_rt;

static const char *kFragNames[6] = {
    "vgs_untex_opaque_f",
    "vgs_untex_atest_f",
    "vgs_tex_mod_opaque_f",
    "vgs_tex_mod_atest_f",
    "vgs_tex_full_opaque_f",
    "vgs_tex_full_atest_f"
};

/* Map PS2 GS ALPHA=(A-B)*C>>7 + D to SceGxmBlendInfo + shader alpha routing */
typedef struct {
    bool            enabled;
    SceGxmBlendInfo info;
    uint8_t         color_mask;
    bool            use_fix_alpha;  /* Route ALPHA.FIX/128 through o_color.a */
    bool            scale_src_alpha;/* Scale PS2 0x80=1.0 alpha -> 1.0 in shader */
    uint8_t         blend_hash;
} VgsMappedBlend;

static uint8_t fbmsk_to_color_mask(uint32_t fbmsk) {
    uint8_t m = 0u;
    if ((fbmsk & 0x000000FFu) != 0x000000FFu) m |= VGXM_COLOR_MASK_R;
    if ((fbmsk & 0x0000FF00u) != 0x0000FF00u) m |= VGXM_COLOR_MASK_G;
    if ((fbmsk & 0x00FF0000u) != 0x00FF0000u) m |= VGXM_COLOR_MASK_B;
    if ((fbmsk & 0xFF000000u) != 0xFF000000u) m |= VGXM_COLOR_MASK_A;
    return m;
}

static VgsMappedBlend map_gs_blend(bool abe, const VgsAlpha *al, uint32_t fbmsk) {
    VgsMappedBlend out;
    memset(&out, 0, sizeof(out));
    out.color_mask = fbmsk_to_color_mask(fbmsk);
    if (!abe) {
        out.enabled = false;
        out.info = vgxm_make_blend_info(SCE_GXM_BLEND_FUNC_NONE, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO,
                                        SCE_GXM_BLEND_FUNC_NONE, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO,
                                        out.color_mask);
        out.blend_hash = 0u;
        return out;
    }

    out.enabled = true;
    SceGxmBlendFunc   func = SCE_GXM_BLEND_FUNC_ADD;
    SceGxmBlendFactor src  = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    SceGxmBlendFactor dst  = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    uint8_t hash = 1u;

    bool is_fix = (al->c == VGS_BLEND_FIX);
    bool is_ad  = (al->c == VGS_BLEND_AD);
    SceGxmBlendFactor cf     = is_ad ? SCE_GXM_BLEND_FACTOR_DST_ALPHA : SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    SceGxmBlendFactor inv_cf = is_ad ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    out.use_fix_alpha   = is_fix;
    out.scale_src_alpha = (al->c == VGS_BLEND_AS);

    /* (A - B) * C + D common PS2 GS formulas */
    if (al->a == VGS_BLEND_CS && al->b == VGS_BLEND_CD && al->d == VGS_BLEND_CD) {
        /* Standard alpha blend: Cs*C + Cd*(1-C) */
        func = SCE_GXM_BLEND_FUNC_ADD; src = cf; dst = inv_cf; hash = 2u;
    } else if (al->a == VGS_BLEND_CS && al->b == VGS_BLEND_ZERO && al->d == VGS_BLEND_CD) {
        /* Additive blend: Cs*C + Cd */
        func = SCE_GXM_BLEND_FUNC_ADD; src = cf; dst = SCE_GXM_BLEND_FACTOR_ONE; hash = 3u;
    } else if (al->a == VGS_BLEND_ZERO && al->b == VGS_BLEND_CS && al->d == VGS_BLEND_CD) {
        /* Subtractive blend: Cd - Cs*C */
        func = SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT; src = cf; dst = SCE_GXM_BLEND_FACTOR_ONE; hash = 4u;
    } else if (al->a == VGS_BLEND_CD && al->b == VGS_BLEND_CS && al->d == VGS_BLEND_CS) {
        /* Inverted alpha blend: Cs*(1-C) + Cd*C */
        func = SCE_GXM_BLEND_FUNC_ADD; src = inv_cf; dst = cf; hash = 5u;
    } else if (al->a == VGS_BLEND_CS && al->b == VGS_BLEND_ZERO && al->d == VGS_BLEND_ZERO) {
        /* Modulated overwrite: Cs*C */
        func = SCE_GXM_BLEND_FUNC_ADD; src = cf; dst = SCE_GXM_BLEND_FACTOR_ZERO; hash = 6u;
    } else if (al->a == VGS_BLEND_CD && al->b == VGS_BLEND_ZERO && al->d == VGS_BLEND_CS) {
        /* Premultiplied additive: Cs + Cd*C */
        func = SCE_GXM_BLEND_FUNC_ADD; src = SCE_GXM_BLEND_FACTOR_ONE; dst = cf; hash = 7u;
    } else if (al->a == VGS_BLEND_CS && al->b == VGS_BLEND_CD && al->d == VGS_BLEND_ZERO) {
        /* Difference: Cs*C - Cd*C */
        func = SCE_GXM_BLEND_FUNC_SUBTRACT; src = cf; dst = cf; hash = 8u;
    } else {
        /* Safe fallback to standard alpha */
        func = SCE_GXM_BLEND_FUNC_ADD; src = cf; dst = inv_cf; hash = 2u;
    }

    if (is_ad) hash |= 0x10u;
    if (is_fix || out.scale_src_alpha) {
        /* Preserve destination alpha when o_color.a was repurposed for FIX or 2x-scaled As,
         * preventing doubled alpha writes into the framebuffer. */
        out.color_mask &= (uint8_t)~VGXM_COLOR_MASK_A;
    }

    out.info = vgxm_make_blend_info(func, src, dst,
                                    SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO,
                                    out.color_mask);
    out.blend_hash = hash;
    return out;
}

static VgxmDepthFunc map_gs_depth_func(const VgsTest *t) {
    if (!t->zte) return VGXM_DEPTH_ALWAYS;
    switch (t->ztst) {
        case VGS_ZTST_NEVER:   return VGXM_DEPTH_NEVER;
        case VGS_ZTST_ALWAYS:  return VGXM_DEPTH_ALWAYS;
        case VGS_ZTST_GREATER: return VGXM_DEPTH_GREATER;
        case VGS_ZTST_GEQUAL:
        default:               return VGXM_DEPTH_GEQUAL;
    }
}

VgsResult vgs_backend_init(void) {
    memset(&s_rt, 0, sizeof(s_rt));
    s_rt.bank = vgxm_bank_load_mem(kVgsShaderBankGxb, sizeof(kVgsShaderBankGxb));
    if (!s_rt.bank) return VGS_ERR_SHADER;

    s_rt.vert_shader = vgxm_bank_get_shader(s_rt.bank, "vgs_v", VGXM_STAGE_VERTEX);
    if (!s_rt.vert_shader) {
        vgxm_bank_destroy(s_rt.bank);
        s_rt.bank = NULL;
        return VGS_ERR_SHADER;
    }
    s_rt.u_v_vp = vgxm_shader_uniform(s_rt.vert_shader, "u_vp");

    for (int i = 0; i < 6; ++i) {
        VgxmShader *fs = vgxm_bank_get_shader(s_rt.bank, kFragNames[i], VGXM_STAGE_FRAGMENT);
        if (!fs) {
            vgs_backend_shutdown();
            return VGS_ERR_SHADER;
        }
        s_rt.frag[i].shader       = fs;
        s_rt.frag[i].u_fog_col    = vgxm_shader_uniform(fs, "u_fog_col");
        s_rt.frag[i].u_gs_params  = vgxm_shader_uniform(fs, "u_gs_params");
        s_rt.frag[i].u_atest      = vgxm_shader_uniform(fs, "u_atest");
        s_rt.frag[i].u_clamp_mode = vgxm_shader_uniform(fs, "u_clamp_mode");
        s_rt.frag[i].u_clamp_rect = vgxm_shader_uniform(fs, "u_clamp_rect");
    }

    /* Build static CDRAM quad index buffer: (0,1,2, 2,1,3, 4,5,6, 6,5,7, ...) */
    uint32_t max_quads = g_vgs.desc.max_batch_verts / 4u;
    if (max_quads < 64u) max_quads = 64u;
    if (max_quads > 16383u) max_quads = 16383u; /* keep base+3 <= 65535 for u16 IBO */
    uint16_t *qidx = (uint16_t *)malloc((size_t)max_quads * 6u * sizeof(uint16_t));
    if (qidx) {
        for (uint32_t q = 0u; q < max_quads; ++q) {
            uint16_t b = (uint16_t)(q * 4u);
            qidx[q * 6u + 0u] = (uint16_t)(b + 0u);
            qidx[q * 6u + 1u] = (uint16_t)(b + 1u);
            qidx[q * 6u + 2u] = (uint16_t)(b + 2u);
            qidx[q * 6u + 3u] = (uint16_t)(b + 2u);
            qidx[q * 6u + 4u] = (uint16_t)(b + 1u);
            qidx[q * 6u + 5u] = (uint16_t)(b + 3u);
        }
        VgxmBufferDesc ibd = { (size_t)max_quads * 6u * sizeof(uint16_t), 4u, VGXM_MEM_CDRAM, qidx };
        s_rt.quad_ibo = vgxm_buffer_create(&ibd);
        if (!s_rt.quad_ibo) {
            ibd.domain = VGXM_MEM_LPDDR;
            s_rt.quad_ibo = vgxm_buffer_create(&ibd);
        }
        if (s_rt.quad_ibo) s_rt.quad_ibo_max_quads = max_quads;
        free(qidx);
    }

    s_rt.active_fbp = g_vgs.primary_fbp;
    return VGS_OK;
}

void vgs_backend_shutdown(void) {
    if (s_rt.pass_active) {
        vgxm_end_pass();
        s_rt.pass_active = false;
    }
    if (s_rt.quad_ibo) vgxm_buffer_destroy(s_rt.quad_ibo);
    for (uint32_t i = 0; i < VGS_MAX_PIPELINES; ++i) {
        if (s_rt.pipes[i].pipe) vgxm_pipeline_destroy(s_rt.pipes[i].pipe);
    }
    for (uint32_t i = 0; i < VGS_MAX_TEX_CACHE; ++i) {
        if (s_rt.tex_cache[i].tex) vgxm_texture_destroy(s_rt.tex_cache[i].tex);
    }
    for (uint32_t i = 0; i < VGS_MAX_TARGETS; ++i) {
        if (s_rt.targets[i].target) vgxm_target_destroy(s_rt.targets[i].target);
    }
    for (int i = 0; i < 6; ++i) {
        if (s_rt.frag[i].shader) vgxm_shader_destroy(s_rt.frag[i].shader);
    }
    if (s_rt.vert_shader) vgxm_shader_destroy(s_rt.vert_shader);
    if (s_rt.bank) vgxm_bank_destroy(s_rt.bank);
    free(s_rt.decode_scratch);
    memset(&s_rt, 0, sizeof(s_rt));
}

void vgs_backend_texflush(void) {
    /* Generation counter already incremented in vgs_texflush(); cache entries re-upload lazily */
}

static VgsTargetEntry *find_or_create_target(uint16_t fbp, const VgsFrame *frame) {
    for (uint32_t i = 0; i < g_vgs.desc.max_targets; ++i) {
        if (s_rt.targets[i].used && s_rt.targets[i].fbp == fbp) {
            s_rt.targets[i].last_used = ++s_rt.lru_clock;
            return &s_rt.targets[i];
        }
    }

    uint32_t log_w = (frame->fbw > 0u) ? ((uint32_t)frame->fbw * 64u) : g_vgs.desc.display_width;
    uint32_t log_h = g_vgs.desc.display_height;
    for (uint32_t i = 0; i < VGS_MAX_TARGETS; ++i) {
        if (g_vgs.target_hints[i].used && g_vgs.target_hints[i].fbp == fbp) {
            log_w = g_vgs.target_hints[i].width;
            log_h = g_vgs.target_hints[i].height;
            break;
        }
    }

    uint32_t tw = (uint32_t)((float)log_w * g_vgs.desc.offscreen_scale + 0.5f);
    uint32_t th = (uint32_t)((float)log_h * g_vgs.desc.offscreen_scale + 0.5f);
    if (tw < 64u) tw = 64u;
    if (th < 64u) th = 64u;
    if (tw > 960u) tw = 960u;
    if (th > 544u) th = 544u;
    tw = (tw + 15u) & ~15u;
    th = (th + 15u) & ~15u;

    int slot = -1;
    int lru_slot = 0;
    uint32_t oldest = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < g_vgs.desc.max_targets; ++i) {
        if (!s_rt.targets[i].used) { slot = (int)i; break; }
        if (s_rt.targets[i].target != s_rt.active_target && s_rt.targets[i].last_used < oldest) {
            oldest = s_rt.targets[i].last_used;
            lru_slot = (int)i;
        }
    }
    if (slot < 0) {
        slot = lru_slot;
        if (s_rt.targets[slot].target) vgxm_target_destroy(s_rt.targets[slot].target);
    }

    VgxmTargetDesc td;
    vgxm_target_desc_defaults(&td, tw, th);
    td.with_depth = true;
    td.scenes_per_frame = 4u;
    VgxmTarget *tgt = vgxm_target_create(&td);
    if (!tgt) {
        s_rt.targets[slot].used = false;
        s_rt.targets[slot].target = NULL;
        return NULL;
    }

    VgsTargetEntry *e = &s_rt.targets[slot];
    e->used               = true;
    e->fbp                = fbp;
    e->logical_w          = log_w;
    e->logical_h          = log_h;
    e->target_w           = tw;
    e->target_h           = th;
    e->last_cleared_frame = 0u;
    e->last_used          = ++s_rt.lru_clock;
    e->target             = tgt;
    return e;
}

static void ensure_pass_for_frame(const VgsFrame *frame) {
    uint16_t fbp = frame->fbp;
    if (s_rt.pass_active && s_rt.active_fbp == fbp) return;

    if (s_rt.pass_active) {
        vgxm_end_pass();
        s_rt.pass_active     = false;
        s_rt.last_bound_pipe = NULL;
        g_vgs.stats.target_switches++;
    }

    VgxmClear no_clear;
    memset(&no_clear, 0, sizeof(no_clear));

    if (fbp == g_vgs.primary_fbp) {
        if (vgxm_begin_pass(NULL, &no_clear) == VGXM_OK) {
            vgxm_get_render_resolution(&s_rt.active_w, &s_rt.active_h);
            s_rt.active_target    = NULL;
            s_rt.active_fbp       = fbp;
            s_rt.active_logical_w = g_vgs.desc.display_width;
            s_rt.active_logical_h = g_vgs.desc.display_height;
            s_rt.pass_active      = true;
            s_rt.last_bound_pipe  = NULL;
        }
    } else {
        VgsTargetEntry *te = find_or_create_target(fbp, frame);
        if (te) {
            VgxmClear pass_clear = no_clear;
            if (te->last_cleared_frame != s_rt.frame_id) {
                /* First time touching this offscreen FBP target this frame:
                 * clear color to transparent black and depth to 0.0 (PS2 reversed-Z far). */
                pass_clear.clear_color = true;
                pass_clear.clear_depth = true;
                pass_clear.depth       = 0.0f;
                te->last_cleared_frame = s_rt.frame_id;
            }
            if (vgxm_begin_pass(te->target, &pass_clear) == VGXM_OK) {
                s_rt.active_target    = te->target;
                s_rt.active_fbp       = fbp;
                s_rt.active_w         = te->target_w;
                s_rt.active_h         = te->target_h;
                s_rt.active_logical_w = te->logical_w;
                s_rt.active_logical_h = te->logical_h;
                s_rt.pass_active      = true;
                s_rt.last_bound_pipe  = NULL;
            }
        }
    }
}

VgsResult vgs_backend_begin_frame(bool clear_color, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                                  bool clear_depth, float depth_z) {
    s_rt.frame_id++;
    s_rt.in_frame        = true;
    s_rt.ring_base       = NULL;
    s_rt.ring_cap        = 0u;
    s_rt.ring_cursor     = 0u;
    s_rt.last_bound_pipe = NULL;
    g_vgs.batch_verts    = g_vgs.cpu_batch_verts;
    g_vgs.batch_cap      = g_vgs.desc.max_batch_verts;
    VgxmClear cl;
    memset(&cl, 0, sizeof(cl));
    cl.clear_color = clear_color;
    cl.r = (float)r / 255.0f;
    cl.g = (float)g / 255.0f;
    cl.b = (float)b / 255.0f;
    cl.a = (float)a / 255.0f;
    cl.clear_depth = clear_depth;
    cl.depth = depth_z;

    if (vgxm_begin_pass(NULL, &cl) != VGXM_OK) return VGS_ERR_GXM;
    vgxm_get_render_resolution(&s_rt.active_w, &s_rt.active_h);
    s_rt.active_target    = NULL;
    s_rt.active_fbp       = g_vgs.primary_fbp;
    s_rt.active_logical_w = g_vgs.desc.display_width;
    s_rt.active_logical_h = g_vgs.desc.display_height;
    s_rt.pass_active      = true;
    return VGS_OK;
}

VgsResult vgs_backend_end_frame(void) {
    if (s_rt.pass_active) {
        vgxm_end_pass();
        s_rt.pass_active = false;
    }
    s_rt.in_frame        = false;
    s_rt.ring_base       = NULL;
    s_rt.ring_cap        = 0u;
    s_rt.ring_cursor     = 0u;
    s_rt.last_bound_pipe = NULL;
    g_vgs.batch_verts    = g_vgs.cpu_batch_verts;
    g_vgs.batch_cap      = g_vgs.desc.max_batch_verts;
    return VGS_OK;
}

void vgs_backend_ensure_batch_space(uint32_t needed_verts) {
    if (g_vgs.batch_count + needed_verts > g_vgs.batch_cap) {
        vgs_flush();
    }
    if (g_vgs.active_cmdlist) {
        /* While capturing into a deferred command list, stage in CPU batch buffer so we
         * do not consume the main frame's transient vertex ring. */
        g_vgs.batch_verts = g_vgs.cpu_batch_verts;
        g_vgs.batch_cap   = g_vgs.desc.max_batch_verts;
        if (s_rt.quad_ibo_max_quads > 0u && g_vgs.batch_cap > s_rt.quad_ibo_max_quads * 4u) {
            g_vgs.batch_cap = s_rt.quad_ibo_max_quads * 4u;
        }
        return;
    }
    if (s_rt.in_frame && g_vgs.batch_count == 0u) {
        if (!s_rt.ring_base || s_rt.ring_cursor + needed_verts > s_rt.ring_cap) {
            uint32_t cap = g_vgs.desc.max_batch_verts;
            if (cap < needed_verts) cap = needed_verts;
            VgsGpuVertex *slice = (VgsGpuVertex *)vgxm_alloc_transient((size_t)cap * sizeof(VgsGpuVertex), 16u);
            if (slice) {
                s_rt.ring_base   = slice;
                s_rt.ring_cap    = cap;
                s_rt.ring_cursor = 0u;
            } else {
                s_rt.ring_base   = NULL;
                s_rt.ring_cap    = 0u;
                s_rt.ring_cursor = 0u;
            }
        }
        if (s_rt.ring_base) {
            uint32_t avail = s_rt.ring_cap - s_rt.ring_cursor;
            if (s_rt.quad_ibo_max_quads > 0u && avail > s_rt.quad_ibo_max_quads * 4u) {
                avail = s_rt.quad_ibo_max_quads * 4u;
            }
            g_vgs.batch_verts = s_rt.ring_base + s_rt.ring_cursor;
            g_vgs.batch_cap   = avail;
        } else {
            g_vgs.batch_verts = g_vgs.cpu_batch_verts;
            g_vgs.batch_cap   = g_vgs.desc.max_batch_verts;
        }
    }
}

static inline uint32_t hash_u32(uint32_t k) {
    k ^= k >> 16;
    k *= 0x7FEB352Du;
    k ^= k >> 15;
    return k;
}

static inline uint32_t hash_tex_key(uint64_t lo, uint64_t hi) {
    uint64_t h = lo ^ (hi * 0x9E3779B97F4A7C15ULL);
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDULL;
    h ^= h >> 33;
    return (uint32_t)h;
}

static void pipe_ht_rebuild(void) {
    memset(s_rt.pipe_ht, 0, sizeof(s_rt.pipe_ht));
    for (uint32_t i = 0; i < VGS_MAX_PIPELINES; ++i) {
        if (!s_rt.pipes[i].used) continue;
        uint32_t h = hash_u32(s_rt.pipes[i].key) & (VGS_PIPE_HT_SIZE - 1u);
        while (s_rt.pipe_ht[h] != 0u) h = (h + 1u) & (VGS_PIPE_HT_SIZE - 1u);
        s_rt.pipe_ht[h] = (uint8_t)(i + 1u);
    }
}

static void tex_ht_rebuild(void) {
    memset(s_rt.tex_ht, 0, sizeof(s_rt.tex_ht));
    for (uint32_t i = 0; i < g_vgs.desc.max_tex_cache; ++i) {
        if (!s_rt.tex_cache[i].used) continue;
        uint32_t h = hash_tex_key(s_rt.tex_cache[i].key_lo, s_rt.tex_cache[i].key_hi) & (VGS_TEX_HT_SIZE - 1u);
        while (s_rt.tex_ht[h] != 0u) h = (h + 1u) & (VGS_TEX_HT_SIZE - 1u);
        s_rt.tex_ht[h] = (uint8_t)(i + 1u);
    }
}

static VgxmPipeline *get_or_create_pipeline(VgsShaderTier tier, const VgsMappedBlend *mb) {
    uint32_t key = ((uint32_t)tier) |
                   ((uint32_t)mb->blend_hash << 4) |
                   ((uint32_t)mb->color_mask << 12) |
                   ((uint32_t)(mb->enabled ? 1u : 0u) << 16);

    if (s_rt.last_pipe && s_rt.last_pipe_key == key) {
        return s_rt.last_pipe;
    }

    uint32_t h = hash_u32(key) & (VGS_PIPE_HT_SIZE - 1u);
    while (s_rt.pipe_ht[h] != 0u) {
        uint32_t idx = (uint32_t)s_rt.pipe_ht[h] - 1u;
        if (s_rt.pipes[idx].used && s_rt.pipes[idx].key == key) {
            s_rt.pipes[idx].last_used = ++s_rt.lru_clock;
            s_rt.last_pipe_key = key;
            s_rt.last_pipe     = s_rt.pipes[idx].pipe;
            return s_rt.pipes[idx].pipe;
        }
        h = (h + 1u) & (VGS_PIPE_HT_SIZE - 1u);
    }

    int slot = -1;
    int lru_slot = 0;
    uint32_t oldest = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < VGS_MAX_PIPELINES; ++i) {
        if (!s_rt.pipes[i].used) { slot = (int)i; break; }
        if (s_rt.pipes[i].last_used < oldest) {
            oldest = s_rt.pipes[i].last_used;
            lru_slot = (int)i;
        }
    }

    VgxmPipelineDesc pd;
    vgxm_pipeline_desc_defaults(&pd);
    pd.vertex_shader   = s_rt.vert_shader;
    pd.fragment_shader = s_rt.frag[tier].shader;
    pd.cull            = VGXM_CULL_NONE;
    pd.depth_test      = true;
    pd.depth_write     = true;
    pd.depth_func      = VGXM_DEPTH_GEQUAL;
    pd.color_mask      = mb->color_mask;
    if (mb->color_mask == VGXM_COLOR_MASK_NONE) {
        pd.color_write_disable = true;
    }
    if (mb->enabled) {
        pd.blend        = VGXM_BLEND_CUSTOM;
        pd.custom_blend = mb->info;
    } else {
        pd.blend = VGXM_BLEND_NONE;
    }

    pd.stream_count = 1u;
    pd.streams[0].stride = (uint16_t)sizeof(VgsGpuVertex);
    pd.streams[0].index_source = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;

    pd.attrib_count = 4u;
    pd.attribs[0].semantic        = "a_pos";
    pd.attribs[0].stream_index    = 0u;
    pd.attribs[0].offset          = (uint16_t)offsetof(VgsGpuVertex, x);
    pd.attribs[0].format          = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    pd.attribs[0].component_count = 3u;

    pd.attribs[1].semantic        = "a_stq";
    pd.attribs[1].stream_index    = 0u;
    pd.attribs[1].offset          = (uint16_t)offsetof(VgsGpuVertex, s);
    pd.attribs[1].format          = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    pd.attribs[1].component_count = 3u;

    pd.attribs[2].semantic        = "a_color";
    pd.attribs[2].stream_index    = 0u;
    pd.attribs[2].offset          = (uint16_t)offsetof(VgsGpuVertex, r);
    pd.attribs[2].format          = SCE_GXM_ATTRIBUTE_FORMAT_U8N;
    pd.attribs[2].component_count = 4u;

    pd.attribs[3].semantic        = "a_fog";
    pd.attribs[3].stream_index    = 0u;
    pd.attribs[3].offset          = (uint16_t)offsetof(VgsGpuVertex, fog);
    pd.attribs[3].format          = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    pd.attribs[3].component_count = 1u;

    VgxmPipeline *pipe = vgxm_pipeline_create(&pd);
    if (!pipe) return NULL;

    bool evicted = (slot < 0);
    if (evicted) {
        slot = lru_slot;
        if (s_rt.pipes[slot].pipe) {
            if (s_rt.last_pipe == s_rt.pipes[slot].pipe) s_rt.last_pipe = NULL;
            vgxm_pipeline_destroy(s_rt.pipes[slot].pipe);
        }
    }

    s_rt.pipes[slot].used      = true;
    s_rt.pipes[slot].key       = key;
    s_rt.pipes[slot].last_used = ++s_rt.lru_clock;
    s_rt.pipes[slot].pipe      = pipe;
    if (evicted) {
        pipe_ht_rebuild();
    } else {
        s_rt.pipe_ht[h] = (uint8_t)(slot + 1u);
    }
    s_rt.last_pipe_key = key;
    s_rt.last_pipe     = pipe;
    g_vgs.stats.pipeline_creates++;
    return pipe;
}

static const VgxmTexture *resolve_gs_texture(const VgsContextState *c) {
    /* Zero-readback RTT fast path: if TBP0 matches a tracked offscreen FBP page (tbp0 == fbp * 32) */
    uint16_t page = (uint16_t)(c->tex0.tbp0 >> 5);
    if ((c->tex0.tbp0 & 31u) == 0u && page != g_vgs.primary_fbp) {
        for (uint32_t i = 0; i < g_vgs.desc.max_targets; ++i) {
            if (s_rt.targets[i].used && s_rt.targets[i].fbp == page &&
                s_rt.targets[i].target != s_rt.active_target) {
                s_rt.targets[i].last_used = ++s_rt.lru_clock;
                g_vgs.stats.rtt_tex_binds++;
                return vgxm_target_texture(s_rt.targets[i].target);
            }
        }
    }

    uint64_t key_lo = ((uint64_t)c->tex0.tbp0) |
                      ((uint64_t)c->tex0.tbw << 14) |
                      ((uint64_t)c->tex0.psm << 20) |
                      ((uint64_t)c->tex0.tw << 26) |
                      ((uint64_t)c->tex0.th << 30) |
                      ((uint64_t)c->tex0.cbp << 34) |
                      ((uint64_t)c->tex0.cpsm << 48) |
                      ((uint64_t)c->tex0.csm << 54) |
                      ((uint64_t)c->tex0.csa << 55);
    uint64_t key_hi = ((uint64_t)g_vgs.texa.ta0) |
                      ((uint64_t)g_vgs.texa.ta1 << 8) |
                      ((uint64_t)(g_vgs.texa.aem ? 1u : 0u) << 16);

    s_rt.lru_clock++;
    int match_slot = -1;
    uint32_t th = hash_tex_key(key_lo, key_hi) & (VGS_TEX_HT_SIZE - 1u);
    while (s_rt.tex_ht[th] != 0u) {
        uint32_t idx = (uint32_t)s_rt.tex_ht[th] - 1u;
        VgsTexEntry *e = &s_rt.tex_cache[idx];
        if (e->used && e->key_lo == key_lo && e->key_hi == key_hi) {
            match_slot = (int)idx;
            break;
        }
        th = (th + 1u) & (VGS_TEX_HT_SIZE - 1u);
    }

    VgxmFilter min_f = (c->tex1.mmin == 0u || c->tex1.mmin == 2u || c->tex1.mmin == 4u)
                       ? VGXM_FILTER_NEAREST : VGXM_FILTER_LINEAR;
    VgxmFilter mag_f = c->tex1.mmag ? VGXM_FILTER_LINEAR : VGXM_FILTER_NEAREST;
    VgxmWrap wrap_u  = (c->clamp.wms == VGS_CLAMP_CLAMP) ? VGXM_WRAP_CLAMP : VGXM_WRAP_REPEAT;
    VgxmWrap wrap_v  = (c->clamp.wmt == VGS_CLAMP_CLAMP) ? VGXM_WRAP_CLAMP : VGXM_WRAP_REPEAT;

    /* Per-page VRAM + CLUT dirty signature: only misses when this texture's actual pages changed */
    uint64_t cur_page_sig = vgs_vram_tex_page_sig(&c->tex0);
    if (match_slot >= 0 && s_rt.tex_cache[match_slot].page_sig == cur_page_sig) {
        VgsTexEntry *e = &s_rt.tex_cache[match_slot];
        e->last_used  = s_rt.lru_clock;
        e->last_frame = s_rt.frame_id;
        vgxm_texture_set_sampler(e->tex, min_f, mag_f, wrap_u, wrap_v);
        g_vgs.stats.tex_cache_hits++;
        return e->tex;
    }

    g_vgs.stats.tex_cache_misses++;
    uint32_t w = 1u << (c->tex0.tw > 10u ? 10u : c->tex0.tw);
    uint32_t h = 1u << (c->tex0.th > 10u ? 10u : c->tex0.th);
    uint32_t pixels = w * h;
    if (pixels > s_rt.decode_scratch_pixels) {
        uint32_t *nb = (uint32_t *)realloc(s_rt.decode_scratch, (size_t)pixels * sizeof(uint32_t));
        if (!nb) return NULL;
        s_rt.decode_scratch = nb;
        s_rt.decode_scratch_pixels = pixels;
    }

    const bool is_p8 = (c->tex0.psm == VGS_PSM_T8 || c->tex0.psm == VGS_PSM_T8H);
    const bool is_p4 = (c->tex0.psm == VGS_PSM_T4 || c->tex0.psm == VGS_PSM_T4HL || c->tex0.psm == VGS_PSM_T4HH);
    VgxmTextureFormat want_fmt = VGXM_TEX_RGBA8;
    const void *upload_data = s_rt.decode_scratch;
    size_t upload_bytes = (size_t)pixels * 4u;
    uint32_t clut[256];
    const uint32_t *pal_ptr = NULL;

    if (is_p8 && w >= 8u && h >= 8u) {
        vgs_vram_decode_clut(g_vgs.vram, &c->tex0, &g_vgs.texa, clut);
        if (vgs_vram_decode_p8(g_vgs.vram, &c->tex0, (uint8_t *)s_rt.decode_scratch) != VGS_OK) {
            return NULL;
        }
        want_fmt     = VGXM_TEX_P8_RGBA;
        upload_bytes = (size_t)pixels;
        pal_ptr      = clut;
    } else if (is_p4 && w >= 8u && h >= 8u) {
        vgs_vram_decode_clut(g_vgs.vram, &c->tex0, &g_vgs.texa, clut);
        if (vgs_vram_decode_p4(g_vgs.vram, &c->tex0, (uint8_t *)s_rt.decode_scratch) != VGS_OK) {
            return NULL;
        }
        want_fmt     = VGXM_TEX_P4_RGBA;
        upload_bytes = (((size_t)w + 1u) / 2u) * (size_t)h;
        pal_ptr      = clut;
    } else {
        if (vgs_vram_decode_rgba8(g_vgs.vram, &c->tex0, &g_vgs.texa, s_rt.decode_scratch) != VGS_OK) {
            return NULL;
        }
    }

    int slot = match_slot;
    bool evicted = false;
    if (slot < 0) {
        int lru_slot = 0;
        uint32_t oldest = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < g_vgs.desc.max_tex_cache; ++i) {
            VgsTexEntry *cand = &s_rt.tex_cache[i];
            if (!cand->used) {
                slot = (int)i;
                break;
            }
            if (cand->last_used < oldest) {
                oldest = cand->last_used;
                lru_slot = (int)i;
            }
        }
        if (slot < 0) {
            slot = lru_slot;
            evicted = true;
        }
    }

    VgsTexEntry *e = &s_rt.tex_cache[slot];
    /* CRITICAL TBDR safety: never overwrite texels or palette in-place on a texture
     * referenced in the current or recent 3 in-flight frames (triple-buffered SGX543 TBDR).
     * Destroy into VitaGXM's deferred ring and allocate a fresh texture instead. */
    bool in_flight = e->used && e->tex && ((s_rt.frame_id - e->last_frame) < 4u);
    if (e->used && e->tex && !in_flight && e->w == w && e->h == h && e->fmt == want_fmt) {
        vgxm_texture_update(e->tex, 0u, upload_data, upload_bytes);
        if (pal_ptr) {
            vgxm_texture_set_palette(e->tex, pal_ptr);
        }
    } else {
        if (e->tex) vgxm_texture_destroy(e->tex);
        VgxmTextureDesc td;
        memset(&td, 0, sizeof(td));
        td.width         = w;
        td.height        = h;
        td.mip_levels    = 1u;
        td.format        = want_fmt;
        td.domain        = g_vgs.desc.use_lpddr_textures ? VGXM_MEM_LPDDR : VGXM_MEM_CDRAM;
        td.swizzled      = (w >= 8u && h >= 8u) || (pal_ptr != NULL);
        td.min_filter    = min_f;
        td.mag_filter    = mag_f;
        td.wrap_u        = wrap_u;
        td.wrap_v        = wrap_v;
        td.palette_rgba  = pal_ptr;
        td.initial_data  = upload_data;
        td.initial_bytes = upload_bytes;
        e->tex = vgxm_texture_create(&td);
        if (!e->tex) {
            e->used = false;
            tex_ht_rebuild();
            return NULL;
        }
        e->w   = w;
        e->h   = h;
        e->fmt = want_fmt;
    }

    vgxm_texture_set_sampler(e->tex, min_f, mag_f, wrap_u, wrap_v);
    e->used       = true;
    e->key_lo     = key_lo;
    e->key_hi     = key_hi;
    e->page_sig   = cur_page_sig;
    e->last_used  = s_rt.lru_clock;
    e->last_frame = s_rt.frame_id;
    if (evicted) {
        tex_ht_rebuild();
    } else if (match_slot < 0) {
        s_rt.tex_ht[th] = (uint8_t)(slot + 1u);
    }
    return e->tex;
}

static bool submit_draw_pass_target(VgxmDeferredCtx *dctx,
                                    uint32_t target_w, uint32_t target_h,
                                    uint32_t logical_w, uint32_t logical_h,
                                    VgsShaderTier tier, const VgsContextState *c, const VgsPrim *p,
                                    const VgsMappedBlend *mb, const VgxmTexture *tex,
                                    const void *gpu_verts, uint32_t vert_count, bool is_quads,
                                    bool depth_test, bool depth_write, VgxmDepthFunc depth_func,
                                    VgsAlphaTest atst_override) {
    VgxmPipeline *pipe = get_or_create_pipeline(tier, mb);
    if (!pipe || target_w == 0u || target_h == 0u || logical_w == 0u || logical_h == 0u) return false;

    /* Map GS scissor rectangle from logical PS2 display space to active Vita target space */
    float sx = (float)target_w / (float)logical_w;
    float sy = (float)target_h / (float)logical_h;
    uint32_t sc_x0 = (uint32_t)((float)c->scissor.x0 * sx);
    uint32_t sc_y0 = (uint32_t)((float)c->scissor.y0 * sy);
    uint32_t sc_x1 = (uint32_t)((float)(c->scissor.x1 + 1u) * sx + 0.5f);
    uint32_t sc_y1 = (uint32_t)((float)(c->scissor.y1 + 1u) * sy + 0.5f);
    if (sc_x0 > target_w) sc_x0 = target_w;
    if (sc_y0 > target_h) sc_y0 = target_h;
    if (sc_x1 > target_w) sc_x1 = target_w;
    if (sc_y1 > target_h) sc_y1 = target_h;
    uint32_t sc_w = (sc_x1 > sc_x0) ? (sc_x1 - sc_x0) : 0u;
    uint32_t sc_h = (sc_y1 > sc_y0) ? (sc_y1 - sc_y0) : 0u;
    if (sc_w == 0u || sc_h == 0u) return false;

    if (dctx) {
        vgxm_dctx_bind_pipeline(dctx, pipe);
        vgxm_dctx_set_depth_state(dctx, depth_test, depth_write, depth_func);
        vgxm_dctx_set_viewport(dctx, 0.0f, 0.0f, (float)target_w, (float)target_h, 0.0f, 1.0f);
        vgxm_dctx_set_scissor(dctx, sc_x0, sc_y0, sc_w, sc_h);

        void *vub = vgxm_dctx_reserve_vertex_uniforms(dctx);
        if (vub) {
            float vp[4] = {
                2.0f / (float)logical_w,
                2.0f / (float)logical_h,
                0.0f,
                0.0f
            };
            vgxm_uniform_write_fast(vub, s_rt.u_v_vp, vp, 4u);
        }
    } else {
        bool pipe_changed = (pipe != s_rt.last_bound_pipe);
        if (pipe_changed) {
            vgxm_bind_pipeline(pipe);
        }
        vgxm_set_depth_state(depth_test, depth_write, depth_func);
        vgxm_set_viewport(0.0f, 0.0f, (float)target_w, (float)target_h, 0.0f, 1.0f);
        vgxm_set_scissor(sc_x0, sc_y0, sc_w, sc_h);

        /* Dirty-tracked vertex uniform u_v_vp upload (skipped when pipeline & logical target unchanged) */
        if (pipe_changed ||
            s_rt.last_vp_log_w != logical_w ||
            s_rt.last_vp_log_h != logical_h) {
            void *vub = vgxm_reserve_vertex_uniforms();
            if (vub) {
                float vp[4] = {
                    2.0f / (float)logical_w,
                    2.0f / (float)logical_h,
                    0.0f,
                    0.0f
                };
                vgxm_uniform_write_fast(vub, s_rt.u_v_vp, vp, 4u);
                s_rt.last_vp_log_w = logical_w;
                s_rt.last_vp_log_h = logical_h;
            }
        }
        s_rt.last_bound_pipe = pipe;
    }

    /* Fragment uniforms */
    const VgsShaderProg *fp = &s_rt.frag[tier];
    void *fub = dctx ? vgxm_dctx_reserve_fragment_uniforms(dctx) : vgxm_reserve_fragment_uniforms();
    if (fub) {
        float fog_col[4] = {
            (float)g_vgs.fog_r * (1.0f / 255.0f),
            (float)g_vgs.fog_g * (1.0f / 255.0f),
            (float)g_vgs.fog_b * (1.0f / 255.0f),
            p->fge ? 1.0f : 0.0f
        };
        float alpha_scale = mb->scale_src_alpha ? 2.0f : 1.0f;
        float fix_alpha   = mb->use_fix_alpha ? ((float)c->alpha.fix * (1.0f / 128.0f)) : -1.0f;
        if (fix_alpha > 1.0f) fix_alpha = 1.0f;
        float gs_params[4] = {
            (float)c->tex0.tfx,
            (float)c->tex0.tcc,
            alpha_scale,
            fix_alpha
        };
        vgxm_uniform_write_fast(fub, fp->u_fog_col, fog_col, 4u);
        vgxm_uniform_write_fast(fub, fp->u_gs_params, gs_params, 4u);

        if (fp->u_atest.param) {
            float atest[4] = {
                (float)atst_override,
                (float)c->test.aref * (1.0f / 255.0f),
                0.0f,
                0.0f
            };
            vgxm_uniform_write_fast(fub, fp->u_atest, atest, 4u);
        }
        if (fp->u_clamp_mode.param) {
            float cm[4] = {
                (float)c->clamp.wms,
                (float)c->clamp.wmt,
                (float)(1u << c->tex0.tw),
                (float)(1u << c->tex0.th)
            };
            float cr[4] = {
                (float)c->clamp.minu,
                (float)c->clamp.maxu,
                (float)c->clamp.minv,
                (float)c->clamp.maxv
            };
            vgxm_uniform_write_fast(fub, fp->u_clamp_mode, cm, 4u);
            vgxm_uniform_write_fast(fub, fp->u_clamp_rect, cr, 4u);
        }
    }

    if (dctx) {
        if (tex) vgxm_dctx_bind_texture(dctx, 0u, tex);
        vgxm_dctx_bind_vertex_stream(dctx, 0u, gpu_verts);
        if (is_quads && s_rt.quad_ibo && (vert_count / 4u) <= s_rt.quad_ibo_max_quads) {
            vgxm_dctx_draw_indexed(dctx, VGXM_PRIM_TRIANGLES, VGXM_INDEX_U16,
                                   vgxm_buffer_ptr(s_rt.quad_ibo), (vert_count / 4u) * 6u);
        } else {
            vgxm_dctx_draw(dctx, VGXM_PRIM_TRIANGLES, 0u, vert_count);
        }
    } else {
        if (tex) vgxm_bind_texture(0u, tex);
        vgxm_bind_vertex_stream(0u, gpu_verts);
        if (is_quads && s_rt.quad_ibo && (vert_count / 4u) <= s_rt.quad_ibo_max_quads) {
            vgxm_draw_indexed(VGXM_PRIM_TRIANGLES, VGXM_INDEX_U16,
                              vgxm_buffer_ptr(s_rt.quad_ibo), (vert_count / 4u) * 6u);
        } else {
            vgxm_draw(VGXM_PRIM_TRIANGLES, 0u, vert_count);
        }
        g_vgs.stats.draw_calls++;
    }
    return true;
}

static void submit_draw_pass(VgsShaderTier tier, const VgsContextState *c, const VgsPrim *p,
                             const VgsMappedBlend *mb, const VgxmTexture *tex,
                             const void *gpu_verts, uint32_t vert_count, bool is_quads,
                             bool depth_test, bool depth_write, VgxmDepthFunc depth_func,
                             VgsAlphaTest atst_override) {
    (void)submit_draw_pass_target(NULL, s_rt.active_w, s_rt.active_h,
                                  s_rt.active_logical_w, s_rt.active_logical_h,
                                  tier, c, p, mb, tex, gpu_verts, vert_count, is_quads,
                                  depth_test, depth_write, depth_func, atst_override);
}

static void resolve_deferred_target_dims(const VgsFrame *frame,
                                         uint32_t *out_tw, uint32_t *out_th,
                                         uint32_t *out_lw, uint32_t *out_lh) {
    if (s_rt.pass_active && s_rt.active_fbp == frame->fbp && s_rt.active_w > 0u && s_rt.active_h > 0u) {
        *out_tw = s_rt.active_w;
        *out_th = s_rt.active_h;
        *out_lw = s_rt.active_logical_w;
        *out_lh = s_rt.active_logical_h;
        return;
    }
    if (frame->fbp == g_vgs.primary_fbp) {
        vgxm_get_render_resolution(out_tw, out_th);
        *out_lw = g_vgs.desc.display_width;
        *out_lh = g_vgs.desc.display_height;
        return;
    }
    uint32_t log_w = (frame->fbw > 0u) ? ((uint32_t)frame->fbw * 64u) : g_vgs.desc.display_width;
    uint32_t log_h = g_vgs.desc.display_height;
    for (uint32_t i = 0; i < VGS_MAX_TARGETS; ++i) {
        if (g_vgs.target_hints[i].used && g_vgs.target_hints[i].fbp == frame->fbp) {
            log_w = g_vgs.target_hints[i].width;
            log_h = g_vgs.target_hints[i].height;
            break;
        }
    }
    uint32_t tw = (uint32_t)((float)log_w * g_vgs.desc.offscreen_scale + 0.5f);
    uint32_t th = (uint32_t)((float)log_h * g_vgs.desc.offscreen_scale + 0.5f);
    if (tw < 64u) tw = 64u;
    if (th < 64u) th = 64u;
    if (tw > 960u) tw = 960u;
    if (th > 544u) th = 544u;
    tw = (tw + 15u) & ~15u;
    th = (th + 15u) & ~15u;
    *out_tw = tw;
    *out_th = th;
    *out_lw = log_w;
    *out_lh = log_h;
}

static VgsAlphaTest invert_atst(VgsAlphaTest a) {
    switch (a) {
        case VGS_ATST_NEVER:    return VGS_ATST_ALWAYS;
        case VGS_ATST_ALWAYS:   return VGS_ATST_NEVER;
        case VGS_ATST_LESS:     return VGS_ATST_GEQUAL;
        case VGS_ATST_LEQUAL:   return VGS_ATST_GREATER;
        case VGS_ATST_EQUAL:    return VGS_ATST_NOTEQUAL;
        case VGS_ATST_GEQUAL:   return VGS_ATST_LESS;
        case VGS_ATST_GREATER:  return VGS_ATST_LEQUAL;
        case VGS_ATST_NOTEQUAL: return VGS_ATST_EQUAL;
        default:                return VGS_ATST_ALWAYS;
    }
}

uint32_t vgs_backend_record_batch(VgxmDeferredCtx *dctx, const VgsGpuVertex *verts,
                                  uint32_t vert_count, bool is_quads, bool *out_is_atest) {
    if (!dctx || !verts || vert_count == 0u) return 0u;
    const VgsPrim *p = vgs_effective_prim();
    const VgsContextState *c = &g_vgs.ctx[p->ctxt & 1u];

    size_t bytes = (size_t)vert_count * sizeof(VgsGpuVertex);
    void *gpu_verts = vgxm_dctx_alloc_transient(dctx, bytes, 16u);
    if (!gpu_verts) return 0u;
    memcpy(gpu_verts, verts, bytes);

    const VgxmTexture *tex = NULL;
    if (p->tme) {
        tex = resolve_gs_texture(c);
        if (!tex) return 0u;
    }

    uint32_t target_w = 0u, target_h = 0u, logical_w = 0u, logical_h = 0u;
    resolve_deferred_target_dims(&c->frame, &target_w, &target_h, &logical_w, &logical_h);

    VgsShaderTier tier = vgs_select_shader_tier();
    VgsMappedBlend mb = map_gs_blend(p->abe, &c->alpha, c->frame.fbmsk);
    bool depth_test = c->test.zte;
    bool depth_write = !c->zbuf.zmsk;
    VgxmDepthFunc depth_func = map_gs_depth_func(&c->test);

    if (out_is_atest) {
        *out_is_atest = (tier == VGS_SHADER_UNTEX_ATEST ||
                         tier == VGS_SHADER_MOD_ATEST ||
                         tier == VGS_SHADER_FULL_ATEST);
    }

    uint32_t emitted = 0u;
    if (!c->test.ate || c->test.atst == VGS_ATST_ALWAYS || c->test.afail == VGS_AFAIL_KEEP) {
        if (submit_draw_pass_target(dctx, target_w, target_h, logical_w, logical_h,
                                    tier, c, p, &mb, tex, gpu_verts, vert_count, is_quads,
                                    depth_test, depth_write, depth_func, c->test.atst)) {
            emitted = 1u;
        }
        return emitted;
    }

    /* Two-pass fallback for PS2 AFAIL = FB_ONLY / ZB_ONLY / RGB_ONLY */
    if (submit_draw_pass_target(dctx, target_w, target_h, logical_w, logical_h,
                                tier, c, p, &mb, tex, gpu_verts, vert_count, is_quads,
                                depth_test, depth_write, depth_func, c->test.atst)) {
        emitted++;
    }

    VgsAlphaTest inv = invert_atst(c->test.atst);
    VgsMappedBlend mb2 = mb;
    bool dw2 = depth_write;
    if (c->test.afail == VGS_AFAIL_FB_ONLY) {
        dw2 = false;
    } else if (c->test.afail == VGS_AFAIL_RGB_ONLY) {
        dw2 = false;
        mb2.color_mask &= VGXM_COLOR_MASK_RGB;
    } else if (c->test.afail == VGS_AFAIL_ZB_ONLY) {
        mb2.color_mask = VGXM_COLOR_MASK_NONE;
    }
    if (submit_draw_pass_target(dctx, target_w, target_h, logical_w, logical_h,
                                tier, c, p, &mb2, tex, gpu_verts, vert_count, is_quads,
                                depth_test, dw2, depth_func, inv)) {
        emitted++;
    }
    return emitted;
}

VgsResult vgs_backend_execute_cmdlist(const VgxmCmdList *gxm_cl) {
    if (!gxm_cl || !s_rt.in_frame) return VGS_ERR_INVALID_ARG;
    const VgsPrim *p = vgs_effective_prim();
    const VgsContextState *c = &g_vgs.ctx[p->ctxt & 1u];
    ensure_pass_for_frame(&c->frame);
    if (!s_rt.pass_active) return VGS_ERR_GXM;

    VgxmResult res = vgxm_cmdlist_execute(gxm_cl);
    /* Synchronize both VitaGXM and VitaGS state shadow caches after deferred replay */
    vgxm_flush_state_cache();
    s_rt.last_bound_pipe = NULL;
    s_rt.last_vp_log_w   = 0u;
    s_rt.last_vp_log_h   = 0u;
    return (res == VGXM_OK) ? VGS_OK : VGS_ERR_GXM;
}

void vgs_backend_flush_batch(const VgsGpuVertex *verts, uint32_t vert_count, bool is_quads) {
    if (!verts || vert_count == 0u) return;
    if (g_vgs.active_cmdlist) {
        vgs_cmdlist_record_from_flush(g_vgs.active_cmdlist, verts, vert_count, is_quads);
        return;
    }
    const VgsPrim *p = vgs_effective_prim();
    const VgsContextState *c = &g_vgs.ctx[p->ctxt & 1u];

    /* Zero double-copy: when verts were emitted directly into our transient ring slice,
     * consume the slice in-place without memcpy; only copy if flushed from CPU fallback. */
    const void *gpu_verts = NULL;
    if (s_rt.ring_base &&
        verts >= s_rt.ring_base &&
        verts < s_rt.ring_base + s_rt.ring_cap) {
        gpu_verts = verts;
        s_rt.ring_cursor += vert_count;
    } else {
        size_t bytes = (size_t)vert_count * sizeof(VgsGpuVertex);
        void *tv = vgxm_alloc_transient(bytes, 16u);
        if (!tv) return;
        memcpy(tv, verts, bytes);
        gpu_verts = tv;
    }

    ensure_pass_for_frame(&c->frame);
    if (!s_rt.pass_active) return;

    const VgxmTexture *tex = NULL;
    if (p->tme) {
        tex = resolve_gs_texture(c);
        if (!tex) return;
    }

    VgsShaderTier tier = vgs_select_shader_tier();
    VgsMappedBlend mb = map_gs_blend(p->abe, &c->alpha, c->frame.fbmsk);
    bool depth_test = c->test.zte;
    bool depth_write = !c->zbuf.zmsk;
    VgxmDepthFunc depth_func = map_gs_depth_func(&c->test);

    if (tier == VGS_SHADER_UNTEX_ATEST || tier == VGS_SHADER_MOD_ATEST || tier == VGS_SHADER_FULL_ATEST) {
        g_vgs.stats.alphatest_draws++;
    } else {
        g_vgs.stats.opaque_draws++;
    }

    /* Standard single-pass path (AFAIL == KEEP or ATE disabled) */
    if (!c->test.ate || c->test.atst == VGS_ATST_ALWAYS || c->test.afail == VGS_AFAIL_KEEP) {
        submit_draw_pass(tier, c, p, &mb, tex, gpu_verts, vert_count, is_quads,
                         depth_test, depth_write, depth_func, c->test.atst);
        return;
    }

    /* Two-pass fallback for PS2 AFAIL = FB_ONLY / ZB_ONLY / RGB_ONLY */
    /* Pass 1: pixels passing ATST write both color and depth normally */
    submit_draw_pass(tier, c, p, &mb, tex, gpu_verts, vert_count, is_quads,
                     depth_test, depth_write, depth_func, c->test.atst);

    /* Pass 2: pixels failing ATST perform the AFAIL partial write */
    VgsAlphaTest inv = invert_atst(c->test.atst);
    VgsMappedBlend mb2 = mb;
    bool dw2 = depth_write;
    if (c->test.afail == VGS_AFAIL_FB_ONLY) {
        dw2 = false;
    } else if (c->test.afail == VGS_AFAIL_RGB_ONLY) {
        dw2 = false;
        mb2.color_mask &= VGXM_COLOR_MASK_RGB;
    } else if (c->test.afail == VGS_AFAIL_ZB_ONLY) {
        mb2.color_mask = VGXM_COLOR_MASK_NONE;
    }
    submit_draw_pass(tier, c, p, &mb2, tex, gpu_verts, vert_count, is_quads,
                     depth_test, dw2, depth_func, inv);
}

#endif /* !VITAGS_HOST_ONLY */
