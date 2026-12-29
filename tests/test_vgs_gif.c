/* SPDX-License-Identifier: MIT */
#include "vitags/vitags.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    VgsGpuVertex  verts[64];
    uint32_t      count;
    uint32_t      calls;
    VgsShaderTier last_tier;
} Capture;

static void on_draw(const VgsGpuVertex *verts, uint32_t count, VgsShaderTier tier, void *user) {
    Capture *cap = (Capture *)user;
    cap->calls++;
    cap->last_tier = tier;
    for (uint32_t i = 0; i < count && cap->count < 64u; ++i) {
        cap->verts[cap->count++] = verts[i];
    }
}

static void test_gif_packed_ad_and_sprite(void) {
    Capture cap;
    memset(&cap, 0, sizeof(cap));
    vgs_host_set_draw_callback(on_draw, &cap);

    /* Packet 1: A+D register setup (XYOFFSET_1 = (16, 32) in 12.4, PRIM = SPRITE UV) */
    uint64_t pkt[16];
    memset(pkt, 0, sizeof(pkt));
    vgs_gif_encode_tag(2u, false, false, 0u, VGS_GIF_PACKED, 1u, VGS_REG_AD, &pkt[0], &pkt[1]);
    pkt[2] = vgs_pack_xyoffset(16u * 16u, 32u * 16u);
    pkt[3] = VGS_REG_XYOFFSET_1;
    pkt[4] = vgs_pack_prim(VGS_PRIM_SPRITE, false, true, false, false, false, true, 0u, false);
    pkt[5] = VGS_REG_PRIM;

    /* Packet 2: PACKED UV + RGBAQ + XYZ2 for 1 sprite (2 vertices -> 6 triangle verts) */
    uint64_t regs = ((uint64_t)VGS_REG_UV) |
                    ((uint64_t)VGS_REG_RGBAQ << 4) |
                    ((uint64_t)VGS_REG_XYZ2 << 8);
    vgs_gif_encode_tag(2u, true, false, 0u, VGS_GIF_PACKED, 3u, regs, &pkt[6], &pkt[7]);

    /* Vertex 0: UV=(0,0), RGBA=(10,20,30,40), XY=(16+10, 32+20) */
    pkt[8]  = 0ull;
    pkt[9]  = 0ull;
    pkt[10] = 10ull | (20ull << 32);
    pkt[11] = 30ull | (40ull << 32);
    pkt[12] = ((uint64_t)(26u * 16u)) | ((uint64_t)(52u * 16u) << 32);
    pkt[13] = 0x1000ull;

    /* Vertex 1 (provoking): UV=(64,64), RGBA=(128,64,32,128), XY=(16+110, 32+120), Z=0x800000 */
    pkt[14] = ((uint64_t)(64u * 16u)) | ((uint64_t)(64u * 16u) << 32);
    pkt[15] = 0ull;

    /* Submit first 8 qwords + finish remaining 2 qwords of second vertex in a single contiguous buffer */
    uint64_t pkt2[20];
    memcpy(pkt2, pkt, sizeof(pkt));
    pkt2[16] = 128ull | (64ull << 32);
    pkt2[17] = 32ull | (128ull << 32);
    pkt2[18] = ((uint64_t)(126u * 16u)) | ((uint64_t)(152u * 16u) << 32);
    pkt2[19] = 0x800000ull;

    size_t consumed = vgs_gif_submit(pkt2, 10u);
    assert(consumed == 10u);
    vgs_flush();

    /* 4-vert indexed sprite: [0]=tl, [1]=tr, [2]=bl, [3]=br (33% fewer verts than 6-vert expansion) */
    assert(cap.calls == 1u);
    assert(cap.count == 4u);
    assert(cap.last_tier == VGS_SHADER_MOD_OPAQUE);
    /* Top-left should be (10, 20), bottom-right (110, 120), all verts get provoking color (128,64,32,128) */
    assert(fabsf(cap.verts[0].x - 10.0f) < 0.01f && fabsf(cap.verts[0].y - 20.0f) < 0.01f);
    assert(fabsf(cap.verts[1].x - 110.0f) < 0.01f && fabsf(cap.verts[1].y - 20.0f) < 0.01f);
    assert(fabsf(cap.verts[2].x - 10.0f) < 0.01f && fabsf(cap.verts[2].y - 120.0f) < 0.01f);
    assert(fabsf(cap.verts[3].x - 110.0f) < 0.01f && fabsf(cap.verts[3].y - 120.0f) < 0.01f);
    assert(cap.verts[0].r == 128u && cap.verts[0].g == 64u && cap.verts[0].b == 32u && cap.verts[0].a == 128u);
    assert(fabsf(cap.verts[3].s - 1.0f) < 0.01f && fabsf(cap.verts[3].t - 1.0f) < 0.01f);

    /* Multiple consecutive sprites batch together at 4 verts each; switching to triangle auto-flushes */
    memset(&cap, 0, sizeof(cap));
    vgs_kick_xyz2(16u * 16u, 32u * 16u, 0x400000u);
    vgs_kick_xyz2(36u * 16u, 52u * 16u, 0x400000u);
    vgs_kick_xyz2(40u * 16u, 60u * 16u, 0x400000u);
    vgs_kick_xyz2(80u * 16u, 90u * 16u, 0x400000u);
    vgs_write_reg(VGS_REG_PRIM, vgs_pack_prim(VGS_PRIM_TRIANGLE, false, true, false, false, false, true, 0u, false));
    vgs_kick_xyz2(16u * 16u, 32u * 16u, 0x400000u);
    vgs_kick_xyz2(36u * 16u, 32u * 16u, 0x400000u);
    vgs_kick_xyz2(16u * 16u, 52u * 16u, 0x400000u);
    vgs_flush();
    assert(cap.calls == 2u); /* Batch 1: 2 sprites (8 verts); Batch 2: 1 triangle (3 verts) */
    assert(cap.count == 11u);
}

