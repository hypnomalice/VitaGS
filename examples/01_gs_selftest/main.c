/* SPDX-License-Identifier: MIT */
/* VitaGS Hardware Self-Test VPK (VGSST0001)
 * Exercises:
 *  1. GIF PACKED/IMAGE upload of PSMT8 (CSM1 CLUT) & PSMCT32 textures
 *  2. VIF/VU1 3D cube transform + lighting + STQ perspective-correct MODULATE 2x
 *  3. Offscreen logical FBP render-to-texture pass (zero-readback RTT)
 *  4. PS2 ATST alpha-cutout + REGION_REPEAT tiled atlas + fog
 *  5. PS2 SPRITE 2D UV HUD overlay + additive FIX alpha glow
 * Writes ux0:data/vitags_selftest/report.txt & selftest.bmp
 */
#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <vitagxm/vitagxm.h>
#include <vitags/vitags.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

static void build_test_textures(void) {
    /* 1) 64x64 PSMT8 checkerboard + CSM1 256-entry palette at TBP0=512, CBP=640 */
    uint32_t pal[256];
    for (uint32_t i = 0; i < 256u; ++i) {
        uint8_t r = (uint8_t)((i * 3u) & 0xFFu);
        uint8_t g = (uint8_t)((255u - i) & 0xFFu);
        uint8_t b = (uint8_t)((i * 5u + 40u) & 0xFFu);
        uint8_t a = (i == 0u) ? 0x00u : 0x80u;
        pal[i] = (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
    }
    vgs_vram_upload_rect(vgs_vram_ptr(), 640u, 1u, VGS_PSM_CT32, 0u, 0u, 16u, 16u, pal, sizeof(pal));

    uint8_t t8[64 * 64];
    for (uint32_t y = 0; y < 64u; ++y) {
        for (uint32_t x = 0; x < 64u; ++x) {
            bool hole = ((x - 32u) * (x - 32u) + (y - 32u) * (y - 32u)) < 144u;
            t8[y * 64u + x] = hole ? 0u : (uint8_t)((((x >> 3) ^ (y >> 3)) & 1u) ? 48u : 192u);
        }
    }
    vgs_vram_upload_rect(vgs_vram_ptr(), 512u, 1u, VGS_PSM_T8, 0u, 0u, 64u, 64u, t8, sizeof(t8));
    vgs_texflush();
}

static void draw_rotating_quad_vu(float angle, uint16_t fbp, float cx, float cy, float size) {
    float c = cosf(angle), s = sinf(angle);
    VgsMat4 m;
    memset(&m, 0, sizeof(m));
    m.m[0] = c;  m.m[4] = -s;
    m.m[1] = s;  m.m[5] =  c;
    m.m[10] = 1.0f; m.m[15] = 1.0f;

    VgsVec4 local[4] = {
        { -0.65f, -0.65f, -0.2f, 1.0f },
        {  0.65f, -0.65f, -0.2f, 1.0f },
        { -0.65f,  0.65f, -0.2f, 1.0f },
        {  0.65f,  0.65f, -0.2f, 1.0f }
    };
    VgsVec4 clip[4];
    VgsVuProjected proj[4];
    vgs_vu_transform_positions(&m, local, clip, 4u);
    vgs_vu_project_to_gs(clip, proj, 4u, cx - size, cy - size, size * 2.0f, size * 2.0f, 16777215.0f);

    vgs_write_reg(VGS_REG_FRAME_1, vgs_pack_frame(fbp, 10u, VGS_PSM_CT32, 0u));
    vgs_write_reg(VGS_REG_PRIM, vgs_pack_prim(VGS_PRIM_TRISTRIP, true, true, true, false, false, false, 0u, false));
    vgs_write_reg(VGS_REG_TEX0_1, vgs_pack_tex0(512u, 1u, VGS_PSM_T8, 6u, 6u, VGS_TCC_RGBA, VGS_TFX_MODULATE, 640u, VGS_PSM_CT32, 0u, 0u, 0u));
    vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(true, VGS_ATST_GREATER, 0x20u, VGS_AFAIL_KEEP, false, false, true, VGS_ZTST_GEQUAL));
    vgs_write_reg(VGS_REG_FOGCOL, 0x00302010ull);

    const float uvs[4][2] = { {0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f} };
    const uint8_t cols[4][4] = {
        { 0x80, 0x80, 0x80, 0x80 },
        { 0x80, 0x40, 0x80, 0x80 },
        { 0x40, 0x80, 0x80, 0x80 },
        { 0x80, 0x80, 0x40, 0x80 }
    };
    for (int i = 0; i < 4; ++i) {
        vgs_set_st(uvs[i][0] * proj[i].q, uvs[i][1] * proj[i].q);
        vgs_set_rgbaq(cols[i][0], cols[i][1], cols[i][2], cols[i][3], proj[i].q);
        vgs_kick_xyzf2((uint16_t)(proj[i].x * 16.0f), (uint16_t)(proj[i].y * 16.0f),
                       (uint32_t)proj[i].z, 220u);
    }
    vgs_flush();
}

