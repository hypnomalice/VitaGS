/* SPDX-License-Identifier: MIT */
#include "vgs_internal.h"
#include <string.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

/* =========================================================================
 * Primitive Assembly & Zero-Copy Direct-to-Transient Vertex Batching
 * ========================================================================= */

static inline void emit_gpu_vertex(const VgsVertLatch *v, const VgsVertLatch *flat_color_src) {
    VgsGpuVertex tmp __attribute__((aligned(16)));
    tmp.x   = v->x;
    tmp.y   = v->y;
    tmp.z   = v->z;
    tmp.s   = v->s;
    tmp.t   = v->t;
    tmp.q   = v->q;
    tmp.r   = flat_color_src->r;
    tmp.g   = flat_color_src->g;
    tmp.b   = flat_color_src->b;
    tmp.a   = flat_color_src->a;
    tmp.fog = v->fog;

    VgsGpuVertex *dst = &g_vgs.batch_verts[g_vgs.batch_count++];
#if defined(__ARM_NEON)
    const uint32_t *s32 = (const uint32_t *)&tmp;
    uint32_t       *d32 = (uint32_t *)dst;
    vst1q_u32(d32 + 0u, vld1q_u32(s32 + 0u));
    vst1q_u32(d32 + 4u, vld1q_u32(s32 + 4u));
#else
    *dst = tmp;
#endif
    g_vgs.stats.vertices_submitted++;
}

static void emit_triangle(const VgsVertLatch *v0, const VgsVertLatch *v1, const VgsVertLatch *v2, bool iip) {
    if (g_vgs.batch_count > 0u && g_vgs.batch_is_quads) {
        vgs_flush();
    }
    vgs_backend_ensure_batch_space(3u);
    g_vgs.batch_is_quads = false;
    /* PS2 flat shading (IIP == 0) uses the provoking (last) vertex's RGBA */
    const VgsVertLatch *c0 = iip ? v0 : v2;
    const VgsVertLatch *c1 = iip ? v1 : v2;
    const VgsVertLatch *c2 = v2;
    emit_gpu_vertex(v0, c0);
    emit_gpu_vertex(v1, c1);
    emit_gpu_vertex(v2, c2);
    g_vgs.stats.primitives_submitted++;
}

static void emit_sprite(const VgsVertLatch *v0, const VgsVertLatch *v1) {
    if (g_vgs.batch_count > 0u && !g_vgs.batch_is_quads) {
        vgs_flush();
    }
    vgs_backend_ensure_batch_space(4u);
    g_vgs.batch_is_quads = true;

    /* PS2 SPRITE uses v0=(x0,y0,s0,t0), v1=(x1,y1,s1,t1,z,rgba,fog) -> 4-vert indexed quad */
    VgsVertLatch tl = *v0;
    VgsVertLatch tr = *v1;
    VgsVertLatch bl = *v1;
    VgsVertLatch br = *v1;

    /* Resolve STQ perspective divide when FST==0 and q!=1.0 so sprite corners keep true UVs */
    float s0 = v0->s, t0 = v0->t;
    float s1 = v1->s, t1 = v1->t;
    if (v0->q != 1.0f && v0->q != 0.0f) {
        float inv_q0 = 1.0f / v0->q;
        s0 *= inv_q0;
        t0 *= inv_q0;
    }
    if (v1->q != 1.0f && v1->q != 0.0f) {
        float inv_q1 = 1.0f / v1->q;
        s1 *= inv_q1;
        t1 *= inv_q1;
    }

    /* Depth, color, and fog of a PS2 SPRITE always come from the second (provoking) vertex */
    tl.z = v1->z; tl.r = v1->r; tl.g = v1->g; tl.b = v1->b; tl.a = v1->a; tl.fog = v1->fog;
    tl.s = s0; tl.t = t0; tl.q = 1.0f;
    tr.x = v1->x; tr.y = v0->y; tr.s = s1; tr.t = t0; tr.q = 1.0f;
    bl.x = v0->x; bl.y = v1->y; bl.s = s0; bl.t = t1; bl.q = 1.0f;
    br.s = s1; br.t = t1; br.q = 1.0f;

    /* Static quad IBO triangulates [0,1,2, 2,1,3] = (tl,tr,bl), (bl,tr,br) -> 33% less vertex data */
    emit_gpu_vertex(&tl, &br);
    emit_gpu_vertex(&tr, &br);
    emit_gpu_vertex(&bl, &br);
    emit_gpu_vertex(&br, &br);
    g_vgs.stats.primitives_submitted++;
}

