/* SPDX-License-Identifier: MIT */
#ifndef VITAGS_VU_H
#define VITAGS_VU_H

#include "vitags_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * PS2 VIF Unpack & VU1 Vector Transform / Lighting Helper
 * (ARM NEON accelerated on PS Vita, portable C11 on host)
 * ========================================================================= */

typedef enum {
    VGS_VIF_S_32  = 0x00,
    VGS_VIF_S_16  = 0x01,
    VGS_VIF_S_8   = 0x02,
    VGS_VIF_V2_32 = 0x04,
    VGS_VIF_V2_16 = 0x05,
    VGS_VIF_V2_8  = 0x06,
    VGS_VIF_V3_32 = 0x08,
    VGS_VIF_V3_16 = 0x09,
    VGS_VIF_V3_8  = 0x0A,
    VGS_VIF_V4_32 = 0x0C,
    VGS_VIF_V4_16 = 0x0D,
    VGS_VIF_V4_8  = 0x0E,
    VGS_VIF_V4_5  = 0x0F  /* 16-bit RGBA5551 -> 4x 32-bit components */
} VgsVifFormat;

typedef struct {
    float x, y, z, w;
} VgsVec4;

typedef struct {
    /* Column-major 4x4 matrix (m[col*4 + row], matches VU1 VF registers / OpenGL) */
    float m[16];
} VgsMat4;

typedef struct {
    float   x, y, z;       /* Clip-space projected to GS pixel coords + Z */
    float   q;             /* Perspective Q = 1 / W_clip */
    uint8_t adc;           /* 1 = suppress kick (strip break / clipped) */
} VgsVuProjected;

typedef struct {
    float dir[3];          /* Unit direction toward light */
    float color[3];        /* RGB intensity (0..1) */
} VgsVuDirLight;

/**
 * Unpack `num_verts` packed PS2 VIF elements from `src` into 4-component float vectors
 * (`out_xyzw`, length `num_verts`).
 * When `is_unsigned` is true, integer components are zero-extended (VIF USN=1); otherwise
 * sign-extended (VIF USN=0). `scale` multiplies every decoded component (pass 1.0f for raw).
 * For `S_32`/`V2_32`/`V3_32`/`V4_32`, if `as_float32` is true, 32-bit words are read as IEEE float.
 * Returns number of bytes consumed from `src`.
 */
size_t vgs_vif_unpack(VgsVifFormat fmt, bool is_unsigned, bool as_float32,
                      float scale, const void *src, uint32_t num_verts,
                      VgsVec4 *out_xyzw);

/** Transform `count` 3D positions (w=1) by column-major 4x4 matrix `mvp` -> clip space. */
void vgs_vu_transform_positions(const VgsMat4 *mvp, const VgsVec4 *in_pos,
                                VgsVec4 *out_clip, uint32_t count);

/**
 * Project clip-space vertices into PS2 GS 12.4 screen space + Z24 + Q.
 * `vp_x, vp_y, vp_w, vp_h` define the GS viewport in pixels (relative to XYOFFSET);
 * `z_scale` maps NDC Z [-1,1] into PS2 reversed-Z [0..z_scale] (near -> z_scale, far -> 0).
 * Vertices behind the near plane (w <= 0.001f) are flagged with `adc = 1`.
 */
void vgs_vu_project_to_gs(const VgsVec4 *clip, VgsVuProjected *out_proj, uint32_t count,
                          float vp_x, float vp_y, float vp_w, float vp_h,
                          float z_scale);

/**
 * Compute PS2-scaled diffuse+ambient lighting (0x80 = 1.0 full bright, clamped to 0..255)
 * for `count` normals against up to 3 directional lights + ambient RGB.
 */
void vgs_vu_light_diffuse(const VgsVec4 *normals, const VgsVec4 *base_rgba,
                          const float ambient_rgb[3],
                          const VgsVuDirLight *lights, uint32_t light_count,
                          uint8_t (*out_rgba)[4], uint32_t count);

#ifdef __cplusplus
}
#endif

#endif /* VITAGS_VU_H */
