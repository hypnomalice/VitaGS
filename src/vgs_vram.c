/* SPDX-License-Identifier: MIT */
#include "vgs_internal.h"
#include <string.h>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

/* =========================================================================
 * PS2 GS Page / Block / Column Swizzle Tables
 * ========================================================================= */

static const uint8_t kBlock32[4][8] = {
    {  0,  1,  4,  5, 16, 17, 20, 21 },
    {  2,  3,  6,  7, 18, 19, 22, 23 },
    {  8,  9, 12, 13, 24, 25, 28, 29 },
    { 10, 11, 14, 15, 26, 27, 30, 31 }
};

static const uint8_t kColWord32[2][8] = {
    {  0,  1,  4,  5,  8,  9, 12, 13 },
    {  2,  3,  6,  7, 10, 11, 14, 15 }
};

static const uint8_t kBlock16[8][4] = {
    {  0,  2,  8, 10 },
    {  1,  3,  9, 11 },
    {  4,  6, 12, 14 },
    {  5,  7, 13, 15 },
    { 16, 18, 24, 26 },
    { 17, 19, 25, 27 },
    { 20, 22, 28, 30 },
    { 21, 23, 29, 31 }
};

static const uint8_t kBlock16S[8][4] = {
    {  0,  2, 16, 18 },
    {  1,  3, 17, 19 },
    {  8, 10, 24, 26 },
    {  9, 11, 25, 27 },
    {  4,  6, 20, 22 },
    {  5,  7, 21, 23 },
    { 12, 14, 28, 30 },
    { 13, 15, 29, 31 }
};

static const uint8_t kColHalf16[2][16] = {
    {  0,  1,  4,  5,  8,  9, 12, 13, 16, 17, 20, 21, 24, 25, 28, 29 },
    {  2,  3,  6,  7, 10, 11, 14, 15, 18, 19, 22, 23, 26, 27, 30, 31 }
};

static const uint8_t kColByte8[4][16] = {
    {  0,  1,  4,  5,  8,  9, 12, 13, 32, 33, 36, 37, 40, 41, 44, 45 },
    {  2,  3,  6,  7, 10, 11, 14, 15, 34, 35, 38, 39, 42, 43, 46, 47 },
    { 16, 17, 20, 21, 24, 25, 28, 29, 48, 49, 52, 53, 56, 57, 60, 61 },
    { 18, 19, 22, 23, 26, 27, 30, 31, 50, 51, 54, 55, 58, 59, 62, 63 }
};

static inline uint32_t vgs_page_stride_64(uint32_t bw) {
    return (bw == 0u) ? 1u : bw;
}

static inline uint32_t vgs_page_stride_128(uint32_t bw) {
    uint32_t p = (bw + 1u) >> 1;
    return (p == 0u) ? 1u : p;
}

static void vgs_mark_rect_page_bits(uint64_t bits[8], uint32_t bp, uint32_t bw, VgsPsm psm,
                                    uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (w == 0u || h == 0u) return;
    uint32_t pw_shift = 6u, ph_shift = 5u;
    uint32_t stride = vgs_page_stride_64(bw);
    switch (psm) {
        case VGS_PSM_CT16:
        case VGS_PSM_CT16S:
        case VGS_PSM_Z16:
        case VGS_PSM_Z16S:
            pw_shift = 6u; ph_shift = 6u; stride = vgs_page_stride_64(bw);
            break;
        case VGS_PSM_T8:
            pw_shift = 7u; ph_shift = 6u; stride = vgs_page_stride_128(bw);
            break;
        case VGS_PSM_T4:
            pw_shift = 7u; ph_shift = 7u; stride = vgs_page_stride_128(bw);
            break;
        default: /* CT32, CT24, Z32, Z24, T8H, T4HL, T4HH */
            pw_shift = 6u; ph_shift = 5u; stride = vgs_page_stride_64(bw);
            break;
    }

    uint32_t px0 = x >> pw_shift;
    uint32_t px1 = (x + w - 1u) >> pw_shift;
    uint32_t py0 = y >> ph_shift;
    uint32_t py1 = (y + h - 1u) >> ph_shift;
    uint32_t base_page = bp >> 5;
    bool unaligned_bp = ((bp & 31u) != 0u);

    for (uint32_t py = py0; py <= py1; ++py) {
        uint32_t row_off = py * stride;
        for (uint32_t px = px0; px <= px1; ++px) {
            uint32_t p0 = (base_page + row_off + px) & (VGS_VRAM_PAGES - 1u);
            bits[p0 >> 6] |= (1ull << (p0 & 63u));
            if (unaligned_bp) {
                uint32_t p1 = (p0 + 1u) & (VGS_VRAM_PAGES - 1u);
                bits[p1 >> 6] |= (1ull << (p1 & 63u));
            }
        }
    }
}

void vgs_vram_dirty_rect(uint32_t bp, uint32_t bw, VgsPsm psm,
                         uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint64_t bits[8];
    memset(bits, 0, sizeof(bits));
    vgs_mark_rect_page_bits(bits, bp, bw, psm, x, y, w, h);
    for (uint32_t word = 0u; word < 8u; ++word) {
        uint64_t m = bits[word];
        while (m != 0ull) {
            uint32_t bit = (uint32_t)__builtin_ctzll(m);
            g_vgs.page_gen[(word << 6) | bit]++;
            m &= (m - 1ull);
        }
    }
}

static uint64_t vgs_hash_page_bits(const uint64_t bits[8]) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (uint32_t word = 0u; word < 8u; ++word) {
        uint64_t m = bits[word];
        while (m != 0ull) {
            uint32_t bit = (uint32_t)__builtin_ctzll(m);
            uint32_t p = (word << 6) | bit;
            h ^= ((uint64_t)g_vgs.page_gen[p] | ((uint64_t)p << 32));
            h *= 0x100000001B3ull;
            m &= (m - 1ull);
        }
    }
    return h;
}

