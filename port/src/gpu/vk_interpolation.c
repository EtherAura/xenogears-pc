/*
 * The Vulkan device's side of smooth motion (interpolation.c; vk_internal.h):
 * the captures of the hi-res copy at each endpoint, kept immutable (frozen
 * versions, the source canvas and its cache, on the device or, short of
 * room, in system memory), and the replay that draws a picture between two
 * native frames from a snapshot's draws into a canvas of its own, for the
 * present pass (interpolationRender).
 */

#include "vk_internal.h"
#include "system/env.h"

/* After a full drain, when the menu has reset the timeline or the device
 * is shutting down. Refresh the descriptors before using the device again. */
void interpolationReleaseImages(void) {
    for (int i = 0; i <= INTERP_FRAMES; i++)
        destroyImage(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i]);
    memset(vk.interpolationSystem, 0, sizeof(vk.interpolationSystem));
    for (int i = 0; i < INTERP_FRAMES * INTERP_FREEZES; i++) {
        destroyImage(&vk.interpolationFrozen[i], &vk.interpolationFrozenMemory[i], &vk.interpolationFrozenView[i]);
        vk.interpolationFrozenW[i] = vk.interpolationFrozenH[i] = vk.interpolationFrozenN[i] = 0;
    }
    destroyImage(&vk.interpolationCache, &vk.interpolationCacheMemory, &vk.interpolationCacheView);
    destroyImage(&vk.interpolationSource, &vk.interpolationSourceMemory, &vk.interpolationSourceView);
    vk.interpolationW = vk.interpolationH = vk.interpolationN = 0;
    vk.interpolationCanvasW = vk.interpolationCanvasH = 0;
    vk.interpolationSourceW = vk.interpolationSourceH = 0;
}

