/* SPDX-License-Identifier: MIT */
#include "vitags/vitags.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_uninitialized_and_null_guards(void) {
    assert(vgs_cmdlist_create(0u, 0u) == NULL);
    assert(!vgs_cmdlist_is_valid(NULL));
    assert(vgs_cmdlist_draw_count(NULL) == 0u);
    assert(vgs_cmdlist_begin_record(NULL) == VGS_ERR_NOT_INIT);
    assert(vgs_cmdlist_end_record(NULL) == VGS_ERR_NOT_INIT);
    assert(vgs_cmdlist_execute(NULL) == VGS_ERR_NOT_INIT);
    vgs_cmdlist_reset(NULL);
    vgs_cmdlist_destroy(NULL);
}

static void test_pass_capture_batch_and_replay(void) {
    VgsDesc d;
    vgs_desc_defaults(&d);
    assert(vgs_init(&d) == VGS_OK);

    VgsCmdList *cl  = vgs_cmdlist_create(256u * 1024u, 256u * 1024u);
    VgsCmdList *cl2 = vgs_cmdlist_create(0u, 0u);
    assert(cl != NULL && cl2 != NULL);
    assert(!vgs_cmdlist_is_valid(cl));
    assert(vgs_cmdlist_draw_count(cl) == 0u);

    VgsGpuVertex tri[3];
    VgsGpuVertex quad[4];
    memset(tri, 0, sizeof(tri));
    memset(quad, 0, sizeof(quad));

    /* Error paths before begin_record */
    assert(vgs_cmdlist_end_record(cl) == VGS_ERR_INVALID_ARG);
    assert(vgs_cmdlist_submit_batch(cl, tri, 3u, false) == VGS_ERR_INVALID_ARG);
    assert(vgs_cmdlist_execute(cl) == VGS_ERR_INVALID_ARG);

    /* Ahead-of-time static pass recording (outside vgs_begin_frame) */
    vgs_write_reg(VGS_REG_XYOFFSET_1, vgs_pack_xyoffset(0u, 0u));
    vgs_write_reg(VGS_REG_PRIM, vgs_pack_prim(VGS_PRIM_TRIANGLE, true, false, false, false, false, false, 0u, false));
    vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(false, VGS_ATST_ALWAYS, 0u, VGS_AFAIL_KEEP, false, false, true, VGS_ZTST_GEQUAL));
    vgs_set_rgbaq(0x80u, 0x80u, 0x80u, 0x80u, 1.0f);

    assert(vgs_cmdlist_begin_record(cl) == VGS_OK);
    assert(vgs_cmdlist_begin_record(cl) == VGS_ERR_INVALID_ARG);  /* double begin */
    assert(vgs_cmdlist_begin_record(cl2) == VGS_ERR_INVALID_ARG); /* concurrent second cmdlist */
    assert(!vgs_cmdlist_is_valid(cl));

    /* Invalid direct batch args */
    assert(vgs_cmdlist_submit_batch(cl, NULL, 3u, false) == VGS_ERR_INVALID_ARG);
    assert(vgs_cmdlist_submit_batch(cl, tri, 0u, false) == VGS_ERR_INVALID_ARG);
    assert(vgs_cmdlist_submit_batch(cl, tri, 3u, true) == VGS_ERR_INVALID_ARG); /* quad must be multiple of 4 */

    /* 1) Capture via normal GS vertex kicks (opaque triangle -> 1 draw) */
    vgs_kick_xyz2(0u, 0u, 100u);
    vgs_kick_xyz2(160u, 0u, 100u);
    vgs_kick_xyz2(0u, 160u, 100u);

    /* 2) Direct static quad batch (flushes previous triangle first -> +1 opaque draw) */
    assert(vgs_cmdlist_submit_batch(cl, quad, 4u, true) == VGS_OK);

    /* 3) Alpha-test + AFAIL=FB_ONLY two-pass batch -> +2 hardware draws, 1 alphatest batch */
    vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(true, VGS_ATST_GREATER, 0x40u, VGS_AFAIL_FB_ONLY, false, false, true, VGS_ZTST_GEQUAL));
    assert(vgs_cmdlist_submit_batch(cl, tri, 3u, false) == VGS_OK);
    vgs_write_reg(VGS_REG_TEST_1, vgs_pack_test(false, VGS_ATST_ALWAYS, 0u, VGS_AFAIL_KEEP, false, false, true, VGS_ZTST_GEQUAL));

    assert(vgs_cmdlist_draw_count(cl) == 4u);
    assert(!vgs_cmdlist_is_valid(cl));

    assert(vgs_cmdlist_end_record(cl) == VGS_OK);
    assert(vgs_cmdlist_is_valid(cl));
    assert(vgs_cmdlist_draw_count(cl) == 4u);

    /* Cannot execute outside vgs_begin_frame */
    assert(vgs_cmdlist_execute(cl) == VGS_ERR_INVALID_ARG);

    /* Replay across 2 frames interleaved with immediate draws */
    for (int f = 0; f < 2; ++f) {
        assert(vgs_begin_frame(true, 0u, 0u, 0u, 255u, true, 0.0f) == VGS_OK);

        /* Immediate draw before replay (queued, then auto-flushed by execute) */
        vgs_kick_xyz2(0u, 0u, 200u);
        vgs_kick_xyz2(320u, 0u, 200u);
        vgs_kick_xyz2(0u, 320u, 200u);

        assert(vgs_cmdlist_execute(cl) == VGS_OK);

        /* Immediate draw after replay */
        vgs_kick_xyz2(16u, 16u, 300u);
        vgs_kick_xyz2(64u, 16u, 300u);
        vgs_kick_xyz2(16u, 64u, 300u);
        vgs_flush();

        VgsStats st;
        vgs_get_stats(&st);
        /* 1 immediate + 4 cmdlist + 1 immediate = 6 draws; 1 + 2 + 1 = 4 opaque; 1 alphatest */
        assert(st.draw_calls == 6u);
        assert(st.opaque_draws == 4u);
        assert(st.alphatest_draws == 1u);

        assert(vgs_end_frame() == VGS_OK);
    }

    /* Re-recording inside an active frame flushes pending immediate draws BEFORE capturing */
    assert(vgs_begin_frame(true, 0u, 0u, 0u, 255u, true, 0.0f) == VGS_OK);
    vgs_kick_xyz2(0u, 0u, 100u);
    vgs_kick_xyz2(80u, 0u, 100u);
    vgs_kick_xyz2(0u, 80u, 100u);

    assert(vgs_cmdlist_begin_record(cl) == VGS_OK);
    assert(vgs_cmdlist_draw_count(cl) == 0u);
    assert(vgs_cmdlist_execute(cl2) == VGS_ERR_INVALID_ARG); /* cannot execute while recording */

    vgs_kick_xyz2(0u, 0u, 150u);
    vgs_kick_xyz2(80u, 0u, 150u);
    vgs_kick_xyz2(0u, 80u, 150u);
    assert(vgs_cmdlist_end_record(cl) == VGS_OK);
    assert(vgs_cmdlist_is_valid(cl));
    assert(vgs_cmdlist_draw_count(cl) == 1u);

    /* Only the pre-record immediate draw ran so far (1); executing adds +1 -> 2 */
    VgsStats st;
    vgs_get_stats(&st);
    assert(st.draw_calls == 1u);
    assert(vgs_cmdlist_execute(cl) == VGS_OK);
    vgs_get_stats(&st);
    assert(st.draw_calls == 2u);

    /* Reset invalidates list */
    vgs_cmdlist_reset(cl);
    assert(!vgs_cmdlist_is_valid(cl));
    assert(vgs_cmdlist_draw_count(cl) == 0u);
    assert(vgs_cmdlist_execute(cl) == VGS_ERR_INVALID_ARG);

    assert(vgs_end_frame() == VGS_OK);

    /* Destroying while recording clears active_cmdlist cleanly */
    assert(vgs_cmdlist_begin_record(cl2) == VGS_OK);
    vgs_cmdlist_destroy(cl2);
    assert(vgs_cmdlist_begin_record(cl) == VGS_OK);
    vgs_cmdlist_destroy(cl);

    vgs_shutdown();
}

int main(void) {
    test_uninitialized_and_null_guards();
    test_pass_capture_batch_and_replay();
    printf("test_vgs_cmdlist: ALL PASSED\n");
    return 0;
}