static void vgs_mark_clut_page_bits(uint64_t bits[8], const VgsTex0 *tex0) {
    bool is_4bit = (tex0->psm == VGS_PSM_T4 || tex0->psm == VGS_PSM_T4HL || tex0->psm == VGS_PSM_T4HH);
    VgsPsm cpsm = tex0->cpsm;
    if (cpsm != VGS_PSM_CT32 && cpsm != VGS_PSM_CT16 && cpsm != VGS_PSM_CT16S) {
        cpsm = VGS_PSM_CT32;
    }
    if (tex0->csm == 0u) {
        /* CSM1: 8x2 (T4 csa=0) or 16x16 (T8 / T4 csa>0) at bw=1 */
        uint32_t cw = (is_4bit && tex0->csa == 0u) ? 8u : 16u;
        uint32_t ch = (is_4bit && tex0->csa == 0u) ? 2u : 16u;
        vgs_mark_rect_page_bits(bits, tex0->cbp, 1u, cpsm, 0u, 0u, cw, ch);
    } else {
        /* CSM2: linear strip of 16 or 256 entries offset by csa*16 */
        uint32_t entries = is_4bit ? 16u : 256u;
        uint32_t x0 = (uint32_t)tex0->csa * 16u;
        vgs_mark_rect_page_bits(bits, tex0->cbp, 1u, cpsm, x0, 0u, entries, 1u);
    }
}

uint64_t vgs_vram_clut_page_sig(const VgsTex0 *tex0) {
    if (!tex0) return 0ull;
    uint64_t bits[8];
    memset(bits, 0, sizeof(bits));
    vgs_mark_clut_page_bits(bits, tex0);
    return vgs_hash_page_bits(bits);
}

uint64_t vgs_vram_tex_page_sig(const VgsTex0 *tex0) {
    if (!tex0) return 0ull;
    uint64_t bits[8];
    memset(bits, 0, sizeof(bits));
    uint32_t w = 1u << (tex0->tw > 10u ? 10u : tex0->tw);
    uint32_t h = 1u << (tex0->th > 10u ? 10u : tex0->th);
    vgs_mark_rect_page_bits(bits, tex0->tbp0, tex0->tbw, tex0->psm, 0u, 0u, w, h);
    bool paletted = (tex0->psm == VGS_PSM_T8 || tex0->psm == VGS_PSM_T8H ||
                     tex0->psm == VGS_PSM_T4 || tex0->psm == VGS_PSM_T4HL || tex0->psm == VGS_PSM_T4HH);
    if (paletted) {
        vgs_mark_clut_page_bits(bits, tex0);
    }
    return vgs_hash_page_bits(bits);
}

uint8_t *vgs_vram_ptr(void) {
    return g_vgs.vram;
}

uint32_t vgs_vram_generation(void) {
    return g_vgs.vram_gen;
}

uint32_t vgs_vram_addr_ct32(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    uint32_t page = (x >> 6) + (y >> 5) * vgs_page_stride_64(bw);
    uint32_t blk  = kBlock32[(y >> 3) & 3u][(x >> 3) & 7u];
    uint32_t col  = (y >> 1) & 3u;
    uint32_t word = kColWord32[y & 1u][x & 7u];
    uint32_t addr = (((bp + page * 32u + blk) * 64u) + col * 16u + word) * 4u;
    return addr & (VGS_VRAM_BYTES - 1u);
}

uint32_t vgs_vram_addr_ct16(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    uint32_t page = (x >> 6) + (y >> 6) * vgs_page_stride_64(bw);
    uint32_t blk  = kBlock16[(y >> 3) & 7u][(x >> 4) & 3u];
    uint32_t col  = (y >> 1) & 3u;
    uint32_t half = kColHalf16[y & 1u][x & 15u];
    uint32_t addr = (((bp + page * 32u + blk) * 128u) + col * 32u + half) * 2u;
    return addr & (VGS_VRAM_BYTES - 1u);
}

uint32_t vgs_vram_addr_ct16s(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    uint32_t page = (x >> 6) + (y >> 6) * vgs_page_stride_64(bw);
    uint32_t blk  = kBlock16S[(y >> 3) & 7u][(x >> 4) & 3u];
    uint32_t col  = (y >> 1) & 3u;
    uint32_t half = kColHalf16[y & 1u][x & 15u];
    uint32_t addr = (((bp + page * 32u + blk) * 128u) + col * 32u + half) * 2u;
    return addr & (VGS_VRAM_BYTES - 1u);
}

uint32_t vgs_vram_addr_t8(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    uint32_t page = (x >> 7) + (y >> 6) * vgs_page_stride_128(bw);
    uint32_t blk  = kBlock32[(y >> 4) & 3u][(x >> 4) & 7u];
    uint32_t col  = (y >> 2) & 3u;
    uint32_t cx   = (x & 15u) ^ ((col & 1u) ? 8u : 0u);
    uint32_t off  = kColByte8[y & 3u][cx];
    uint32_t addr = ((bp + page * 32u + blk) * 256u) + col * 64u + off;
    return addr & (VGS_VRAM_BYTES - 1u);
}

uint32_t vgs_vram_addr_t4_nibble(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    uint32_t page = (x >> 7) + (y >> 7) * vgs_page_stride_128(bw);
    uint32_t blk  = kBlock16[(y >> 4) & 7u][(x >> 5) & 3u];
    uint32_t col  = (y >> 2) & 3u;
    uint32_t cx   = (x & 31u) ^ ((col & 1u) ? 16u : 0u);
    uint32_t byte_off = kColByte8[y & 3u][cx >> 1];
    uint32_t nibble_idx = (((bp + page * 32u + blk) * 256u + col * 64u + byte_off) * 2u) | (cx & 1u);
    return nibble_idx & ((VGS_VRAM_BYTES * 2u) - 1u);
}

static inline uint32_t read_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void write_u32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}

static inline void write_u16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

