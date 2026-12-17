/* nn::codec hardware Opus decoder, implemented with libopus on the host (the hwopus service is a
   hardware-accelerated libopus). Input frames carry Nintendo's 8-byte big-endian header
   {payload size, final range}; the decoder's final range is checked against it. A header range of 0 is not a
   recorded value: none of the 280,723 packets in 1.4.3's English voice streams has it, while a fan dub's encoder
   writes 0 into every packet (all 186,758 of the PKG PT-BR dub, which decode without error). Those are not checked. */
#include "runtime.h"
#include <opus.h>
#include <pthread.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define R_INVALID 0x1fcd1u   /* codec: invalid argument (module 111) */
#define R_MGR_BUSY 0x3a6fu   /* codec::ResultNotEnoughIoBuffer / queue busy (module 111) */
#define OPUS_MAX_PACKET 0x1800
#define OPUS_MAX_PCM (960 * 2 * 2 * 3)

void hle_bind_system_event(void *event, int autoclear);
void hle_signal_system_event(void *event);

/* A fixed-capacity host table could terminate a running game when another
 * stream opened. Allocate one stable node per live decoder and free it when
 * finalized and unused; growing the registry must not move a decoder another
 * thread uses. Lock order: lock -> d->use_lock (never take lock while holding
 * use_lock). */
