# VitaGS

Clean-room, MIT-licensed **PlayStation 2 Graphics Synthesizer (GS), GIF, and VIF/VU1** translation library built on [VitaGXM](https://github.com/hypnomalice/VitaGXM) for native PS Vita ports, decompilations, and static recompilations (`PS2Recomp`).

## Features
- **Dual-Context PS2 GS State Machine (`CONTEXT_1` / `CONTEXT_2`)**: Raw 64-bit register dispatch (`vgs_write_reg`) plus typed C11 setters for `PRIM`, `PRMODECONT`, `PRMODE`, `FRAME`, `ZBUF`, `TEX0`, `TEX1`, `CLAMP`, `ALPHA`, `TEST`, `SCISSOR`, `XYOFFSET`, `FOGCOL`, `TEXA`, `PABE`, `FBA`, `BITBLTBUF`, `TRXPOS`, `TRXREG`, `TRXDIR`, and `HWREG`.
- **PS2 GIF Packet Stream Decoder (`vitags_gif.h`)**: Full `PACKED` (including `A+D` and `ADC` bit 111 kick suppression), `REGLIST`, and `IMAGE` (`HWREG` VRAM uploads) parsing, with automatic `SPRITE` → quad, `TRIFAN`, `LINE`, and `POINT` triangulation.
- **Exact 4 MiB GS VRAM Swizzle & Texture/CLUT Cache (`vitags_vram.h`)**: Bijective PS2 page/block/column swizzling for `PSMCT32`, `PSMCT24`, `PSMCT16`, `PSMCT16S`, `PSMT8`, `PSMT4`, `PSMT8H`, `PSMT4HL`, and `PSMT4HH`, with `CSM1` 32-entry block-swapped and `CSM2` linear CLUT decoding, `TEXA` (`TA0`/`TA1`/`AEM`) alpha expansion, `LOCAL→LOCAL` copies, and an LRU `VitaGXM` texture cache.
- **Logical Offscreen `FBP` Render-Target Pool (Zero-Readback RTT)**: Automatically maps offscreen `FRAME` targets to pooled `VgxmTarget` surfaces (with configurable `offscreen_scale` for half-res PS2 post-FX) and binds them directly as textures when `TEX0.TBP0` references an offscreen `FBP`.
- **Pre-Baked 8 KiB SGX543 Shader Bank (`psp2cgc -O3`)**: 7 MIT Cg shaders covering PS2 `STQ` perspective correction, `UV` texel coords, `MODULATE` (`0x80 = 1.0` 2× scaling), `DECAL`, `HIGHLIGHT`, `HIGHLIGHT2`, `TCC`, `FOG`, `REGION_CLAMP`/`REGION_REPEAT`, and `ATST` — isolating `discard` to alpha-test shaders so opaque geometry preserves SGX543 TBDR Early-Z/HSR.
- **NEON-Accelerated VIF Unpack & VU1 Helper (`vitags_vu.h`)**: Unpacks `S_32..V4_5` VIF streams and provides ARM NEON 4×4 matrix transform, PS2 reversed-Z screen projection (with `ADC` near-plane clipping), and PS2 `0x80`-scaled diffuse lighting.

## PS2 Hardware Caveats on PS Vita (Honest Compatibility Matrix)
| GS Feature | VitaGS Behavior | Notes |
| --- | --- | --- |
| `MODULATE`/`DECAL`/`HIGHLIGHT`/`HIGHLIGHT2`, `STQ`/`UV`, `FOG` | **Native & Fast** | Single-pass pre-baked `.gxp` bank; zero `discard` on opaque draws. |
| `ALPHA` `(A-B)*C>>7 + D` (standard, additive, subtractive, `FIX`) | **Native & Fast** | `FIX` alpha is routed through fragment alpha to avoid SGX543 constant-factor limits. |
| `ATST` (`AFAIL = KEEP`) | **Native** | Tested against raw PS2 `0..255` alpha prior to `0x80→1.0` blend scaling. |
| `AFAIL = FB_ONLY / ZB_ONLY / RGB_ONLY` | **2-Pass Fallback** | Handled automatically when used. |
| Offscreen `FBP` bloom / shadows / reflections | **Logical RTT Pool** | Zero CPU readback when `TBP0 == FBP * 32`; tune `offscreen_scale` for fillrate. |
| Raw VRAM page reinterpretation (e.g., CT32→T8 aliasing) | **Per-Game Hook** | SGX543 TBDR cannot cheaply read back live FBOs every draw; use game-level hooks. |
| `DATE` (Destination Alpha Test) & sub-byte `FBMASK` | **Approximate** | Byte-level `RGBA` color masks are native; per-bit `FBMASK` and `DATE` require custom passes. |
| VU0/VU1 custom microcode | **Caller / Recomp** | Use `PS2Recomp` output or `vitags_vu.h` HLE helpers. |

## Building (VitaSDK)
```bash
cmake -B build \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cmake --install build --prefix "$VITASDK/arm-vita-eabi"
```

Pass `-DVITAGS_VITAGXM_DIR=/path/to/VitaGXM` if `VitaGXM` is not yet installed in `$VITASDK`, and `-DVITAGS_BUILD_EXAMPLES=ON` to build `VitaGS_SelfTest.vpk` (`VGSST0001`).

## License
MIT — see [LICENSE](LICENSE).
