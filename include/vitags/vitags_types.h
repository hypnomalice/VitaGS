/* SPDX-License-Identifier: MIT */
#ifndef VITAGS_TYPES_H
#define VITAGS_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VITAGS_VERSION_MAJOR 1
#define VITAGS_VERSION_MINOR 0
#define VITAGS_VERSION_PATCH 0

/* PS2 GS VRAM is 4 MiB (1,048,576 32-bit words; 512 pages x 8 KiB) */
#define VGS_VRAM_BYTES       (4u * 1024u * 1024u)
#define VGS_VRAM_WORDS       (VGS_VRAM_BYTES / 4u)
#define VGS_PAGE_BYTES       8192u
#define VGS_BLOCK_BYTES      256u
#define VGS_MAX_TARGETS      16u
#define VGS_MAX_TEX_CACHE    128u
#define VGS_MAX_PIPELINES    128u

typedef enum {
    VGS_OK = 0,
    VGS_ERR_INVALID_ARG = -1,
    VGS_ERR_ALREADY_INIT = -2,
    VGS_ERR_NOT_INIT = -3,
    VGS_ERR_OUT_OF_MEMORY = -4,
    VGS_ERR_GXM = -5,
    VGS_ERR_SHADER = -6,
    VGS_ERR_UNSUPPORTED = -7
} VgsResult;

/* =========================================================================
 * PS2 Graphics Synthesizer (GS) Register Addresses
 * ========================================================================= */
typedef enum {
    VGS_REG_PRIM       = 0x00,
    VGS_REG_RGBAQ      = 0x01,
    VGS_REG_ST         = 0x02,
    VGS_REG_UV         = 0x03,
    VGS_REG_XYZF2      = 0x04,
    VGS_REG_XYZ2       = 0x05,
    VGS_REG_TEX0_1     = 0x06,
    VGS_REG_TEX0_2     = 0x07,
    VGS_REG_CLAMP_1    = 0x08,
    VGS_REG_CLAMP_2    = 0x09,
    VGS_REG_FOG        = 0x0A,
    VGS_REG_XYZF3      = 0x0C,
    VGS_REG_XYZ3       = 0x0D,
    VGS_REG_AD         = 0x0E, /* GIF PACKED A+D pseudo-register */
    VGS_REG_NOP        = 0x0F,
    VGS_REG_TEX1_1     = 0x14,
    VGS_REG_TEX1_2     = 0x15,
    VGS_REG_TEX2_1     = 0x16,
    VGS_REG_TEX2_2     = 0x17,
    VGS_REG_XYOFFSET_1 = 0x18,
    VGS_REG_XYOFFSET_2 = 0x19,
    VGS_REG_PRMODECONT = 0x1A,
    VGS_REG_PRMODE     = 0x1B,
    VGS_REG_TEXCLUT    = 0x1C,
    VGS_REG_SCANMSK    = 0x22,
    VGS_REG_MIPTBP1_1  = 0x34,
    VGS_REG_MIPTBP1_2  = 0x35,
    VGS_REG_MIPTBP2_1  = 0x36,
    VGS_REG_MIPTBP2_2  = 0x37,
    VGS_REG_TEXA       = 0x3B,
    VGS_REG_FOGCOL     = 0x3D,
    VGS_REG_TEXFLUSH   = 0x3F,
    VGS_REG_SCISSOR_1  = 0x40,
    VGS_REG_SCISSOR_2  = 0x41,
    VGS_REG_ALPHA_1    = 0x42,
    VGS_REG_ALPHA_2    = 0x43,
    VGS_REG_DIMX       = 0x44,
    VGS_REG_DTHE       = 0x45,
    VGS_REG_COLCLAMP   = 0x46,
    VGS_REG_TEST_1     = 0x47,
    VGS_REG_TEST_2     = 0x48,
    VGS_REG_PABE       = 0x49,
    VGS_REG_FBA_1      = 0x4A,
    VGS_REG_FBA_2      = 0x4B,
    VGS_REG_FRAME_1    = 0x4C,
    VGS_REG_FRAME_2    = 0x4D,
    VGS_REG_ZBUF_1     = 0x4E,
    VGS_REG_ZBUF_2     = 0x4F,
    VGS_REG_BITBLTBUF  = 0x50,
    VGS_REG_TRXPOS     = 0x51,
    VGS_REG_TRXREG     = 0x52,
    VGS_REG_TRXDIR     = 0x53,
    VGS_REG_HWREG      = 0x54,
    VGS_REG_SIGNAL     = 0x60,
    VGS_REG_FINISH     = 0x61,
    VGS_REG_LABEL      = 0x62
} VgsReg;

