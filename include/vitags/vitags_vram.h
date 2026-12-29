/* SPDX-License-Identifier: MIT */
#ifndef VITAGS_VRAM_H
#define VITAGS_VRAM_H

#include "vitags_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * PS2 GS 4 MiB Local VRAM Swizzle/Deswizzle & Texture Decoder
 * ========================================================================= */

/** Return pointer to VitaGS's internal 4 MiB local GS VRAM mirror (NULL if not initialized). */
uint8_t *vgs_vram_ptr(void);

/** Return current VRAM modification generation counter (increments on uploads / transfers). */
uint32_t vgs_vram_generation(void);

/**
 * Compute byte offset (or pixel index for T4/T4HL/T4HH) inside 4 MiB GS VRAM using the
 * PS2 Graphics Synthesizer's page/block/column layout.
 * `bp` is base pointer in 64-word (256-byte) blocks; `bw` is buffer width in 64-pixel units.
 */
uint32_t vgs_vram_addr_ct32(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
uint32_t vgs_vram_addr_ct16(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
uint32_t vgs_vram_addr_ct16s(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
uint32_t vgs_vram_addr_t8(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
uint32_t vgs_vram_addr_t4_nibble(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);

/** Read/write a single pixel in a 4 MiB VRAM buffer for any supported GS pixel format. */
uint32_t vgs_vram_read_pixel(const uint8_t *vram, uint32_t bp, uint32_t bw,
                             VgsPsm psm, uint32_t x, uint32_t y);
void     vgs_vram_write_pixel(uint8_t *vram, uint32_t bp, uint32_t bw,
                              VgsPsm psm, uint32_t x, uint32_t y, uint32_t val);

/**
 * Upload linear host pixel data directly into a 4 MiB GS VRAM buffer at (dsax, dsay)
 * with dimensions (rrw x rrh). `src_bytes` must hold tightly packed pixels for `dpsm`.
 */
VgsResult vgs_vram_upload_rect(uint8_t *vram, uint32_t dbp, uint32_t dbw, VgsPsm dpsm,
                               uint32_t dsax, uint32_t dsay, uint32_t rrw, uint32_t rrh,
                               const void *src, size_t src_bytes);

/** Perform a GS LOCAL->LOCAL VRAM rectangle copy inside `vram`. */
VgsResult vgs_vram_copy_local(uint8_t *vram,
                              uint32_t sbp, uint32_t sbw, VgsPsm spsm,
                              uint32_t ssax, uint32_t ssay,
                              uint32_t dbp, uint32_t dbw, VgsPsm dpsm,
                              uint32_t dsax, uint32_t dsay,
                              uint32_t rrw, uint32_t rrh, uint8_t dir);

/**
 * Decode a 256-entry (or 16-entry for T4) CLUT from `vram` into RGBA8888 (0xAABBGGRR) entries.
 * Handles CSM1 32-entry block-swap indexing, CSM2 linear indexing, CSA offset, and TEXA expansion.
 */
void vgs_vram_decode_clut(const uint8_t *vram, const VgsTex0 *tex0, const VgsTexa *texa,
                          uint32_t out_clut_rgba[256]);

/**
 * Decode any GS texture described by `tex0` + `texa` from `vram` into linear RGBA8888
 * (`out_rgba` must hold `(1u << tex0->tw) * (1u << tex0->th)` uint32_t pixels, ABGR little-endian).
 */
VgsResult vgs_vram_decode_rgba8(const uint8_t *vram, const VgsTex0 *tex0, const VgsTexa *texa,
                                uint32_t *out_rgba);

/**
 * Decode an 8-bit paletted GS texture (VGS_PSM_T8 or VGS_PSM_T8H) into raw linear 8-bit indices
 * (`(1u << tex0->tw) * (1u << tex0->th)` bytes) for native SGX543 `VGXM_TEX_P8_RGBA` (4x CDRAM savings).
 */
VgsResult vgs_vram_decode_p8(const uint8_t *vram, const VgsTex0 *tex0, uint8_t *out_p8);

/**
 * Decode a 4-bit paletted GS texture (VGS_PSM_T4, VGS_PSM_T4HL, or VGS_PSM_T4HH) into packed
 * SGX543 linear 4-bit indices (`(((1u << tex0->tw) + 1u) / 2u) * (1u << tex0->th)` bytes,
 * low nibble = even x, high nibble = odd x) for native `VGXM_TEX_P4_RGBA` (8x CDRAM savings).
 */
VgsResult vgs_vram_decode_p4(const uint8_t *vram, const VgsTex0 *tex0, uint8_t *out_p4);

#ifdef __cplusplus
}
#endif

#endif /* VITAGS_VRAM_H */