static void emit_line_as_quad(const VgsVertLatch *v0, const VgsVertLatch *v1, bool iip) {
    /* Expand 1-pixel GS line to 4-vert indexed thin quad */
    float dx = v1->x - v0->x;
    float dy = v1->y - v0->y;
    float nx = 0.0f, ny = 0.5f;
    float len2 = dx * dx + dy * dy;
    if (len2 > 1e-6f) {
        float ax = dx < 0.0f ? -dx : dx;
        float ay = dy < 0.0f ? -dy : dy;
        float inv = 0.5f / (ax > ay ? ax : ay);
        nx = -dy * inv;
        ny =  dx * inv;
    }
    VgsVertLatch a = *v0, b = *v0, c = *v1, d = *v1;
    a.x -= nx; a.y -= ny;
    b.x += nx; b.y += ny;
    c.x -= nx; c.y -= ny;
    d.x += nx; d.y += ny;
    const VgsVertLatch *c0 = iip ? v0 : v1;
    if (g_vgs.batch_count > 0u && !g_vgs.batch_is_quads) vgs_flush();
    vgs_backend_ensure_batch_space(4u);
    g_vgs.batch_is_quads = true;
    /* [0]=a, [1]=c, [2]=b, [3]=d -> IBO [0,1,2, 2,1,3] = (a,c,b), (b,c,d) */
    emit_gpu_vertex(&a, c0);
    emit_gpu_vertex(&c, v1);
    emit_gpu_vertex(&b, c0);
    emit_gpu_vertex(&d, v1);
    g_vgs.stats.primitives_submitted++;
}

static void emit_point_as_quad(const VgsVertLatch *v) {
    VgsVertLatch tl = *v, tr = *v, bl = *v, br = *v;
    tl.x -= 0.5f; tl.y -= 0.5f;
    tr.x += 0.5f; tr.y -= 0.5f;
    bl.x -= 0.5f; bl.y += 0.5f;
    br.x += 0.5f; br.y += 0.5f;
    if (g_vgs.batch_count > 0u && !g_vgs.batch_is_quads) vgs_flush();
    vgs_backend_ensure_batch_space(4u);
    g_vgs.batch_is_quads = true;
    emit_gpu_vertex(&tl, v);
    emit_gpu_vertex(&tr, v);
    emit_gpu_vertex(&bl, v);
    emit_gpu_vertex(&br, v);
    g_vgs.stats.primitives_submitted++;
}