/* =========================================================================
 * PS2 GS Pixel Storage Modes (PSM)
 * ========================================================================= */
typedef enum {
    VGS_PSM_CT32  = 0x00, /* 32-bit RGBA8888 (64x32 page) */
    VGS_PSM_CT24  = 0x01, /* 24-bit RGB888 in low 24 bits of CT32 page */
    VGS_PSM_CT16  = 0x02, /* 16-bit RGBA5551 (64x64 page) */
    VGS_PSM_CT16S = 0x0A, /* 16-bit RGBA5551 alt block order (64x64 page) */
    VGS_PSM_T8    = 0x13, /* 8-bit CLUT indexed (128x64 page) */
    VGS_PSM_T4    = 0x14, /* 4-bit CLUT indexed (128x128 page) */
    VGS_PSM_T8H   = 0x1B, /* 8-bit CLUT indexed in CT32 bits [31:24] */
    VGS_PSM_T4HL  = 0x24, /* 4-bit CLUT indexed in CT32 bits [27:24] */
    VGS_PSM_T4HH  = 0x2C, /* 4-bit CLUT indexed in CT32 bits [31:28] */
    VGS_PSM_Z32   = 0x30, /* 32-bit Z-buffer */
    VGS_PSM_Z24   = 0x31, /* 24-bit Z-buffer */
    VGS_PSM_Z16   = 0x32, /* 16-bit Z-buffer */
    VGS_PSM_Z16S  = 0x3A  /* 16-bit Z-buffer alt block order */
} VgsPsm;

typedef enum {
    VGS_PRIM_POINT     = 0,
    VGS_PRIM_LINE      = 1,
    VGS_PRIM_LINESTRIP = 2,
    VGS_PRIM_TRIANGLE  = 3,
    VGS_PRIM_TRISTRIP  = 4,
    VGS_PRIM_TRIFAN    = 5,
    VGS_PRIM_SPRITE    = 6
} VgsPrimType;

typedef enum {
    VGS_TFX_MODULATE   = 0, /* Cv = (Ct * Cf) >> 7 (PS2 2x modulate) */
    VGS_TFX_DECAL      = 1, /* Cv = Ct */
    VGS_TFX_HIGHLIGHT  = 2, /* Cv = ((Ct * Cf) >> 7) + Af */
    VGS_TFX_HIGHLIGHT2 = 3  /* Cv = ((Ct * Cf) >> 7) + Af, Av = At */
} VgsTfx;

typedef enum {
    VGS_TCC_RGB  = 0, /* Av = Af (vertex alpha) */
    VGS_TCC_RGBA = 1  /* Av = (At * Af) >> 7 (for MODULATE) */
} VgsTcc;

typedef enum {
    VGS_CLAMP_REPEAT        = 0,
    VGS_CLAMP_CLAMP         = 1,
    VGS_CLAMP_REGION_CLAMP  = 2,
    VGS_CLAMP_REGION_REPEAT = 3
} VgsClampMode;

typedef enum {
    VGS_ATST_NEVER    = 0,
    VGS_ATST_ALWAYS   = 1,
    VGS_ATST_LESS     = 2,
    VGS_ATST_LEQUAL   = 3,
    VGS_ATST_EQUAL    = 4,
    VGS_ATST_GEQUAL   = 5,
    VGS_ATST_GREATER  = 6,
    VGS_ATST_NOTEQUAL = 7
} VgsAlphaTest;

typedef enum {
    VGS_AFAIL_KEEP     = 0, /* Discard color + depth */
    VGS_AFAIL_FB_ONLY  = 1, /* Update color only (skip Z write) */
    VGS_AFAIL_ZB_ONLY  = 2, /* Update Z only (skip color write) */
    VGS_AFAIL_RGB_ONLY = 3  /* Update RGB only (skip alpha + Z write) */
} VgsAlphaFail;

typedef enum {
    VGS_ZTST_NEVER   = 0,
    VGS_ZTST_ALWAYS  = 1,
    VGS_ZTST_GEQUAL  = 2, /* Standard PS2 reversed-Z depth test (larger Z = closer) */
    VGS_ZTST_GREATER = 3
} VgsDepthTest;

typedef enum {
    VGS_BLEND_CS  = 0, /* Source color (Cs) */
    VGS_BLEND_CD  = 1, /* Destination color (Cd) */
    VGS_BLEND_ZERO = 2 /* Zero */
} VgsBlendColor;