typedef struct MgrReq {
    struct MgrReq *next;
    size_t n;
    int samples;
    uint8_t data[];
} MgrReq;
typedef struct Mgr Mgr;
typedef struct Decoder {
    const void *guest;
    OpusDecoder *dec;
    int rate, channels;
    struct Decoder *next;
    pthread_mutex_t use_lock;
    int refs, finalized;
    uint64_t reset_seq;
    Mgr *mgr;
    MgrReq *wait, *wait_tail, *done, *done_tail;
    int nwait, ndone;
} Decoder;
struct Mgr {
    void *guest_mgr;
    void *event;
    int io_total, io_used, ndec, cap;
    int refs, finalized;
    Decoder **dec;
};
static Decoder *decoders;
static size_t decoder_count, decoder_high_water, decoder_created, decoder_finalized, decoder_reinitialized;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static void decoder_stats(const char *event) { /* registry lock held */
    fprintf(stderr, "[totk-audio] Opus %s: active %zu, peak %zu, created %zu, finalized %zu, reinitialized %zu (dynamic registry)\n",
            event, decoder_count, decoder_high_water, decoder_created, decoder_finalized, decoder_reinitialized);
}
static int codec_trace(void) {
    const char *v = getenv("TOTK_CODEC_TRACE");
    return v && *v && strcmp(v, "0");
}
static void free_req_list(MgrReq *r) {
    while (r) { MgrReq *n = r->next; free(r); r = n; }
}
static void mgr_dec_clear(Decoder *d) { /* lock held */
    if (d->mgr && !d->mgr->finalized) d->mgr->io_used -= d->nwait + d->ndone;
    free_req_list(d->wait); free_req_list(d->done);
    d->wait = d->wait_tail = d->done = d->done_tail = NULL;
    d->nwait = d->ndone = 0;
}
static void decoder_destroy_unlinked(Decoder *d) { /* called with no locks held */
    opus_decoder_destroy(d->dec);
    pthread_mutex_destroy(&d->use_lock);
    free(d);
}
static Decoder *find_decoder(const void *guest) { /* lock held */
    Decoder *d = decoders;
    while (d && d->guest != guest) d = d->next;
    return d;
}
static Decoder *acquire(const void *guest) {
    pthread_mutex_lock(&lock);
    Decoder *d = find_decoder(guest);
    if (d) { d->refs++; pthread_mutex_lock(&d->use_lock); }
    pthread_mutex_unlock(&lock);
    if (!d) runtime_fail("unknown hardware Opus decoder");
    return d;
}
static void release(Decoder *d) {
    pthread_mutex_unlock(&d->use_lock);
    pthread_mutex_lock(&lock);
    int destroy = (--d->refs == 0 && d->finalized);
    pthread_mutex_unlock(&lock);
    if (destroy) decoder_destroy_unlinked(d);
}
static int valid_format(int rate, int channels) {
    return (rate == 48000 || rate == 24000 || rate == 16000 || rate == 12000 || rate == 8000) && (channels == 1 || channels == 2);
}
static size_t work_size(int rate, int channels, int option) {
    (void)option; if (!valid_format(rate, channels)) return 0;
    return (size_t)opus_decoder_get_size(channels) + 0x1000;   /* host keeps the state; the game's buffer is reserved but unused */
}
static unsigned initialize_common(void *guest, int rate, int channels, Mgr *mgr) {
    if (!guest || !valid_format(rate, channels)) return R_INVALID;
    Decoder *d = calloc(1, sizeof *d);
    if (!d) runtime_fail("hardware Opus decoder allocation");
    int err = 0;
    d->dec = opus_decoder_create(rate, channels, &err);
    if (!d->dec || err != OPUS_OK) {
        if (d->dec) opus_decoder_destroy(d->dec);
        free(d); runtime_fail("libopus decoder creation");
    }
    if (pthread_mutex_init(&d->use_lock, NULL)) {
        opus_decoder_destroy(d->dec); free(d); runtime_fail("hardware Opus decoder mutex");
    }
    d->guest = guest; d->rate = rate; d->channels = channels; d->mgr = mgr;
    pthread_mutex_lock(&lock);
    if (mgr && !mgr->finalized) {
        if (mgr->ndec == mgr->cap) {
            mgr->cap = mgr->cap ? mgr->cap * 2 : 4;
            Decoder **arr = realloc(mgr->dec, (size_t)mgr->cap * sizeof *arr);
            if (!arr) runtime_fail("Opus manager decoder table realloc");
            mgr->dec = arr;
        }
    }
    for (Decoder *old = decoders; old; old = old->next) if (old->guest == guest) {
        /* Preserve #18: the game may initialize the same object without
         * Finalize. Replace its state, waiting for any in-flight operation,
         * rather than adding another entry for the same guest object. */
        old->refs++;
        pthread_mutex_lock(&old->use_lock);
        if (old->mgr && !old->mgr->finalized && old->mgr != mgr) {
            mgr_dec_clear(old);
            for (int i = 0; i < old->mgr->ndec; i++) if (old->mgr->dec[i] == old) { old->mgr->dec[i] = old->mgr->dec[--old->mgr->ndec]; break; }
        } else if (old->mgr) {
            mgr_dec_clear(old);
        }
        old->reset_seq++;
        OpusDecoder *previous = old->dec;
        old->dec = d->dec; old->rate = rate; old->channels = channels;
        if (old->mgr != mgr) {
            old->mgr = mgr;
            if (mgr && !mgr->finalized) mgr->dec[mgr->ndec++] = old;
        }
        decoder_reinitialized++;
        if (decoder_reinitialized == 1)
            fprintf(stderr, "[totk] hardware Opus decoder %p initialized again without Finalize: its slot is reused (logged once)\n", guest);
        if (codec_trace()) decoder_stats("reinitialize");
        pthread_mutex_unlock(&lock);
        opus_decoder_destroy(previous); release(old);
        pthread_mutex_destroy(&d->use_lock); free(d);
        return 0;
    }
    if (mgr && !mgr->finalized) mgr->dec[mgr->ndec++] = d;
    d->next = decoders; decoders = d; decoder_count++; decoder_created++;
    int peak = decoder_count > decoder_high_water;
    if (peak) decoder_high_water = decoder_count;
    /* past the old fixed 64: at 65 and every power of two, so a leak shows in a normal log */
    if (codec_trace() || (peak && decoder_count > 64 && (decoder_count == 65 || !(decoder_count & (decoder_count - 1)))))
        decoder_stats("initialize");
    pthread_mutex_unlock(&lock);
    return 0;
}
static unsigned initialize(void *guest, int rate, int channels, void *work, size_t size, int option) {
    (void)work; (void)option;
    if (size < work_size(rate, channels, 0)) return R_INVALID;
    return initialize_common(guest, rate, channels, NULL);
}
static void finalize(void *guest) {
    pthread_mutex_lock(&lock);
    Decoder **slot = &decoders;
    while (*slot && (*slot)->guest != guest) slot = &(*slot)->next;
    Decoder *d = *slot;
    if (!d) { pthread_mutex_unlock(&lock); runtime_fail("unknown hardware Opus decoder"); }
    *slot = d->next; d->finalized = 1; decoder_count--; decoder_finalized++;
    if (d->mgr) {
        mgr_dec_clear(d);
        if (!d->mgr->finalized) {
            for (int i = 0; i < d->mgr->ndec; i++) if (d->mgr->dec[i] == d) { d->mgr->dec[i] = d->mgr->dec[--d->mgr->ndec]; break; }
        }
        d->mgr = NULL;
    }
    int destroy_now = (d->refs == 0);
    if (codec_trace()) decoder_stats("finalize");
    if (!destroy_now) {
        pthread_mutex_unlock(&lock);
        return;
    }
    pthread_mutex_lock(&d->use_lock);
    pthread_mutex_unlock(&lock);
    pthread_mutex_unlock(&d->use_lock);
    decoder_destroy_unlinked(d);
}
static int sample_rate(const void *guest) { Decoder *d = acquire(guest); int v = d->rate; release(d); return v; }
static int channel_count(const void *guest) { Decoder *d = acquire(guest); int v = d->channels; release(d); return v; }
static unsigned reset(void *guest) {
    pthread_mutex_lock(&lock);
    Decoder *d = find_decoder(guest);
    if (!d) { pthread_mutex_unlock(&lock); runtime_fail("unknown hardware Opus decoder"); }
    d->refs++; d->reset_seq++;
    if (d->mgr) mgr_dec_clear(d);
    pthread_mutex_lock(&d->use_lock);
    pthread_mutex_unlock(&lock);
    int ok = opus_decoder_ctl(d->dec, OPUS_RESET_STATE);
    release(d);
    return ok == OPUS_OK ? 0 : R_INVALID;
}
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static unsigned decode_with_decoder(Decoder *d, size_t *consumed, int *samples, int16_t *out, size_t out_size, const uint8_t *in, size_t in_size, int strict_integrity) {
    uint32_t n = be32(in), range = be32(in + 4);
    if (n > in_size - 8 || n > INT_MAX) return R_INVALID;
    size_t capacity = out_size / (sizeof(int16_t) * (size_t)d->channels);
    if (capacity > INT_MAX) return R_INVALID;
    int max = (int)capacity;
    int got = opus_decode(d->dec, in + 8, (opus_int32)n, out, max, 0);
    if (got < 0) { fprintf(stderr, "[totk] opus_decode: %s\n", opus_strerror(got)); return R_INVALID; }
    opus_uint32 final = 0; opus_decoder_ctl(d->dec, OPUS_GET_FINAL_RANGE(&final));
    if (n && range && final != range) {
        fprintf(stderr, "[totk] Opus final range %#x != stream %#x\n", final, range);
        if (strict_integrity) runtime_fail("Opus stream integrity");
    }
    *consumed = 8 + n; *samples = got; return 0;
}
static unsigned decode(void *guest, size_t *consumed, int *samples, int16_t *out, size_t out_size, const uint8_t *in, size_t in_size) {
    if (!consumed || !samples || !out || !in || in_size < 8) return R_INVALID;
    uint32_t n = be32(in);
    if (n > in_size - 8 || n > INT_MAX) return R_INVALID;
    Decoder *d = acquire(guest);
    dm_guest_write_prepare(out, out_size);
    unsigned r = decode_with_decoder(d, consumed, samples, out, out_size, in, in_size, 1);
    release(d);
    return r;
}

