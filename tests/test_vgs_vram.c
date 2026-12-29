/* SPDX-License-Identifier: MIT */
#include "vgs_internal.h"
#include "vitags/vitags.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_ct32_and_upper_bits(void) {
    uint8_t *vram = (uint8_t *)calloc(1u, VGS_VRAM_BYTES);
    assert(vram != NULL);

    /* Verify CT32 swizzle bijection over a full 64x32 page (2048 unique words) */
    uint8_t seen[2048];
    memset(seen, 0, sizeof(seen));
    for (uint32_t y = 0; y < 32; ++y) {
        for (uint32_t x = 0; x < 64; ++x) {
            uint32_t addr = vgs_vram_addr_ct32(0u, 1u, x, y);
            assert((addr & 3u) == 0u);
            assert(addr < VGS_PAGE_BYTES);
            assert(seen[addr >> 2] == 0u);
            seen[addr >> 2] = 1u;

            uint32_t val = 0xA0000000u | (y << 16) | (x << 8) | ((x ^ y) & 0xFFu);
            vgs_vram_write_pixel(vram, 0u, 1u, VGS_PSM_CT32, x, y, val);
        }
    }
    for (uint32_t y = 0; y < 32; ++y) {
        for (uint32_t x = 0; x < 64; ++x) {
            uint32_t expected = 0xA0000000u | (y << 16) | (x << 8) | ((x ^ y) & 0xFFu);
            assert(vgs_vram_read_pixel(vram, 0u, 1u, VGS_PSM_CT32, x, y) == expected);
        }
    }

    /* Verify CT24 preserves upper 8 bits (T8H) and T4HL/T4HH share upper byte cleanly */
    vgs_vram_write_pixel(vram, 32u, 1u, VGS_PSM_CT24, 5u, 7u, 0x112233u);
    vgs_vram_write_pixel(vram, 32u, 1u, VGS_PSM_T8H,  5u, 7u, 0x9Au);
    assert(vgs_vram_read_pixel(vram, 32u, 1u, VGS_PSM_CT24, 5u, 7u) == 0x112233u);
    assert(vgs_vram_read_pixel(vram, 32u, 1u, VGS_PSM_T8H,  5u, 7u) == 0x9Au);
    assert(vgs_vram_read_pixel(vram, 32u, 1u, VGS_PSM_T4HL, 5u, 7u) == 0x0Au);
    assert(vgs_vram_read_pixel(vram, 32u, 1u, VGS_PSM_T4HH, 5u, 7u) == 0x09u);

    vgs_vram_write_pixel(vram, 32u, 1u, VGS_PSM_T4HL, 5u, 7u, 0x05u);
    vgs_vram_write_pixel(vram, 32u, 1u, VGS_PSM_T4HH, 5u, 7u, 0x0Cu);
    assert(vgs_vram_read_pixel(vram, 32u, 1u, VGS_PSM_T8H,  5u, 7u) == 0xC5u);
    assert(vgs_vram_read_pixel(vram, 32u, 1u, VGS_PSM_CT24, 5u, 7u) == 0x112233u);

    free(vram);
}

static void test_ct16_t8_t4_bijections(void) {
    /* CT16 / CT16S: 64x64 = 4096 halfwords */
    uint8_t seen16[4096];
    memset(seen16, 0, sizeof(seen16));
    for (uint32_t y = 0; y < 64; ++y) {
        for (uint32_t x = 0; x < 64; ++x) {
            uint32_t a = vgs_vram_addr_ct16(0u, 1u, x, y);
            assert((a & 1u) == 0u && a < VGS_PAGE_BYTES);
            assert(seen16[a >> 1] == 0u);
            seen16[a >> 1] = 1u;
        }
    }
    memset(seen16, 0, sizeof(seen16));
    for (uint32_t y = 0; y < 64; ++y) {
        for (uint32_t x = 0; x < 64; ++x) {
            uint32_t a = vgs_vram_addr_ct16s(0u, 1u, x, y);
            assert((a & 1u) == 0u && a < VGS_PAGE_BYTES);
            assert(seen16[a >> 1] == 0u);
            seen16[a >> 1] = 1u;
        }
    }

    /* T8: 128x64 = 8192 bytes */
    uint8_t seen8[8192];
    memset(seen8, 0, sizeof(seen8));
    for (uint32_t y = 0; y < 64; ++y) {
        for (uint32_t x = 0; x < 128; ++x) {
            uint32_t a = vgs_vram_addr_t8(0u, 2u, x, y);
            assert(a < VGS_PAGE_BYTES);
            assert(seen8[a] == 0u);
            seen8[a] = 1u;
        }
    }

    /* T4: 128x128 = 16384 nibbles */
    uint8_t seen4[16384];
    memset(seen4, 0, sizeof(seen4));
    for (uint32_t y = 0; y < 128; ++y) {
        for (uint32_t x = 0; x < 128; ++x) {
            uint32_t n = vgs_vram_addr_t4_nibble(0u, 2u, x, y);
            assert(n < VGS_PAGE_BYTES * 2u);
            assert(seen4[n] == 0u);
            seen4[n] = 1u;
        }
    }
}