typedef enum {
    VGS_BLEND_AS  = 0, /* Source alpha (As, 0x80 = 1.0) */
    VGS_BLEND_AD  = 1, /* Destination alpha (Ad) */
    VGS_BLEND_FIX = 2  /* Fixed alpha register ALPHA.FIX (0x80 = 1.0) */
} VgsBlendAlpha;

typedef enum {
    VGS_TRXDIR_HOST_TO_LOCAL  = 0,
    VGS_TRXDIR_LOCAL_TO_HOST  = 1,
    VGS_TRXDIR_LOCAL_TO_LOCAL = 2,
    VGS_TRXDIR_DEACTIVATE     = 3
} VgsTrxDir;

typedef enum {
    VGS_GIF_PACKED  = 0,
    VGS_GIF_REGLIST = 1,
    VGS_GIF_IMAGE   = 2,
    VGS_GIF_IMAGE2  = 3
} VgsGifMode;

/* =========================================================================
 * Decoded GS Register State Structs
 * ========================================================================= */

typedef struct {
    VgsPrimType prim;
    bool        iip;  /* true = Gouraud shading, false = Flat (provoking vertex) */
    bool        tme;  /* Texture mapping enable */
    bool        fge;  /* Fogging enable */
    bool        abe;  /* Alpha blending enable */
    bool        aa1;  /* Antialiasing hint */
    bool        fst;  /* true = UV texel coords, false = STQ perspective coords */
    uint8_t     ctxt; /* Active drawing context: 0 = CONTEXT_1, 1 = CONTEXT_2 */
    bool        fix;  /* Fragment value control */
} VgsPrim;

typedef struct {
    uint16_t fbp;    /* Framebuffer base pointer in 2048-word (8 KiB) pages (0..511) */
    uint8_t  fbw;    /* Framebuffer width in 64-pixel units (1..63 -> 64..4032 px) */
    VgsPsm   psm;    /* Pixel storage format (CT32/CT24/CT16/CT16S) */
    uint32_t fbmsk;  /* 32-bit write mask (1 = masked / protected from writes) */
} VgsFrame;

typedef struct {
    uint16_t zbp;    /* Z-buffer base pointer in 2048-word (8 KiB) pages */
    VgsPsm   psm;    /* Z32 / Z24 / Z16 / Z16S */
    bool     zmsk;   /* true = Z-buffer write disabled */
} VgsZbuf;

typedef struct {
    uint16_t tbp0;   /* Texture base pointer in 64-word (256-byte) blocks (0..16383) */
    uint8_t  tbw;    /* Texture buffer width in 64-pixel units (0..63) */
    VgsPsm   psm;    /* Pixel storage format */
    uint8_t  tw;     /* log2(width), clamped to 0..10 (1..1024) */
    uint8_t  th;     /* log2(height), clamped to 0..10 (1..1024) */
    VgsTcc   tcc;    /* RGB or RGBA */
    VgsTfx   tfx;    /* MODULATE / DECAL / HIGHLIGHT / HIGHLIGHT2 */
    uint16_t cbp;    /* CLUT base pointer in 64-word (256-byte) blocks */
    VgsPsm   cpsm;   /* CLUT pixel format (CT32/CT16/CT16S) */
    uint8_t  csm;    /* 0 = CSM1 (32-entry block-swapped), 1 = CSM2 (linear) */
    uint8_t  csa;    /* CLUT entry offset (units of 16 entries, 0..31) */
    uint8_t  cld;    /* CLUT buffer load control (0..5) */
} VgsTex0;

typedef struct {
    bool    lcm;     /* LOD calculation method */
    uint8_t mxl;     /* Max mip level (0..6) */
    bool    mmag;    /* true = LINEAR, false = NEAREST */
    uint8_t mmin;    /* 0=NEAREST, 1=LINEAR, 2..5=MIPMAP variants */
    bool    mtba;
    uint8_t l;
    int16_t k;       /* Signed 8.4 fixed-point LOD bias */
} VgsTex1;

typedef struct {
    VgsClampMode wms;  /* Horizontal wrap/clamp mode */
    VgsClampMode wmt;  /* Vertical wrap/clamp mode */
    uint16_t     minu; /* Region min U / mask U (10-bit) */
    uint16_t     maxu; /* Region max U / fix U (10-bit) */
    uint16_t     minv; /* Region min V / mask V (10-bit) */
    uint16_t     maxv; /* Region max V / fix V (10-bit) */
} VgsClamp;