uint32_t vgs_vram_read_pixel(const uint8_t *vram, uint32_t bp, uint32_t bw,
                             VgsPsm psm, uint32_t x, uint32_t y) {
    if (!vram) return 0u;
    switch (psm) {
        case VGS_PSM_CT32:
        case VGS_PSM_Z32:
            return read_u32_le(vram + vgs_vram_addr_ct32(bp, bw, x, y));
        case VGS_PSM_CT24:
        case VGS_PSM_Z24:
            return read_u32_le(vram + vgs_vram_addr_ct32(bp, bw, x, y)) & 0x00FFFFFFu;
        case VGS_PSM_CT16:
        case VGS_PSM_Z16:
            return read_u16_le(vram + vgs_vram_addr_ct16(bp, bw, x, y));
        case VGS_PSM_CT16S:
        case VGS_PSM_Z16S:
            return read_u16_le(vram + vgs_vram_addr_ct16s(bp, bw, x, y));
        case VGS_PSM_T8:
            return vram[vgs_vram_addr_t8(bp, bw, x, y)];
        case VGS_PSM_T4: {
            uint32_t nib = vgs_vram_addr_t4_nibble(bp, bw, x, y);
            uint8_t b = vram[nib >> 1];
            return (nib & 1u) ? (uint32_t)(b >> 4) : (uint32_t)(b & 0x0Fu);
        }
        case VGS_PSM_T8H:
            return (read_u32_le(vram + vgs_vram_addr_ct32(bp, bw, x, y)) >> 24) & 0xFFu;
        case VGS_PSM_T4HL:
            return (read_u32_le(vram + vgs_vram_addr_ct32(bp, bw, x, y)) >> 24) & 0x0Fu;
        case VGS_PSM_T4HH:
            return (read_u32_le(vram + vgs_vram_addr_ct32(bp, bw, x, y)) >> 28) & 0x0Fu;
        default:
            return 0u;
    }
}

void vgs_vram_write_pixel(uint8_t *vram, uint32_t bp, uint32_t bw,
                          VgsPsm psm, uint32_t x, uint32_t y, uint32_t val) {
    if (!vram) return;
    switch (psm) {
        case VGS_PSM_CT32:
        case VGS_PSM_Z32:
            write_u32_le(vram + vgs_vram_addr_ct32(bp, bw, x, y), val);
            break;
        case VGS_PSM_CT24:
        case VGS_PSM_Z24: {
            uint8_t *p = vram + vgs_vram_addr_ct32(bp, bw, x, y);
            uint32_t old = read_u32_le(p);
            write_u32_le(p, (old & 0xFF000000u) | (val & 0x00FFFFFFu));
            break;
        }
        case VGS_PSM_CT16:
        case VGS_PSM_Z16:
            write_u16_le(vram + vgs_vram_addr_ct16(bp, bw, x, y), (uint16_t)val);
            break;
        case VGS_PSM_CT16S:
        case VGS_PSM_Z16S:
            write_u16_le(vram + vgs_vram_addr_ct16s(bp, bw, x, y), (uint16_t)val);
            break;
        case VGS_PSM_T8:
            vram[vgs_vram_addr_t8(bp, bw, x, y)] = (uint8_t)(val & 0xFFu);
            break;
        case VGS_PSM_T4: {
            uint32_t nib = vgs_vram_addr_t4_nibble(bp, bw, x, y);
            uint8_t *p = &vram[nib >> 1];
            if (nib & 1u) {
                *p = (uint8_t)((*p & 0x0Fu) | ((val & 0x0Fu) << 4));
            } else {
                *p = (uint8_t)((*p & 0xF0u) | (val & 0x0Fu));
            }
            break;
        }
        case VGS_PSM_T8H: {
            uint8_t *p = vram + vgs_vram_addr_ct32(bp, bw, x, y);
            uint32_t old = read_u32_le(p);
            write_u32_le(p, (old & 0x00FFFFFFu) | ((val & 0xFFu) << 24));
            break;
        }
        case VGS_PSM_T4HL: {
            uint8_t *p = vram + vgs_vram_addr_ct32(bp, bw, x, y);
            uint32_t old = read_u32_le(p);
            write_u32_le(p, (old & 0xF0FFFFFFu) | ((val & 0x0Fu) << 24));
            break;
        }
        case VGS_PSM_T4HH: {
            uint8_t *p = vram + vgs_vram_addr_ct32(bp, bw, x, y);
            uint32_t old = read_u32_le(p);
            write_u32_le(p, (old & 0x0FFFFFFFu) | ((val & 0x0Fu) << 28));
            break;
        }
        default:
            break;
    }
}

VgsResult vgs_vram_upload_rect(uint8_t *vram, uint32_t dbp, uint32_t dbw, VgsPsm dpsm,
                               uint32_t dsax, uint32_t dsay, uint32_t rrw, uint32_t rrh,
                               const void *src, size_t src_bytes) {
    if (!vram || !src || rrw == 0u || rrh == 0u) return VGS_ERR_INVALID_ARG;
    const uint8_t *in = (const uint8_t *)src;
    size_t pos = 0;

    for (uint32_t y = 0; y < rrh; ++y) {
        for (uint32_t x = 0; x < rrw; ++x) {
            uint32_t px = 0;
            switch (dpsm) {
                case VGS_PSM_CT32:
                case VGS_PSM_Z32:
                    if (pos + 4u > src_bytes) return VGS_OK;
                    px = read_u32_le(in + pos);
                    pos += 4u;
                    break;
                case VGS_PSM_CT24:
                case VGS_PSM_Z24:
                    if (pos + 3u > src_bytes) return VGS_OK;
                    px = (uint32_t)in[pos] | ((uint32_t)in[pos + 1u] << 8) | ((uint32_t)in[pos + 2u] << 16);
                    pos += 3u;
                    break;
                case VGS_PSM_CT16:
                case VGS_PSM_CT16S:
                case VGS_PSM_Z16:
                case VGS_PSM_Z16S:
                    if (pos + 2u > src_bytes) return VGS_OK;
                    px = read_u16_le(in + pos);
                    pos += 2u;
                    break;
                case VGS_PSM_T8:
                case VGS_PSM_T8H:
                    if (pos + 1u > src_bytes) return VGS_OK;
                    px = in[pos++];
                    break;
                case VGS_PSM_T4:
                case VGS_PSM_T4HL:
                case VGS_PSM_T4HH: {
                    size_t pixel_idx = (size_t)y * rrw + x;
                    size_t byte_idx = pixel_idx >> 1;
                    if (byte_idx >= src_bytes) return VGS_OK;
                    px = (pixel_idx & 1u) ? (uint32_t)(in[byte_idx] >> 4) : (uint32_t)(in[byte_idx] & 0x0Fu);
                    break;
                }
                default:
                    return VGS_ERR_UNSUPPORTED;
            }
            vgs_vram_write_pixel(vram, dbp, dbw, dpsm, dsax + x, dsay + y, px);
        }
    }
    if (vram == g_vgs.vram && g_vgs.initialized) {
        g_vgs.vram_gen++;
        vgs_vram_dirty_rect(dbp, dbw, dpsm, dsax, dsay, rrw, rrh);
    }
    return VGS_OK;
}