void interpolationSets(void) {
    for (int k = 0; k < FRAMES; k++) {
        FrameCtx* f = &vk.frames[k];
        for (int s = 0; s < INTERP_SETS; s++) {
            /* The context's spans and pack cache are shared. The pack
             * buffer binding is also updated by resWriteSet on resize. */
            const uint32_t shared[] = {0, 1, RESIDENT_BINDING};
            VkCopyDescriptorSet copy[3];
            for (int i = 0; i < 3; ++i) {
                copy[i] = (VkCopyDescriptorSet){.sType = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET};
                copy[i].srcSet = f->set; copy[i].srcBinding = shared[i];
                copy[i].dstSet = f->interpolationSet[s]; copy[i].dstBinding = shared[i];
                copy[i].descriptorCount = 1;
            }
            vkUpdateDescriptorSets(vk.device, 0, NULL, 3, copy);
            VkImageView targetView = s>=INTERP_FRAMES+2 ? vk.interpolationFrozenView[s-INTERP_FRAMES-2] : s==INTERP_FRAMES+1 ? vk.interpolationSourceView : vk.interpolationView[s];
            VkDescriptorImageInfo target = {VK_NULL_HANDLE,targetView?targetView:vk.dummy32View,VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo cache = {VK_NULL_HANDLE, vk.interpolationCacheView?vk.interpolationCacheView:vk.dummy32View, VK_IMAGE_LAYOUT_GENERAL};
            VkImageView sourceView=s==INTERP_FRAMES+1?vk.interpolationView[INTERP_FRAMES]:vk.interpolationSourceView;
            VkDescriptorImageInfo source = {VK_NULL_HANDLE,sourceView?sourceView:vk.dummy32View,VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo unused16 = {VK_NULL_HANDLE, vk.scratchView, VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo move = {VK_NULL_HANDLE,vk.hiScratchView?vk.hiScratchView:vk.dummy32View,VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo wide16 = {VK_NULL_HANDLE, vk.wideView, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet w[7];
            for (int b = 2; b < SET_BINDINGS; ++b) {
                w[b - 2] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                w[b - 2].dstSet = f->interpolationSet[s]; w[b - 2].dstBinding = (uint32_t)b;
                w[b - 2].descriptorCount = 1;
                w[b - 2].descriptorType = (vk.storageLimit4 && (b == 2 || b >= 5)) ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                                                                                   : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                w[b - 2].pImageInfo = b == 2 ? &wide16 : b == 4 ? &source : b == 5 ? &unused16 : b == 6 ? &cache : b == 7 ? &move : &target;
            }
            if (s >= INTERP_FRAMES + 1) { vkUpdateDescriptorSets(vk.device,6,w,0,NULL); continue; }
            w[6] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w[6].dstSet = f->interpolationPicture[s]; w[6].descriptorCount = 1;
            w[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w[6].pImageInfo = &target;
            vkUpdateDescriptorSets(vk.device, 7, w, 0, NULL);
        }
    }
}

static int interpolationImages(int w, int h, int n, int wide, int capture, int fw, int fh, int mw, int mh);
/* A picture between's scene draws (interpolationRender): the depth builds'
 * set 1, the replay canvas's depth image; VK_NULL_HANDLE otherwise. */
static VkDescriptorSet interpolationDepthSet;
static void interpolationPassClip(VkCommandBuffer cmd, VkDescriptorSet set, VkPipeline pipeline,
                              const void* constants, int bytes, int w, int h, uint32_t first, uint32_t count, const InterpFrame* replay, const VRect* clip) {
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent = (VkExtent2D){(uint32_t)w, (uint32_t)h}; ri.layerCount = 1;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiPipelineFor(pipeline));
    VkDescriptorSet sets[2] = {set, vk.effectSet};
    if (interpolationDepthSet != VK_NULL_HANDLE) sets[1] = interpolationDepthSet;
    /* The utility shader declares its source in set 1 even for a native
     * replicate pass. Bind it explicitly, rather than inherit an old draw. */
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiLayout, 0,
                            pipeline == vk.hiUtilPipeline || interpolationDepthSet != VK_NULL_HANDLE ? 2 : 1, sets, 0, NULL);
    VkViewport viewport = {0, 0, (float)w, (float)h, 0, 1};
    if (replay) {
        const HiDrawConstants* c = constants;
        viewport.width = (float)c->targetW; viewport.height = (float)c->targetH;
    }
    VkRect2D scissor = {{0, 0}, {(uint32_t)w, (uint32_t)h}};
    if (clip) {
        int n = ((const HiDrawConstants*)constants)->rasterScale; /* clip: 1x pixels */
        scissor.offset = (VkOffset2D){clip->x0*n,clip->y0*n};
        scissor.extent = (VkExtent2D){(uint32_t)(clip->x1-clip->x0+1)*n,(uint32_t)(clip->y1-clip->y0+1)*n};
    }
    vkCmdSetViewport(cmd, 0, 1, &viewport); vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, vk.hiLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, (uint32_t)bytes, constants);
    vkCmdDraw(cmd, count, 1, first, 0);
    vkCmdEndRendering(cmd);
}

static void interpolationPass(VkCommandBuffer cmd, VkDescriptorSet set, VkPipeline pipeline,
                              const void* constants, int bytes, int w, int h, uint32_t first, uint32_t count, const InterpFrame* replay) {
    interpolationPassClip(cmd,set,pipeline,constants,bytes,w,h,first,count,replay,NULL);
}

int gvkInterpolationReady(void) {
    if (!gvkHiReady() || vk.storageLimit4) return 0; /* the replay draws with the copy's pipelines (vk.c createHiPipelines) */
    int n = vk.hiN ? vk.hiN : 1;
    if (vk.interpolationRetry && vk.interpolationFailedN == n) {
        --vk.interpolationRetry;
        return 0;
    }
    vk.interpolationRetry = 0;
    return 1;
}

static int interpolationImages(int w, int h, int n, int wide, int capture, int fw, int fh, int mw, int mh) {
    int cw = capture ? (wide ? (vk.hiN ? vk.hiWideW : WIDE_W) : VRAM_W) : w;
    /* Keep the authored raster coordinates, but allocate only the two field
     * slots. The scratch strips stay beside them, below row512. */
    int ch = capture ? (wide ? VRAM_H+256 : VRAM_H) : fw ? VRAM_H : h;
    /* Wide replay owns a compact strip atlas; native x=960 scratch does
     * not require a full VRAM-width enhanced image. */
    if (cw < fw) cw = fw;
    if (ch < fh) ch = fh;
    /* A wide ordered step reads one wrapped 8-bit texture window at a time.
     * Rebase its owned copy to (0,0), rather than retaining empty framebuffer
     * rows around it. Frozen captures already use local coordinates. Native
     * cache-prefix replay still requires the complete source canvas. */
    int sw = wide ? (fw > 256 ? fw : 256) : cw;
    int sh = wide ? (fh > 256 ? fh : 256) : ch;
    /* XG_TEST_INTERPOLATION_SPILL=1 (interpolationgputest): no room for the workspace at all while
     * the wide canvas is on the device, which then moves to system memory (failed: below). */
    int spill = envTestFlag("XG_TEST_INTERPOLATION_SPILL") && vk.hiWide && !vk.hiWideSystem;
    /* A larger move needs only a larger scratch image, whose contents never
     * outlive one replay: grow it alone (or rebuild everything when even
     * that fails) and keep the captured endpoints. */
    if (!spill && vk.interpolationW == w && vk.interpolationH == h && vk.interpolationN == n && vk.interpolationCanvasW >= cw && vk.interpolationCanvasH >= ch && vk.interpolationSourceW >= sw && vk.interpolationSourceH >= sh && hiScratchFor(mw*n,mh*n)) return 1;
    deviceIdle(DEVICE_IDLE_FLUSH);
    int changed = vk.interpolationW != 0;
    for (int i = 0; i <= INTERP_FRAMES; i++)
        destroyImage(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i]);
    destroyImage(&vk.interpolationCache, &vk.interpolationCacheMemory, &vk.interpolationCacheView);
    destroyImage(&vk.interpolationSource, &vk.interpolationSourceMemory, &vk.interpolationSourceView);
    vk.interpolationW = vk.interpolationH = vk.interpolationN = 0;
    vk.interpolationCanvasW = cw; vk.interpolationCanvasH = ch;
    vk.interpolationSourceW = sw; vk.interpolationSourceH = sh;
    int failStage = (int)envTestInt("XG_TEST_INTERPOLATION_ALLOC_FAIL", 0);
    if (spill) goto failed;
    if (!createImage32(&vk.interpolationCache, &vk.interpolationCacheMemory, &vk.interpolationCacheView,5,257) ||
        failStage == 1 ||
        !hiScratchFor(mw*n,mh*n) ||
        !createImage32(&vk.interpolationImage[INTERP_FRAMES], &vk.interpolationMemory[INTERP_FRAMES],
                       &vk.interpolationView[INTERP_FRAMES], cw*n, ch*n)) {
        goto failed;
    }
    /* Ordered self-feedback reads the source repeatedly during replay.
     * Keep it with the output and copy scratch on the device; immutable
     * endpoint and frozen-version storage below can use system memory. */
    if (!createImage32(&vk.interpolationSource,&vk.interpolationSourceMemory,&vk.interpolationSourceView,sw*n,sh*n)) goto failed;
    if (failStage == 2) goto failed;
    for (int i = 0; i < INTERP_FRAMES; i++) {
        vk.interpolationSystem[i] = 0;
        if (failStage == 3 && i == 3) goto failed;
        if (!createImage32(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i], w*n, h*n)) {
            vk.interpolationSystem[i] = 1;
            if (!createImage32Memory(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i], w*n, h*n, 1)) goto failed;
        }
    }
    VkCommandBuffer cmd = recording();
    for (int i = 0; i <= INTERP_FRAMES; i++)
        imageBarrier(cmd, vk.interpolationImage[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                     VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                     VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    imageBarrier(cmd, vk.interpolationCache, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                 VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    imageBarrier(cmd, vk.interpolationSource, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                 VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    vk.interpolationRetry = 0;
    vk.interpolationW = w; vk.interpolationH = h; vk.interpolationN = n;
    interpolationSets();
    if (changed) interpolationReset();
    return 1;
failed:
    for (int i = 0; i <= INTERP_FRAMES; i++)
        destroyImage(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i]);
    destroyImage(&vk.interpolationCache, &vk.interpolationCacheMemory, &vk.interpolationCacheView);
    destroyImage(&vk.interpolationSource, &vk.interpolationSourceMemory, &vk.interpolationSourceView);
    /* Reserve room for the replay canvases before abandoning smoothing.
     * A complete lossless native image can use a compatible system heap.
     * The residency flag limits this retry to one spill, never a loop. */
    if (!failStage && hiWideToSystem()) {
        if (changed) interpolationReset();
        return interpolationImages(w,h,n,wide,capture,fw,fh,mw,mh);
    }
    interpolationReset();
    vk.interpolationRetry = 60; vk.interpolationFailedN = n;
    gpuWarnOnce("interpolation-memory", "interpolation: capture workspace unavailable at %dx; retrying after 60 field frames", n);
    return 0;
}

void gvkInterpolationCapture(int slot, const InterpFrame* f) {
    if (vk.device == VK_NULL_HANDLE || slot < 0 || slot >= INTERP_FRAMES) return;
    cpuResolveFlush();
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    /* Grow first: under memory pressure growth can turn upscaling off. */
    if (f->wide) hiWideRows(f->viewY+f->viewH);
    int n = vk.hiN ? vk.hiN : 1;
    int fw = f->frozen ? f->frozenRect.x1-f->frozenRect.x0+1 : 0;
    int fh = f->frozen ? f->frozenRect.y1-f->frozenRect.y0+1 : 0;
    /* Copy scratch uses local coordinates. Only its largest actual move
     * needs storage; it does not need the full capture atlas. */
    int mw = 1, mh = 1;
    for (uint32_t i = 0; i < f->opCount; i++) if (f->ops[i].kind == INTERP_OP_COPY) {
        if (f->ops[i].w > mw) mw = f->ops[i].w;
        if (f->ops[i].h > mh) mh = f->ops[i].h;
    }
    /* capture.frag also uses the move image for native cache samples,
     * addressed by destination pixel rather than by copy-local coordinates.
     * A strong wave can reach below every copy, and frozen transitions may
     * have no copies at all. Cover their clipped native destinations too;
     * the allocation is scaled, while these temporary samples are not. */
    if (!f->wide && (f->capture || f->frozenWrites)) {
        for (uint32_t i = 0; i < f->vertexCount; i++) {
            const HiVertex* v = &f->vertices[i];
            if (!(v->sample[3] & INTERP_SAMPLE_CAPTURE)) continue;
            int w = ((int)(v->clipMax & 65535) + f->viewX + n) / n;
            int h = ((int)(v->clipMax >> 16) + f->viewY + n) / n;
            if (w > mw) mw = w;
            if (h > mh) mh = h;
        }
    }
    if (!interpolationImages(f->viewW, f->viewH, n, f->wide, f->capture, fw, fh, mw, mh)) return;
    endBatch();
    if (vk.hiN) {
        if (f->wide && (vk.hiWide == VK_NULL_HANDLE || f->viewX + f->viewW > vk.hiWideW)) {
            interpolationReset(); return;
        }
        copyImage(f->wide ? vk.hiWide : vk.hiVram, f->viewX * n, f->viewY * n,
                  vk.interpolationImage[slot], 0, 0, f->viewW * n, f->viewH * n);
    } else {
        VkCommandBuffer cmd = recording();
        fullBarrier(cmd);
        HiUtilConstants c = {0}; c.n = 1; c.op = HI_OP_REPLICATE;
        c.srcKind = f->wide;
        c.src0[0] = f->viewX; c.src0[1] = f->viewY;
        interpolationPass(cmd, frame()->interpolationSet[slot], vk.hiUtilPipeline, &c, sizeof(c), f->viewW, f->viewH, 0, 3, NULL);
        vk.needBarrier = 1;
    }
}

int gvkInterpolationFreeze(int slot, int version, VRect rect, int wide) {
    if (vk.device==VK_NULL_HANDLE || slot<0 || slot>=INTERP_FRAMES || version<0 || version>=INTERP_FREEZES) return 0;
    if (wide) hiWideRows(rect.y1+1); /* first: growth can turn upscaling off */
    int k=slot*INTERP_FREEZES+version,n=vk.hiN?vk.hiN:1,w=rect.x1-rect.x0+1,h=rect.y1-rect.y0+1;
    if (vk.interpolationFrozenW[k]!=w || vk.interpolationFrozenH[k]!=h || vk.interpolationFrozenN[k]!=n) {
        deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.interpolationFrozen[k],&vk.interpolationFrozenMemory[k],&vk.interpolationFrozenView[k]);
        /* System memory keeps scarce device memory for the canvases, but a
         * fade-in freezes a 64 MB capture per native frame at 12x: copying
         * them out over the bus and sampling them back held the GPU at 11 ms
         * a vblank for the fade (xg-lla). While the device heap has room
         * (deviceHeapPercent, where the budget is known) they stay there. */
        VkDeviceSize bytes=(VkDeviceSize)w*n*h*n*4;
        int percent=deviceHeapPercent(bytes), local=percent>=0 && percent<HI_TRIM_HEAP_PERCENT;
        if (!(local && createImage32(&vk.interpolationFrozen[k],&vk.interpolationFrozenMemory[k],&vk.interpolationFrozenView[k],w*n,h*n)) &&
            !createImage32Memory(&vk.interpolationFrozen[k],&vk.interpolationFrozenMemory[k],&vk.interpolationFrozenView[k],w*n,h*n,1)) return 0;
        if (local && !vk.frozenLocalLogged) { vk.frozenLocalLogged=1; gpuLog("interpolation: frozen captures in device memory (heap at %d%% of its budget with one)",percent); }
        vk.interpolationFrozenW[k]=w; vk.interpolationFrozenH[k]=h; vk.interpolationFrozenN[k]=n;
        imageBarrier(recording(),vk.interpolationFrozen[k],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_2_NONE,0,VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT);
        interpolationSets();
    }
    endBatch();
    if (vk.hiN) copyImage(wide?vk.hiWide:vk.hiVram,rect.x0*n,rect.y0*n,vk.interpolationFrozen[k],0,0,w*n,h*n);
    else {
        VkCommandBuffer cmd=recording(); fullBarrier(cmd);
        HiUtilConstants c={0}; c.n=1; c.op=HI_OP_REPLICATE; c.srcKind=wide; c.src0[0]=rect.x0; c.src0[1]=rect.y0;
        interpolationPass(cmd,frame()->interpolationSet[INTERP_FRAMES+2+k],vk.hiUtilPipeline,&c,sizeof(c),w,h,0,3,NULL);
        vk.needBarrier=1;
    }
    return 1;
}

typedef struct {
    int32_t n, action, first, seed;
    int32_t source[2];
    uint32_t mode, window;
    int32_t feedback, frozen;
    int32_t readOffset[2];
} CaptureConstants;

static int interpolationFeedback(const HiVertex* v, VRect box) {
    int u0 = (int)fminf(v[0].u,fminf(v[1].u,v[2].u));
    int u1 = (int)fmaxf(v[0].u,fmaxf(v[1].u,v[2].u));
    int v0 = (int)fminf(v[0].v,fminf(v[1].v,v[2].v));
    int v1 = (int)fmaxf(v[0].v,fmaxf(v[1].v,v[2].v));
    if (v->texWindow || u0 < 0 || u1 > 255 || v0 < 0 || v1 > 255) { u0=v0=0; u1=v1=255; }
    else { u0=u0>0?u0-1:0; u1=u1<255?u1+1:255; v0=v0>0?v0-1:0; v1=v1<255?v1+1:255; }
    VPiece pieces[4];
    int n = vramWrap((int16_t)v->sample[0]+u0,(int16_t)(v->sample[0]>>16)+v0,u1-u0+1,v1-v0+1,pieces);
    for (int i = 0; i < n; i++) {
        VRect r = pieces[i].r;
        if (r.x0 <= box.x1 && box.x0 <= r.x1 && r.y0 <= box.y1 && box.y0 <= r.y1) return 1;
    }
    return 0;
}

/* The same native 128-halfword burst dependencies as gvkHiMove. Wide moves
 * already have snapshot semantics; both paths use only private images. */
/* Private replay images are touched only by storage-image shaders and
 * transfers. Keep vertex fetch and unrelated colour output outside these
 * dependencies; neither reads nor writes the replay workspace. */
static void interpolationBarrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 mb={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask=mb.dstStageMask=VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    mb.srcAccessMask=VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstAccessMask=VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
        VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    VkDependencyInfo dep={.sType=VK_STRUCTURE_TYPE_DEPENDENCY_INFO,.memoryBarrierCount=1,.pMemoryBarriers=&mb};
    vkCmdPipelineBarrier2(cmd,&dep);
}
static void interpolationCopyImage(VkImage from,int fx,int fy,VkImage to,int tx,int ty,int w,int h) {
    VkCommandBuffer cmd=recording();interpolationBarrier(cmd);int q=gtStart(cmd,GT_COPY);
    VkImageCopy r={.srcSubresource=colorLayers,.srcOffset={fx,fy,0},.dstSubresource=colorLayers,
        .dstOffset={tx,ty,0},.extent={w,h,1}};
    vkCmdCopyImage(cmd,from,VK_IMAGE_LAYOUT_GENERAL,to,VK_IMAGE_LAYOUT_GENERAL,1,&r);gtStop(cmd,q);
    vk.needBarrier=1;
}

static void interpolationCopyReplay(VkCommandBuffer cmd, VkImage target, const InterpOp* op, int n, int wide) {
    if (wide && (op->sx+op->w<=op->dx || op->dx+op->w<=op->sx ||
                 op->sy+op->h<=op->dy || op->dy+op->h<=op->sy)) {
        /* Vulkan permits disjoint regions of the same image. Saved wave
         * strips are outside the display and need no intermediate copy. */
        interpolationCopyImage(target,op->sx*n,op->sy*n,target,op->dx*n,op->dy*n,op->w*n,op->h*n);
    } else if (wide) {
        interpolationCopyImage(target,op->sx*n,op->sy*n,vk.hiScratch,0,0,op->w*n,op->h*n);
        interpolationCopyImage(vk.hiScratch,0,0,target,op->dx*n,op->dy*n,op->w*n,op->h*n);
    } else {
        uint16_t step[VRAM_H*(VRAM_W/COPY_PIECE)];
        VRect rects[VRAM_H*(VRAM_W/COPY_PIECE)];
        int steps = vramCopySteps(op->sx,op->sy,op->dx,op->dy,op->w,op->h,step);
        for (int s = 0; s < steps; s++) {
            int nr = vramCopyStepRects(step,op->w,op->h,s,rects);
            for (int k = 0; k < nr; k++) {
                VRect r = rects[k]; VPiece p[4];
                int count = vramWrap(op->sx+r.x0,op->sy+r.y0,r.x1-r.x0+1,r.y1-r.y0+1,p);
                for (int i = 0; i < count; i++) interpolationCopyImage(target,p[i].r.x0*n,p[i].r.y0*n,vk.hiScratch,
                    (r.x0+p[i].dx)*n,(r.y0+p[i].dy)*n,(p[i].r.x1-p[i].r.x0+1)*n,(p[i].r.y1-p[i].r.y0+1)*n);
            }
            for (int k = 0; k < nr; k++) {
                VRect r = rects[k]; VPiece p[4];
                int count = vramWrap(op->dx+r.x0,op->dy+r.y0,r.x1-r.x0+1,r.y1-r.y0+1,p);
                for (int i = 0; i < count; i++) interpolationCopyImage(vk.hiScratch,(r.x0+p[i].dx)*n,(r.y0+p[i].dy)*n,target,
                    p[i].r.x0*n,p[i].r.y0*n,(p[i].r.x1-p[i].r.x0+1)*n,(p[i].r.y1-p[i].r.y0+1)*n);
            }
        }
    }
    interpolationBarrier(cmd);
}

static int interpolationRunVertices(const HiVertex* vertices, unsigned count, VkBuffer* outBuffer, VkDeviceSize* outOffset) {
    FrameCtx* ctx=frame();size_t bytes=count*sizeof(HiVertex);int chunk=0;
    while(chunk<16 && ctx->interpolationRunUsed[chunk]+bytes>VERTEX_BYTES)chunk++;
    if(chunk==16)return 0;
    HostBuffer* buffer=&ctx->interpolationRuns[chunk];
    if(buffer->buffer==VK_NULL_HANDLE)createHostBuffer(buffer,VERTEX_BYTES,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,0);
    VkDeviceSize offset=ctx->interpolationRunUsed[chunk];
    memcpy(buffer->map+offset,vertices,bytes);ctx->interpolationRunUsed[chunk]+=bytes;
    *outBuffer=buffer->buffer;*outOffset=offset;return 1;
}
static void interpolationLocalSource(HiVertex* v, VRect source) {
    int x = (int16_t)v->sample[0] - source.x0;
    int y = (int16_t)(v->sample[0] >> 16) - source.y0;
    v->sample[0] = (uint32_t)(uint16_t)x | (uint32_t)(uint16_t)y << 16;
    v->sample[3] |= INTERP_SAMPLE_STEP_SOURCE;
}
static int interpolationRun(const HiVertex* v,const float* plane,VRect source,int x0,int y0,int x1,int y1,
                            VkBuffer* outBuffer, VkDeviceSize* outOffset) {
    HiVertex q[6];float x[4]={(float)x0,(float)x1,(float)x0,(float)x1},y[4]={(float)y0,(float)y0,(float)y1,(float)y1};
    for(int k=0;k<4;k++) {
        q[k]=*v;q[k].x=x[k];q[k].y=y[k];
        q[k].u=plane[0]*x[k]+plane[1]*y[k]+plane[2];
        q[k].v=plane[3]*x[k]+plane[4]*y[k]+plane[5];
        interpolationLocalSource(&q[k],source);
    }
    q[5]=q[3];q[3]=q[1];q[4]=q[2];
    return interpolationRunVertices(q,6,outBuffer,outOffset);
}
static void interpolationPlane(const HiVertex* v, int axis, float* p) {
    float x1=v[1].x-v[0].x,y1=v[1].y-v[0].y,x2=v[2].x-v[0].x,y2=v[2].y-v[0].y;
    float a=axis?v[0].v:v[0].u,b=axis?v[1].v:v[1].u,c=axis?v[2].v:v[2].u;
    float det=x1*y2-y1*x2;
    p[0]=((b-a)*y2-(c-a)*y1)/det;
    p[1]=((c-a)*x1-(b-a)*x2)/det;
    p[2]=a-p[0]*v[0].x-p[1]*v[0].y;
}

static int replayRectsMeet(VRect a,VRect b) {
    return a.x0<=b.x1 && b.x0<=a.x1 && a.y0<=b.y1 && b.y0<=a.y1;
}

/* Adjacent wave primitives can share a pass when none reads a destination
 * written by the group. Sources stay in place; no extra snapshot/copy is
 * needed. Conservative enhanced bounds also cover fractional edge samples. */
static uint32_t interpolationWideParallel(const HiVertex* vertices,uint32_t first,uint32_t limit) {
    VRect sources[64],destinations[64];unsigned used=0;
    uint32_t end=first;
    while(end<limit && used<64) {
        const HiVertex* v=vertices+end;VRect source;
        if(!(v->sample[3]&INTERP_SAMPLE_EVOLVING) || !interpCaptureRect(v,&source))break;
        VRect dest={(int)floorf(fminf(v[0].x,fminf(v[1].x,v[2].x)))-1,
            (int)floorf(fminf(v[0].y,fminf(v[1].y,v[2].y)))-1,
            (int)ceilf(fmaxf(v[0].x,fmaxf(v[1].x,v[2].x)))+1,
            (int)ceilf(fmaxf(v[0].y,fmaxf(v[1].y,v[2].y)))+1};
        if(replayRectsMeet(source,dest))break;
        int conflict=0;
        for(unsigned i=0;i<used;i++)
            if(replayRectsMeet(source,destinations[i]) || replayRectsMeet(dest,sources[i]) ||
               (!vk.interlock && !hiTrianglesDisjoint(v,vertices+first+i*3))) { conflict=1;break; }
        if(conflict)break;
        sources[used]=source;destinations[used++]=dest;end+=3;
    }
    return used>1?end:first;
}

static int interpolationWideReplay(VkCommandBuffer cmd, VkDescriptorSet set, const HiDrawConstants* c,
                                    int w, int h, uint32_t first, const HiVertex* v, const InterpFrame* f) {
    int32_t rows[8+8*VRAM_H]; VRect box;
    if (!gp0InterpolationSpans(v,rows,&box)) {
        /* A fractional intermediate can cover enhanced samples while its
         * integer triangle is empty. Own the source before drawing it. */
        VRect source; if (!interpCaptureRect(v,&source)) return 0;
        interpolationCopyImage(vk.interpolationImage[INTERP_FRAMES],source.x0*c->n,source.y0*c->n,vk.interpolationSource,
            0,0,(source.x1-source.x0+1)*c->n,(source.y1-source.y0+1)*c->n);
        interpolationBarrier(cmd);
        HiVertex q[3]; memcpy(q,v,sizeof(q));
        for (int i=0;i<3;i++) interpolationLocalSource(&q[i],source);
        VkBuffer buffer;VkDeviceSize offset;
        if (!interpolationRunVertices(q,3,&buffer,&offset)) return 0;
        vkCmdBindVertexBuffers(cmd,0,1,&buffer,&offset);
        interpolationPass(cmd,set,vk.interpolationWidePipeline,c,sizeof(*c),w,h,0,3,f); return 1;
    }
    if (!vk.interpolationSteps) vk.interpolationSteps=malloc(WIDE_W*VRAM_H*sizeof(uint32_t));
    if(!vk.interpolationSteps)return 0;
    int overlap=0,last=interpCaptureSteps(v,rows,box,vk.interpolationSteps,c->n,&overlap);
    uint32_t* map=vk.interpolationSteps;int bw=box.x1-box.x0+1;
    if(last<0)return 0;
    if(!last&&!(c->n>1&&overlap)){interpolationPass(cmd,set,vk.interpolationWidePipeline,c,sizeof(*c),w,h,first,3,f);return 1;}
    float uvPlanes[6]; interpolationPlane(v,0,uvPlanes); interpolationPlane(v,1,uvPlanes+3);
    for (int step=0; step<=last; step++) {
        VRect source; interpCaptureRect(v,&source);
        interpolationCopyImage(vk.interpolationImage[INTERP_FRAMES],source.x0*c->n,source.y0*c->n,vk.interpolationSource,
            0,0,(source.x1-source.x0+1)*c->n,(source.y1-source.y0+1)*c->n);
        interpolationBarrier(cmd);
        VkBuffer runBuffer=VK_NULL_HANDLE;VkDeviceSize runOffset=0;uint32_t runCount=0;
        for (int y=box.y0; y<=box.y1; y++) {
            const int32_t* r=rows+8+(y-rows[0])*8;
            for (int x=r[0]; x<=r[1];) {
                if (map[(y-box.y0)*bw+x-box.x0]!=(uint32_t)step) { x++; continue; }
                int x0=x++;
                while (x<=r[1] && map[(y-box.y0)*bw+x-box.x0]==(uint32_t)step) x++;
                VkBuffer nextBuffer;VkDeviceSize nextOffset;
                if(!interpolationRun(v,uvPlanes,source,x0,y,x,y+1,&nextBuffer,&nextOffset))return 0;
                if(runCount && nextBuffer!=runBuffer) {
                    vkCmdBindVertexBuffers(cmd,0,1,&runBuffer,&runOffset);
                    interpolationPass(cmd,set,vk.interpolationWidePipeline,c,sizeof(*c),w,h,0,runCount,f);interpolationBarrier(cmd);runCount=0;
                }
                if(!runCount){runBuffer=nextBuffer;runOffset=nextOffset;}
                runCount+=6;
            }
        }
        if(runCount) {
            vkCmdBindVertexBuffers(cmd,0,1,&runBuffer,&runOffset);
            interpolationPass(cmd,set,vk.interpolationWidePipeline,c,sizeof(*c),w,h,0,runCount,f);
        }
        interpolationBarrier(cmd);
    }
    return 1;
}

/* A cold cache and sources untouched since its reset make cached reads
 * identical to an immutable copy. Prove that for the complete draw order;
 * strong/self-overlapping waves retain the serialized cache replay. */
static int interpolationNativePrefix(const InterpFrame* f, const HiVertex* vertices, uint32_t count) {
    if (f->wide || !f->capture || f->frozen) return 0;
    VRect written[INTERP_MAX_VERTICES/3];
    uint32_t operation=0, used=0;
    int cold=0;
    for (uint32_t first=0; first<count; first+=3) {
        while (operation<f->opCount && f->ops[operation].vertex==first) {
            const InterpOp* op=&f->ops[operation++];
            if (op->kind==INTERP_OP_CACHE) { cold=!op->w; used=0; }
            else if (op->kind==INTERP_OP_COPY) {
                /* Authored copies follow their cache reset, before reads. */
                if (used) return 0;
            } else return 0;
        }
        const HiVertex* v=vertices+first;
        VRect box; int32_t rows[8+8*VRAM_H];
        if (!gp0InterpolationSpans(v,rows,&box)) continue;
        if (v->sample[3]&INTERP_SAMPLE_EVOLVING) {
            VRect source;
            if (!cold || !interpCaptureRect(v,&source)) return 0;
            for (uint32_t i=0; i<=used; i++) {
                VRect r=i==used?box:written[i];
                if (source.x0<=r.x1 && r.x0<=source.x1 && source.y0<=r.y1 && r.y0<=source.y1) return 0;
            }
        }
        if (cold) written[used++]=box;
    }
    return 1;
}

/* The seam fringe the native copy gives each opaque projected triangle (gp0SealTriangle), given to
 * the replayed ones too (xg-ugy.9): without it every picture between two native ones drew the
 * room's silhouettes up to a native pixel inside theirs, and edges against the dark past a room
 * flickered with motion smoothing (seen with the free camera looking down into rooms). The strips
 * follow their triangle; the operations (opAt, from f->ops) and the scene's end move with the
 * vertices. Captured and frozen pictures are replayed as recorded. Every vertex loses its seal
 * mark (DRAW_SEAL_MASK). Returns the new vertex count. */
static int interpolationSealReplay(const InterpFrame* f, HiVertex* v, int count, uint32_t* opAt, uint32_t* sceneEnd) {
    static HiVertex* out;
    int marked = 0;
    for (int i = 0; i < count; i += 3) marked |= (v[i].mode & DRAW_SEAL_MASK) != 0;
    if (marked && hiresSeamGuard() && !f->capture && !f->frozen && !out) out = malloc(INTERP_MAX_VERTICES * sizeof(*out));
    if (!marked || !hiresSeamGuard() || f->capture || f->frozen || !out) {
        for (int i = 0; i < count; i++) v[i].mode &= ~DRAW_SEAL_MASK;
        return count;
    }
    int n = 0, depth = f->sceneBlur || f->sceneLight;
    uint32_t o = 0;
    for (int i = 0; i < count; i += 3) {
        while (o < f->opCount && f->ops[o].vertex == (uint32_t)i) opAt[o++] = (uint32_t)n;
        if (f->sceneEnd == (uint32_t)i) *sceneEnd = (uint32_t)n;
        unsigned perimeter = (v[i].mode & DRAW_SEAL_MASK) >> DRAW_SEAL_SHIFT;
        HiVertex tri[3], sealed[21];
        for (int k = 0; k < 3; k++) { tri[k] = v[i + k]; tri[k].mode &= ~DRAW_SEAL_MASK; }
        int m = 3;
        if (perimeter) {
            /* Built where the live strips were: there their corners were rounded to a float. */
            HiVertex live[3];
            memcpy(live, tri, sizeof(live));
            for (int k = 0; k < 3; k++) { live[k].x += (float)f->viewX; live[k].y += (float)f->viewY; }
            m = gp0SealTriangle(live, sealed, perimeter, depth);
            for (int k = 3; k < m; k++) { sealed[k].x -= (float)f->viewX; sealed[k].y -= (float)f->viewY; }
        }
        memcpy(sealed, tri, sizeof(tri));
        if (n + m > INTERP_MAX_VERTICES) { /* no room: replayed as recorded */
            for (uint32_t k = 0; k < f->opCount; k++) opAt[k] = f->ops[k].vertex;
            *sceneEnd = f->sceneEnd;
            for (int k = 0; k < count; k++) v[k].mode &= ~DRAW_SEAL_MASK;
            return count;
        }
        memcpy(out + n, sealed, (size_t)m * sizeof(*out));
        n += m;
    }
    while (o < f->opCount) opAt[o++] = (uint32_t)n;
    if (f->sceneEnd >= (uint32_t)count) *sceneEnd = (uint32_t)n;
    memcpy(v, out, (size_t)n * sizeof(*v));
    return n;
}

/* Without a subpixel position the live draw keeps a projected face within the texels its native walk
 * sampled in the draw area (gp0.c triangle): past the last sampled row or column a texel repeats. A
 * face that stands where its frame drew it takes the same range here; replayed with its vertices'
 * range, a still ground showed its next texels on the view's last row in every frame between. A
 * moving face keeps the vertices' range, and so does one with mip data, which is laid out by it.
 * Every vertex loses its mark (DRAW_WALK_TEXELS). */
static void interpolationWalkTexels(const InterpFrame* f, HiVertex* v, int count) {
    for (int i = 0; i < count; i += 3) {
        const HiVertex* drawn = &f->vertices[i];
        int still = (v[i].mode & DRAW_WALK_TEXELS) && !(v[i].sample[3] & INTERP_SAMPLE_MIPS);
        for (int k = 0; k < 3; k++) {
            v[i + k].mode &= ~DRAW_WALK_TEXELS;
            if (v[i + k].x != drawn[k].x || v[i + k].y != drawn[k].y) still = 0;
        }
        if (still) gp0InterpolationTransitionBounds(&v[i]);
    }
}

/* Draw a plain replay's triangles where the live batch drew them, stored back into the replay's own
 * canvas (HiVertex.rasterShift). A vertex goes to the device multiplied by its w, and the division
 * back rounds by its place in the viewport: drawn at the canvas's origin, a still scene's edges and
 * shades came out different in a few pixels on every frame between. The ordered lists rasterise in
 * place, and captured or frozen pictures already keep the frame's own coordinates. Returns whether
 * the vertices were shifted. */
static int interpolationInPlace(const InterpFrame* f, HiVertex* v, int count) {
    int n = vk.interpolationN;
    if (!vk.hiN || vk.orderedEnabled || f->capture || f->frozen) return 0;
    /* The render area takes in the whole canvas, which stays larger than the view after a capture. */
    for (int i = 0; i < count; i++) {
        int x = rasterShiftX(&v[i]) + f->viewX, y = rasterShiftY(&v[i]) + f->viewY;
        if (x < 0 || y < 0 || (uint32_t)((x + vk.interpolationCanvasW) * n) > vk.limits.maxFramebufferWidth ||
            (uint32_t)((y + vk.interpolationCanvasH) * n) > vk.limits.maxFramebufferHeight) return 0;
    }
    for (int i = 0; i < count; i++) {
        int x = rasterShiftX(&v[i]) + f->viewX, y = rasterShiftY(&v[i]) + f->viewY;
        v[i].rasterShift = ((uint32_t)x & 0xFFFFu) | (uint32_t)y << 16;
    }
    return 1;
}

/* At an integral 1x pose, use the same fixed-point Gouraud sampler as the
 * live wide raster. Varying interpolation can land on either side of a
 * colour rounding boundary across devices. Fractional poses keep their
 * existing subpixel shading. */
static int frozenWideColorSpans(const InterpFrame* f, const HiVertex* v) {
    if (!f->wide || vk.interpolationN != 1 || !(v[0].mode & DRAW_GOURAUD) ||
        (v[0].sample[3] & (INTERP_SAMPLE_CAPTURE | INTERP_SAMPLE_EVOLVING)) != INTERP_SAMPLE_CAPTURE)
        return 0;
    for (int i = 0; i < 3; i++) {
        const HiVertex* p = &v[i];
        if (p->w != 1.0f || p->x != floorf(p->x) || p->y != floorf(p->y) ||
            p->r != floorf(p->r) || p->g != floorf(p->g) || p->b != floorf(p->b)) return 0;
    }
    return 1;
}

static int isOrthonormal3(const float m[3][3]) {
    for (int i = 0; i < 3; i++) {
        float len2 = m[i][0] * m[i][0] + m[i][1] * m[i][1] + m[i][2] * m[i][2];
        if (fabsf(len2 - 1.0f) > 0.05f) return 0;
        for (int j = i + 1; j < 3; j++) {
            float d = m[i][0] * m[j][0] + m[i][1] * m[j][1] + m[i][2] * m[j][2];
            if (fabsf(d) > 0.05f) return 0;
        }
    }
    return 1;
}

static void orthonormalize3(float m[3][3]) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < i; j++) {
            float d = m[i][0] * m[j][0] + m[i][1] * m[j][1] + m[i][2] * m[j][2];
            for (int k = 0; k < 3; k++) m[i][k] -= d * m[j][k];
        }
        float len = sqrtf(m[i][0] * m[i][0] + m[i][1] * m[i][1] + m[i][2] * m[i][2]);
        if (len > 1.0e-5f) for (int k = 0; k < 3; k++) m[i][k] /= len;
    }
}

