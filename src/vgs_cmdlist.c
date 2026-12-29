/* SPDX-License-Identifier: MIT */
#include "vgs_internal.h"
#include <stdlib.h>
#include <string.h>

struct VgsCmdList {
    bool     recording;
    bool     valid;
    uint32_t draw_count;
    uint32_t opaque_draws;
    uint32_t alphatest_draws;
    uint32_t vert_count;
    size_t   cmd_ring_bytes;
    size_t   transient_bytes;
#ifndef VITAGS_HOST_ONLY
    VgxmDeferredCtx *dctx;
    VgxmCmdList      gxm_cl;
#endif
};

VgsCmdList *vgs_cmdlist_create(size_t cmd_ring_bytes, size_t transient_bytes) {
    if (!g_vgs.initialized) return NULL;

    VgsCmdList *cl = (VgsCmdList *)calloc(1u, sizeof(VgsCmdList));
    if (!cl) return NULL;

    cl->cmd_ring_bytes  = cmd_ring_bytes;
    cl->transient_bytes = transient_bytes;

#ifndef VITAGS_HOST_ONLY
    VgxmDeferredDesc dd;
    vgxm_deferred_desc_defaults(&dd);
    if (cmd_ring_bytes > 0u) {
        size_t vdm  = cmd_ring_bytes / 8u;
        size_t vtx  = (cmd_ring_bytes * 5u) / 8u;
        size_t frag = (cmd_ring_bytes > vdm + vtx) ? (cmd_ring_bytes - vdm - vtx) : 0u;
        if (vdm  < 16u * 1024u) vdm  = 16u * 1024u;
        if (vtx  < 32u * 1024u) vtx  = 32u * 1024u;
        if (frag < 32u * 1024u) frag = 32u * 1024u;
        dd.vdm_bytes      = (uint32_t)vdm;
        dd.vertex_bytes   = (uint32_t)vtx;
        dd.fragment_bytes = (uint32_t)frag;
    }
    if (transient_bytes > 0u) {
        dd.transient_bytes = (uint32_t)transient_bytes;
    }

    cl->dctx = vgxm_deferred_create(&dd);
    if (!cl->dctx) {
        free(cl);
        return NULL;
    }
    vgxm_cmdlist_reset(&cl->gxm_cl);
#endif

    return cl;
}

void vgs_cmdlist_destroy(VgsCmdList *cl) {
    if (!cl) return;
    if (g_vgs.active_cmdlist == cl) {
        g_vgs.active_cmdlist = NULL;
        g_vgs.batch_count    = 0u;
        g_vgs.batch_is_quads = false;
    }
#ifndef VITAGS_HOST_ONLY
    if (cl->dctx) {
        if (cl->recording) {
            VgxmCmdList discard;
            (void)vgxm_cmdlist_end(cl->dctx, &discard);
            cl->recording = false;
        }
        vgxm_deferred_destroy(cl->dctx);
        cl->dctx = NULL;
    }
#endif
    free(cl);
}

VgsResult vgs_cmdlist_begin_record(VgsCmdList *cl) {
    if (!g_vgs.initialized) return VGS_ERR_NOT_INIT;
    if (!cl || cl->recording || g_vgs.active_cmdlist != NULL) {
        return VGS_ERR_INVALID_ARG;
    }

    /* Flush any pending immediate draws before switching into deferred capture mode */
    if (g_vgs.batch_count > 0u) {
        vgs_flush();
    }

    cl->valid           = false;
    cl->draw_count      = 0u;
    cl->opaque_draws    = 0u;
    cl->alphatest_draws = 0u;
    cl->vert_count      = 0u;

#ifndef VITAGS_HOST_ONLY
    if (!cl->dctx) return VGS_ERR_INVALID_ARG;
    vgxm_cmdlist_reset(&cl->gxm_cl);
    if (vgxm_cmdlist_begin(cl->dctx) != VGXM_OK) {
        return VGS_ERR_GXM;
    }
#endif

    cl->recording        = true;
    g_vgs.active_cmdlist = cl;
    g_vgs.batch_verts    = g_vgs.cpu_batch_verts;
    g_vgs.batch_cap      = g_vgs.desc.max_batch_verts;
    g_vgs.batch_count    = 0u;
    g_vgs.batch_is_quads = false;
    return VGS_OK;
}

static bool record_batch_into_cmdlist(VgsCmdList *cl, const VgsGpuVertex *verts,
                                      uint32_t vert_count, bool is_quads) {
    if (!cl || !cl->recording || !verts || vert_count == 0u) return false;

#ifndef VITAGS_HOST_ONLY
    if (!cl->dctx) return false;
    bool is_atest = false;
    uint32_t emitted = vgs_backend_record_batch(cl->dctx, verts, vert_count, is_quads, &is_atest);
    if (emitted == 0u) return false;
    cl->draw_count += emitted;
    cl->vert_count += vert_count;
    if (is_atest) cl->alphatest_draws++;
    else          cl->opaque_draws++;
    return true;
#else
    (void)is_quads;
    const VgsPrim *p = vgs_effective_prim();
    const VgsContextState *c = &g_vgs.ctx[p->ctxt & 1u];
    VgsShaderTier tier = vgs_select_shader_tier();
    bool is_atest = (tier == VGS_SHADER_UNTEX_ATEST ||
                     tier == VGS_SHADER_MOD_ATEST ||
                     tier == VGS_SHADER_FULL_ATEST);
    uint32_t emitted = 1u;
    if (c->test.ate && c->test.atst != VGS_ATST_ALWAYS && c->test.afail != VGS_AFAIL_KEEP) {
        emitted = 2u;
    }
    cl->draw_count += emitted;
    cl->vert_count += vert_count;
    if (is_atest) cl->alphatest_draws++;
    else          cl->opaque_draws++;
    return true;
#endif
}