VgsResult vgs_vram_copy_local(uint8_t *vram,
                              uint32_t sbp, uint32_t sbw, VgsPsm spsm,
                              uint32_t ssax, uint32_t ssay,
                              uint32_t dbp, uint32_t dbw, VgsPsm dpsm,
                              uint32_t dsax, uint32_t dsay,
                              uint32_t rrw, uint32_t rrh, uint8_t dir) {
    if (!vram || rrw == 0u || rrh == 0u) return VGS_ERR_INVALID_ARG;
    bool rev_x = (dir & 1u) != 0u;
    bool rev_y = (dir & 2u) != 0u;
    for (uint32_t iy = 0; iy < rrh; ++iy) {
        uint32_t y = rev_y ? (rrh - 1u - iy) : iy;
        for (uint32_t ix = 0; ix < rrw; ++ix) {
            uint32_t x = rev_x ? (rrw - 1u - ix) : ix;
            uint32_t val = vgs_vram_read_pixel(vram, sbp, sbw, spsm, ssax + x, ssay + y);
            vgs_vram_write_pixel(vram, dbp, dbw, dpsm, dsax + x, dsay + y, val);
        }
    }
    if (vram == g_vgs.vram && g_vgs.initialized) {
        g_vgs.vram_gen++;
        vgs_vram_dirty_rect(dbp, dbw, dpsm, dsax, dsay, rrw, rrh);
    }
    return VGS_OK;
}

static inline uint32_t expand_ct16_to_rgba8(uint16_t c, const VgsTexa *texa) {
    uint32_t r5 = c & 0x1Fu;
    uint32_t g5 = (c >> 5) & 0x1Fu;
    uint32_t b5 = (c >> 10) & 0x1Fu;
    uint32_t a1 = (c >> 15) & 1u;
    uint32_t r = (r5 << 3) | (r5 >> 2);
    uint32_t g = (g5 << 3) | (g5 >> 2);
    uint32_t b = (b5 << 3) | (b5 >> 2);
    uint32_t a;
    if (a1) {
        a = texa ? texa->ta1 : 0x80u;
    } else if (texa && texa->aem && r5 == 0u && g5 == 0u && b5 == 0u) {
        a = 0u;
    } else {
        a = texa ? texa->ta0 : 0x00u;
    }
    return r | (g << 8) | (b << 16) | (a << 24);
}

static inline uint32_t expand_ct24_to_rgba8(uint32_t rgb, const VgsTexa *texa) {
    uint32_t rgb24 = rgb & 0x00FFFFFFu;
    uint32_t a;
    if (texa && texa->aem && rgb24 == 0u) {
        a = 0u;
    } else {
        a = texa ? texa->ta0 : 0x80u;
    }
    return rgb24 | (a << 24);
}

static inline uint32_t csm1_swizzle_index(uint32_t i) {
    uint32_t mid = i & 0x18u;
    if (mid == 0x08u) return i + 8u;
    if (mid == 0x10u) return i - 8u;
    return i;
}

void vgs_vram_decode_clut(const uint8_t *vram, const VgsTex0 *tex0, const VgsTexa *texa,
                          uint32_t out_clut_rgba[256]) {
    if (!vram || !tex0 || !out_clut_rgba) return;
    bool is_4bit = (tex0->psm == VGS_PSM_T4 || tex0->psm == VGS_PSM_T4HL || tex0->psm == VGS_PSM_T4HH);
    uint32_t entries = is_4bit ? 16u : 256u;
    VgsPsm cpsm = tex0->cpsm;
    if (cpsm != VGS_PSM_CT32 && cpsm != VGS_PSM_CT16 && cpsm != VGS_PSM_CT16S) {
        cpsm = VGS_PSM_CT32;
    }

    for (uint32_t i = 0; i < entries; ++i) {
        uint32_t sx, sy;
        if (tex0->csm == 0u) {
            /* CSM1 layout in VRAM:
             * - T8 (256 colors): 16x16 grid with 32-entry middle-block swap ([8..15] <-> [16..23])
             * - T4 (16 colors):  8x2 grid (CSA offsets by 16 entries when using shared 256-entry CLUT) */
            if (is_4bit && tex0->csa == 0u) {
                sx = i & 7u;
                sy = i >> 3;
            } else {
                uint32_t idx = csm1_swizzle_index((i + (uint32_t)tex0->csa * 16u) & 0xFFu);
                sx = idx & 15u;
                sy = idx >> 4;
            }
        } else {
            /* CSM2: linear horizontal strip starting at CBP (width = entries) */
            uint32_t idx = i + (uint32_t)tex0->csa * 16u;
            sx = idx;
            sy = 0u;
        }
        uint32_t raw = vgs_vram_read_pixel(vram, tex0->cbp, 1u, cpsm, sx, sy);
        if (cpsm == VGS_PSM_CT32) {
            out_clut_rgba[i] = raw;
        } else {
            out_clut_rgba[i] = expand_ct16_to_rgba8((uint16_t)raw, texa);
        }
    }
    if (is_4bit) {
        for (uint32_t i = 16u; i < 256u; ++i) {
            out_clut_rgba[i] = out_clut_rgba[i & 15u];
        }
    }
}

typedef struct {
    bool     valid;
    uint64_t page_sig;
    uint64_t key;
    uint32_t rgba[256];
} VgsClutCacheSlot;

static VgsClutCacheSlot s_clut_cache[4];
static uint32_t         s_clut_rr = 0u;

void vgs_vram_reset_caches(void) {
    memset(s_clut_cache, 0, sizeof(s_clut_cache));
    s_clut_rr = 0u;
}