static void test_tristrip_adc_and_image_upload(void) {
    Capture cap;
    memset(&cap, 0, sizeof(cap));
    vgs_host_set_draw_callback(on_draw, &cap);

    /* Reset XYOFFSET to (0, 0), PRIM = TRISTRIP untextured */
    vgs_write_reg(VGS_REG_XYOFFSET_1, vgs_pack_xyoffset(0u, 0u));
    vgs_write_reg(VGS_REG_PRIM, vgs_pack_prim(VGS_PRIM_TRISTRIP, true, false, false, false, false, false, 0u, false));
    vgs_set_rgbaq(0x80u, 0x40u, 0x20u, 0x80u, 1.0f);

    /* Kick 4 verts where vert 2 has ADC=1 -> suppresses triangle (0,1,2), emits only (1,2,3) */
    vgs_kick_xyz2(0u, 0u, 100u);
    vgs_kick_xyz2(160u, 0u, 100u);
    vgs_kick_xyz3(0u, 160u, 100u);   /* ADC=1 */
    vgs_kick_xyz2(160u, 160u, 100u); /* ADC=0 -> emits 1 triangle (3 verts) */
    vgs_flush();

    assert(cap.count == 3u);
    assert(cap.last_tier == VGS_SHADER_UNTEX_OPAQUE);

    /* Test GIF IMAGE mode upload (4x1 CT32 = 1 qword) */
    uint64_t img_pkt[12];
    memset(img_pkt, 0, sizeof(img_pkt));
    vgs_gif_encode_tag(4u, false, false, 0u, VGS_GIF_PACKED, 1u, VGS_REG_AD, &img_pkt[0], &img_pkt[1]);
    img_pkt[2] = vgs_pack_bitbltbuf(0u, 1u, VGS_PSM_CT32, 128u, 1u, VGS_PSM_CT32);
    img_pkt[3] = VGS_REG_BITBLTBUF;
    img_pkt[4] = vgs_pack_trxpos(0u, 0u, 0u, 0u, 0u);
    img_pkt[5] = VGS_REG_TRXPOS;
    img_pkt[6] = vgs_pack_trxreg(4u, 1u);
    img_pkt[7] = VGS_REG_TRXREG;
    img_pkt[8] = VGS_TRXDIR_HOST_TO_LOCAL;
    img_pkt[9] = VGS_REG_TRXDIR;

    vgs_gif_encode_tag(1u, true, false, 0u, VGS_GIF_IMAGE, 0u, 0ull, &img_pkt[10], &img_pkt[11]);

    uint64_t full[14];
    memcpy(full, img_pkt, sizeof(img_pkt));
    full[12] = 0x11223344ull | (0x55667788ull << 32);
    full[13] = 0xAABBCCDDull | (0x12345678ull << 32);

    assert(vgs_gif_submit(full, 7u) == 7u);
    const uint8_t *vram = vgs_vram_ptr();
    assert(vgs_vram_read_pixel(vram, 128u, 1u, VGS_PSM_CT32, 0u, 0u) == 0x11223344u);
    assert(vgs_vram_read_pixel(vram, 128u, 1u, VGS_PSM_CT32, 1u, 0u) == 0x55667788u);
    assert(vgs_vram_read_pixel(vram, 128u, 1u, VGS_PSM_CT32, 2u, 0u) == 0xAABBCCDDu);
    assert(vgs_vram_read_pixel(vram, 128u, 1u, VGS_PSM_CT32, 3u, 0u) == 0x12345678u);
}

int main(void) {
    VgsDesc d;
    vgs_desc_defaults(&d);
    assert(vgs_init(&d) == VGS_OK);
    assert(vgs_begin_frame(true, 0, 0, 0, 255, true, 0.0f) == VGS_OK);
    test_gif_packed_ad_and_sprite();
    test_tristrip_adc_and_image_upload();
    assert(vgs_end_frame() == VGS_OK);
    vgs_shutdown();
    printf("test_vgs_gif: ALL PASSED\n");
    return 0;
}