typedef struct {
    VgsBlendColor a;
    VgsBlendColor b;
    VgsBlendAlpha c;
    VgsBlendColor d;
    uint8_t       fix; /* 0..255 (0x80 = 1.0) */
} VgsAlpha;

typedef struct {
    bool         ate;   /* Alpha test enable */
    VgsAlphaTest atst;  /* Alpha comparison function */
    uint8_t      aref;  /* Alpha reference value (0..255 raw GS alpha) */
    VgsAlphaFail afail; /* Behavior on alpha test failure */
    bool         date;  /* Destination alpha test enable */
    bool         datm;  /* Destination alpha test mode (0 = pass if Ad==0, 1 = Ad==1) */
    bool         zte;   /* Depth test enable */
    VgsDepthTest ztst;  /* Depth comparison function */
} VgsTest;

typedef struct {
    uint16_t x0;
    uint16_t x1;
    uint16_t y0;
    uint16_t y1;
} VgsScissor;

typedef struct {
    uint16_t ofx; /* 12.4 fixed-point X offset */
    uint16_t ofy; /* 12.4 fixed-point Y offset */
} VgsXyOffset;

typedef struct {
    uint8_t ta0; /* Alpha value expanded when A==0 (CT16) or always (CT24) */
    bool    aem; /* Alpha expand method: if true and R=G=B=0, output alpha = 0 */
    uint8_t ta1; /* Alpha value expanded when A==1 (CT16) */
} VgsTexa;

typedef struct {
    uint16_t sbp;
    uint8_t  sbw;
    VgsPsm   spsm;
    uint16_t dbp;
    uint8_t  dbw;
    VgsPsm   dpsm;
} VgsBitbltbuf;

typedef struct {
    uint16_t ssax;
    uint16_t ssay;
    uint16_t dsax;
    uint16_t dsay;
    uint8_t  dir; /* Transmission order for LOCAL->LOCAL (0..3) */
} VgsTrxpos;

typedef struct {
    uint16_t rrw; /* Transfer width in pixels */
    uint16_t rrh; /* Transfer height in pixels */
} VgsTrxreg;

typedef struct {
    uint16_t   nloop;
    bool       eop;
    bool       pre;
    uint16_t   prim;
    VgsGifMode flg;
    uint8_t    nreg;     /* 1..16 (raw 0 means 16) */
    uint8_t    regs[16]; /* 4-bit register descriptors */
} VgsGifTag;

/* =========================================================================
 * VitaGS Vertex, Configuration & Telemetry
 * ========================================================================= */

/** Hardware vertex emitted to VitaGXM (36 bytes, 4-byte aligned). */
typedef struct {
    float   x, y, z;       /* GS screen coordinates (pixels after XYOFFSET) + normalized Z [0..1] */
    float   s, t, q;       /* STQ or normalized UV (with q=1.0) */
    uint8_t r, g, b, a;    /* Raw PS2 RGBA (0..255; 0x80 = 1.0 in modulate/alpha) */
    float   fog;           /* Fog factor [0..1] (0 = full fog, 1 = no fog; GS F/255) */
} VgsGpuVertex;

/** VitaGS initialization descriptor. */
typedef struct {
    uint32_t display_width;       /* Logical PS2 display width (default: 640) */
    uint32_t display_height;      /* Logical PS2 display height (default: 448) */
    uint32_t max_tex_cache;       /* Max cached GPU textures (default: 96, max: VGS_MAX_TEX_CACHE) */
    uint32_t max_targets;         /* Max pooled offscreen FBP targets (default: 8, max: VGS_MAX_TARGETS) */
    uint32_t max_batch_verts;     /* CPU vertex batch size before auto-flush (default: 4096) */
    float    offscreen_scale;     /* Scale multiplier for offscreen FBP targets (default: 1.0f; e.g. 0.5f for half-res post-FX) */
    bool     preserve_aspect;     /* false = stretch PS2 viewport to full Vita target (default: false) */
    bool     use_lpddr_textures;  /* false = CDRAM textures (fast), true = LPDDR (more headroom) */
} VgsDesc;