static const uint32_t *vgs_get_cached_clut(const uint8_t *vram, const VgsTex0 *tex0,
                                           const VgsTexa *texa, uint32_t scratch[256]) {
    if (vram == g_vgs.vram && g_vgs.initialized) {
        bool is_4bit = (tex0->psm == VGS_PSM_T4 || tex0->psm == VGS_PSM_T4HL || tex0->psm == VGS_PSM_T4HH);
        uint64_t key = ((uint64_t)tex0->cbp) |
                       ((uint64_t)tex0->cpsm << 14) |
                       ((uint64_t)tex0->csm << 20) |
                       ((uint64_t)tex0->csa << 21) |
                       ((uint64_t)(is_4bit ? 1u : 0u) << 26) |
                       ((uint64_t)(texa ? texa->ta0 : 0u) << 28) |
                       ((uint64_t)(texa ? texa->ta1 : 0x80u) << 36) |
                       ((uint64_t)((texa && texa->aem) ? 1u : 0u) << 44);
        uint64_t sig = vgs_vram_clut_page_sig(tex0);
        for (uint32_t i = 0u; i < 4u; ++i) {
            if (s_clut_cache[i].valid && s_clut_cache[i].page_sig == sig && s_clut_cache[i].key == key) {
                return s_clut_cache[i].rgba;
            }
        }
        VgsClutCacheSlot *slot = &s_clut_cache[s_clut_rr++ & 3u];
        vgs_vram_decode_clut(vram, tex0, texa, slot->rgba);
        slot->valid    = true;
        slot->page_sig = sig;
        slot->key      = key;
        return slot->rgba;
    }
    vgs_vram_decode_clut(vram, tex0, texa, scratch);
    return scratch;
}

static inline void store4_rgba(uint32_t *dst, uint32_t p0, uint32_t p1, uint32_t p2, uint32_t p3) {
    dst[0] = p0;
    dst[1] = p1;
    dst[2] = p2;
    dst[3] = p3;
}

#ifdef __ARM_NEON
static inline void expand_ct16_8px_neon(uint32_t *dst, const uint16_t raw[8], const VgsTexa *texa) {
    uint16x8_t v = vld1q_u16(raw);
    uint16x8_t m5 = vdupq_n_u16(0x1Fu);
    uint16x8_t r5 = vandq_u16(v, m5);
    uint16x8_t g5 = vandq_u16(vshrq_n_u16(v, 5), m5);
    uint16x8_t b5 = vandq_u16(vshrq_n_u16(v, 10), m5);
    uint8x8_t r8 = vmovn_u16(vorrq_u16(vshlq_n_u16(r5, 3), vshrq_n_u16(r5, 2)));
    uint8x8_t g8 = vmovn_u16(vorrq_u16(vshlq_n_u16(g5, 3), vshrq_n_u16(g5, 2)));
    uint8x8_t b8 = vmovn_u16(vorrq_u16(vshlq_n_u16(b5, 3), vshrq_n_u16(b5, 2)));

    uint8_t ta0 = texa ? texa->ta0 : 0x00u;
    uint8_t ta1 = texa ? texa->ta1 : 0x80u;
    uint8x8_t a1_mask = vmovn_u16(vtstq_u16(v, vdupq_n_u16(0x8000u)));
    uint8x8_t a_low = vdup_n_u8(ta0);
    if (texa && texa->aem) {
        uint8x8_t rgb_zero = vmovn_u16(vceqq_u16(vandq_u16(v, vdupq_n_u16(0x7FFFu)), vdupq_n_u16(0u)));
        a_low = vbic_u8(a_low, rgb_zero);
    }
    uint8x8_t a8 = vbsl_u8(a1_mask, vdup_n_u8(ta1), a_low);
    uint8x8x4_t rgba = { { r8, g8, b8, a8 } };
    vst4_u8((uint8_t *)dst, rgba);
}

static inline void expand_ct24_4px_neon(uint32_t *dst, const uint32_t raw[4], const VgsTexa *texa) {
    uint32x4_t rgb = vandq_u32(vld1q_u32(raw), vdupq_n_u32(0x00FFFFFFu));
    uint32_t ta0_sh = ((uint32_t)(texa ? texa->ta0 : 0x80u)) << 24;
    uint32x4_t alpha = vdupq_n_u32(ta0_sh);
    if (texa && texa->aem) {
        uint32x4_t z = vceqq_u32(rgb, vdupq_n_u32(0u));
        alpha = vbicq_u32(alpha, z);
    }
    vst1q_u32(dst, vorrq_u32(rgb, alpha));
}
#endif

