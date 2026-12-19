/* Exercise the exported SDK 20/21 ABIs with synthetic VP8/VP9 packets. No game
   data, graphics device or guest SDK is needed; only events are stand-ins. */
#include "../../runtime/ns2_codec.c"
#include <assert.h>
#include <vpx/vp8cx.h>
#include <vpx/vpx_encoder.h>

static unsigned bound, destroyed;
void hle_bind_system_event(void *event, int autoclear) {
    (void)autoclear; memset(event, 0, 0x30); ((unsigned *)event)[0] = 1; bound++;
}
void hle_signal_system_event(void *event) { assert(((unsigned *)event)[0]); ((unsigned *)event)[1] = 1; }
static void test_clear(void *event) { assert(((unsigned *)event)[0]); ((unsigned *)event)[1] = 0; }
static void test_destroy(void *event) { assert(((unsigned *)event)[0]); memset(event, 0, 0x30); destroyed++; }
void *runtime_symbol(const char *name) {
    if (!strcmp(name, "_ZN2nn2os16ClearSystemEventEPNS0_15SystemEventTypeE")) return test_clear;
    if (!strcmp(name, "_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE")) return test_destroy;
    abort();
}
_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "%s\n", message); abort(); }
static void *entry(const char *name) {
    void *fn = runtime_ns2_codec_override(name);
    if (!fn) { fprintf(stderr, "missing override: %s\n", name); abort(); }
    return fn;
}
static void *codec_entry(const char *codec, const char *prefix, const char *suffix) {
    char name[512]; snprintf(name, sizeof name, "_ZN2nn5codec%s%s%s", prefix, codec, suffix); return entry(name);
}

