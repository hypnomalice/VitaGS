/* SPDX-License-Identifier: MIT */
#include "vitags/vitags.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    /* 1. VIF V3_16 signed unpack with fixed-point scale 1/16 */
    int16_t raw_v3[6] = { 16, -32, 48, 0, 64, -16 };
    VgsVec4 out[2];
    size_t consumed = vgs_vif_unpack(VGS_VIF_V3_16, false, false, 1.0f / 16.0f, raw_v3, 2u, out);
    assert(consumed == sizeof(raw_v3));
    assert(fabsf(out[0].x - 1.0f) < 1e-4f && fabsf(out[0].y + 2.0f) < 1e-4f && fabsf(out[0].z - 3.0f) < 1e-4f);
    assert(fabsf(out[1].x - 0.0f) < 1e-4f && fabsf(out[1].y - 4.0f) < 1e-4f && fabsf(out[1].z + 1.0f) < 1e-4f);

    /* 2. VIF V4_8 unsigned RGBA unpack */
    uint8_t raw_c[4] = { 128u, 64u, 255u, 128u };
    VgsVec4 col[1];
    assert(vgs_vif_unpack(VGS_VIF_V4_8, true, false, 1.0f, raw_c, 1u, col) == 4u);
    assert(col[0].x == 128.0f && col[0].y == 64.0f && col[0].z == 255.0f && col[0].w == 128.0f);

    /* 3. VIF S_32 float broadcast */
    float s32 = 2.5f;
    VgsVec4 sb[1];
    assert(vgs_vif_unpack(VGS_VIF_S_32, false, true, 1.0f, &s32, 1u, sb) == 4u);
    assert(sb[0].x == 2.5f && sb[0].y == 2.5f && sb[0].z == 2.5f && sb[0].w == 2.5f);

    /* 4. VU1 4x4 transform + GS reversed-Z projection */
    VgsMat4 id;
    memset(&id, 0, sizeof(id));
    id.m[0] = 1.0f; id.m[5] = 1.0f; id.m[10] = 1.0f; id.m[15] = 1.0f;
    VgsVec4 pts[3] = {
        {  0.0f,  0.0f, -1.0f, 1.0f }, /* Center near -> z = z_scale */
        {  1.0f, -1.0f,  1.0f, 1.0f }, /* Bottom-right far -> z = 0 */
        {  0.0f,  0.0f,  0.0f, 1.0f }
    };
    VgsVec4 clip[3];
    vgs_vu_transform_positions(&id, pts, clip, 3u);
    clip[2].w = -0.5f; /* Behind camera -> must set ADC=1 */

    VgsVuProjected proj[3];
    vgs_vu_project_to_gs(clip, proj, 3u, 0.0f, 0.0f, 640.0f, 448.0f, 16777215.0f);
    assert(proj[0].adc == 0u && fabsf(proj[0].x - 320.0f) < 0.01f && fabsf(proj[0].y - 224.0f) < 0.01f);
    assert(fabsf(proj[0].z - 16777215.0f) < 1.0f);
    assert(proj[1].adc == 0u && fabsf(proj[1].x - 640.0f) < 0.01f && fabsf(proj[1].y - 448.0f) < 0.01f);
    assert(fabsf(proj[1].z) < 1.0f);
    assert(proj[2].adc == 1u);

    /* 5. Diffuse lighting in PS2 0x80 = 1.0 color space */
    VgsVec4 nrm[2] = { { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f, 0.0f } };
    float amb[3] = { 0.25f, 0.25f, 0.25f };
    VgsVuDirLight light = { { 0.0f, 0.0f, 1.0f }, { 0.75f, 0.5f, 0.0f } };
    uint8_t rgba[2][4];
    vgs_vu_light_diffuse(nrm, NULL, amb, &light, 1u, rgba, 2u);
    assert(rgba[0][0] == 128u && rgba[0][1] == 96u && rgba[0][2] == 32u && rgba[0][3] == 128u);
    assert(rgba[1][0] == 32u  && rgba[1][1] == 32u && rgba[1][2] == 32u && rgba[1][3] == 128u);

    printf("test_vgs_vu: ALL PASSED\n");
    return 0;
}