VgsResult vgs_vram_decode_rgba8(const uint8_t *vram, const VgsTex0 *tex0, const VgsTexa *texa,
                                uint32_t *out_rgba) {
    if (!vram || !tex0 || !out_rgba) return VGS_ERR_INVALID_ARG;
    uint32_t tw = tex0->tw > 10u ? 10u : tex0->tw;
    uint32_t th = tex0->th > 10u ? 10u : tex0->th;
    uint32_t w = 1u << tw;
    uint32_t h = 1u << th;

    if (tex0->psm == VGS_PSM_T8) {
        uint32_t clut_scratch[256];
        const uint32_t *clut = vgs_get_cached_clut(vram, tex0, texa, clut_scratch);
        uint32_t stride128 = vgs_page_stride_128(tex0->tbw);
        uint32_t bp = tex0->tbp0;

        for (uint32_t y = 0u; y < h; ++y) {
            uint32_t *row = out_rgba + (size_t)y * w;
            uint32_t page_y = (y >> 6) * stride128;
            uint32_t blk_row = (y >> 4) & 3u;
            uint32_t col = (y >> 2) & 3u;
            uint32_t xor_x = (col & 1u) ? 8u : 0u;
            const uint8_t *col_lut = kColByte8[y & 3u];
            const uint8_t *l0 = col_lut + xor_x;
            const uint8_t *l1 = col_lut + (xor_x ^ 8u);

            for (uint32_t bx = 0u; bx < w; bx += 16u) {
                uint32_t page = (bx >> 7) + page_y;
                uint32_t blk  = kBlock32[blk_row][(bx >> 4) & 7u];
                uint32_t base = (((bp + page * 32u + blk) * 256u) + col * 64u) & (VGS_VRAM_BYTES - 1u);
                const uint8_t *src = vram + base;
                if (bx + 16u <= w) {
                    store4_rgba(row + bx +  0u, clut[src[l0[0]]], clut[src[l0[1]]], clut[src[l0[2]]], clut[src[l0[3]]]);
                    store4_rgba(row + bx +  4u, clut[src[l0[4]]], clut[src[l0[5]]], clut[src[l0[6]]], clut[src[l0[7]]]);
                    store4_rgba(row + bx +  8u, clut[src[l1[0]]], clut[src[l1[1]]], clut[src[l1[2]]], clut[src[l1[3]]]);
                    store4_rgba(row + bx + 12u, clut[src[l1[4]]], clut[src[l1[5]]], clut[src[l1[6]]], clut[src[l1[7]]]);
                } else {
                    for (uint32_t i = 0u; bx + i < w; ++i) {
                        row[bx + i] = clut[src[col_lut[i ^ xor_x]]];
                    }
                }
            }
        }
        return VGS_OK;
    }

    if (tex0->psm == VGS_PSM_T4) {
        uint32_t clut_scratch[256];
        const uint32_t *clut = vgs_get_cached_clut(vram, tex0, texa, clut_scratch);
        uint32_t stride128 = vgs_page_stride_128(tex0->tbw);
        uint32_t bp = tex0->tbp0;

        for (uint32_t y = 0u; y < h; ++y) {
            uint32_t *row = out_rgba + (size_t)y * w;
            uint32_t page_y = (y >> 7) * stride128;
            uint32_t blk_row = (y >> 4) & 7u;
            uint32_t col = (y >> 2) & 3u;
            uint32_t byte_xor = (col & 1u) ? 8u : 0u;
            const uint8_t *col_lut = kColByte8[y & 3u];
            const uint8_t *l0 = col_lut + byte_xor;
            const uint8_t *l1 = col_lut + (byte_xor ^ 8u);

            for (uint32_t bx = 0u; bx < w; bx += 32u) {
                uint32_t page = (bx >> 7) + page_y;
                uint32_t blk  = kBlock16[blk_row][(bx >> 5) & 3u];
                uint32_t base = (((bp + page * 32u + blk) * 256u) + col * 64u) & (VGS_VRAM_BYTES - 1u);
                const uint8_t *src = vram + base;
                if (bx + 32u <= w) {
                    for (uint32_t i = 0u; i < 8u; i += 2u) {
                        uint8_t b0 = src[l0[i]];
                        uint8_t b1 = src[l0[i + 1u]];
                        store4_rgba(row + bx + i * 2u,
                                    clut[b0 & 0x0Fu], clut[b0 >> 4],
                                    clut[b1 & 0x0Fu], clut[b1 >> 4]);
                    }
                    for (uint32_t i = 0u; i < 8u; i += 2u) {
                        uint8_t b0 = src[l1[i]];
                        uint8_t b1 = src[l1[i + 1u]];
                        store4_rgba(row + bx + 16u + i * 2u,
                                    clut[b0 & 0x0Fu], clut[b0 >> 4],
                                    clut[b1 & 0x0Fu], clut[b1 >> 4]);
                    }
                } else {
                    for (uint32_t i = 0u; bx + i < w; ++i) {
                        uint32_t cx = i ^ (byte_xor << 1);
                        uint8_t b = src[col_lut[cx >> 1]];
                        row[bx + i] = clut[(cx & 1u) ? (b >> 4) : (b & 0x0Fu)];
                    }
                }
            }
        }
        return VGS_OK;
    }

    if (tex0->psm == VGS_PSM_CT16 || tex0->psm == VGS_PSM_CT16S) {
        bool is_s = (tex0->psm == VGS_PSM_CT16S);
        uint32_t stride64 = vgs_page_stride_64(tex0->tbw);
        uint32_t bp = tex0->tbp0;
        for (uint32_t y = 0u; y < h; ++y) {
            uint32_t *row = out_rgba + (size_t)y * w;
            uint32_t page_y = (y >> 6) * stride64;
            uint32_t blk_row = (y >> 3) & 7u;
            uint32_t col = (y >> 1) & 3u;
            const uint8_t *hlut = kColHalf16[y & 1u];
            for (uint32_t bx = 0u; bx < w; bx += 16u) {
                uint32_t page = (bx >> 6) + page_y;
                uint32_t blk  = is_s ? kBlock16S[blk_row][(bx >> 4) & 3u]
                                     : kBlock16[blk_row][(bx >> 4) & 3u];
                uint32_t base = (((bp + page * 32u + blk) * 128u + col * 32u) * 2u) & (VGS_VRAM_BYTES - 1u);
                const uint8_t *src = vram + base;
                if (bx + 16u <= w) {
#ifdef __ARM_NEON
                    uint16_t tmp0[8], tmp1[8];
                    for (uint32_t i = 0u; i < 8u; ++i) {
                        tmp0[i] = read_u16_le(src + (size_t)hlut[i] * 2u);
                        tmp1[i] = read_u16_le(src + (size_t)hlut[8u + i] * 2u);
                    }
                    expand_ct16_8px_neon(row + bx, tmp0, texa);
                    expand_ct16_8px_neon(row + bx + 8u, tmp1, texa);
#else
                    for (uint32_t i = 0u; i < 16u; ++i) {
                        row[bx + i] = expand_ct16_to_rgba8(read_u16_le(src + (size_t)hlut[i] * 2u), texa);
                    }
#endif
                } else {
                    for (uint32_t i = 0u; bx + i < w; ++i) {
                        row[bx + i] = expand_ct16_to_rgba8(read_u16_le(src + (size_t)hlut[i] * 2u), texa);
                    }
                }
            }
        }
        return VGS_OK;
    }

    if (tex0->psm == VGS_PSM_CT24) {
        uint32_t stride64 = vgs_page_stride_64(tex0->tbw);
        uint32_t bp = tex0->tbp0;
        for (uint32_t y = 0u; y < h; ++y) {
            uint32_t *row = out_rgba + (size_t)y * w;
            uint32_t page_y = (y >> 5) * stride64;
            uint32_t blk_row = (y >> 3) & 3u;
            uint32_t col = (y >> 1) & 3u;
            const uint8_t *wlut = kColWord32[y & 1u];
            for (uint32_t bx = 0u; bx < w; bx += 8u) {
                uint32_t page = (bx >> 6) + page_y;
                uint32_t blk  = kBlock32[blk_row][(bx >> 3) & 7u];
                uint32_t base = (((bp + page * 32u + blk) * 64u + col * 16u) * 4u) & (VGS_VRAM_BYTES - 1u);
                const uint8_t *src = vram + base;
                if (bx + 8u <= w) {
#ifdef __ARM_NEON
                    uint32_t tmp0[4], tmp1[4];
                    for (uint32_t i = 0u; i < 4u; ++i) {
                        tmp0[i] = read_u32_le(src + (size_t)wlut[i] * 4u);
                        tmp1[i] = read_u32_le(src + (size_t)wlut[4u + i] * 4u);
                    }
                    expand_ct24_4px_neon(row + bx, tmp0, texa);
                    expand_ct24_4px_neon(row + bx + 4u, tmp1, texa);
#else
                    for (uint32_t i = 0u; i < 8u; ++i) {
                        row[bx + i] = expand_ct24_to_rgba8(read_u32_le(src + (size_t)wlut[i] * 4u), texa);
                    }
#endif
                } else {
                    for (uint32_t i = 0u; bx + i < w; ++i) {
                        row[bx + i] = expand_ct24_to_rgba8(read_u32_le(src + (size_t)wlut[i] * 4u), texa);
                    }
                }
            }
        }
        return VGS_OK;
    }

    bool paletted = (tex0->psm == VGS_PSM_T8H || tex0->psm == VGS_PSM_T4HL ||
                     tex0->psm == VGS_PSM_T4HH);
    uint32_t clut_scratch[256];
    const uint32_t *clut = paletted ? vgs_get_cached_clut(vram, tex0, texa, clut_scratch) : NULL;

    for (uint32_t y = 0; y < h; ++y) {
        uint32_t *row = out_rgba + (size_t)y * w;
        for (uint32_t x = 0; x < w; ++x) {
            uint32_t raw = vgs_vram_read_pixel(vram, tex0->tbp0, tex0->tbw, tex0->psm, x, y);
            switch (tex0->psm) {
                case VGS_PSM_CT32:
                    row[x] = raw;
                    break;
                case VGS_PSM_CT24:
                    row[x] = expand_ct24_to_rgba8(raw, texa);
                    break;
                case VGS_PSM_CT16:
                case VGS_PSM_CT16S:
                    row[x] = expand_ct16_to_rgba8((uint16_t)raw, texa);
                    break;
                case VGS_PSM_T8H:
                    row[x] = clut[raw & 0xFFu];
                    break;
                case VGS_PSM_T4HL:
                case VGS_PSM_T4HH:
                    row[x] = clut[raw & 0x0Fu];
                    break;
                default:
                    return VGS_ERR_UNSUPPORTED;
            }
        }
    }
    return VGS_OK;
}