static void run(int version, int codec, int remote, const void *packet, size_t length) {
    const char *name = codec == CV_VP9 ? "Vp9" : "Vp8";
    union { uint64_t align; uint8_t bytes[0x400]; } decoder = {0}, pool = {0};
    cv_pref21 pref = {0};
    if (version == 21) {
        struct { uint64_t before; cv_pref21 pref; uint64_t after; } guarded;
        memset(&guarded, 0xa5, sizeof guarded);
        cv_pref21 (*make)(uint16_t,uint16_t,uint32_t,uint32_t) = entry("_ZN2nn5codec25MakeDecodeImagePreferenceEttNS0_24VideoDecoderOutputFormatENS0_15ImageTilingModeE");
        guarded.pref = make(16, 16, 3, 1);
        assert(guarded.before == UINT64_C(0xa5a5a5a5a5a5a5a5) && guarded.after == guarded.before);
        for (unsigned i = 0; i < 5; i++) assert(!guarded.pref.reserved[i]);
        pref = guarded.pref;
    } else {
        cv_pref (*make)(uint16_t,uint16_t,uint32_t,uint32_t) = entry("_ZN2nn5codec25MakeDecodeImagePreferenceEttNS0_24VideoDecoderOutputFormatENS0_9CodecModeE");
        pref.host = make(16, 16, 3, 1);
    }
    uint64_t size, align;
    Result (*pool_size)(uint64_t *,uint64_t *,const cv_pref *,uint32_t) = entry("_ZN2nn5codec31CalculateDecoderImagePoolBufferEPmS1_RKNS0_27VideoDecoderImagePreferenceEj");
    assert(!pool_size(&size, &align, &pref.host, 1) && size >= 16*16*4 && align == 4096);
    if (version == 21) {
        Result (*init_pool)(void *,void *,uint64_t,const cv_pref21 *,uint32_t) = entry("_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_27VideoDecoderImagePreferenceEj");
        assert(!init_pool(pool.bytes, NULL, size, &pref, 1));
    } else {
        Result (*init_pool)(void *,void *,uint64_t,const cv_pref *,uint32_t,uint32_t) = entry("_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_27VideoDecoderImagePreferenceEjNS0_9CodecModeE");
        assert(!init_pool(pool.bytes, NULL, size, &pref.host, 1, 1));
    }
    char suffix[256];
    const char *ending = version == 21 ? "ENS0_22VideoDecoderOutputModeE" : "E";
    if (remote) {
        snprintf(suffix, sizeof suffix, "Decoder%sEPNS0_14%sDecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormat%s", version == 21 ? "ByRemoteMemory" : "", name, ending);
        void *fn = codec_entry(name, version == 21 ? "34Initialize" : "20Initialize", suffix);
        if (version == 21) assert(!((Result (*)(void *,uint64_t,uint16_t,uint16_t,uint32_t,uint32_t,uint32_t,uint32_t))fn)(decoder.bytes,4096,16,16,1,1,3,1));
        else assert(!((Result (*)(void *,uint64_t,uint16_t,uint16_t,uint32_t,uint32_t,uint32_t))fn)(decoder.bytes,4096,16,16,1,1,3));
    } else {
        snprintf(suffix, sizeof suffix, "Decoder%sEPNS0_14%sDecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormat%s", version == 21 ? "ByTransferMemory" : "", name, ending);
        void *fn = codec_entry(name, version == 21 ? "36Initialize" : "20Initialize", suffix);
        if (version == 21) assert(!((Result (*)(void *,void *,uint64_t,uint64_t,uint16_t,uint16_t,uint32_t,uint32_t,uint32_t,uint32_t))fn)(decoder.bytes,NULL,4096,4096,16,16,1,1,3,1));
        else assert(!((Result (*)(void *,void *,uint64_t,uint64_t,uint16_t,uint16_t,uint32_t,uint32_t,uint32_t))fn)(decoder.bytes,NULL,4096,4096,16,16,1,1,3));
    }
    void *event = NULL;
    snprintf(suffix,sizeof suffix,"DecoderSubmissionReadyEventE%sPNS0_14%sDecoderTypeE",version == 21 ? "" : "PPNS_2os15SystemEventTypeE",name);
    void *get_event = codec_entry(name,"33Get",suffix);
    if (version == 21) event = ((void *(*)(void *))get_event)(decoder.bytes);
    else assert(!((Result (*)(void **,void *))get_event)(&event,decoder.bytes));
    assert(event && ((unsigned *)event)[1]);
    /* These entry names include the decoder type a second time. */
#define LOOKUP(type,prefix,tail) (snprintf(suffix,sizeof suffix,tail,name),(type)codec_entry(name,prefix,suffix))
    Result (*reg)(void *,uint32_t,void *,uint32_t) = LOOKUP(Result (*)(void *,uint32_t,void *,uint32_t),"24Register","DecoderBufferEPNS0_14%sDecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj");
    Result (*acq)(uint32_t *,cv_sync *,void *) = LOOKUP(Result (*)(uint32_t *,cv_sync *,void *),"29Acquire","DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_14%sDecoderTypeE");
    void (*rel)(void *,uint32_t,cv_sync) = LOOKUP(void (*)(void *,uint32_t,cv_sync),"29Release","DecoderOutputBufferEPNS0_14%sDecoderTypeEjNS_2gs16NativeSyncHandleE");
    Result (*submit)(uint64_t *,void *,const void *,uint64_t,int64_t,bool) = LOOKUP(Result (*)(uint64_t *,void *,const void *,uint64_t,int64_t,bool),"27Submit","DecoderInputBufferEPmPNS0_14%sDecoderTypeEPKvmNS_8TimeSpanEb");
    Result (*props)(uint16_t *,uint16_t *,uint16_t *,uint16_t *,int64_t *,bool *,void *,uint32_t) = LOOKUP(Result (*)(uint16_t *,uint16_t *,uint16_t *,uint16_t *,int64_t *,bool *,void *,uint32_t),"35Get","DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_14%sDecoderTypeEj");
    bool (*wait)(const cv_sync *) = entry("_ZN2nn2gs17TryWaitNativeSyncERKNS0_16NativeSyncHandleE");
    assert(!reg(decoder.bytes,0,pool.bytes,0));
    uint32_t index; cv_sync sync;
    assert(!acq(&index,&sync,decoder.bytes) && index == 0 && wait(&sync));
    rel(decoder.bytes,index,sync);
    assert(!acq(&index,&sync,decoder.bytes) && !wait(&sync));
    uint16_t w,h,cw,ch; int64_t ts; bool eos; uint64_t submitted;
    assert(props(&w,&h,&cw,&ch,&ts,&eos,decoder.bytes,index) == CV_NONE);
    assert(!submit(&submitted,decoder.bytes,packet,length,123456,false) && wait(&sync));
    assert(!props(&w,&h,&cw,&ch,&ts,&eos,decoder.bytes,index));
    assert(w == 16 && h == 16 && cw == w && ch == h && ts == 123456 && !eos);
    uint8_t rgba[16*16*4]; memset(rgba,0,sizeof rgba);
    Result (*read_rgba)(const void *,uint32_t,uint16_t,uint16_t,uint16_t,uint16_t,void *,uint64_t,uint64_t) = entry("_ZN2nn5codec26ReadDecoderOutputImageRgbaEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm");
    assert(!read_rgba(pool.bytes,0,0,0,w,h,rgba,w*4,sizeof rgba));
    for (unsigned i = 0; i < sizeof rgba; i += 4) {
        for (unsigned c = 0; c < 3; c++) assert(rgba[i+c] >= 91 && rgba[i+c] <= 95);
        assert(rgba[i+3] == 255);
    }
    rel(decoder.bytes,index,sync);
    assert(!acq(&index,&sync,decoder.bytes) && !wait(&sync));
    assert(!submit(&submitted,decoder.bytes,NULL,0,0,true) && wait(&sync));
    assert(!props(&w,&h,&cw,&ch,&ts,&eos,decoder.bytes,index) && eos);
    Result (*fin)(void *) = LOOKUP(Result (*)(void *),"18Finalize","DecoderEPNS0_14%sDecoderTypeE");
    assert(!fin(decoder.bytes) && !*(void **)decoder.bytes);
    void (*pool_fin)(void *) = entry("_ZN2nn5codec24FinalizeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeE");
    pool_fin(pool.bytes); assert(!*(void **)pool.bytes);
#undef LOOKUP
}
int main(void) {
    for (int codec = CV_VP8; codec <= CV_VP9; codec++) {
        vpx_codec_iface_t *iface = codec == CV_VP9 ? vpx_codec_vp9_cx() : vpx_codec_vp8_cx();
        vpx_codec_ctx_t encoder; vpx_codec_enc_cfg_t cfg;
        assert(vpx_codec_enc_config_default(iface,&cfg,0) == VPX_CODEC_OK);
        cfg.g_w = cfg.g_h = 16; cfg.g_timebase.num = 1; cfg.g_timebase.den = 30;
        cfg.g_lag_in_frames = 0; cfg.rc_min_quantizer = cfg.rc_max_quantizer = 0;
        assert(vpx_codec_enc_init(&encoder,iface,&cfg,0) == VPX_CODEC_OK);
        vpx_image_t *image = vpx_img_alloc(NULL,VPX_IMG_FMT_I420,16,16,1); assert(image);
        memset(image->planes[0],96,image->stride[0]*16);
        memset(image->planes[1],128,image->stride[1]*8); memset(image->planes[2],128,image->stride[2]*8);
        assert(vpx_codec_encode(&encoder,image,0,1,VPX_EFLAG_FORCE_KF,VPX_DL_GOOD_QUALITY) == VPX_CODEC_OK);
        vpx_codec_iter_t iter = NULL; const vpx_codec_cx_pkt_t *packet = vpx_codec_get_cx_data(&encoder,&iter);
        assert(packet && packet->kind == VPX_CODEC_CX_FRAME_PKT);
        for (int version = 20; version <= 21; version++) for (int remote = 0; remote < 2; remote++)
            run(version,codec,remote,packet->data.frame.buf,packet->data.frame.sz);
        vpx_img_free(image); assert(vpx_codec_destroy(&encoder) == VPX_CODEC_OK);
    }
    assert(bound == 8 && destroyed == bound);
    puts("8 SDK 20/21 VP8/VP9 decoder lifecycles passed");
}