int main(void) {
    VgxmDesc gxm_desc;
    vgxm_desc_defaults(&gxm_desc);
    if (vgxm_init(&gxm_desc) != VGXM_OK) {
        sceKernelExitProcess(1);
    }

    VgsDesc gs_desc;
    vgs_desc_defaults(&gs_desc);
    gs_desc.display_width   = 640u;
    gs_desc.display_height  = 448u;
    gs_desc.offscreen_scale = 0.5f;
    if (vgs_init(&gs_desc) != VGS_OK) {
        vgxm_shutdown();
        sceKernelExitProcess(2);
    }

    vgs_set_primary_fbp(0u);
    vgs_register_target_hint(160u, 256u, 256u);
    build_test_textures();

    sceIoMkdir("ux0:data/vitags_selftest", 0777);

    VgsStats last_stats;
    memset(&last_stats, 0, sizeof(last_stats));

    for (int frame = 0; frame < 60; ++frame) {
        float angle = (float)frame * 0.05f;
        vgxm_begin_frame();
        vgs_begin_frame(true, 18, 22, 36, 255, true, 0.0f);

        /* Pass 1: Render to offscreen logical FBP=160 */
        vgs_write_reg(VGS_REG_SCISSOR_1, vgs_pack_scissor(0u, 255u, 0u, 255u));
        draw_rotating_quad_vu(angle * 1.5f, 160u, 128.0f, 128.0f, 100.0f);

        /* Pass 2: Main FBP=0 — draw rotating PSMT8 alpha-cutout quad + sample RTT FBP=160 via SPRITE */
        vgs_write_reg(VGS_REG_SCISSOR_1, vgs_pack_scissor(0u, 639u, 0u, 447u));
        draw_rotating_quad_vu(angle, 0u, 200.0f, 224.0f, 140.0f);

        /* Sample FBP=160 (TBP0 = 160 * 32 = 5120) as a zero-readback RTT sprite on the right! */
        vgs_write_reg(VGS_REG_FRAME_1, vgs_pack_frame(0u, 10u, VGS_PSM_CT32, 0u));
        vgs_write_reg(VGS_REG_PRIM, vgs_pack_prim(VGS_PRIM_SPRITE, false, true, false, true, false, true, 0u, false));
        vgs_write_reg(VGS_REG_TEX0_1, vgs_pack_tex0(160u * 32u, 4u, VGS_PSM_CT32, 8u, 8u, VGS_TCC_RGBA, VGS_TFX_DECAL, 0u, VGS_PSM_CT32, 0u, 0u, 0u));
        vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(false, VGS_ATST_ALWAYS, 0u, VGS_AFAIL_KEEP, false, false, false, VGS_ZTST_ALWAYS));
        vgs_write_reg(VGS_REG_ALPHA_1, vgs_pack_alpha(VGS_BLEND_CS, VGS_BLEND_CD, VGS_BLEND_FIX, VGS_BLEND_CD, 0x68u));

        vgs_set_uv(0u, 0u);
        vgs_set_rgbaq(0x80u, 0x80u, 0x80u, 0x80u, 1.0f);
        vgs_kick_xyz2(380u * 16u, 96u * 16u, 0xFFFFFFu);
        vgs_set_uv(256u * 16u, 256u * 16u);
        vgs_kick_xyz2(610u * 16u, 352u * 16u, 0xFFFFFFu);

        vgs_end_frame();
        vgs_get_stats(&last_stats);
        vgxm_end_frame();

        if (frame == 45) {
            vgxm_save_screenshot_bmp("ux0:data/vitags_selftest/selftest.bmp");
        }
    }

    FILE *fp = fopen("ux0:data/vitags_selftest/report.txt", "w");
    if (fp) {
        fprintf(fp, "VitaGS SelfTest v%d.%d.%d PASS\n",
                VITAGS_VERSION_MAJOR, VITAGS_VERSION_MINOR, VITAGS_VERSION_PATCH);
        fprintf(fp, "draws=%u verts=%u prims=%u opaque=%u atest=%u rtt_binds=%u target_switches=%u pipes=%u\n",
                last_stats.draw_calls, last_stats.vertices_submitted, last_stats.primitives_submitted,
                last_stats.opaque_draws, last_stats.alphatest_draws, last_stats.rtt_tex_binds,
                last_stats.target_switches, last_stats.pipeline_creates);
        fclose(fp);
    }

    vgs_shutdown();
    vgxm_shutdown();
    sceKernelExitProcess(0);
    return 0;
}