VgsResult vgs_vram_decode_p8(const uint8_t *vram, const VgsTex0 *tex0, uint8_t *out_p8) {
    if (!vram || !tex0 || !out_p8) return VGS_ERR_INVALID_ARG;
    if (tex0->psm != VGS_PSM_T8 && tex0->psm != VGS_PSM_T8H) return VGS_ERR_UNSUPPORTED;

    uint32_t tw = tex0->tw > 10u ? 10u : tex0->tw;
    uint32_t th = tex0->th > 10u ? 10u : tex0->th;
    uint32_t w = 1u << tw;
    uint32_t h = 1u << th;

    if (tex0->psm == VGS_PSM_T8) {
        uint32_t stride128 = vgs_page_stride_128(tex0->tbw);
        uint32_t bp = tex0->tbp0;

        for (uint32_t y = 0u; y < h; ++y) {
            uint8_t *row = out_p8 + (size_t)y * w;
            uint32_t page_y = (y >> 6) * stride128;
            uint32_t blk_row = (y >> 4) & 3u;
            uint32_t col = (y >> 2) & 3u;
            uint32_t xor_x = (col & 1u) ? 8u : 0u;
            const uint8_t *col_lut = kColByte8[y & 3u];
            const uint8_t *l0 = col_lut + xor_x;
            const uint8_t *l1 = col_lut + (xor_x ^ 8u);

            for (uint32_t bx = 0u; bx < w; bx += 16u) {
                uint32_t page = (bx >> 7) + page_y;
                uint32_t blk  = kBlock32[blk_row][(bx >> 4) & 7u];
                uint32_t base = (((bp + page * 32u + blk) * 256u) + col * 64u) & (VGS_VRAM_BYTES - 1u);
                const uint8_t *src = vram + base;
                if (bx + 16u <= w) {
                    for (uint32_t i = 0u; i < 8u; ++i) row[bx + i]      = src[l0[i]];
                    for (uint32_t i = 0u; i < 8u; ++i) row[bx + 8u + i] = src[l1[i]];
                } else {
                    for (uint32_t i = 0u; bx + i < w; ++i) {
                        row[bx + i] = src[col_lut[i ^ xor_x]];
                    }
                }
            }
        }
        return VGS_OK;
    }

    for (uint32_t y = 0u; y < h; ++y) {
        uint8_t *row = out_p8 + (size_t)y * w;
        for (uint32_t x = 0u; x < w; ++x) {
            row[x] = (uint8_t)(vgs_vram_read_pixel(vram, tex0->tbp0, tex0->tbw, VGS_PSM_T8H, x, y) & 0xFFu);
        }
    }
    return VGS_OK;
}