/* ---------- SDK 20/21 HardwareOpusDecoderManager ---------- */
static Mgr *mgr_of(const void *gm) {
    Mgr *m = gm ? *(Mgr *const *)gm : NULL;
    if (!m) runtime_fail("unknown hardware Opus decoder manager");
    return m;
}
static size_t mgr_work_size(int rate, int channels, int64_t frame, int decoders_n, int io) {
    (void)rate; (void)channels; (void)frame; (void)decoders_n; (void)io;
    return 0x1000;
}
static unsigned mgr_initialize(void *gm, void *event, int rate, int channels, int64_t frame, int decoders_n, int io, void *work, size_t size) {
    (void)rate; (void)channels; (void)frame; (void)work; (void)size;
    if (!gm) return R_INVALID;
    if (event) hle_bind_system_event(event, 1);
    Mgr *m = calloc(1, sizeof *m);
    if (!m) runtime_fail("hardware Opus decoder manager allocation");
    m->guest_mgr = gm; m->event = event; m->io_total = io > 0 ? io : 1; m->cap = decoders_n > 0 ? decoders_n : 1;
    m->dec = calloc((size_t)m->cap, sizeof *m->dec);
    if (!m->dec) runtime_fail("hardware Opus decoder manager table");
    *(Mgr **)gm = m;
    return 0;
}
static void mgr_finalize(void *gm) {
    if (!gm) return;
    Mgr *m = *(Mgr **)gm;
    if (!m) return;
    *(Mgr **)gm = NULL;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < m->ndec; i++) if (m->dec[i]) { mgr_dec_clear(m->dec[i]); m->dec[i]->mgr = NULL; }
    m->ndec = 0; m->finalized = 1;
    int free_now = (m->refs == 0);
    if (free_now) { free(m->dec); free(m); }
    pthread_mutex_unlock(&lock);
}
static int mgr_free_io(const void *gm) {
    Mgr *m = mgr_of(gm);
    pthread_mutex_lock(&lock);
    int n = m->io_total - m->io_used;
    pthread_mutex_unlock(&lock);
    return n > 0 ? n : 0;
}
static int mgr_free_dec(const void *gm) {
    Mgr *m = mgr_of(gm);
    pthread_mutex_lock(&lock);
    int n = m->cap - m->ndec;
    pthread_mutex_unlock(&lock);
    return n > 0 ? n : 0;
}
static void *mgr_get(const void *guest) {
    pthread_mutex_lock(&lock);
    Decoder *d = find_decoder(guest);
    void *gm = (d && d->mgr) ? d->mgr->guest_mgr : NULL;
    pthread_mutex_unlock(&lock);
    return gm;
}
static unsigned initialize_for_mgr(void *guest, int rate, int channels, int64_t frame, void *gm) {
    (void)frame;
    Mgr *m = mgr_of(gm);
    return initialize_common(guest, rate, channels, m);
}
static unsigned enqueue(void *guest, size_t *consumed, const void *in, size_t in_size) {
    if (consumed) *consumed = 0;
    if (!in || in_size < 8 || in_size > OPUS_MAX_PACKET) return R_MGR_BUSY;
    MgrReq *r = malloc(sizeof *r + (in_size > OPUS_MAX_PCM ? in_size : OPUS_MAX_PCM));
    if (!r) runtime_fail("hardware Opus enqueue allocation");
    r->next = NULL; r->n = in_size; r->samples = 0; memcpy(r->data, in, in_size);
    pthread_mutex_lock(&lock);
    Decoder *d = find_decoder(guest);
    if (!d) { pthread_mutex_unlock(&lock); free(r); runtime_fail("unknown hardware Opus decoder"); }
    Mgr *m = d->mgr;
    if (!m || m->finalized || m->io_used >= m->io_total) { pthread_mutex_unlock(&lock); free(r); return R_MGR_BUSY; }
    m->io_used++; d->nwait++;
    if (d->wait_tail) d->wait_tail->next = r; else d->wait = r;
    d->wait_tail = r;
    pthread_mutex_unlock(&lock);
    if (consumed) *consumed = in_size;
    return 0;
}
static unsigned execute(void *gm) {
    Mgr *m = mgr_of(gm);
    int any = 0;
    void *ev = NULL;
    pthread_mutex_lock(&lock);
    ev = m->event;
    while (!m->finalized) {
        Decoder *d = NULL; MgrReq *r = NULL;
        for (int i = 0; i < m->ndec; i++) if (m->dec[i]->wait) { d = m->dec[i]; break; }
        if (!d) break;
        r = d->wait; d->wait = r->next; if (!d->wait) d->wait_tail = NULL; d->nwait--;
        uint64_t rseq = d->reset_seq;
        d->refs++; m->refs++;
        pthread_mutex_lock(&d->use_lock);
        pthread_mutex_unlock(&lock);
        uint8_t pkt[OPUS_MAX_PACKET]; size_t n = r->n, used = 0; int samples = 0; memcpy(pkt, r->data, n);
        unsigned res = decode_with_decoder(d, &used, &samples, (int16_t *)r->data, OPUS_MAX_PCM, pkt, n, 0);
        if (res || samples <= 0) {
            static int nred; if (nred++ < 4) fprintf(stderr, "[cp77] [RED] hwopus decode of %zu-byte packet failed (%#x), silence instead\n", n, res);
            samples = 960; memset(r->data, 0, (size_t)samples * (size_t)d->channels * 2);
        }
        r->samples = samples; r->n = (size_t)samples * (size_t)d->channels * 2; r->next = NULL;
        pthread_mutex_unlock(&d->use_lock);
        pthread_mutex_lock(&lock);
        if (!d->finalized && !m->finalized && d->mgr == m && d->reset_seq == rseq) {
            if (d->done_tail) d->done_tail->next = r; else d->done = r;
            d->done_tail = r; d->ndone++; any = 1;
        } else {
            free(r);
            if (!m->finalized) m->io_used--;
        }
        int destroy_d = (--d->refs == 0 && d->finalized);
        int free_m = (--m->refs == 0 && m->finalized);
        if (destroy_d || free_m) {
            Decoder *dd = destroy_d ? d : NULL;
            Mgr *mm = free_m ? m : NULL;
            pthread_mutex_unlock(&lock);
            if (dd) decoder_destroy_unlinked(dd);
            if (mm) { free(mm->dec); free(mm); }
            if (free_m) break;
            pthread_mutex_lock(&lock);
        }
    }
    if (!m->finalized) pthread_mutex_unlock(&lock);
    if (any && ev) hle_signal_system_event(ev);
    return 0;
}
static unsigned dequeue(void *guest, int *samples, int16_t *out, size_t out_size) {
    if (samples) *samples = 0;
    pthread_mutex_lock(&lock);
    Decoder *d = find_decoder(guest);
    if (!d) { pthread_mutex_unlock(&lock); runtime_fail("unknown hardware Opus decoder"); }
    Mgr *m = d->mgr;
    if (!m || m->finalized) { pthread_mutex_unlock(&lock); return R_MGR_BUSY; }
    MgrReq *r = d->done;
    if (!r) { pthread_mutex_unlock(&lock); return R_MGR_BUSY; }
    if (!out || r->n > out_size) { pthread_mutex_unlock(&lock); return R_MGR_BUSY; }
    d->done = r->next; if (!d->done) d->done_tail = NULL; d->ndone--; m->io_used--;
    pthread_mutex_unlock(&lock);
    dm_guest_write_prepare(out, r->n);
    memcpy(out, r->data, r->n);
    if (samples) *samples = r->samples;
    free(r);
    return 0;
}
static int count_reqs(const void *guest, int which) {
    pthread_mutex_lock(&lock);
    Decoder *d = find_decoder(guest);
    if (!d) { pthread_mutex_unlock(&lock); runtime_fail("unknown hardware Opus decoder"); }
    int n = (!d->mgr || d->mgr->finalized) ? 0 : (which == 0 ? d->nwait : which == 2 ? d->ndone : 0);
    pthread_mutex_unlock(&lock);
    return n;
}
static int waiting_count(const void *guest) { return count_reqs(guest, 0); }
static int executing_count(const void *guest) { return count_reqs(guest, 1); }
static int completed_count(const void *guest) { return count_reqs(guest, 2); }

