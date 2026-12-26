/* SPDX-License-Identifier: MIT */
#include "vitags/vitags.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    VgsDesc d;
    vgs_desc_defaults(&d);
    assert(vgs_init(&d) == VGS_OK);

    /* Dual context isolation */
    vgs_write_reg(VGS_REG_FRAME_1, vgs_pack_frame(0u, 10u, VGS_PSM_CT32, 0u));
    vgs_write_reg(VGS_REG_FRAME_2, vgs_pack_frame(200u, 4u, VGS_PSM_CT16, 0xFF000000u));
    assert(vgs_get_frame(0)->fbp == 0u && vgs_get_frame(0)->fbw == 10u);
    assert(vgs_get_frame(1)->fbp == 200u && vgs_get_frame(1)->psm == VGS_PSM_CT16);

    /* Shader tier selection: verify opaque zero-discard vs alpha-test vs full TFX/REGION */
    vgs_write_reg(VGS_REG_PRIM, vgs_pack_prim(VGS_PRIM_TRIANGLE, true, false, false, false, false, false, 0u, false));
    vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(false, VGS_ATST_ALWAYS, 0u, VGS_AFAIL_KEEP, false, false, true, VGS_ZTST_GEQUAL));
    assert(vgs_select_shader_tier() == VGS_SHADER_UNTEX_OPAQUE);

    /* ATE=1 + ATST=ALWAYS still selects zero-discard opaque tier! */
    vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(true, VGS_ATST_ALWAYS, 0x40u, VGS_AFAIL_KEEP, false, false, true, VGS_ZTST_GEQUAL));
    assert(vgs_select_shader_tier() == VGS_SHADER_UNTEX_OPAQUE);

    /* ATE=1 + ATST=GREATER selects alpha-test tier */
    vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(true, VGS_ATST_GREATER, 0x40u, VGS_AFAIL_KEEP, false, false, true, VGS_ZTST_GEQUAL));
    assert(vgs_select_shader_tier() == VGS_SHADER_UNTEX_ATEST);

    /* Textured MODULATE without region clamp -> MOD tier */
    vgs_write_reg(VGS_REG_PRIM, vgs_pack_prim(VGS_PRIM_TRIANGLE, true, true, false, false, false, false, 0u, false));
    vgs_write_reg(VGS_REG_TEX0_1, vgs_pack_tex0(64u, 1u, VGS_PSM_CT32, 6u, 6u, VGS_TCC_RGBA, VGS_TFX_MODULATE, 0u, VGS_PSM_CT32, 0u, 0u, 0u));
    vgs_write_reg(VGS_REG_CLAMP_1, vgs_pack_clamp(VGS_CLAMP_REPEAT, VGS_CLAMP_CLAMP, 0u, 0u, 0u, 0u));
    assert(vgs_select_shader_tier() == VGS_SHADER_MOD_ATEST);

    vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(false, VGS_ATST_ALWAYS, 0u, VGS_AFAIL_KEEP, false, false, true, VGS_ZTST_GEQUAL));
    assert(vgs_select_shader_tier() == VGS_SHADER_MOD_OPAQUE);

    /* REGION_REPEAT or HIGHLIGHT upgrades automatically to FULL opaque (still zero discard!) */
    vgs_write_reg(VGS_REG_CLAMP_1, vgs_pack_clamp(VGS_CLAMP_REGION_REPEAT, VGS_CLAMP_REPEAT, 31u, 64u, 0u, 0u));
    assert(vgs_select_shader_tier() == VGS_SHADER_FULL_OPAQUE);

    /* PRMODECONT = 0 switches attributes to PRMODE while keeping PRIM.prim */
    vgs_write_reg(VGS_REG_PRMODE, vgs_pack_prim(VGS_PRIM_POINT, false, false, true, true, false, false, 1u, false));
    vgs_write_reg(VGS_REG_PRMODECONT, 0ull);
    const VgsPrim *eff = vgs_get_active_prim();
    assert(eff->prim == VGS_PRIM_TRIANGLE);
    assert(eff->tme == false && eff->fge == true && eff->abe == true && eff->ctxt == 1u);

    /* Context 2 alpha & scissor decoding */
    vgs_write_reg(VGS_REG_ALPHA_2, vgs_pack_alpha(VGS_BLEND_CS, VGS_BLEND_ZERO, VGS_BLEND_FIX, VGS_BLEND_CD, 0x40u));
    assert(vgs_get_alpha(1)->c == VGS_BLEND_FIX && vgs_get_alpha(1)->fix == 0x40u);
    vgs_write_reg(VGS_REG_SCISSOR_2, vgs_pack_scissor(10u, 310u, 20u, 220u));
    assert(vgs_get_scissor(1)->x0 == 10u && vgs_get_scissor(1)->x1 == 310u);
    assert(vgs_get_scissor(1)->y0 == 20u && vgs_get_scissor(1)->y1 == 220u);

    vgs_shutdown();
    printf("test_vgs_state: ALL PASSED\n");
    return 0;
}