static void test_csm1_clut_and_decode(void) {
    uint8_t *vram = (uint8_t *)calloc(1u, VGS_VRAM_BYTES);
    assert(vram != NULL);

    /* Upload 16x16 CSM1 palette at CBP = 256 (CT32) */
    uint32_t pal_in[256];
    for (uint32_t i = 0; i < 256; ++i) {
        /* Store unique color per VRAM slot (x, y) */
        pal_in[i] = 0x80000000u | (i << 16) | ((255u - i) << 8) | i;
    }
    assert(vgs_vram_upload_rect(vram, 256u, 1u, VGS_PSM_CT32, 0u, 0u, 16u, 16u,
                                pal_in, sizeof(pal_in)) == VGS_OK);

    /* Upload 16x16 T8 image at TBP0 = 64 */
    uint8_t idx_img[256];
    for (uint32_t i = 0; i < 256; ++i) idx_img[i] = (uint8_t)i;
    assert(vgs_vram_upload_rect(vram, 64u, 1u, VGS_PSM_T8, 0u, 0u, 16u, 16u,
                                idx_img, sizeof(idx_img)) == VGS_OK);

    VgsTex0 tex0;
    memset(&tex0, 0, sizeof(tex0));
    tex0.tbp0 = 64u;
    tex0.tbw  = 1u;
    tex0.psm  = VGS_PSM_T8;
    tex0.tw   = 4u; /* 16 */
    tex0.th   = 4u; /* 16 */
    tex0.cbp  = 256u;
    tex0.cpsm = VGS_PSM_CT32;
    tex0.csm  = 0u; /* CSM1 */

    VgsTexa texa = { 0x00u, true, 0x80u };
    uint32_t decoded[256];
    assert(vgs_vram_decode_rgba8(vram, &tex0, &texa, decoded) == VGS_OK);

    /* Verify CSM1 swap: logical index 8 reads physical slot 16; logical 16 reads physical 8 */
    assert(decoded[0]  == pal_in[0]);
    assert(decoded[8]  == pal_in[16]);
    assert(decoded[15] == pal_in[23]);
    assert(decoded[16] == pal_in[8]);
    assert(decoded[23] == pal_in[15]);
    assert(decoded[24] == pal_in[24]);

    /* Verify native P8 decode matches RGBA8 decode through CLUT */
    uint32_t clut256[256];
    uint8_t p8_out[256];
    vgs_vram_decode_clut(vram, &tex0, &texa, clut256);
    assert(vgs_vram_decode_p8(vram, &tex0, p8_out) == VGS_OK);
    for (uint32_t i = 0; i < 256u; ++i) {
        assert(clut256[p8_out[i]] == decoded[i]);
    }

    /* Verify native P4 decode on 32x16 T4 image matches RGBA8 decode through CLUT */
    uint8_t t4_raw[32 * 16 / 2];
    for (uint32_t i = 0; i < sizeof(t4_raw); ++i) {
        t4_raw[i] = (uint8_t)(((i * 3u) & 0x0Fu) | ((((i * 7u) + 1u) & 0x0Fu) << 4));
    }
    assert(vgs_vram_upload_rect(vram, 128u, 1u, VGS_PSM_T4, 0u, 0u, 32u, 16u,
                                t4_raw, sizeof(t4_raw)) == VGS_OK);
    VgsTex0 tex4 = tex0;
    tex4.tbp0 = 128u;
    tex4.psm  = VGS_PSM_T4;
    tex4.tw   = 5u; /* 32 */
    tex4.th   = 4u; /* 16 */
    uint32_t dec4[32 * 16];
    uint8_t p4_out[32 * 16 / 2];
    uint32_t clut16[256];
    vgs_vram_decode_clut(vram, &tex4, &texa, clut16);
    assert(vgs_vram_decode_rgba8(vram, &tex4, &texa, dec4) == VGS_OK);
    assert(vgs_vram_decode_p4(vram, &tex4, p4_out) == VGS_OK);
    for (uint32_t i = 0; i < 32u * 16u; ++i) {
        uint8_t nib = (uint8_t)((p4_out[i >> 1] >> ((i & 1u) * 4u)) & 0x0Fu);
        assert(clut16[nib] == dec4[i]);
    }

    /* Verify TEXA AEM expansion on CT16 */
    uint16_t ct16_px[4] = {
        0x0000u, /* Black A=0 -> AEM makes alpha 0 even if TA0=0x40 */
        0x001Fu, /* Red   A=0 -> alpha = TA0 = 0x40 */
        0x83E0u, /* Green A=1 -> alpha = TA1 = 0x80 */
        0xFC00u  /* Blue  A=1 -> alpha = TA1 = 0x80 */
    };
    assert(vgs_vram_upload_rect(vram, 512u, 1u, VGS_PSM_CT16, 0u, 0u, 2u, 2u,
                                ct16_px, sizeof(ct16_px)) == VGS_OK);
    tex0.tbp0 = 512u;
    tex0.psm  = VGS_PSM_CT16;
    tex0.tw   = 1u;
    tex0.th   = 1u;
    texa.ta0  = 0x40u;
    texa.aem  = true;
    texa.ta1  = 0x80u;
    uint32_t out16[4];
    assert(vgs_vram_decode_rgba8(vram, &tex0, &texa, out16) == VGS_OK);
    assert((out16[0] >> 24) == 0x00u);
    assert((out16[1] >> 24) == 0x40u && (out16[1] & 0xFFu) == 0xFFu);
    assert((out16[2] >> 24) == 0x80u && ((out16[2] >> 8) & 0xFFu) == 0xFFu);
    assert((out16[3] >> 24) == 0x80u && ((out16[3] >> 16) & 0xFFu) == 0xFFu);

    /* Verify LOCAL->LOCAL copy */
    assert(vgs_vram_copy_local(vram, 512u, 1u, VGS_PSM_CT16, 0u, 0u,
                               600u, 1u, VGS_PSM_CT16, 4u, 4u, 2u, 2u, 0u) == VGS_OK);
    assert(vgs_vram_read_pixel(vram, 600u, 1u, VGS_PSM_CT16, 5u, 4u) == 0x001Fu);
    assert(vgs_vram_read_pixel(vram, 600u, 1u, VGS_PSM_CT16, 4u, 5u) == 0x83E0u);

    free(vram);
}