void *runtime_codec_override(const char *name) {
    static const struct { const char *name; void *fn; } map[] = {
        {"_ZN2nn5codec36GetHardwareOpusDecoderWorkBufferSizeEiii", work_size},
        {"_ZN2nn5codec29InitializeHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeEiiPvmi", initialize},
        {"_ZN2nn5codec27FinalizeHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeE", finalize},
        {"_ZN2nn5codec32GetHardwareOpusDecoderSampleRateEPKNS0_23HardwareOpusDecoderTypeE", sample_rate},
        {"_ZN2nn5codec34GetHardwareOpusDecoderChannelCountEPKNS0_23HardwareOpusDecoderTypeE", channel_count},
        {"_ZN2nn5codec24ResetHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeE", reset},
        {"_ZN2nn5codec33DecodeOpusInterleavedWithHardwareEPNS0_23HardwareOpusDecoderTypeEPmPiPsmPKvm", decode},
        {"_ZN2nn5codec43GetHardwareOpusDecoderManagerWorkBufferSizeEiiNS_8TimeSpanEii", mgr_work_size},
        {"_ZN2nn5codec36InitializeHardwareOpusDecoderManagerEPNS0_30HardwareOpusDecoderManagerTypeEPNS_2os15SystemEventTypeEiiNS_8TimeSpanEiiPvm", mgr_initialize},
        {"_ZN2nn5codec34FinalizeHardwareOpusDecoderManagerEPNS0_30HardwareOpusDecoderManagerTypeE", mgr_finalize},
        {"_ZN2nn5codec46GetHardwareOpusDecoderManagerFreeIoBufferCountEPKNS0_30HardwareOpusDecoderManagerTypeE", mgr_free_io},
        {"_ZN2nn5codec53GetHardwareOpusDecoderManagerFreeDecoderResourceCountEPKNS0_30HardwareOpusDecoderManagerTypeE", mgr_free_dec},
        {"_ZN2nn5codec29InitializeHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeEiiNS_8TimeSpanEPNS0_30HardwareOpusDecoderManagerTypeE", initialize_for_mgr},
        {"_ZN2nn5codec29GetHardwareOpusDecoderManagerEPNS0_23HardwareOpusDecoderTypeE", mgr_get},
        {"_ZN2nn5codec36EnqueueOpusDataToHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeEPmPKvm", enqueue},
        {"_ZN2nn5codec34ExecuteHardwareOpusDecoderDecodingEPNS0_30HardwareOpusDecoderManagerTypeE", execute},
        {"_ZN2nn5codec48DequeuePcmInterleavedDataFromHardwareOpusDecoderEPNS0_23HardwareOpusDecoderTypeEPiPsm", dequeue},
        {"_ZN2nn5codec47GetHardwareOpusDecoderWaitingDecodeRequestCountEPKNS0_23HardwareOpusDecoderTypeE", waiting_count},
        {"_ZN2nn5codec49GetHardwareOpusDecoderExecutingDecodeRequestCountEPKNS0_23HardwareOpusDecoderTypeE", executing_count},
        {"_ZN2nn5codec49GetHardwareOpusDecoderCompletedDecodeRequestCountEPKNS0_23HardwareOpusDecoderTypeE", completed_count},
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(name, map[i].name)) return map[i].fn;
    return NULL;
}
