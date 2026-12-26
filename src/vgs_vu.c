/* SPDX-License-Identifier: MIT */
#include "vitags/vitags_vu.h"
#include <string.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define VGS_HAVE_NEON 1
#else
#define VGS_HAVE_NEON 0
#endif

static inline uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}

static inline uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline float rd_f32(const uint8_t *p) {
    union { uint32_t u; float f; } c;
    c.u = rd_u32(p);
    return c.f;
}

static inline float rd_elem(const uint8_t *p, uint32_t elem_bytes, bool is_unsigned, bool as_float32, float scale) {
    if (elem_bytes == 4u) {
        if (as_float32) return rd_f32(p) * scale;
        uint32_t u = rd_u32(p);
        return (is_unsigned ? (float)u : (float)(int32_t)u) * scale;
    } else if (elem_bytes == 2u) {
        uint16_t u = rd_u16(p);
        return (is_unsigned ? (float)u : (float)(int16_t)u) * scale;
    } else {
        uint8_t u = p[0];
        return (is_unsigned ? (float)u : (float)(int8_t)u) * scale;
    }
}

size_t vgs_vif_unpack(VgsVifFormat fmt, bool is_unsigned, bool as_float32,
                      float scale, const void *src, uint32_t num_verts,
                      VgsVec4 *out_xyzw) {
    if (!src || !out_xyzw || num_verts == 0u) return 0u;
    const uint8_t *in = (const uint8_t *)src;
    size_t pos = 0u;

    if (fmt == VGS_VIF_V4_5) {
        for (uint32_t i = 0; i < num_verts; ++i) {
            uint16_t c = rd_u16(in + pos);
            pos += 2u;
            out_xyzw[i].x = (float)((c & 0x1Fu) << 3) * scale;
            out_xyzw[i].y = (float)(((c >> 5) & 0x1Fu) << 3) * scale;
            out_xyzw[i].z = (float)(((c >> 10) & 0x1Fu) << 3) * scale;
            out_xyzw[i].w = (float)(((c >> 15) & 1u) << 7) * scale;
        }
        return pos;
    }

    uint32_t vn = ((uint32_t)fmt >> 2) & 3u; /* 0=S, 1=V2, 2=V3, 3=V4 */
    uint32_t vl = (uint32_t)fmt & 3u;        /* 0=32, 1=16, 2=8 */
    uint32_t elem_bytes = (vl == 0u) ? 4u : ((vl == 1u) ? 2u : 1u);
    uint32_t comps = vn + 1u;

    for (uint32_t i = 0; i < num_verts; ++i) {
        float c[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        for (uint32_t k = 0; k < comps; ++k) {
            c[k] = rd_elem(in + pos, elem_bytes, is_unsigned, as_float32, scale);
            pos += elem_bytes;
        }
        if (vn == 0u) {
            /* VIF S_32/S_16/S_8 broadcasts the scalar into all 4 lanes */
            out_xyzw[i].x = c[0];
            out_xyzw[i].y = c[0];
            out_xyzw[i].z = c[0];
            out_xyzw[i].w = c[0];
        } else {
            out_xyzw[i].x = c[0];
            out_xyzw[i].y = c[1];
            out_xyzw[i].z = c[2];
            out_xyzw[i].w = c[3];
        }
    }
    return pos;
}

void vgs_vu_transform_positions(const VgsMat4 *mvp, const VgsVec4 *in_pos,
                                VgsVec4 *out_clip, uint32_t count) {
    if (!mvp || !in_pos || !out_clip || count == 0u) return;

#if VGS_HAVE_NEON
    float32x4_t c0 = vld1q_f32(&mvp->m[0]);
    float32x4_t c1 = vld1q_f32(&mvp->m[4]);
    float32x4_t c2 = vld1q_f32(&mvp->m[8]);
    float32x4_t c3 = vld1q_f32(&mvp->m[12]);
    for (uint32_t i = 0; i < count; ++i) {
        float32x4_t res = vmlaq_n_f32(c3, c0, in_pos[i].x);
        res = vmlaq_n_f32(res, c1, in_pos[i].y);
        res = vmlaq_n_f32(res, c2, in_pos[i].z);
        vst1q_f32(&out_clip[i].x, res);
    }
#else
    const float *m = mvp->m;
    for (uint32_t i = 0; i < count; ++i) {
        float x = in_pos[i].x;
        float y = in_pos[i].y;
        float z = in_pos[i].z;
        out_clip[i].x = m[0] * x + m[4] * y + m[8]  * z + m[12];
        out_clip[i].y = m[1] * x + m[5] * y + m[9]  * z + m[13];
        out_clip[i].z = m[2] * x + m[6] * y + m[10] * z + m[14];
        out_clip[i].w = m[3] * x + m[7] * y + m[11] * z + m[15];
    }
#endif
}

void vgs_vu_project_to_gs(const VgsVec4 *clip, VgsVuProjected *out_proj, uint32_t count,
                          float vp_x, float vp_y, float vp_w, float vp_h,
                          float z_scale) {
    if (!clip || !out_proj || count == 0u) return;
    float half_w = vp_w * 0.5f;
    float half_h = vp_h * 0.5f;
    float cx = vp_x + half_w;
    float cy = vp_y + half_h;

    for (uint32_t i = 0; i < count; ++i) {
        float w = clip[i].w;
        if (w <= 1e-4f) {
            out_proj[i].x   = cx;
            out_proj[i].y   = cy;
            out_proj[i].z   = 0.0f;
            out_proj[i].q   = 1.0f;
            out_proj[i].adc = 1u;
            continue;
        }
        float q = 1.0f / w;
        float ndc_x = clip[i].x * q;
        float ndc_y = clip[i].y * q;
        float ndc_z = clip[i].z * q;
        /* PS2 reversed-Z: ndc_z = -1 (near) -> z_scale, ndc_z = +1 (far) -> 0 */
        float z_rev = (1.0f - (ndc_z * 0.5f + 0.5f)) * z_scale;
        if (z_rev < 0.0f) z_rev = 0.0f;
        if (z_rev > z_scale) z_rev = z_scale;

        out_proj[i].x   = cx + ndc_x * half_w;
        out_proj[i].y   = cy - ndc_y * half_h;
        out_proj[i].z   = z_rev;
        out_proj[i].q   = q;
        out_proj[i].adc = 0u;
    }
}

static inline uint8_t clamp_u8(float v) {
    if (v <= 0.0f) return 0u;
    if (v >= 255.0f) return 255u;
    return (uint8_t)(v + 0.5f);
}

void vgs_vu_light_diffuse(const VgsVec4 *normals, const VgsVec4 *base_rgba,
                          const float ambient_rgb[3],
                          const VgsVuDirLight *lights, uint32_t light_count,
                          uint8_t (*out_rgba)[4], uint32_t count) {
    if (!normals || !out_rgba || count == 0u) return;
    if (light_count > 3u) light_count = 3u;

    float ar = ambient_rgb ? ambient_rgb[0] : 0.2f;
    float ag = ambient_rgb ? ambient_rgb[1] : 0.2f;
    float ab = ambient_rgb ? ambient_rgb[2] : 0.2f;

    for (uint32_t i = 0; i < count; ++i) {
        float lr = ar, lg = ag, lb = ab;
        float nx = normals[i].x, ny = normals[i].y, nz = normals[i].z;
        for (uint32_t l = 0; l < light_count; ++l) {
            float d = nx * lights[l].dir[0] + ny * lights[l].dir[1] + nz * lights[l].dir[2];
            if (d > 0.0f) {
                lr += d * lights[l].color[0];
                lg += d * lights[l].color[1];
                lb += d * lights[l].color[2];
            }
        }
        float mr = base_rgba ? base_rgba[i].x : 1.0f;
        float mg = base_rgba ? base_rgba[i].y : 1.0f;
        float mb = base_rgba ? base_rgba[i].z : 1.0f;
        float ma = base_rgba ? base_rgba[i].w : 1.0f;

        /* Scale to PS2 0x80 = 1.0 color range */
        out_rgba[i][0] = clamp_u8(lr * mr * 128.0f);
        out_rgba[i][1] = clamp_u8(lg * mg * 128.0f);
        out_rgba[i][2] = clamp_u8(lb * mb * 128.0f);
        out_rgba[i][3] = clamp_u8(ma * 128.0f);
    }
}