void vgs_cmdlist_record_from_flush(VgsCmdList *cl, const VgsGpuVertex *verts,
                                   uint32_t vert_count, bool is_quads) {
    (void)record_batch_into_cmdlist(cl, verts, vert_count, is_quads);
}

VgsResult vgs_cmdlist_submit_batch(VgsCmdList *cl, const VgsGpuVertex *verts,
                                   uint32_t vert_count, bool is_quads) {
    if (!g_vgs.initialized) return VGS_ERR_NOT_INIT;
    if (!cl || !cl->recording || !verts || vert_count == 0u) {
        return VGS_ERR_INVALID_ARG;
    }
    if (is_quads && (vert_count % 4u) != 0u) {
        return VGS_ERR_INVALID_ARG;
    }

    /* Flush any staged GS vertices first so ordering with kick/GIF calls is preserved */
    if (g_vgs.active_cmdlist == cl && g_vgs.batch_count > 0u) {
        vgs_flush();
    }

    return record_batch_into_cmdlist(cl, verts, vert_count, is_quads) ? VGS_OK : VGS_ERR_GXM;
}

VgsResult vgs_cmdlist_end_record(VgsCmdList *cl) {
    if (!g_vgs.initialized) return VGS_ERR_NOT_INIT;
    if (!cl || !cl->recording) return VGS_ERR_INVALID_ARG;

    if (g_vgs.active_cmdlist == cl) {
        if (g_vgs.batch_count > 0u) {
            vgs_flush();
        }
        g_vgs.active_cmdlist = NULL;
    }
    cl->recording = false;

#ifndef VITAGS_HOST_ONLY
    if (!cl->dctx) return VGS_ERR_INVALID_ARG;
    if (vgxm_cmdlist_end(cl->dctx, &cl->gxm_cl) != VGXM_OK) {
        cl->valid = false;
        return VGS_ERR_GXM;
    }
    cl->valid = vgxm_cmdlist_is_valid(&cl->gxm_cl);
    return cl->valid ? VGS_OK : VGS_ERR_GXM;
#else
    cl->valid = true;
    return VGS_OK;
#endif
}

void vgs_cmdlist_reset(VgsCmdList *cl) {
    if (!cl) return;
    if (g_vgs.active_cmdlist == cl) {
        g_vgs.active_cmdlist = NULL;
        g_vgs.batch_count    = 0u;
        g_vgs.batch_is_quads = false;
    }
#ifndef VITAGS_HOST_ONLY
    if (cl->recording && cl->dctx) {
        VgxmCmdList discard;
        (void)vgxm_cmdlist_end(cl->dctx, &discard);
    }
    vgxm_cmdlist_reset(&cl->gxm_cl);
#endif
    cl->recording       = false;
    cl->valid           = false;
    cl->draw_count      = 0u;
    cl->opaque_draws    = 0u;
    cl->alphatest_draws = 0u;
    cl->vert_count      = 0u;
}

VgsResult vgs_cmdlist_execute(const VgsCmdList *cl) {
    if (!g_vgs.initialized) return VGS_ERR_NOT_INIT;
    if (!g_vgs.in_frame || g_vgs.active_cmdlist != NULL) return VGS_ERR_INVALID_ARG;
    if (!cl || !cl->valid || cl->recording) return VGS_ERR_INVALID_ARG;

    /* Preserve draw ordering: flush any queued immediate draws before executing the list */
    if (g_vgs.batch_count > 0u) {
        vgs_flush();
    }

#ifndef VITAGS_HOST_ONLY
    if (!vgxm_cmdlist_is_valid(&cl->gxm_cl)) return VGS_ERR_INVALID_ARG;
    VgsResult res = vgs_backend_execute_cmdlist(&cl->gxm_cl);
    if (res != VGS_OK) return res;
#endif

    g_vgs.stats.draw_calls      += cl->draw_count;
    g_vgs.stats.opaque_draws    += cl->opaque_draws;
    g_vgs.stats.alphatest_draws += cl->alphatest_draws;
    return VGS_OK;
}

bool vgs_cmdlist_is_valid(const VgsCmdList *cl) {
    if (!cl || !cl->valid || cl->recording) return false;
#ifndef VITAGS_HOST_ONLY
    return vgxm_cmdlist_is_valid(&cl->gxm_cl);
#else
    return true;
#endif
}

uint32_t vgs_cmdlist_draw_count(const VgsCmdList *cl) {
    return cl ? cl->draw_count : 0u;
}
