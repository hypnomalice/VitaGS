/* SPDX-License-Identifier: MIT */
#ifndef VITAGS_GIF_H
#define VITAGS_GIF_H

#include "vitags_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * PS2 GIF Packet Parser (PACKED / REGLIST / IMAGE)
 * ========================================================================= */

/** Decode a 128-bit (2 x uint64_t little-endian) PS2 GIFtag into `out_tag`. */
void vgs_gif_decode_tag(uint64_t lo, uint64_t hi, VgsGifTag *out_tag);

/** Build a 128-bit PS2 GIFtag (`out_lo`, `out_hi`) from fields. */
void vgs_gif_encode_tag(uint16_t nloop, bool eop, bool pre, uint16_t prim,
                        VgsGifMode flg, uint8_t nreg, uint64_t regs_packed,
                        uint64_t *out_lo, uint64_t *out_hi);

/**
 * Submit a buffer of 128-bit qword-aligned PS2 GIF packets to VitaGS.
 * Parses chained GIFtags until `eop` is reached or `qword_count` qwords are consumed.
 * Supports PACKED (including A+D and ADC bit 111), REGLIST, and IMAGE (HWREG VRAM upload).
 * Returns the number of 128-bit qwords consumed.
 */
size_t vgs_gif_submit(const void *qwords, size_t qword_count);

#ifdef __cplusplus
}
#endif

#endif /* VITAGS_GIF_H */