typedef struct {
    uint32_t draw_calls;
    uint32_t vertices_submitted;
    uint32_t primitives_submitted;
    uint32_t gif_packets;
    uint32_t vram_uploads;
    uint32_t vram_upload_bytes;
    uint32_t tex_cache_hits;
    uint32_t tex_cache_misses;
    uint32_t target_switches;
    uint32_t rtt_tex_binds;       /* Draws sampling an offscreen FBP target directly (zero readback) */
    uint32_t pipeline_creates;
    uint32_t opaque_draws;        /* Draws using zero-discard SGX543 Early-Z/HSR shaders */
    uint32_t alphatest_draws;     /* Draws using alpha-test discard shaders */
} VgsStats;

/* =========================================================================
 * Inline GS Register Packing Helpers (matches PS2 GS User's Manual bitfields)
 * ========================================================================= */

static inline uint64_t vgs_pack_prim(VgsPrimType prim, bool iip, bool tme, bool fge,
                                     bool abe, bool aa1, bool fst, uint8_t ctxt, bool fix) {
    return ((uint64_t)(prim & 7u)) |
           ((uint64_t)(iip ? 1u : 0u) << 3) |
           ((uint64_t)(tme ? 1u : 0u) << 4) |
           ((uint64_t)(fge ? 1u : 0u) << 5) |
           ((uint64_t)(abe ? 1u : 0u) << 6) |
           ((uint64_t)(aa1 ? 1u : 0u) << 7) |
           ((uint64_t)(fst ? 1u : 0u) << 8) |
           ((uint64_t)(ctxt & 1u) << 9) |
           ((uint64_t)(fix ? 1u : 0u) << 10);
}

static inline uint64_t vgs_pack_frame(uint16_t fbp, uint8_t fbw, VgsPsm psm, uint32_t fbmsk) {
    return ((uint64_t)(fbp & 0x1FFu)) |
           ((uint64_t)(fbw & 0x3Fu) << 16) |
           ((uint64_t)((uint32_t)psm & 0x3Fu) << 24) |
           ((uint64_t)fbmsk << 32);
}

static inline uint64_t vgs_pack_zbuf(uint16_t zbp, VgsPsm psm, bool zmsk) {
    return ((uint64_t)(zbp & 0x1FFu)) |
           ((uint64_t)((uint32_t)psm & 0xFu) << 24) |
           ((uint64_t)(zmsk ? 1u : 0u) << 32);
}

static inline uint64_t vgs_pack_tex0(uint16_t tbp0, uint8_t tbw, VgsPsm psm,
                                     uint8_t tw, uint8_t th, VgsTcc tcc, VgsTfx tfx,
                                     uint16_t cbp, VgsPsm cpsm, uint8_t csm,
                                     uint8_t csa, uint8_t cld) {
    return ((uint64_t)(tbp0 & 0x3FFFu)) |
           ((uint64_t)(tbw & 0x3Fu) << 14) |
           ((uint64_t)((uint32_t)psm & 0x3Fu) << 20) |
           ((uint64_t)(tw & 0xFu) << 26) |
           ((uint64_t)(th & 0xFu) << 30) |
           ((uint64_t)((uint32_t)tcc & 1u) << 34) |
           ((uint64_t)((uint32_t)tfx & 3u) << 35) |
           ((uint64_t)(cbp & 0x3FFFu) << 37) |
           ((uint64_t)((uint32_t)cpsm & 0xFu) << 51) |
           ((uint64_t)(csm & 1u) << 55) |
           ((uint64_t)(csa & 0x1Fu) << 56) |
           ((uint64_t)(cld & 7u) << 61);
}

static inline uint64_t vgs_pack_clamp(VgsClampMode wms, VgsClampMode wmt,
                                      uint16_t minu, uint16_t maxu,
                                      uint16_t minv, uint16_t maxv) {
    return ((uint64_t)((uint32_t)wms & 3u)) |
           ((uint64_t)((uint32_t)wmt & 3u) << 2) |
           ((uint64_t)(minu & 0x3FFu) << 4) |
           ((uint64_t)(maxu & 0x3FFu) << 14) |
           ((uint64_t)(minv & 0x3FFu) << 24) |
           ((uint64_t)(maxv & 0x3FFu) << 34);
}

static inline uint64_t vgs_pack_alpha(VgsBlendColor a, VgsBlendColor b,
                                      VgsBlendAlpha c, VgsBlendColor d, uint8_t fix) {
    return ((uint64_t)((uint32_t)a & 3u)) |
           ((uint64_t)((uint32_t)b & 3u) << 2) |
           ((uint64_t)((uint32_t)c & 3u) << 4) |
           ((uint64_t)((uint32_t)d & 3u) << 6) |
           ((uint64_t)fix << 32);
}