/* Blend the room's frame (roomRot, roomTrans), the world map's sky centre
 * (roomOffset) and the live footstep dust puffs between two native frames.
 * Interpolating camera position in map space (-R^T * t) avoids chord drift
 * when turning far from the world map's origin and cleanly detects a map
 * wrap or camera teleport (>= 2000 view units) without false positives from
 * normal rotation; across a cut or wrap the room and dust snap instead of
 * blending across the discontinuity. */
static void blendSceneRoom(LightParams* lit, const LightParams* to, float a) {
    float r0[3][3], t0[3], player0[3], player1[3];
    memcpy(r0, lit->roomRot, sizeof(r0));
    memcpy(t0, lit->roomTrans, sizeof(t0));
    int hasOffset = lit->roomOffset[0] != 0 || lit->roomOffset[1] != 0 || lit->roomOffset[2] != 0 ||
                    to->roomOffset[0] != 0 || to->roomOffset[1] != 0 || to->roomOffset[2] != 0;
    for (int i = 0; i < 3; i++) {
        player0[i] = t0[i] + lit->roomOffset[i];
        player1[i] = to->roomTrans[i] + to->roomOffset[i];
    }
    if (isOrthonormal3(r0) && isOrthonormal3(to->roomRot)) {
        float trace = 0;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) trace += r0[i][j] * to->roomRot[i][j];
        if (trace < 1.5f) return; /* camera cut: keep the earlier frame's room and dust */
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) lit->roomRot[i][j] = r0[i][j] + a * (to->roomRot[i][j] - r0[i][j]);
        orthonormalize3(lit->roomRot);
        float p0[3] = {0}, p1[3] = {0};
        for (int j = 0; j < 3; j++) {
            for (int i = 0; i < 3; i++) {
                p0[j] -= r0[i][j] * t0[i];
                p1[j] -= to->roomRot[i][j] * to->roomTrans[i];
            }
        }
        int roomJump = fabsf(p1[0] - p0[0]) >= 2000.0f || fabsf(p1[1] - p0[1]) >= 2000.0f ||
                       fabsf(p1[2] - p0[2]) >= 2000.0f;
        float pMid[3], dp[3]; /* dp = p0 - pMid */
        for (int j = 0; j < 3; j++) {
            dp[j] = roomJump ? 0.0f : -a * (p1[j] - p0[j]);
            pMid[j] = p0[j] - dp[j];
        }
        for (int i = 0; i < 3; i++) {
            float t = 0;
            for (int j = 0; j < 3; j++) t -= lit->roomRot[i][j] * pMid[j];
            lit->roomTrans[i] = t;
        }
        for (int k = 0; k < lit->dustCount; k++) {
            float q0[3] = {lit->dust[k][0], lit->dust[k][1], lit->dust[k][2]}, m[3] = {0};
            for (int j = 0; j < 3; j++) {
                for (int i = 0; i < 3; i++) m[j] += r0[i][j] * q0[i];
                m[j] += dp[j];
            }
            for (int i = 0; i < 3; i++) {
                float q = 0;
                for (int j = 0; j < 3; j++) q += lit->roomRot[i][j] * m[j];
                lit->dust[k][i] = q;
            }
        }
        if (hasOffset) {
            int playerJump = fabsf(player1[0] - player0[0]) >= 2000.0f || fabsf(player1[1] - player0[1]) >= 2000.0f ||
                             fabsf(player1[2] - player0[2]) >= 2000.0f;
            for (int i = 0; i < 3; i++) {
                float playerMid = playerJump ? player0[i] : player0[i] + a * (player1[i] - player0[i]);
                lit->roomOffset[i] = playerMid - lit->roomTrans[i];
            }
        }
    } else {
        int roomJump = fabsf(to->roomTrans[0] - t0[0]) >= 2000.0f || fabsf(to->roomTrans[1] - t0[1]) >= 2000.0f ||
                       fabsf(to->roomTrans[2] - t0[2]) >= 2000.0f;
        if (!roomJump) {
            for (int i = 0; i < 3; i++) {
                float dt = a * (to->roomTrans[i] - t0[i]);
                lit->roomTrans[i] = t0[i] + dt;
                for (int k = 0; k < lit->dustCount; k++) lit->dust[k][i] += dt;
            }
            if (hasOffset) {
                for (int i = 0; i < 3; i++) lit->roomOffset[i] += a * (to->roomOffset[i] - lit->roomOffset[i]);
            }
        }
    }
}

