# Changelog

## 1.0.1
- Enable `-Werror` on VitaSDK builds and fix GCC 15 `vita-elf-create` segment-overlap in `01_gs_selftest` via `-ffunction-sections -fdata-sections -Wl,--gc-sections`.

## 1.0.0 — Initial Release
- Complete PS2 GS dual-context (`CONTEXT_1` / `CONTEXT_2`) register state machine and raw 64-bit register dispatch.
- PS2 GIF packet parser (`PACKED`, `REGLIST`, `IMAGE`) with `A+D`, `ADC` kick suppression, and primitive triangulation (`POINT`, `LINE`, `LINESTRIP`, `TRIANGLE`, `TRISTRIP`, `TRIFAN`, `SPRITE`).
- Bijective 4 MiB GS VRAM swizzle/deswizzle engine for `PSMCT32`, `PSMCT24`, `PSMCT16`, `PSMCT16S`, `PSMT8`, `PSMT4`, `PSMT8H`, `PSMT4HL`, `PSMT4HH` with `CSM1`/`CSM2` CLUTs and `TEXA` expansion.
- `VitaGXM` hardware backend with pre-baked 7-shader `.gxb` bank (7,344 bytes, compiled with `psp2cgc -O3`), pipeline cache, LRU texture cache, CLUT cache, logical offscreen `FBP` render-target pool (zero-readback RTT), and 2-pass `AFAIL` fallback.
- ARM NEON `VIF` unpack and `VU1` transform/projection/lighting helpers (`vitags_vu.h`).
- 4 host unit test suites (`-DVITAGS_HOST_ONLY`) and PS Vita self-test VPK (`VGSST0001`).