void vgs_kick_vertex_internal(uint16_t x_12_4, uint16_t y_12_4,
                              uint32_t z_raw, bool has_fog,
                              uint8_t fog, bool adc) {
    if (!g_vgs.initialized) return;
    const VgsPrim *p = vgs_effective_prim();
    const VgsContextState *c = &g_vgs.ctx[p->ctxt & 1u];

    if (has_fog) {
        g_vgs.cur_fog = fog;
    }

    VgsVertLatch v;
    v.x = (float)((int32_t)x_12_4 - (int32_t)c->xyoffset.ofx) * (1.0f / 16.0f);
    v.y = (float)((int32_t)y_12_4 - (int32_t)c->xyoffset.ofy) * (1.0f / 16.0f);
    v.z = (float)(z_raw & c->z_mask) * c->inv_z_max;

    if (p->fst) {
        /* UV mode: 10.4 fixed-point texel coordinates -> normalized [0..1] using cached reciprocals */
        v.s = ((float)g_vgs.cur_u * (1.0f / 16.0f)) * c->inv_tex_w;
        v.t = ((float)g_vgs.cur_v * (1.0f / 16.0f)) * c->inv_tex_h;
        v.q = 1.0f;
    } else {
        /* STQ mode: perspective-correct coordinates */
        v.s = g_vgs.cur_s;
        v.t = g_vgs.cur_t;
        v.q = g_vgs.cur_q;
    }

    v.r   = g_vgs.cur_r;
    v.g   = g_vgs.cur_g;
    v.b   = g_vgs.cur_b;
    v.a   = g_vgs.cur_a;
    v.fog = (float)g_vgs.cur_fog * (1.0f / 255.0f);

    switch (p->prim) {
        case VGS_PRIM_POINT:
            if (!adc) emit_point_as_quad(&v);
            break;

        case VGS_PRIM_LINE:
            if (g_vgs.vqueue_count == 0u) {
                g_vgs.vqueue[0] = v;
                g_vgs.vqueue_count = 1u;
            } else {
                if (!adc) emit_line_as_quad(&g_vgs.vqueue[0], &v, p->iip);
                g_vgs.vqueue_count = 0u;
            }
            break;

        case VGS_PRIM_LINESTRIP:
            if (g_vgs.vqueue_count > 0u && !adc) {
                emit_line_as_quad(&g_vgs.vqueue[0], &v, p->iip);
            }
            g_vgs.vqueue[0] = v;
            g_vgs.vqueue_count = 1u;
            break;

        case VGS_PRIM_TRIANGLE:
            g_vgs.vqueue[g_vgs.vqueue_count++] = v;
            if (g_vgs.vqueue_count == 3u) {
                if (!adc) emit_triangle(&g_vgs.vqueue[0], &g_vgs.vqueue[1], &g_vgs.vqueue[2], p->iip);
                g_vgs.vqueue_count = 0u;
            }
            break;

        case VGS_PRIM_TRISTRIP:
            if (g_vgs.vqueue_count < 2u) {
                g_vgs.vqueue[g_vgs.vqueue_count++] = v;
            } else {
                if (!adc) {
                    if ((g_vgs.strip_parity & 1u) == 0u) {
                        emit_triangle(&g_vgs.vqueue[0], &g_vgs.vqueue[1], &v, p->iip);
                    } else {
                        emit_triangle(&g_vgs.vqueue[1], &g_vgs.vqueue[0], &v, p->iip);
                    }
                }
                g_vgs.vqueue[0] = g_vgs.vqueue[1];
                g_vgs.vqueue[1] = v;
                g_vgs.strip_parity ^= 1u;
            }
            break;

        case VGS_PRIM_TRIFAN:
            if (g_vgs.vqueue_count < 2u) {
                g_vgs.vqueue[g_vgs.vqueue_count++] = v;
            } else {
                if (!adc) {
                    emit_triangle(&g_vgs.vqueue[0], &g_vgs.vqueue[1], &v, p->iip);
                }
                g_vgs.vqueue[1] = v;
            }
            break;

        case VGS_PRIM_SPRITE:
            if (g_vgs.vqueue_count == 0u) {
                g_vgs.vqueue[0] = v;
                g_vgs.vqueue_count = 1u;
            } else {
                if (!adc) emit_sprite(&g_vgs.vqueue[0], &v);
                g_vgs.vqueue_count = 0u;
            }
            break;
    }
}

/* =========================================================================
 * GIF Packet Tag Decode/Encode & Stream Parser
 * ========================================================================= */

void vgs_gif_decode_tag(uint64_t lo, uint64_t hi, VgsGifTag *out_tag) {
    if (!out_tag) return;
    out_tag->nloop = (uint16_t)(lo & 0x7FFFu);
    out_tag->eop   = ((lo >> 15) & 1u) != 0u;
    out_tag->pre   = ((lo >> 46) & 1u) != 0u;
    out_tag->prim  = (uint16_t)((lo >> 47) & 0x7FFu);
    out_tag->flg   = (VgsGifMode)((lo >> 58) & 3u);
    uint8_t nr     = (uint8_t)((lo >> 60) & 0xFu);
    out_tag->nreg  = (nr == 0u) ? 16u : nr;
    for (int i = 0; i < 16; ++i) {
        out_tag->regs[i] = (uint8_t)((hi >> (i * 4)) & 0xFu);
    }
}

