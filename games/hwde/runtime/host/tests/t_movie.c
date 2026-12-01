// The movie decoder's constructor take-overs: HWDE links NintendoSDK_movie 3.5.1, whose movie::Decoder constructor takes two arguments (DecoderType, DecoderOutputFormat) and has no
// DecoderMode at all; the host's takes four. Before this test's subject existed, neither of the two take-overs (SDK 4's three-argument form and the host's four-argument one) matched the
// game's symbol: the SDK built its own decoder, self[1] was never the host's object, and h_movie_Configure called through a null G.find_buf (HWDE: SIGSEGV addr=0 at the first movie).
// What is checked here: the SDK 3 symbol resolves to the new hook (the registered swforce entry, not a comment), the hook builds a host decoder with the *translated* output format
// (SDK 3's 3 = NV12 and 1 = PCM16 against the host's 4 and 1) and mode 0, the SDK's accessors are resolved so Configure is not a call through null, and destruction leaves the object's
// guards in place: every method then returns the SDK's failure code instead of crashing.
// No guest and no movie exist here: guest_sym hands out a vtable, an operator delete and, for the SDK accessors, a pointer that aborts if anything ever calls it (a wrong call is loud,
// not a null dereference). libvpx and the VideoToolbox decoder are linked for real; nothing in this test decodes a packet.
#include "../hle_movie.c"
#include <string.h>

static int checks, fails;
#undef CHECK   // stb_vorbis.c, built into hle_movie.c, has one of its own
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

static void *g_deleted;
static void fake_delete(void *p) { g_deleted = p; }
static void never_called(void) { die("movie test: the guest accessor stub was called"); }
static uint8_t g_vtable[0x40];

void *guest_sym(const char *n) {
    if (!strcmp(n, "_ZTVN5movie7DecoderE")) return g_vtable;
    if (!strcmp(n, "_ZdlPv")) return (void *)fake_delete;
    return (void *)never_called;   // the SDK's Buffer / MediaData / SignalEvent accessors: resolved, never called here
}
uint64_t now_ns(void) { return 1000000000ull; }
void *dm_guest_thread_spawn(void (*fn)(void *), void *arg, int prio, size_t stack) { (void)fn; (void)arg; (void)prio; (void)stack; return NULL; }
void dm_host_helper_qos(qos_class_t q) { (void)q; }
void dm_yield_to_core_peers(void) { }
// hle_movie.c registers two observation gates in a constructor (the SDK's ring list); hle.c is not built here, so the registration is recorded and nothing watches
static void (*g_gate[OBS_MAX])(const uint64_t *);
void gate_obs_set(int id, void (*fn)(const uint64_t *regs)) { if (id > 0 && id < OBS_MAX) g_gate[id] = fn; }

// The three methods a destroyed decoder must survive: their md_of guard is what the SDK's own object did not have
static void dead_object_returns_failure(void **self, const char *when) {
    CHECK(h_movie_Configure(self, NULL) == 0x1000, when);
    CHECK(h_movie_Start(self) == 0x2002, when);
    CHECK(h_movie_RegEv(self, NULL) == 0x1000, when);
}

static void t_registration(void) {
    CHECK(!strcmp(hle_force_h_movie_Decoder3.name, "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatE"),
          "the SDK 3 symbol is registered to the new hook");
    CHECK(hle_force_h_movie_Decoder3.fn == (void *)h_movie_Decoder3, "the registered entry points at h_movie_Decoder3");
    CHECK(!strcmp(hle_force_h_movie_Decoder4.name, "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE"), "SDK 4's entry is untouched");
    CHECK(!strcmp(hle_force_h_movie_Decoder.name, "_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi"), "the four-argument entry is untouched");
}

// HWDE's video track: DecoderType 1 (AVC) and SDK 3's output format 3, which is NV12 — the host's NV12 is 4, so passing the number through would have the host read it as ABGR
static void t_video(void) {
    void *self[2] = {0};
    h_movie_Decoder3(self, 1, 3);
    mdec_t *d = md_of(self);
    CHECK(d != NULL, "the hook built a host decoder for (AVC, NV12)");
    if (!d) return;
    CHECK(self[0] == g_vtable + 0x10, "the object got the SDK's vtable");
    CHECK(d->type == MD_TYPE_AVC, "the type passes through unchanged");
    CHECK(d->fmt == MD_FMT_NV12, "SDK 3's output format 3 is translated to the host's NV12");
    CHECK(d->fmt != 3, "the game's own format number is not passed through (3 is the host's ABGR)");
    CHECK(d->mode == 0, "no native texture mode: SDK 3 has no DecoderMode to ask for one");
    CHECK(d->nout == MD_NOUT_VIDEO, "a video decoder's output slots");
    CHECK(G.find_buf != NULL && G.signal != NULL, "the SDK's accessors are resolved: Configure is not a call through null");
    CHECK(h_movie_Configure(self, NULL) == 0, "Configure on the live object succeeds");
    h_movie_DecD1(self);
    CHECK(md_of(self) == NULL, "the complete-object destructor freed the host object");
    dead_object_returns_failure(self, "after D1 every method returns the SDK's failure code");
    h_movie_DecD2(self);   // a second destructor on the same object: the guard makes it a no-op
    dead_object_returns_failure(self, "a second destructor changes nothing");
}

// HWDE's audio track: AAC (4) to interleaved PCM16, which is 1 in both the SDK and the host
static void t_audio(void) {
    void **self = calloc(2, sizeof *self);
    h_movie_Decoder3(self, 4, 1);
    mdec_t *d = md_of(self);
    CHECK(d != NULL, "the hook built a host decoder for (AAC, PCM16)");
    if (!d) return;
    CHECK(d->type == MD_TYPE_AAC && d->fmt == MD_FMT_PCM16 && MD_AUDIO(d), "an audio decoder with PCM16 output");
    CHECK(d->mode == 0, "audio asks for no mode either");
    CHECK(d->nout == MD_NOUT, "an audio decoder's output slots");
    g_deleted = NULL;
    h_movie_DecD0(self);   // the deleting destructor: the host object first, then the object through the game's operator delete
    CHECK(g_deleted == self, "D0 handed the object to the game's operator delete");
    dead_object_returns_failure(self, "after D0 every method returns the SDK's failure code");
    free(self);
}

// SDK 3's format 2 is ARGB, which the host can only take into an NVN texture (MD_MODE_TEX) — a mode this SDK cannot ask for. The decoder must be refused, not guessed at
static void t_refused(void) {
    void *self[2] = {0};
    h_movie_Decoder3(self, 1, 2);
    CHECK(md_of(self) == NULL, "an ARGB request is refused: no host decoder");
    dead_object_returns_failure(self, "a refused decoder returns the SDK's failure code from every method");
    void *other[2] = {0};
    h_movie_Decoder3(other, 9, 3);
    CHECK(md_of(other) == NULL, "an unknown decoder type is refused too");
}

int main(void) {
    t_registration();
    t_video();
    t_audio();
    t_refused();
    fprintf(stderr, "t_movie: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