static inline uint64_t vgs_pack_test(bool ate, VgsAlphaTest atst, uint8_t aref,
                                     VgsAlphaFail afail, bool date, bool datm,
                                     bool zte, VgsDepthTest ztst) {
    return ((uint64_t)(ate ? 1u : 0u)) |
           ((uint64_t)((uint32_t)atst & 7u) << 1) |
           ((uint64_t)aref << 4) |
           ((uint64_t)((uint32_t)afail & 3u) << 12) |
           ((uint64_t)(date ? 1u : 0u) << 14) |
           ((uint64_t)(datm ? 1u : 0u) << 15) |
           ((uint64_t)(zte ? 1u : 0u) << 16) |
           ((uint64_t)((uint32_t)ztst & 3u) << 17);
}

static inline uint64_t vgs_pack_scissor(uint16_t x0, uint16_t x1, uint16_t y0, uint16_t y1) {
    return ((uint64_t)(x0 & 0x7FFu)) |
           ((uint64_t)(x1 & 0x7FFu) << 16) |
           ((uint64_t)(y0 & 0x7FFu) << 32) |
           ((uint64_t)(y1 & 0x7FFu) << 48);
}

static inline uint64_t vgs_pack_xyoffset(uint16_t ofx_12_4, uint16_t ofy_12_4) {
    return ((uint64_t)ofx_12_4) | ((uint64_t)ofy_12_4 << 32);
}

static inline uint64_t vgs_pack_bitbltbuf(uint16_t sbp, uint8_t sbw, VgsPsm spsm,
                                          uint16_t dbp, uint8_t dbw, VgsPsm dpsm) {
    return ((uint64_t)(sbp & 0x3FFFu)) |
           ((uint64_t)(sbw & 0x3Fu) << 16) |
           ((uint64_t)((uint32_t)spsm & 0x3Fu) << 24) |
           ((uint64_t)(dbp & 0x3FFFu) << 32) |
           ((uint64_t)(dbw & 0x3Fu) << 48) |
           ((uint64_t)((uint32_t)dpsm & 0x3Fu) << 56);
}

static inline uint64_t vgs_pack_trxpos(uint16_t ssax, uint16_t ssay,
                                       uint16_t dsax, uint16_t dsay, uint8_t dir) {
    return ((uint64_t)(ssax & 0x7FFu)) |
           ((uint64_t)(ssay & 0x7FFu) << 16) |
           ((uint64_t)(dsax & 0x7FFu) << 32) |
           ((uint64_t)(dsay & 0x7FFu) << 48) |
           ((uint64_t)(dir & 3u) << 59);
}

static inline uint64_t vgs_pack_trxreg(uint16_t rrw, uint16_t rrh) {
    return ((uint64_t)(rrw & 0xFFFu)) | ((uint64_t)(rrh & 0xFFFu) << 32);
}

static inline uint64_t vgs_pack_xyz2(uint16_t x_12_4, uint16_t y_12_4, uint32_t z) {
    return ((uint64_t)x_12_4) | ((uint64_t)y_12_4 << 16) | ((uint64_t)z << 32);
}

static inline uint64_t vgs_pack_xyzf2(uint16_t x_12_4, uint16_t y_12_4, uint32_t z24, uint8_t fog) {
    return ((uint64_t)x_12_4) |
           ((uint64_t)y_12_4 << 16) |
           ((uint64_t)(z24 & 0xFFFFFFu) << 32) |
           ((uint64_t)fog << 56);
}

static inline uint64_t vgs_pack_rgbaq(uint8_t r, uint8_t g, uint8_t b, uint8_t a, float q) {
    uint32_t qbits = 0;
    union { float f; uint32_t u; } conv;
    conv.f = q;
    qbits = conv.u;
    return ((uint64_t)r) | ((uint64_t)g << 8) | ((uint64_t)b << 16) |
           ((uint64_t)a << 24) | ((uint64_t)qbits << 32);
}

static inline uint64_t vgs_pack_st(float s, float t) {
    union { float f; uint32_t u; } cs, ct;
    cs.f = s;
    ct.f = t;
    return ((uint64_t)cs.u) | ((uint64_t)ct.u << 32);
}

static inline uint64_t vgs_pack_uv(uint16_t u_10_4, uint16_t v_10_4) {
    return ((uint64_t)(u_10_4 & 0x3FFFu)) | ((uint64_t)(v_10_4 & 0x3FFFu) << 16);
}

#ifdef __cplusplus
}
#endif

#endif /* VITAGS_TYPES_H */