void vgs_gif_encode_tag(uint16_t nloop, bool eop, bool pre, uint16_t prim,
                        VgsGifMode flg, uint8_t nreg, uint64_t regs_packed,
                        uint64_t *out_lo, uint64_t *out_hi) {
    uint64_t lo = ((uint64_t)(nloop & 0x7FFFu)) |
                  ((uint64_t)(eop ? 1u : 0u) << 15) |
                  ((uint64_t)(pre ? 1u : 0u) << 46) |
                  ((uint64_t)(prim & 0x7FFu) << 47) |
                  ((uint64_t)((uint32_t)flg & 3u) << 58) |
                  ((uint64_t)(nreg & 0xFu) << 60);
    if (out_lo) *out_lo = lo;
    if (out_hi) *out_hi = regs_packed;
}

static void vgs_gif_exec_packed(uint8_t desc_reg, uint64_t lo, uint64_t hi) {
    switch (desc_reg) {
        case VGS_REG_PRIM:
            vgs_write_reg(VGS_REG_PRIM, lo);
            break;
        case VGS_REG_RGBAQ: {
            /* PACKED RGBAQ: R=[7:0], G=[39:32], B=[71:64], A=[103:96]; Q comes from previous ST! */
            uint8_t r = (uint8_t)(lo & 0xFFu);
            uint8_t g = (uint8_t)((lo >> 32) & 0xFFu);
            uint8_t b = (uint8_t)(hi & 0xFFu);
            uint8_t a = (uint8_t)((hi >> 32) & 0xFFu);
            vgs_set_rgbaq(r, g, b, a, g_vgs.cur_q);
            break;
        }
        case VGS_REG_ST: {
            /* PACKED ST: S=[31:0], T=[63:32], Q=[95:64] */
            union { uint32_t u; float f; } cs, ct, cq;
            cs.u = (uint32_t)(lo & 0xFFFFFFFFu);
            ct.u = (uint32_t)(lo >> 32);
            cq.u = (uint32_t)(hi & 0xFFFFFFFFu);
            g_vgs.cur_s = cs.f;
            g_vgs.cur_t = ct.f;
            g_vgs.cur_q = cq.f;
            break;
        }
        case VGS_REG_UV:
            /* PACKED UV: U=[13:0], V=[45:32] */
            vgs_set_uv((uint16_t)(lo & 0x3FFFu), (uint16_t)((lo >> 32) & 0x3FFFu));
            break;
        case VGS_REG_XYZF2: {
            /* PACKED XYZF2: X=[15:0], Y=[47:32], Z=[91:68], F=[107:100], ADC=[111] */
            uint16_t x = (uint16_t)(lo & 0xFFFFu);
            uint16_t y = (uint16_t)((lo >> 32) & 0xFFFFu);
            uint32_t z = (uint32_t)((hi >> 4) & 0xFFFFFFu);
            uint8_t  f = (uint8_t)((hi >> 36) & 0xFFu);
            bool   adc = ((hi >> 47) & 1u) != 0u;
            vgs_kick_vertex_internal(x, y, z, true, f, adc);
            break;
        }
        case VGS_REG_XYZ2: {
            /* PACKED XYZ2: X=[15:0], Y=[47:32], Z=[95:64], ADC=[111] */
            uint16_t x = (uint16_t)(lo & 0xFFFFu);
            uint16_t y = (uint16_t)((lo >> 32) & 0xFFFFu);
            uint32_t z = (uint32_t)(hi & 0xFFFFFFFFu);
            bool   adc = ((hi >> 47) & 1u) != 0u;
            vgs_kick_vertex_internal(x, y, z, false, 0u, adc);
            break;
        }
        case VGS_REG_TEX0_1:
        case VGS_REG_TEX0_2:
        case VGS_REG_CLAMP_1:
        case VGS_REG_CLAMP_2:
            vgs_write_reg(desc_reg, lo);
            break;
        case VGS_REG_FOG:
            /* PACKED FOG: F=[107:100] */
            vgs_set_fog((uint8_t)((hi >> 36) & 0xFFu));
            break;
        case VGS_REG_XYZF3: {
            uint16_t x = (uint16_t)(lo & 0xFFFFu);
            uint16_t y = (uint16_t)((lo >> 32) & 0xFFFFu);
            uint32_t z = (uint32_t)((hi >> 4) & 0xFFFFFFu);
            uint8_t  f = (uint8_t)((hi >> 36) & 0xFFu);
            vgs_kick_vertex_internal(x, y, z, true, f, true);
            break;
        }
        case VGS_REG_XYZ3: {
            uint16_t x = (uint16_t)(lo & 0xFFFFu);
            uint16_t y = (uint16_t)((lo >> 32) & 0xFFFFu);
            uint32_t z = (uint32_t)(hi & 0xFFFFFFFFu);
            vgs_kick_vertex_internal(x, y, z, false, 0u, true);
            break;
        }
        case VGS_REG_AD: {
            uint8_t addr = (uint8_t)(hi & 0x7Fu);
            vgs_write_reg(addr, lo);
            break;
        }
        case VGS_REG_NOP:
        default:
            break;
    }
}