VgsResult vgs_vram_decode_p4(const uint8_t *vram, const VgsTex0 *tex0, uint8_t *out_p4) {
    if (!vram || !tex0 || !out_p4) return VGS_ERR_INVALID_ARG;
    if (tex0->psm != VGS_PSM_T4 && tex0->psm != VGS_PSM_T4HL && tex0->psm != VGS_PSM_T4HH) {
        return VGS_ERR_UNSUPPORTED;
    }

    uint32_t tw = tex0->tw > 10u ? 10u : tex0->tw;
    uint32_t th = tex0->th > 10u ? 10u : tex0->th;
    uint32_t w = 1u << tw;
    uint32_t h = 1u << th;
    size_t row_bytes = ((size_t)w + 1u) / 2u;

    if (tex0->psm == VGS_PSM_T4) {
        uint32_t stride128 = vgs_page_stride_128(tex0->tbw);
        uint32_t bp = tex0->tbp0;

        for (uint32_t y = 0u; y < h; ++y) {
            uint8_t *row = out_p4 + (size_t)y * row_bytes;
            uint32_t page_y = (y >> 7) * stride128;
            uint32_t blk_row = (y >> 4) & 7u;
            uint32_t col = (y >> 2) & 3u;
            uint32_t byte_xor = (col & 1u) ? 8u : 0u;
            const uint8_t *col_lut = kColByte8[y & 3u];
            const uint8_t *l0 = col_lut + byte_xor;
            const uint8_t *l1 = col_lut + (byte_xor ^ 8u);

            for (uint32_t bx = 0u; bx < w; bx += 32u) {
                uint32_t page = (bx >> 7) + page_y;
                uint32_t blk  = kBlock16[blk_row][(bx >> 5) & 3u];
                uint32_t base = (((bp + page * 32u + blk) * 256u) + col * 64u) & (VGS_VRAM_BYTES - 1u);
                const uint8_t *src = vram + base;
                if (bx + 32u <= w) {
                    /* PS2 T4 byte order (low nibble = even x, high nibble = odd x) matches SGX543 P4 */
                    for (uint32_t i = 0u; i < 8u; ++i) row[(bx >> 1) + i]      = src[l0[i]];
                    for (uint32_t i = 0u; i < 8u; ++i) row[(bx >> 1) + 8u + i] = src[l1[i]];
                } else {
                    for (uint32_t x = 0u; bx + x < w; x += 2u) {
                        uint32_t cx0 = x ^ (byte_xor << 1);
                        uint8_t b0 = src[col_lut[cx0 >> 1]];
                        uint8_t n0 = (uint8_t)((cx0 & 1u) ? (b0 >> 4) : (b0 & 0x0Fu));
                        uint8_t n1 = 0u;
                        if (bx + x + 1u < w) {
                            uint32_t cx1 = (x + 1u) ^ (byte_xor << 1);
                            uint8_t b1 = src[col_lut[cx1 >> 1]];
                            n1 = (uint8_t)((cx1 & 1u) ? (b1 >> 4) : (b1 & 0x0Fu));
                        }
                        row[(bx + x) >> 1] = (uint8_t)(n0 | (n1 << 4));
                    }
                }
            }
        }
        return VGS_OK;
    }

    for (uint32_t y = 0u; y < h; ++y) {
        uint8_t *row = out_p4 + (size_t)y * row_bytes;
        for (uint32_t x = 0u; x < w; x += 2u) {
            uint8_t n0 = (uint8_t)(vgs_vram_read_pixel(vram, tex0->tbp0, tex0->tbw, tex0->psm, x, y) & 0x0Fu);
            uint8_t n1 = 0u;
            if (x + 1u < w) {
                n1 = (uint8_t)(vgs_vram_read_pixel(vram, tex0->tbp0, tex0->tbw, tex0->psm, x + 1u, y) & 0x0Fu);
            }
            row[x >> 1] = (uint8_t)(n0 | (n1 << 4));
        }
    }
    return VGS_OK;
}

/* =========================================================================
 * HWREG Streaming Upload Helper (HOST -> LOCAL via BITBLTBUF/TRXPOS/TRXREG)
 * ========================================================================= */

static void vgs_hwreg_commit_pixel(uint32_t px) {
    VgsHwTransfer *x = &g_vgs.hwxfer;
    if (!x->active || !g_vgs.vram) return;
    vgs_vram_write_pixel(g_vgs.vram,
                         g_vgs.bitbltbuf.dbp, g_vgs.bitbltbuf.dbw, g_vgs.bitbltbuf.dpsm,
                         g_vgs.trxpos.dsax + x->cur_x,
                         g_vgs.trxpos.dsay + x->cur_y,
                         px);
    x->cur_x++;
    if (x->cur_x >= g_vgs.trxreg.rrw) {
        x->cur_x = 0u;
        x->cur_y++;
        if (x->cur_y >= g_vgs.trxreg.rrh) {
            x->active = false;
            x->carry_len = 0u;
            g_vgs.vram_gen++;
            vgs_vram_dirty_rect(g_vgs.bitbltbuf.dbp, g_vgs.bitbltbuf.dbw, g_vgs.bitbltbuf.dpsm,
                                g_vgs.trxpos.dsax, g_vgs.trxpos.dsay,
                                g_vgs.trxreg.rrw, g_vgs.trxreg.rrh);
            g_vgs.stats.vram_uploads++;
        }
    }
}

void vgs_hwreg_write(uint64_t val) {
    VgsHwTransfer *x = &g_vgs.hwxfer;
    if (!x->active || !g_vgs.vram) return;

    uint8_t bytes[8];
    for (int i = 0; i < 8; ++i) {
        bytes[i] = (uint8_t)((val >> (i * 8)) & 0xFFu);
    }
    g_vgs.stats.vram_upload_bytes += 8u;

    switch (g_vgs.bitbltbuf.dpsm) {
        case VGS_PSM_CT32:
        case VGS_PSM_Z32:
            vgs_hwreg_commit_pixel((uint32_t)(val & 0xFFFFFFFFu));
            vgs_hwreg_commit_pixel((uint32_t)(val >> 32));
            break;
        case VGS_PSM_CT24:
        case VGS_PSM_Z24: {
            uint8_t buf[16];
            memcpy(buf, x->carry, x->carry_len);
            memcpy(buf + x->carry_len, bytes, 8u);
            uint32_t total = x->carry_len + 8u;
            uint32_t pos = 0u;
            while (pos + 3u <= total && x->active) {
                uint32_t px = (uint32_t)buf[pos] | ((uint32_t)buf[pos + 1u] << 8) | ((uint32_t)buf[pos + 2u] << 16);
                vgs_hwreg_commit_pixel(px);
                pos += 3u;
            }
            if (x->active) {
                x->carry_len = total - pos;
                if (x->carry_len > 0u) memcpy(x->carry, buf + pos, x->carry_len);
            } else {
                x->carry_len = 0u;
            }
            break;
        }
        case VGS_PSM_CT16:
        case VGS_PSM_CT16S:
        case VGS_PSM_Z16:
        case VGS_PSM_Z16S:
            for (int i = 0; i < 4 && x->active; ++i) {
                vgs_hwreg_commit_pixel((uint32_t)((val >> (i * 16)) & 0xFFFFu));
            }
            break;
        case VGS_PSM_T8:
        case VGS_PSM_T8H:
            for (int i = 0; i < 8 && x->active; ++i) {
                vgs_hwreg_commit_pixel(bytes[i]);
            }
            break;
        case VGS_PSM_T4:
        case VGS_PSM_T4HL:
        case VGS_PSM_T4HH:
            for (int i = 0; i < 8 && x->active; ++i) {
                vgs_hwreg_commit_pixel(bytes[i] & 0x0Fu);
                if (x->active) vgs_hwreg_commit_pixel((bytes[i] >> 4) & 0x0Fu);
            }
            break;
        default:
            x->active = false;
            break;
    }
}