int interpolationRender(const GpuDisplay* d, double vblank, PresentConstants* pc, int sample) {
    if (!interpolationEnabled()) return 0;
    int before, after; double alpha;
    const InterpFrame* f = sample ? interpolationSample(d, vblank, &before, &after, &alpha) :
        interpolationPicture(d, vblank, &before, &after, &alpha);
    if (!f) return 0;
    const InterpFrame* current = interpolationFrame(after);
    if (pc->src != current->wide || pc->disp[0] < current->viewX || pc->disp[1] < current->viewY ||
        pc->disp[0] + pc->disp[2] > current->viewX + current->viewW ||
        pc->disp[1] + pc->disp[3] > current->viewY + current->viewH) {
        interpolationReport("native", "display-viewport-change", vblank, -1); return 0;
    }
    if (!vk.interpolationW || f->viewW != vk.interpolationW || f->viewH != vk.interpolationH) {
        interpolationReport("native", "replay-target-size", vblank, -1); return 0;
    }
    int slot;
    uint32_t motionKinds = interpFramesMotionKinds(f, interpolationFrame(after));
    if (alpha <= 0 || !motionKinds) slot = before;
    else if (alpha >= 1) slot = after;
    else {
        slot = INTERP_FRAMES;
        if (!vk.interpolationVertices) vk.interpolationVertices = malloc(INTERP_MAX_VERTICES * sizeof(HiVertex));
        int count = interpFrameVertices(f, interpolationFrame(after), alpha, vk.interpolationVertices, INTERP_MAX_VERTICES);
        if (!count) { interpolationReport("native", "replay-vertices", vblank, alpha); return 0; }
        /* >60 Hz sub-vblank cel sprite pose stepping: when a cel actor steps
         * from step s0 to s0+1 across this vblank, request the intermediate
         * sub-phase from the cached motion field without stalling. */
        enum { MAX_SUB_POSES = 32 };
        struct {
            const SpritePose* pose;
            uint32_t palOffset, origSample0, origSample3, spanOffset;
            uint16_t palSize;
            int64_t kept;
            uint8_t filter;
        } subPoses[MAX_SUB_POSES];
        unsigned subPoseCount = 0;
        if (vk.hiN && !f->capture && !f->frozen) {
            for (uint32_t di = 0; di < f->drawCount && subPoseCount < MAX_SUB_POSES; ++di) {
                const InterpDraw* dx = &f->draws[di];
                if (!dx->pose.active || !dx->placement || dx->count != 6 || dx->pose.palSize == 0 || dx->pose.palSize > 256)
                    continue;
                const InterpDraw* dy = interpDrawPartner(current, dx);
                if (!dy || !dy->pose.active || dy->pose.tween != dx->pose.tween ||
                    dy->pose.ticks != dx->pose.ticks || dy->pose.step != dx->pose.step + 1) continue;
                unsigned ticks = dx->pose.ticks;
                unsigned subTicks = ticks * 4 <= POSE_MOTION_TICKS ? ticks * 4
                                  : ticks * 2 <= POSE_MOTION_TICKS ? ticks * 2 : ticks;
                if (subTicks <= ticks) continue;
                unsigned subStep = (unsigned)lround(((double)dx->pose.step + alpha) * (double)subTicks / (double)ticks);
                if (!subStep || subStep >= subTicks ||
                    subStep * ticks == dx->pose.step * subTicks ||
                    subStep * ticks == dy->pose.step * subTicks) continue;
                float dummyW = 0;
                const SpritePose* sub = texturePoseStepAsync(dx->pose.from, dx->pose.to, dx->pose.tween,
                                                             subStep, subTicks, &dummyW);
                HiVertex* v0 = &vk.interpolationVertices[dx->first];
                int refW = (int)(v0->sample[2] & 0xffffu), refH = (int)(v0->sample[2] >> 16);
                if (!sub || !sub->indices || sub->w != refW || sub->h != refH) continue;
                unsigned si = subPoseCount++;
                subPoses[si].pose = sub;
                subPoses[si].palOffset = dx->pose.palOffset;
                subPoses[si].palSize = dx->pose.palSize;
                subPoses[si].origSample0 = v0->sample[0];
                subPoses[si].origSample3 = v0->sample[3];
                subPoses[si].kept = -1;
                subPoses[si].spanOffset = 0;
                subPoses[si].filter = dx->pose.filter;
                uint32_t s3 = (uint32_t)(dx->pose.filter + 1) | ((uint32_t)sub->scale << 8) |
                              INTERP_SAMPLE_RESIDENT | INTERP_SAMPLE_INDEXED | INTERP_SAMPLE_PALETTE |
                              ((uint32_t)(dx->pose.palSize - 1) << 24);
                for (uint32_t k = 0; k < 6; ++k) {
                    v0[k].sample[0] = 0x80000000u | si;
                    v0[k].sample[3] = s3;
                }
            }
        }
        interpolationWalkTexels(f, vk.interpolationVertices, count);
        for (int i = 0; i < count; i += 3) {
            HiVertex* v = &vk.interpolationVertices[i];
            if (!(v->sample[3] & INTERP_SAMPLE_CAPTURE)) continue;
            gp0InterpolationTransitionBounds(v);
            VRect sampled;
            if (!interpCaptureRect(v,&sampled)) { interpolationReport("native","capture-uv-bounds",vblank,alpha); return 0; }
            int w=vk.interpolationCanvasW,h=vk.interpolationCanvasH;
            if (!(v->sample[3]&INTERP_SAMPLE_EVOLVING)) {
                VRect rect=f->frozenRects[v->sample[3]>>24]; w=rect.x1-rect.x0+1; h=rect.y1-rect.y0+1;
            }
            if (sampled.x0<0 || sampled.y0<0 || sampled.x1>=w || sampled.y1>=h) {
                interpolationReport("native","capture-source-bounds",vblank,alpha); return 0;
            }
        }
        static uint32_t opAt[INTERP_MAX_OPS]; /* where each operation runs in the (sealed) replay */
        uint32_t sceneEnd = f->sceneEnd;
        for (uint32_t o = 0; o < f->opCount; o++) opAt[o] = f->ops[o].vertex;
        count = interpolationSealReplay(f, vk.interpolationVertices, count, opAt, &sceneEnd);
        int inPlace = interpolationInPlace(f, vk.interpolationVertices, count);
        /* A scene blurred by its depth (scene.c): the picture between gets the
         * same, at the same point of the replay. The scene itself must be
         * plain: no captures, and no frozen source, copy or triangle that
         * reads one before the scene's end. A frozen picture laid over it
         * afterwards (the transition a room starts under, black until the
         * room fades in: its triangles and their frozen source, all in the
         * UI) is drawn over the lit and blurred scene, as in the native
         * frame. The rest show the native picture,
         * which has its effects. The images first: making them can hand the
         * frame over, which must not happen once the replay is being
         * recorded. */
        int blurAt = -1;
        DofParams blur = f->fx.dof;
        LightParams lit = f->fx.light;
        lit.rangeMeasure = 0; /* a picture between: shown with its frame's line, not measured again */
        /* A painted view is scaled up where its scene ends (scene.c showCover),
         * here by a scale between the two frames' (a frame without one: 1). */
        const InterpFrame* covered = f->fx.cover.zoom > 0 ? f : interpolationFrame(after);
        SceneCover cover = covered->fx.cover;
        SceneCoverMap coverMap;
        int coverX = covered->fx.coverFrame.x0 - covered->viewX, coverY = covered->fx.coverFrame.y0 - covered->viewY;
        int coverW = covered->fx.coverFrame.x1 - covered->fx.coverFrame.x0 + 1;
        int coverH = covered->fx.coverFrame.y1 - covered->fx.coverFrame.y0 + 1;
        int covering = 0;
        if (cover.zoom > 0 && f->sceneEnd) {
            float from = f->fx.cover.zoom > 1 ? f->fx.cover.zoom : 1, to = interpolationFrame(after)->fx.cover.zoom;
            cover.zoom = from + (float)alpha * ((to > 1 ? to : 1) - from);
            if (covered != f) cover.half = 0; /* its sides are not black yet */
            covering = sceneCoverMap(&cover, coverW, coverH, vk.interpolationN, &coverMap);
            if (covering && (coverX < 0 || coverY < 0 || coverX + coverW > f->viewW || coverY + coverH > f->viewH)) {
                interpolationReport("native", "painted-view-frame", vblank, alpha); return 0;
            }
        }
        if (f->sceneBlur || f->sceneLight || f->sceneFilm || covering) {
            int plain = !f->capture && vk.hiN != 0 && sceneEnd <= (uint32_t)count;
            for (uint32_t o = 0; plain && o < f->opCount; o++)
                if (f->ops[o].kind != INTERP_OP_FROZEN || f->ops[o].vertex < f->sceneEnd) plain = 0;
            for (uint32_t i = 0; plain && i < sceneEnd; i += 3)
                if (vk.interpolationVertices[i].sample[3] & (INTERP_SAMPLE_CAPTURE | INTERP_SAMPLE_EVOLVING | INTERP_SAMPLE_NATIVE_CACHE)) plain = 0;
            if (!plain || !sceneMake() ||
                !sceneDepthImage(SCENE_REPLAY, vk.interpolationCanvasW * vk.interpolationN, vk.interpolationCanvasH * vk.interpolationN) ||
                (f->sceneBlur && !sceneWorkImages(f->viewW * dofScale(vk.interpolationN), f->viewH * dofScale(vk.interpolationN), 0)) ||
                ((f->sceneLight || f->sceneFilm) && !sceneLightImages(f->viewW, f->viewH))) {
                interpolationReport("native", f->sceneBlur ? "depth-of-field-replay" : "scene-lighting-replay", vblank, alpha); return 0;
            }
            if (covering && !vk.scene.cover) { interpolationReport("native", "painted-view-replay", vblank, alpha); return 0; }
            blurAt = (int)sceneEnd;
            /* The focus, the view and the strengths move with the picture. */
            const InterpFrame* next = interpolationFrame(after);
            float a = (float)alpha;
            if (f->sceneBlur && next->sceneBlur) blur.focus += a * (next->fx.dof.focus - blur.focus);
            if (f->sceneLight && next->sceneLight) {
                const LightParams* to = &next->fx.light;
                float up[3], length = 0;
                for (int k = 0; k < 3; k++) { up[k] = lit.up[k] + a * (to->up[k] - lit.up[k]); length += up[k] * up[k]; }
                length = sqrtf(length);
                if (length > 1.0e-4f) for (int k = 0; k < 3; k++) lit.up[k] = up[k] / length;
                lit.focus += a * (to->focus - lit.focus);
                lit.screenZ += a * (to->screenZ - lit.screenZ);
                lit.top += a * (to->top - lit.top); lit.shade += a * (to->shade - lit.shade);
                lit.bounce += a * (to->bounce - lit.bounce); lit.glow += a * (to->glow - lit.glow);
                lit.fogMost += a * (to->fogMost - lit.fogMost); lit.grade += a * (to->grade - lit.grade);
                lit.shadow += a * (to->shadow - lit.shadow);
                lit.lampHalo += a * (to->lampHalo - lit.lampHalo);
                lit.lampShadow += a * (to->lampShadow - lit.lampShadow);
                lit.lampPool += a * (to->lampPool - lit.lampPool);
                lit.lampHeight += a * (to->lampHeight - lit.lampHeight);
                lit.lampFlicker += a * (to->lampFlicker - lit.lampFlicker);
                float sun[3]; length = 0;
                for (int k = 0; k < 3; k++) { sun[k] = lit.sun[k] + a * (to->sun[k] - lit.sun[k]); length += sun[k] * sun[k]; }
                length = sqrtf(length);
                if (length > 1.0e-4f) for (int k = 0; k < 3; k++) lit.sun[k] = sun[k] / length;
                /* The room moves with the view: what keeps its place in it (the clouds' or the leaves' shadows, the
                 * water's glints, the firelight's rhythm, the particles and the footstep dust) stays where it is on the
                 * ground, without blending across a camera cut or world-map wrap. */
                blendSceneRoom(&lit, to, a);
                /* The leaves, the glints, the particles, the light shafts, the firelight and the clouds' drift go on
                 * with the picture's time (times do not blend across the hour they repeat over; cloud drift wraps
                 * cleanly). */
                if (to->surfaceTime >= lit.surfaceTime) lit.surfaceTime += a * (to->surfaceTime - lit.surfaceTime);
                if (to->particleTime >= lit.particleTime) lit.particleTime += a * (to->particleTime - lit.particleTime);
                if (to->shaftTime >= lit.shaftTime) lit.shaftTime += a * (to->shaftTime - lit.shaftTime);
                if (to->flickerTime >= lit.flickerTime) lit.flickerTime += a * (to->flickerTime - lit.flickerTime);
                if (lit.clouds > 0 && to->clouds > 0) {
                    const float period = (float)SCENE_CLOUD_PERIOD;
                    for (int k = 0; k < 2; k++) {
                        float d = to->cloudDrift[k] - lit.cloudDrift[k];
                        if (d < -0.5f * period) d += period;
                        if (d >= 0.0f && d < 0.5f * period) {
                            lit.cloudDrift[k] += a * d;
                            if (lit.cloudDrift[k] >= period) lit.cloudDrift[k] -= period;
                        }
                    }
                }
                if (lit.placeKind && to->placeKind == lit.placeKind &&
                    fabsf(to->placeOrigin[0] - lit.placeOrigin[0]) < 2000.0f &&
                    fabsf(to->placeOrigin[1] - lit.placeOrigin[1]) < 2000.0f) {
                    lit.placeOrigin[0] += a * (to->placeOrigin[0] - lit.placeOrigin[0]);
                    lit.placeOrigin[1] += a * (to->placeOrigin[1] - lit.placeOrigin[1]);
                }
                /* The actors' ground points move with them; their order is the actors'. */
                if (to->figures == lit.figures)
                    for (int k = 0; k < lit.figures; k++)
                        for (int i = 0; i < 3; i++) lit.figure[k][i] += a * (to->figure[k][i] - lit.figure[k][i]);
            }
        }
        if (!vk.interpolationSpans) vk.interpolationSpans = malloc(SPAN_BYTES);
        if (!vk.interpolationSpans) return 0;
        uint32_t spanCount = 0;
        if (f->frozenWrites && !f->wide) for (int i=0;i<count;i++)
            if ((vk.interpolationVertices[i].sample[3]&INTERP_SAMPLE_CAPTURE) && !(vk.interpolationVertices[i].sample[3]&INTERP_SAMPLE_EVOLVING))
                vk.interpolationVertices[i].sample[3] |= INTERP_SAMPLE_NATIVE_CACHE;
        if (f->capture || f->frozen) for (int i = 0; i < count; i++) {
            HiVertex* v = &vk.interpolationVertices[i];
            v->x += f->viewX; v->y += f->viewY;
            v->clipMin += (uint32_t)f->viewX | (uint32_t)f->viewY << 16;
            v->clipMax += (uint32_t)f->viewX | (uint32_t)f->viewY << 16;
        }
        int nativePrefix=interpolationNativePrefix(f,vk.interpolationVertices,(uint32_t)count);
        if (nativePrefix) for (int i=0;i<count;i++)
            if (vk.interpolationVertices[i].sample[3]&INTERP_SAMPLE_EVOLVING)
                vk.interpolationVertices[i].sample[3] |= INTERP_SAMPLE_UNCACHED|INTERP_SAMPLE_STEP_SOURCE;
        for (int i = 0; i < count; i += 3) {
            HiVertex* v = &vk.interpolationVertices[i];
            int exactColor = frozenWideColorSpans(f, v);
            if (!exactColor && !(v->sample[3] & (INTERP_SAMPLE_EVOLVING|INTERP_SAMPLE_NATIVE_CACHE))) continue;
            int32_t rows[8+8*VRAM_H]; VRect box;
            int ints = gp0InterpolationSpans(v,rows,&box);
            if ((size_t)(spanCount+ints+f->pixelCount)*4 > SPAN_BYTES) {
                interpolationReport("native","replay-span-capacity",vblank,alpha); return 0;
            }
            for (int k = 0; k < 3; k++) {
                v[k].sample[1] = spanCount;
                v[k].sample[2] = ints ? (exactColor ? INTERP_SPAN_COLOR : 1u) : 0u;
            }
            if (ints) memcpy(vk.interpolationSpans+spanCount,rows,(size_t)ints*4);
            spanCount += ints;
        }
        int nativeBatch=!vk.hiN && !f->wide && f->capture && !nativePrefix;
        uint32_t batchBase=spanCount;
        if (nativeBatch) spanCount+=(uint32_t)count/3*5;
        size_t vb = (size_t)count*sizeof(HiVertex), pb = (size_t)f->pixelCount*4, sb = (size_t)spanCount*4;
        size_t lb = f->sceneLight && lightNeedsBlock(&lit) ? lightBlockBytes(&lit) : 0; /* lightBlock's */
        endBatch();
        if (vb > frameVertexBytes || pb+sb+lb > SPAN_BYTES) return 0;
        uint32_t packOffsets[INTERP_PACK_PAGES];
        unsigned packCount = 0;
        uint64_t uploadStart = vk.resUploadBytes;
        if (f->packPages) for (unsigned i = 0; i < INTERP_PACK_PAGES; ++i) {
            if (!(f->packPages & (UINT64_C(1) << i))) continue;
            const TextureSample* page = interpolationPackPage(i);
            size_t pixels = (size_t)page->w * page->h * page->scale * page->scale;
            int64_t offset = resPlace(page, pixels, RES_REPLAY_IMAGE);
            if (offset < 0) {
                interpolationReport("native", "replay-pack-capacity", vblank, alpha);
                return 0;
            }
            packOffsets[i] = (uint32_t)offset;
            ++packCount;
        }
        size_t subBytes = 0;
        for (unsigned si = 0; si < subPoseCount; ++si) {
            const SpritePose* sub = subPoses[si].pose;
            TextureSample subSample = {.revision = sub->revision, .w = sub->w, .h = sub->h,
                                       .scale = sub->scale, .indices = sub->indices, .keep = 1};
            size_t spx = (size_t)sub->w * sub->h * sub->scale * sub->scale;
            subPoses[si].kept = resPlace(&subSample, spx, RES_IMAGE);
            if (subPoses[si].kept >= 0) {
                ++packCount;
                subBytes += (size_t)(1u + subPoses[si].palSize) * 4u;
            }
        }
        if (frame()->vertexUsed+vb > frameVertexBytes || frame()->spanUsed+pb+sb+lb+subBytes > SPAN_BYTES) {
            if(vk.presentAcquired)return 0;
            submitFrame(NULL,NULL);
        }
        VkCommandBuffer cmd = recording(); FrameCtx* ctx = frame();
        if (packCount) resFlush(ctx);
        uint32_t base = (uint32_t)(ctx->spanUsed/4);
        size_t mb = (size_t)f->mipCount * sizeof(uint32_t);
        if (ctx->spanUsed + pb + sb + lb + subBytes + mb > SPAN_BYTES) mb = 0;
        uint32_t mipBase = base + f->pixelCount + spanCount;
        if (nativeBatch) for (int i=0;i<count;i+=3) {
            const HiVertex* v=vk.interpolationVertices+i;
            uint32_t* entry=(uint32_t*)(vk.interpolationSpans+batchBase+i/3*5);
            entry[0]=v->sample[2]?base+f->pixelCount+v->sample[1]:UINT32_MAX;
            entry[1]=v->mode;entry[2]=v->texWindow;entry[3]=v->sample[0];
            VRect box;int32_t rows[8+8*VRAM_H];
            entry[4]=gp0InterpolationSpans(v,rows,&box)?(uint32_t)interpolationFeedback(v,box):0;
        }
        uint32_t* framePixels = (uint32_t*)(ctx->spans.map + ctx->spanUsed);
        if (pb) memcpy(framePixels, f->pixels, pb);
        if (sb) memcpy(ctx->spans.map+ctx->spanUsed+pb,vk.interpolationSpans,sb);
        if (mb) memcpy(ctx->spans.map+ctx->spanUsed+pb+sb,f->mipWords,mb);
        ctx->spanUsed += pb+sb+mb;
        for (unsigned si = 0; si < subPoseCount; ++si) {
            if (subPoses[si].kept < 0) continue;
            size_t need = (size_t)(1u + subPoses[si].palSize) * 4u;
            if (ctx->spanUsed + need > SPAN_BYTES) { subPoses[si].kept = -1; continue; }
            uint32_t* dst = (uint32_t*)(ctx->spans.map + ctx->spanUsed);
            subPoses[si].spanOffset = (uint32_t)(ctx->spanUsed / 4u);
            dst[0] = (uint32_t)subPoses[si].kept;
            memcpy(dst + 1, f->pixels + subPoses[si].palOffset, (size_t)subPoses[si].palSize * 4u);
            ctx->spanUsed += need;
        }
        unsigned mipTriangles = 0, baseOnlyTriangles = 0;
        for (int i = 0; i < count; i++) {
            HiVertex* v = &vk.interpolationVertices[i];
            if (v->sample[3] && !(v->sample[3]&INTERP_SAMPLE_CAPTURE)) {
                if (subPoseCount && (v->sample[0] & 0x80000000u) && (v->sample[3] & INTERP_SAMPLE_PALETTE)) {
                    unsigned si = v->sample[0] & 0x7fffffffu;
                    if (si < subPoseCount && subPoses[si].kept >= 0) {
                        v->sample[0] = subPoses[si].spanOffset;
                    } else if (si < subPoseCount) {
                        v->sample[0] = subPoses[si].origSample0 + base;
                        v->sample[3] = subPoses[si].origSample3;
                    }
                    continue;
                }
                if (!(v->sample[3] & INTERP_SAMPLE_RESIDENT)) v->sample[0] += base;
                else if (v->sample[3] & INTERP_SAMPLE_PALETTE) {
                    uint32_t header = v->sample[0];
                    framePixels[header] = packOffsets[f->pixels[header]];
                    v->sample[0] += base;
                } else v->sample[0] = packOffsets[v->sample[0]];
                if (v->sample[3] & INTERP_SAMPLE_MIPS) {
                    if (mb && !(v->wideEdge & INTERP_MIP_BASE_ONLY)) {
                        v->wideEdge += mipBase;
                        mipTriangles += i % 3 == 0;
                    } else {
                        v->wideEdge |= INTERP_MIP_BASE_ONLY;
                        baseOnlyTriangles += i % 3 == 0;
                    }
                }
            }
            else if ((v->sample[3] & (INTERP_SAMPLE_EVOLVING | INTERP_SAMPLE_NATIVE_CACHE)) ||
                     v->sample[2] == INTERP_SPAN_COLOR) v->sample[1] += base + f->pixelCount;
        }
        memcpy(ctx->vertices.map+ctx->vertexUsed,vk.interpolationVertices,vb);
        VkDeviceSize offset = ctx->vertexUsed;
        ctx->vertexUsed += vb;
        ctx->vertexUsed = (ctx->vertexUsed+sizeof(GpuVertex)-1)/sizeof(GpuVertex)*sizeof(GpuVertex);
        interpolationBarrier(cmd);
        uint32_t rgb = f->background;
        uint32_t r = (rgb&255u)>>3, g = (rgb>>8&255u)>>3, b = (rgb>>16&255u)>>3;
        VkClearColorValue clear = {.uint32={(r<<3|r>>2)|(g<<3|g>>2)<<8|(b<<3|b>>2)<<16,0,0,0}};
        vkCmdClearColorImage(cmd,vk.interpolationImage[slot],VK_IMAGE_LAYOUT_GENERAL,&clear,1,&colorRange);
        if (blurAt >= 0) {
            VkClearColorValue nothing = {.uint32 = {0xFFFFFFFFu, 0, 0, 0}}; /* dof.comp DEPTH_FAR */
            vkCmdClearColorImage(cmd, vk.scene.depth[SCENE_REPLAY], VK_IMAGE_LAYOUT_GENERAL, &nothing, 1, &colorRange);
            sceneSets(ctx, SCENE_REPLAY);
            if (f->sceneLight || f->sceneFilm) sceneLightSets(ctx, SCENE_REPLAY);
        }
        interpolationBarrier(cmd);
        vkCmdBindVertexBuffers(cmd,0,1,&ctx->vertices.buffer,&offset);
        HiDrawConstants c = {.n = vk.interpolationN, .color = vk.hiN ? vk.hiColor : HIRES_COLOR_DITHER_1X,
                             .targetW = vk.interpolationCanvasW * vk.interpolationN,
                             .targetH = vk.interpolationCanvasH * vk.interpolationN,
                             .ditherX = f->viewX, .ditherY = f->viewY, .rasterScale = 1};
        int canvasW = c.targetW, canvasH = c.targetH;
        if (f->capture || f->frozen) {
            c.targetW = (f->wide?(vk.hiN?vk.hiWideW:WIDE_W):VRAM_W)*vk.interpolationN;
            c.targetH = f->wide ? hiWideRasterHeight(c.n, vk.interpolationCanvasH) : VRAM_H * c.n;
            c.ditherX = c.ditherY = 0;
        }
        /* Keep the replay canvas, effects and copies on the display grid.
         * Only eligible scene runs use a smaller raster. The coarse shader
         * expands each covered sample within its native pixel as on a live
         * frame, so the viewport translation does not shift the raster. */
        int raster = hiresSceneScaleNow();
        int reduced = raster < c.n;
        int coarseViewportW = reduced ? hiViewportSize(c.targetW / c.n * raster) : 0;
        int coarseViewportH = reduced ? hiViewportSize(c.targetH / c.n * raster) : 0;
        if (inPlace) {
            int wideH = hiWideRasterHeight(c.n, vk.hiWideH);
            hiBatchViewport(f->wide, wideH, c.n, &c.targetW, &c.targetH);
            if (reduced) hiBatchViewport(f->wide, wideH, raster, &coarseViewportW, &coarseViewportH);
        }
        int samples = hiresSceneMsaaNow();
        /* Ordinary snapshots own their source texels. Their private target
         * can take the same ordered lists as a live batch. Captures with
         * evolving sources still need the per-operation replay below. */
        int orderedReplay = vk.orderedEnabled && !f->capture && !f->frozen;
        int prevPreDraw = vk.hiPreDraw;
        vk.hiPreDraw = f->preMod;
        unsigned coarseTriangles = 0, aaTriangles = 0;
        uint32_t operation = 0, first = 0;
        while (first < (uint32_t)count || operation < f->opCount) {
            int sourceChanged=0;
            while (operation < f->opCount && opAt[operation] == first) {
                const InterpOp* op = &f->ops[operation++];
                if (op->kind == INTERP_OP_CACHE) {
                    if (nativePrefix) { sourceChanged=1; continue; }
                    CaptureConstants cc = {.n=vk.interpolationN,.seed=op->w?(int)(base+op->data):-1};
                    interpolationPass(cmd,ctx->interpolationSet[slot],vk.capturePipeline,&cc,sizeof(cc),1,1,0,3,NULL);
                    interpolationBarrier(cmd);
                } else if (op->kind==INTERP_OP_FROZEN) {
                    VRect r=f->frozenRects[op->data];
                    interpolationCopyImage(vk.interpolationFrozen[before*INTERP_FREEZES+op->data],0,0,vk.interpolationSource,0,0,
                        (r.x1-r.x0+1)*vk.interpolationN,(r.y1-r.y0+1)*vk.interpolationN);
                    interpolationBarrier(cmd);
                } else {
                    interpolationCopyReplay(cmd,vk.interpolationImage[slot],op,vk.interpolationN,f->wide);
                    sourceChanged=1;
                }
            }
            if (nativePrefix && sourceChanged) {
                interpolationCopyImage(vk.interpolationImage[slot],0,0,vk.interpolationSource,0,0,canvasW,canvasH);
                interpolationBarrier(cmd);
            }
            if (first >= (uint32_t)count) break;
            const HiVertex* v = &vk.interpolationVertices[first];
            if (nativeBatch && (v->sample[3]&INTERP_SAMPLE_EVOLVING)) {
                uint32_t end=first+3,limit=operation<f->opCount?opAt[operation]:(uint32_t)count;
                while (end<limit && (vk.interpolationVertices[end].sample[3]&INTERP_SAMPLE_EVOLVING)) end+=3;
                CaptureConstants cc={.n=1,.action=3,.first=(int)(base+f->pixelCount+batchBase+first/3*5),.seed=(int)((end-first)/3)};
                interpolationPass(cmd,ctx->interpolationSet[slot],vk.capturePipeline,&cc,sizeof(cc),1,1,0,3,NULL);
                interpolationBarrier(cmd);first=end;continue;
            }
            if (!nativePrefix && (v->sample[3]&(INTERP_SAMPLE_EVOLVING|INTERP_SAMPLE_NATIVE_CACHE))) {
                if (!f->wide) {
                    if (v->sample[2]) {
                        VRect box; int32_t rows[8+8*VRAM_H]; gp0InterpolationSpans(v,rows,&box);
                        CaptureConstants cc = {.n=vk.interpolationN,.action=1,.first=(int)v->sample[1],
                            .source={(int16_t)v->sample[0],(int16_t)(v->sample[0]>>16)},.mode=v->mode,.window=v->texWindow,
                            .feedback=interpolationFeedback(v,box)};
                        if (v->sample[3]&INTERP_SAMPLE_NATIVE_CACHE) {
                            VRect r=f->frozenRects[v->sample[3]>>24];
                            cc.frozen=1; cc.source[0]=(v->tex&15)*64; cc.source[1]=((v->tex>>4)&1)*256;
                            cc.readOffset[0]=-r.x0; cc.readOffset[1]=-r.y0; cc.feedback=0;
                        }
                        interpolationPass(cmd,ctx->interpolationSet[slot],vk.capturePipeline,&cc,sizeof(cc),1,1,0,3,NULL);
                        interpolationBarrier(cmd);
                    } else {
                        CaptureConstants cc = {.action=2};
                        interpolationPass(cmd,ctx->interpolationSet[slot],vk.capturePipeline,&cc,sizeof(cc),1,1,0,3,NULL);
                        interpolationBarrier(cmd);
                    }
                    interpolationPass(cmd,ctx->interpolationSet[slot],vk.hiDrawPipeline,&c,sizeof(c),canvasW,canvasH,first,3,f);
                } else {
                    uint32_t limit=operation<f->opCount?opAt[operation]:(uint32_t)count;
                    uint32_t parallel=interpolationWideParallel(vk.interpolationVertices,first,limit);
                    if(parallel>first) {
                        VkPipeline pipeline=hiBatchDisjoint(v,parallel-first)?vk.interpolationWidePipeline:vk.hiWidePipeline;
                        interpolationPass(cmd,ctx->interpolationSet[INTERP_FRAMES+1],pipeline,&c,sizeof(c),canvasW,canvasH,first,parallel-first,f);
                        interpolationBarrier(cmd);first=parallel;continue;
                    }
                    if(!interpolationWideReplay(cmd,ctx->interpolationSet[INTERP_FRAMES+1],&c,canvasW,canvasH,first,v,f)) {
                        vk.hiPreDraw = prevPreDraw;
                        interpolationBarrier(cmd);vk.needBarrier=1;interpolationReport("native","replay-run-capacity",vblank,alpha);return 0;
                    }
                    vkCmdBindVertexBuffers(cmd,0,1,&ctx->vertices.buffer,&offset);
                }
                interpolationBarrier(cmd); first += 3;
            } else {
                uint32_t end = first+3, limit = operation < f->opCount ? opAt[operation] : (uint32_t)count;
                /* The scene's triangles store their depth too, up to where it
                 * ended; there the canvas is blurred, and the rest (the UI)
                 * is drawn over it as in the native frame. */
                int inScene = blurAt >= 0 && first < (uint32_t)blurAt;
                if (inScene && limit > (uint32_t)blurAt) limit = (uint32_t)blurAt;
                int scene = (reduced || samples) && hiSceneTriangle(v);
                int coarse = reduced && scene && (inScene ? sceneCoarseEnsure() : hiCoarseEnsure());
                int msaa = samples && scene;
                /* The coarse shader can expand straight into the private
                 * copy. A list would append and resolve a node for every
                 * expanded pixel and cost more on the sampled scene. */
                int useLists = orderedReplay && !coarse && (!inScene || vk.orderedDepthState > 0);
                /* An interlocked pass orders only the triangles of one raster
                 * shift (vk.c hiShiftBoxesAdd): another shift starts a pass. */
                if (vk.interlock || useLists || msaa) while (end < limit) {
                    const HiVertex* next = vk.interpolationVertices + end;
                    if ((!nativePrefix && (next->sample[3] & (INTERP_SAMPLE_EVOLVING | INTERP_SAMPLE_NATIVE_CACHE))) ||
                        ((reduced || samples) && hiSceneTriangle(next) != scene) ||
                        ((msaa || !useLists) && next->rasterShift != v->rasterShift)) break;
                    end += 3;
                }
                VkPipeline pipeline = coarse ? (f->wide ? vk.hiWideCoarsePipeline : vk.hiCoarsePipeline)
                                             : (f->wide ? vk.hiWidePipeline : vk.hiDrawPipeline);
                HiDrawConstants draw = c;
                draw.rasterScale = coarse ? raster : draw.n;
                if (coarse) {
                    draw.targetW = coarseViewportW;
                    draw.targetH = coarseViewportH;
                    coarseTriangles += (end - first) / 3;
                }
                if (inScene) {
                    pipeline = vk.scene.draw[f->wide != 0][coarse][0];
                    draw.depthW = canvasW; draw.depthH = canvasH;
                }
                VkPipeline aaPipeline = msaa ? hiMsaaPipeline(samples, inScene, coarse, f->wide != 0) : VK_NULL_HANDLE;
                if (msaa && !aaPipeline) {
                    /* Let the next live draws and their new snapshots agree
                     * on the fallback if this sample count failed to set up. */
                    vk.hiPreDraw = prevPreDraw;
                    vk.needBarrier = 1;
                    interpolationReport("native", "scene-msaa-unavailable", vblank, alpha);
                    interpolationReset();
                    return 0;
                }
                /* The canvas's 1x pixels where this run rasterises them. */
                int left = inPlace ? rasterShiftX(v) : 0, top = inPlace ? rasterShiftY(v) : 0;
                VRect area = {left, top, left + canvasW / c.n - 1, top + canvasH / c.n - 1};
                int areaW = (area.x1 + 1) * draw.rasterScale, areaH = (area.y1 + 1) * draw.rasterScale;
                if (inScene) interpolationDepthSet = ctx->sceneDepthSet[SCENE_REPLAY];
                int timing = gtStart(cmd, GT_REPLAY);
                VkDescriptorSet targetSet = ctx->interpolationSet[f->wide ? INTERP_FRAMES + 1 : slot];
                if (aaPipeline) {
                    draw.rasterScale = coarse ? raster : draw.n;
                    if (!coarse) {
                        draw.targetW = hiViewportSize(c.targetW);
                        draw.targetH = hiViewportSize(c.targetH);
                    }
                    if (vk.orderedEnabled) {
                        hiOrderedMsaaDraw(ctx, v, offset + (size_t)first * sizeof(*v), end - first, canvasW, canvasH,
                                          f->wide != 0, targetSet, interpolationDepthSet, &draw, aaPipeline, samples);
                        vkCmdBindVertexBuffers(cmd, 0, 1, &ctx->vertices.buffer, &offset);
                    } else {
                        VkRect2D scissor = hiMsaaScissor(v, end - first, draw.rasterScale, areaW, areaH);
                        hiMsaaDraw(cmd, aaPipeline, targetSet, interpolationDepthSet, scissor, &draw, samples, first, end - first);
                    }
                    aaTriangles += (end - first) / 3;
                } else if (useLists) {
                    /* As a live batch's run (vk.c drawHiBatch): its opaque faces, fills and seam
                     * strips in direct passes where the device has them, the rest on the lists. */
                    if (!coarse && vk.direct.state > 0)
                        hiDirectRun(ctx, targetSet, interpolationDepthSet, f->wide != 0, v,
                                    offset + (size_t)first * sizeof(*v), end - first, canvasW, canvasH, canvasW, canvasH,
                                    &draw, hiresSceneEdgesNow());
                    else
                        drawOrdered(ctx, v, sizeof(*v), offset + (size_t)first * sizeof(*v), 0, end - first,
                                    draw.n, coarse ? raster : draw.n, canvasW, canvasH, f->wide ? 3 : 2,
                                    &draw, sizeof(draw), targetSet, interpolationDepthSet, &draw.depthX, NULL);
                    vkCmdBindVertexBuffers(cmd, 0, 1, &ctx->vertices.buffer, &offset);
                } else {
                    interpolationPassClip(cmd, targetSet, pipeline, &draw, sizeof(draw), areaW, areaH, first,
                                          end - first, f, &area);
                }
                gtStop(cmd, timing);
                interpolationDepthSet = VK_NULL_HANDLE;
                interpolationBarrier(cmd); first = end;
                if (inScene && first >= (uint32_t)blurAt) {
                    /* The canvas is the frame's view: the game's frame starts at its origin inside it. */
                    vk.scene.ditherX = c.ditherX; vk.scene.ditherY = c.ditherY; /* as the canvas's draws */
                    int32_t particleBlock = -1;
                    if (f->sceneLight)
                        particleBlock = sceneLightRecord(cmd, ctx, SCENE_REPLAY, 0, 0, f->viewW, f->viewH, -1, 0, 0, 0, 0, 0, 0,
                                                         vk.interpolationN, &lit, lit.centerX + (float)f->originX,
                                                         lit.centerY + (float)f->originY);
                    if (f->sceneBlur)
                        sceneBlurRecord(cmd, ctx, SCENE_REPLAY, 0, 0, f->viewW, f->viewH, -1, 0, 0, 0, 0, 0, 0, vk.interpolationN, &blur);
                    sceneParticlesRecord(cmd, ctx, SCENE_REPLAY, 0, 0, f->viewW, f->viewH, -1, 0, 0, 0, 0, 0, 0, vk.interpolationN, &lit,
                                         lit.centerX + (float)f->originX, lit.centerY + (float)f->originY, particleBlock, 0);
                    /* The film last, its grain where the frame's is (the canvas is laid out as the frame). */
                    if (f->sceneFilm)
                        sceneFilmRecord(cmd, ctx, SCENE_REPLAY, 0, 0, f->viewW, f->viewH, -1, 0, 0, 0, 0, 0, 0, vk.interpolationN, &lit);
                    if (covering)
                        sceneCoverRecord(cmd, ctx, SCENE_REPLAY, vk.interpolationImage[INTERP_FRAMES], coverX, coverY, coverW, coverH,
                                         vk.interpolationN, &coverMap);
                    vk.scene.ditherX = vk.scene.ditherY = 0;
                    interpolationBarrier(cmd);
                    vkCmdBindVertexBuffers(cmd,0,1,&ctx->vertices.buffer,&offset);
                }
            }
        }
        vk.hiPreDraw = prevPreDraw;
        vk.needBarrier = 1;
        vk.intermediatePictures++;
        if (vk.env.interpolationLog) {
            gpuLog("interpolation: intermediate at %.3f alpha %.6f", vblank, alpha);
            if (coarseTriangles) gpuLog("interpolation: scene raster %dx at %.3f, %u triangles", raster, vblank, coarseTriangles);
            if (aaTriangles) gpuLog("interpolation: scene MSAA %dx at %.3f, %u triangles", samples, vblank, aaTriangles);
            if (mipTriangles || baseOnlyTriangles)
                gpuLog("interpolation: anisotropy at %.3f, %u mip triangles, %u base-only, %zu mip bytes",
                       vblank, mipTriangles, baseOnlyTriangles, mb);
            if (packCount)
                gpuLog("interpolation: resident pack at %.3f, %u pages, %llu base bytes uploaded",
                       vblank, packCount, (unsigned long long)(vk.resUploadBytes - uploadStart));
        }
    }
    pc->src = 4; pc->rgb24 = 0;
    /* Endpoints are local images. The prior game frame may live in the
     * other native framebuffer; use the current frame's display crop. */
    pc->disp[0] = -(pc->disp[0] - current->viewX + (slot == INTERP_FRAMES && (f->capture || f->frozen) ? f->viewX : 0)) * vk.interpolationN;
    pc->disp[1] = -(pc->disp[1] - current->viewY + (slot == INTERP_FRAMES && (f->capture || f->frozen) ? f->viewY : 0)) * vk.interpolationN;
    pc->disp[2] *= vk.interpolationN; pc->disp[3] *= vk.interpolationN;
    vk.pictureOverride = frame()->interpolationPicture[slot];
    vk.interpolatedPictures++;
    interpolationReport(slot == INTERP_FRAMES ? "intermediate" : "endpoint", "compatible", vblank, alpha);
    if (slot == INTERP_FRAMES) {
        const char* const names[] = {"motion-model", "motion-mecha", "motion-particle", "motion-sprite", "motion-shadow", "motion-transition", "motion-wave", "motion-terrain"};
        for (unsigned k = 0; k < sizeof(names) / sizeof(names[0]); k++)
            if (motionKinds & (1u << k)) interpolationReport(names[k], "compatible", vblank, alpha);
    }
    return 1;
}