size_t vgs_gif_submit(const void *qwords, size_t qword_count) {
    if (!g_vgs.initialized || !qwords || qword_count == 0u) return 0u;
    const uint64_t *p = (const uint64_t *)qwords;
    size_t consumed = 0u;

    while (consumed < qword_count) {
        VgsGifTag tag;
        vgs_gif_decode_tag(p[consumed * 2u], p[consumed * 2u + 1u], &tag);
        consumed++;
        g_vgs.stats.gif_packets++;

        if (tag.pre && (tag.flg == VGS_GIF_PACKED || tag.flg == VGS_GIF_REGLIST)) {
            vgs_write_reg(VGS_REG_PRIM, tag.prim);
        }

        if (tag.nloop > 0u) {
            if (tag.flg == VGS_GIF_PACKED) {
                for (uint32_t loop = 0; loop < tag.nloop && consumed < qword_count; ++loop) {
                    for (uint32_t r = 0; r < tag.nreg && consumed < qword_count; ++r) {
                        vgs_gif_exec_packed(tag.regs[r], p[consumed * 2u], p[consumed * 2u + 1u]);
                        consumed++;
                    }
                }
            } else if (tag.flg == VGS_GIF_REGLIST) {
                uint32_t total_regs = (uint32_t)tag.nloop * tag.nreg;
                size_t total_dwords = (qword_count - consumed) * 2u;
                const uint64_t *dw = &p[consumed * 2u];
                uint32_t limit = (total_regs < total_dwords) ? total_regs : (uint32_t)total_dwords;
                for (uint32_t i = 0; i < limit; ++i) {
                    uint8_t reg = tag.regs[i % tag.nreg];
                    if (reg != VGS_REG_NOP) {
                        vgs_write_reg(reg, dw[i]);
                    }
                }
                consumed += (limit + 1u) >> 1;
            } else {
                /* IMAGE / IMAGE2 mode: raw 128-bit qwords streamed to HWREG */
                uint32_t qn = tag.nloop;
                if (consumed + qn > qword_count) qn = (uint32_t)(qword_count - consumed);
                for (uint32_t i = 0; i < qn; ++i) {
                    vgs_hwreg_write(p[(consumed + i) * 2u]);
                    vgs_hwreg_write(p[(consumed + i) * 2u + 1u]);
                }
                consumed += qn;
            }
        }

        if (tag.eop) break;
    }
    return consumed;
}
