/* H.264 of a host movie::Decoder through VideoToolbox: included by shared/runtime/movie_host.c in the parts of the games
   that share it (Jamboree, Mario vs. Donkey Kong; Luigi's Mansion 3, Ori), after their Movie, Signals, free_out,
   push_ready, note and frame_bytes. Movie has: avc, vt, vt_fmt, sps, pps, nsps, npps, held, nheld, scratch, scratch_cap,
   n_out. NV12 out (format 4), or packed RGBA (format 3, the texture mode). */
/* ---- H.264 through VideoToolbox ---- */
typedef struct { const uint8_t *p; int n; } Nal;
/* The NAL units of one input: Annex B (start codes) or 4-byte length prefixes; -1 when the lengths do not add up. */
static int split_nals(const uint8_t *d, int n, Nal *out, int max) {
    int k = 0;
    if (n >= 4 && !d[0] && !d[1] && (d[2] == 1 || (!d[2] && d[3] == 1))) {
        int start = -1;
        for (int i = 0; i + 3 <= n;) {
            if (!d[i] && !d[i + 1] && d[i + 2] == 1) {
                if (start >= 0 && k < max) { int end = i; while (end > start && !d[end - 1]) end--; out[k++] = (Nal){d + start, end - start}; }
                i += 3; start = i; continue;
            }
            i++;
        }
        if (start >= 0 && start < n && k < max) out[k++] = (Nal){d + start, n - start};
        return k;
    }
    for (int i = 0; i + 4 <= n && k < max;) {
        uint32_t len = (uint32_t)d[i] << 24 | (uint32_t)d[i + 1] << 16 | (uint32_t)d[i + 2] << 8 | d[i + 3]; i += 4;
        if (!len || len > (uint32_t)(n - i)) return -1;
        out[k++] = (Nal){d + i, (int)len}; i += (int)len;
    }
    return k;
}
static void avc_close(Movie *m) {
    if (m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; }
    if (m->vt_fmt) { CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    for (int i = 0; i < m->nheld; i++) free(m->held[i].nv12);
    m->nheld = 0;
}
/* VideoToolbox output (synchronous: inside VTDecompressionSessionDecodeFrame, under the decoder's lock): copy the NV12
   planes into a held frame. */
static void avc_output(void *ref, void *frame, OSStatus st, VTDecodeInfoFlags info, CVImageBufferRef img, CMTime pts, CMTime dur) {
    Movie *m = ref; (void)frame; (void)info; (void)dur;
    if (st != noErr || !img) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 decode error %d", (int)st); return; }
    if (m->nheld == AVC_HOLD) runtime_fail("movie decoder: H.264 reorder buffer full");
    CVPixelBufferLockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    if (m->format == FORMAT_RGBA) {   /* texture mode: BGRA from VideoToolbox, swapped to packed RGBA */
        if ((int)CVPixelBufferGetWidth(img) < m->w || (int)CVPixelBufferGetHeight(img) < m->h || CVPixelBufferIsPlanar(img)) runtime_fail("movie decoder: unexpected H.264 BGRA frame layout");
        uint8_t *f = malloc((size_t)frame_bytes(m)); if (!f) runtime_fail("movie H.264 frame allocation");
        const uint8_t *src = CVPixelBufferGetBaseAddress(img); size_t rs = CVPixelBufferGetBytesPerRow(img);
        for (int r = 0; r < m->h; r++) {
            const uint8x16x4_t *in = (const void *)(src + r * rs); uint8_t *o = f + (size_t)r * m->w * 4; int x = 0;
            for (; x + 16 <= m->w; x += 16) { uint8x16x4_t v = vld4q_u8((const uint8_t *)in + x * 4); uint8x16_t b = v.val[0]; v.val[0] = v.val[2]; v.val[2] = b; vst4q_u8(o + x * 4, v); }
            for (; x < m->w; x++) { const uint8_t *q = src + r * rs + x * 4; o[4 * x] = q[2]; o[4 * x + 1] = q[1]; o[4 * x + 2] = q[0]; o[4 * x + 3] = q[3]; }
        }
        CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
        m->held[m->nheld].nv12 = f; m->held[m->nheld++].time = CMTimeConvertScale(pts, 1000000, kCMTimeRoundingMethod_Default).value;
        return;
    }
    if ((int)CVPixelBufferGetWidth(img) < m->w || (int)CVPixelBufferGetHeight(img) < m->h || CVPixelBufferGetPlaneCount(img) != 2) {
        LOG("【红】H.264 frame %zux%zu with %zu planes for the configured %dx%d NV12", CVPixelBufferGetWidth(img), CVPixelBufferGetHeight(img), CVPixelBufferGetPlaneCount(img), m->w, m->h);
        runtime_fail("movie decoder: unexpected H.264 frame layout");
    }
    uint8_t *f = malloc((size_t)frame_bytes(m)); if (!f) runtime_fail("movie H.264 frame allocation");
    const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(img, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(img, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(img, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(img, 1);
    for (int r = 0; r < m->h; r++) memcpy(f + (size_t)r * m->w, y + r * ys, (size_t)m->w);
    for (int r = 0; r < m->h / 2; r++) memcpy(f + (size_t)m->w * m->h + (size_t)r * m->w, uv + r * uvs, (size_t)m->w);
    CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
    m->held[m->nheld].nv12 = f; m->held[m->nheld++].time = CMTimeConvertScale(pts, 1000000, kCMTimeRoundingMethod_Default).value;
}
static int avc_session(Movie *m) {
    if (m->vt) return 1;
    if (!m->nsps || !m->npps) return 0;
    const uint8_t *sets[2] = {m->sps, m->pps}; size_t sizes[2] = {(size_t)m->nsps, (size_t)m->npps};
    OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, 2, sets, sizes, 4, &m->vt_fmt);
    if (st) { LOG("【红】H.264 parameter sets rejected: %d", (int)st); runtime_fail("movie decoder: H.264 parameter sets"); }
    CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    int pf = m->format == FORMAT_RGBA ? kCVPixelFormatType_32BGRA : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange; CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &pf);
    CFDictionarySetValue(attrs, kCVPixelBufferPixelFormatTypeKey, n); CFRelease(n);
    VTDecompressionOutputCallbackRecord cb = {avc_output, m};
    st = VTDecompressionSessionCreate(NULL, m->vt_fmt, NULL, attrs, &cb, &m->vt); CFRelease(attrs);
    if (st) { LOG("【红】VideoToolbox H.264 session: %d", (int)st); runtime_fail("movie decoder: VideoToolbox H.264 session"); }
    LOG("VideoToolbox H.264 session for %dx%d", m->w, m->h);
    return 1;
}
/* An SPS (7) or PPS (8) NAL unit replaces the kept one; returns 1 when it changed. */
static int avc_param(Movie *m, const uint8_t *p, int n) {
    int type = p[0] & 31; uint8_t *dst = type == 7 ? m->sps : m->pps; int *len = type == 7 ? &m->nsps : &m->npps;
    if (n > AVC_PARAM) runtime_fail("movie decoder: H.264 parameter set too large");
    if (*len == n && !memcmp(dst, p, (size_t)n)) return 0;
    memcpy(dst, p, (size_t)n); *len = n; return 1;
}
/* The format's codec-specific data: csd-0 / csd-1 as MediaCodec has them (Annex B parameter sets), or the MP4 avcC record
   (version 1, then SPS and PPS each with a 16-bit length) the movie library keeps under "avcc". Super Mario Odyssey's
   movies carry their SPS and PPS only there (avcc, 61 bytes; the first input is an IDR slice without them). */
static void avc_codec_data(Movie *m, const void *format) {
    static bool (*find_buffer)(const void *, const char *, void **); static void *(*buffer_data)(const void *); static size_t (*buffer_size)(const void *);
    if (!find_buffer) {
        need_symbol((void **)&buffer_data, "_ZNK5movie6Buffer4DataEv"); need_symbol((void **)&buffer_size, "_ZNK5movie6Buffer4SizeEv");
        need_symbol((void **)&find_buffer, "_ZNK5movie9MediaData10FindBufferEPKcPPNS_6BufferE");
    }
    static const char *const keys[] = {"csd-0", "csd-1", "csd-2", "avcc", "avcC"};   /* the movie library's own key names */
    for (int k = 0; k < 5; k++) {
        void *buf = NULL; if (!find_buffer(format, keys[k], &buf) || !buf) continue;
        const uint8_t *d = buffer_data(buf); int n = (int)buffer_size(buf); if (!d || n <= 0) continue;
        if (n > 7 && d[0] == 1) {   /* avcC */
            int at = 5, count = d[at++] & 31;
            for (int pass = 0; pass < 2; pass++) {
                for (int i = 0; i < count && at + 2 <= n; i++) { int len = d[at] << 8 | d[at + 1]; at += 2; if (len <= 0 || at + len > n) break; avc_param(m, d + at, len); at += len; }
                if (!pass && at < n) count = d[at++];
            }
        } else {
            Nal nals[8]; int c = split_nals(d, n, nals, 8);
            for (int i = 0; i < c; i++) if ((nals[i].p[0] & 31) == 7 || (nals[i].p[0] & 31) == 8) avc_param(m, nals[i].p, nals[i].n);
        }
    }
    LOG("H.264 parameter sets from the format: SPS %d bytes, PPS %d bytes", m->nsps, m->npps);
}
/* One input: parameter sets update the session, the other NAL units (access unit delimiters dropped) are one sample. */
static void avc_decode(Movie *m, const uint8_t *d, int n, int64_t time) {
    Nal nals[128]; int k = split_nals(d, n, nals, 128);
    if (k < 0) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 input of %d bytes is neither Annex B nor length-prefixed", n); return; }
    size_t bytes = 0; int changed = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31;
        if (type == 7 || type == 8) changed |= avc_param(m, nals[i].p, nals[i].n);
        else if (type != 9) bytes += 4 + (size_t)nals[i].n;
    }
    if (changed && m->vt) { VTDecompressionSessionWaitForAsynchronousFrames(m->vt); VTDecompressionSessionInvalidate(m->vt); CFRelease(m->vt); m->vt = NULL; CFRelease(m->vt_fmt); m->vt_fmt = NULL; }
    if (!bytes) return;
    if (!avc_session(m)) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】H.264 slice before its SPS and PPS"); return; }
    if (m->scratch_cap < bytes) { free(m->scratch); m->scratch = malloc(bytes); m->scratch_cap = bytes; if (!m->scratch) runtime_fail("movie H.264 sample buffer"); }
    size_t at = 0;
    for (int i = 0; i < k; i++) {
        int type = nals[i].p[0] & 31; if (type == 7 || type == 8 || type == 9) continue;
        uint32_t len = (uint32_t)nals[i].n; uint8_t *o = m->scratch + at;
        o[0] = (uint8_t)(len >> 24); o[1] = (uint8_t)(len >> 16); o[2] = (uint8_t)(len >> 8); o[3] = (uint8_t)len;
        memcpy(o + 4, nals[i].p, len); at += 4 + len;
    }
    CMBlockBufferRef block = NULL; CMSampleBufferRef sample = NULL;
    CMSampleTimingInfo timing = {.duration = kCMTimeInvalid, .presentationTimeStamp = CMTimeMake(time, 1000000), .decodeTimeStamp = kCMTimeInvalid};
    if (CMBlockBufferCreateWithMemoryBlock(NULL, m->scratch, bytes, kCFAllocatorNull, NULL, 0, bytes, 0, &block) ||
        CMSampleBufferCreateReady(NULL, block, m->vt_fmt, 1, 1, &timing, 1, &bytes, &sample)) runtime_fail("movie decoder: H.264 sample buffer");
    VTDecodeInfoFlags info = 0;
    OSStatus st = VTDecompressionSessionDecodeFrame(m->vt, sample, 0, NULL, &info);
    CFRelease(sample); CFRelease(block);
    if (st) { m->errors++; m->last_error = ST_ERROR; if (m->errors <= 4) LOG("【红】VideoToolbox DecodeFrame: %d at %lld us", (int)st, (long long)time); }
}
/* Hand held frames over in presentation order: all of them at end of stream, else those beyond the reorder depth. */
static void avc_emit(Movie *m, Signals *s, int all) {
    while (m->nheld > (all ? 0 : AVC_REORDER)) {
        int best = 0; for (int i = 1; i < m->nheld; i++) if (m->held[i].time < m->held[best].time) best = i;
        int slot = free_out(m); if (slot < 0) return;
        memcpy(m->out[slot], m->held[best].nv12, (size_t)frame_bytes(m)); free(m->held[best].nv12);
        int64_t time = m->held[best].time; m->held[best] = m->held[--m->nheld];
        if (!m->format_sent) { m->format_sent = 1; if (negative() != 2) note(m, s, EV_FORMAT); }
        push_ready(m, s, slot, 0, time, frame_bytes(m)); m->frames++;
    }
}
static int avc_decode_one(Movie *m, Signals *s, const Pending *p) {
    int eos = p->flags & FLAG_EOS && !m->eos_in, need = eos ? m->nheld + (p->size > 0) + 1 : p->size > 0;
    int freeslots = 0; for (int i = 0; i < m->n_out; i++) freeslots += !m->out_held[i];
    if (freeslots < need) return 0;
    if (p->size > 0) {
        uint64_t t0 = now_ns(); avc_decode(m, m->in[p->index] + p->offset, p->size, p->time); m->decode_ns += now_ns() - t0;
        if (m->frames && m->frames % 300 == 0) LOG("%llu frames, decode %.2f ms per frame", (unsigned long long)m->frames, m->decode_ns / 1e6 / (double)m->frames);
    }
    avc_emit(m, s, 0);
    if (eos) {
        if (m->vt) VTDecompressionSessionWaitForAsynchronousFrames(m->vt);
        avc_emit(m, s, 1);
        m->eos_in = 1; int slot = free_out(m); if (slot < 0) runtime_fail("movie decoder: no slot for end of stream");
        push_ready(m, s, slot, FLAG_EOS, p->time, 0);
        LOG("H.264 end of stream after %llu frames (%.2f ms per input, %llu errors)", (unsigned long long)m->frames, m->frames ? m->decode_ns / 1e6 / (double)m->frames : 0.0, (unsigned long long)m->errors);
    }
    m->in_free[m->nin_free++] = p->index; note(m, s, EV_INPUT);
    return 1;
}