static void test_per_page_vram_dirty_tracking(void) {
    VgsDesc d;
    vgs_desc_defaults(&d);
    assert(vgs_init(&d) == VGS_OK);

    /* Texture A at TBP0=32 (page 1, CT32 64x32), Texture B at TBP0=128 (page 4, CT32 64x32),
     * Paletted Texture C at TBP0=256 (page 8, T8 64x64) with CLUT at CBP=320 (page 10) */
    VgsTex0 texA, texB, texC;
    memset(&texA, 0, sizeof(texA));
    texA.tbp0 = 32u;  texA.tbw = 1u; texA.psm = VGS_PSM_CT32; texA.tw = 6u; texA.th = 5u;

    memset(&texB, 0, sizeof(texB));
    texB.tbp0 = 128u; texB.tbw = 1u; texB.psm = VGS_PSM_CT32; texB.tw = 6u; texB.th = 5u;

    memset(&texC, 0, sizeof(texC));
    texC.tbp0 = 256u; texC.tbw = 1u; texC.psm = VGS_PSM_T8;   texC.tw = 6u; texC.th = 6u;
    texC.cbp  = 320u; texC.cpsm = VGS_PSM_CT32; texC.csm = 0u;

    uint64_t sigA0 = vgs_vram_tex_page_sig(&texA);
    uint64_t sigB0 = vgs_vram_tex_page_sig(&texB);
    uint64_t sigC0 = vgs_vram_tex_page_sig(&texC);

    /* TEXFLUSH must NOT invalidate unaffected VRAM page signatures */
    vgs_texflush();
    assert(vgs_vram_tex_page_sig(&texA) == sigA0);
    assert(vgs_vram_tex_page_sig(&texB) == sigB0);
    assert(vgs_vram_tex_page_sig(&texC) == sigC0);

    /* Writing into page 1 (Texture A) must dirty ONLY Texture A, leaving B and C untouched */
    uint32_t dummy[16] = { 0 };
    assert(vgs_vram_upload_rect(vgs_vram_ptr(), 32u, 1u, VGS_PSM_CT32, 0u, 0u, 4u, 4u,
                                dummy, sizeof(dummy)) == VGS_OK);
    assert(vgs_vram_tex_page_sig(&texA) != sigA0);
    assert(vgs_vram_tex_page_sig(&texB) == sigB0);
    assert(vgs_vram_tex_page_sig(&texC) == sigC0);

    /* Writing into CLUT page 10 must dirty ONLY paletted Texture C */
    uint64_t sigA1 = vgs_vram_tex_page_sig(&texA);
    assert(vgs_vram_upload_rect(vgs_vram_ptr(), 320u, 1u, VGS_PSM_CT32, 0u, 0u, 4u, 4u,
                                dummy, sizeof(dummy)) == VGS_OK);
    assert(vgs_vram_tex_page_sig(&texA) == sigA1);
    assert(vgs_vram_tex_page_sig(&texB) == sigB0);
    assert(vgs_vram_tex_page_sig(&texC) != sigC0);

    vgs_shutdown();
}

int main(void) {
    test_ct32_and_upper_bits();
    test_ct16_t8_t4_bijections();
    test_csm1_clut_and_decode();
    test_per_page_vram_dirty_tracking();
    printf("test_vgs_vram: ALL PASSED\n");
    return 0;
}
