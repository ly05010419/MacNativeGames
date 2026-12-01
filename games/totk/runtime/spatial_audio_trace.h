/* macOS source/listener association. Included by the module loader. */
#pragma once
#ifndef TOTK_GAME_V143
#error Apple spatial source hooks require TOTK 1.4.3
#endif

#include <math.h>

enum { SPATIAL_EMITTER = 1, SPATIAL_ACQUIRE, SPATIAL_GAIN, SPATIAL_REQUEST, SPATIAL_ROUTE, SPATIAL_LISTENER, SPATIAL_RENDER };

/* Little-endian records. For EMITTER, owner is the AssetExecutor and object
   is the AAL sound. Its snapshot includes the emitter pointer at +0x168.
   ACQUIRE and GAIN carry VoiceInfo+0x40 (the Audren id and node id).
   REQUEST carries that same pair from the submitted AudrenVoiceIn. */
typedef struct {
    uint32_t kind, sample;
    uint64_t ticks, owner, object, caller;
    uint32_t id, node;
    float xyz[3];
    uint32_t generation;
    uint64_t snapshot[0x1a0 / 8];
    uint64_t linked[0x100 / 8];
} SpatialTraceRecord;
_Static_assert(sizeof(SpatialTraceRecord) == 736, "spatial trace record size");

static int spatial_trace_fd = -1;
static int spatial_pcm_fd = -1;
static unsigned spatial_pcm_blocks;
static unsigned spatial_samples[SPATIAL_RENDER + 1];
static unsigned spatial_sample_limit = 4096;
static uintptr_t spatial_sites[4];
static uintptr_t spatial_gain_plt;
static uintptr_t spatial_listener_global;
static uint64_t spatial_listener_interval, spatial_listener_last;
static int spatial_live;
/* Verified against expected-v1.4.3.json. SDK+0x2253e4 copies these two
   VoiceInfo fields to AudrenVoiceIn[0:8]; GetVoiceNodeId at SDK+0x2213b0
   independently reads +0x14. AcquireVoiceSlot keeps VoiceInfo in x19.
   main+0x55c6c0 follows the listener's +0x2c8/+0x78 chain and reads its
   translation from +0x0c/+0x1c/+0x2c, matching the row-major 3x4 pose. */
enum { SPATIAL_VOICE_REG = 19, SPATIAL_VOICE_IDS = 0x10, SPATIAL_CHANNEL_REG = 23 };
#define SPATIAL_ACQUIRE_RETURN 0xabcbe0
#define SPATIAL_GAIN_PLT 0x2bb91b0
#define SPATIAL_LISTENER_GLOBAL 0x395ebb8
enum { SPATIAL_SLOT_COUNT = 1024 };
static uint64_t spatial_bindings[SPATIAL_SLOT_COUNT];
static uint32_t spatial_last_node[SPATIAL_SLOT_COUNT];
static struct {
    uint32_t sequence, generation, xyz[3];
    uint64_t ticks;
} spatial_positions[SPATIAL_SLOT_COUNT];

/* The game's 16-bit handle holds a 10-bit slot and a generation. Publish each
   XYZ with its full handle and reject partial or stale samples on the reader. */
static void spatial_publish(uint16_t handle, const float xyz[3]) {
    unsigned i = handle & (SPATIAL_SLOT_COUNT - 1);
    uint32_t seq = __atomic_load_n(&spatial_positions[i].sequence, __ATOMIC_RELAXED);
    if ((seq & 1) || !__atomic_compare_exchange_n(&spatial_positions[i].sequence, &seq, seq + 1,
                                                   0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) return;
    uint32_t bits[3];
    memcpy(bits, xyz, sizeof bits);
    __atomic_store_n(&spatial_positions[i].generation, handle, __ATOMIC_SEQ_CST);
    for (int c = 0; c < 3; c++) __atomic_store_n(&spatial_positions[i].xyz[c], bits[c], __ATOMIC_SEQ_CST);
    __atomic_store_n(&spatial_positions[i].ticks, mach_absolute_time(), __ATOMIC_SEQ_CST);
    __atomic_store_n(&spatial_positions[i].sequence, seq + 2, __ATOMIC_SEQ_CST);
}

static int spatial_trace_sample(SpatialTraceRecord *r, unsigned kind) {
    if (spatial_trace_fd < 0) return 0;
    if (__atomic_load_n(&spatial_samples[kind], __ATOMIC_RELAXED) >= spatial_sample_limit) return 0;
    unsigned sample = __atomic_fetch_add(&spatial_samples[kind], 1, __ATOMIC_RELAXED);
    if (sample >= spatial_sample_limit) return 0;
    r->kind = kind;
    r->sample = sample;
    r->ticks = mach_absolute_time();
    return 1;
}

static int spatial_trace_read(uintptr_t addr, void *dst, size_t size) {
    mach_vm_size_t got = 0;
    return addr && mach_vm_read_overwrite(mach_task_self(), addr, size, (uintptr_t)dst, &got) == KERN_SUCCESS
        && got == size;
}

static void spatial_trace_frames(ucontext_t *u, uint64_t *frames, size_t count) {
    uintptr_t fp = u->uc_mcontext->__ss.__fp;
    for (size_t i = 0; i < count; i++) {
        uint64_t frame[2];
        if (!spatial_trace_read(fp, frame, sizeof frame)) break;
        frames[i] = frame[1];
        if (frame[0] <= fp || frame[0] - fp > 0x10000 || frame[0] % 16) break;
        fp = frame[0];
    }
}

static int spatial_trace_trap(ucontext_t *u) {
    if (!spatial_sites[1]) return 0;
    uintptr_t pc = u->uc_mcontext->__ss.__pc;
    uint64_t *x = u->uc_mcontext->__ss.__x;
    int saved_errno = errno;
    SpatialTraceRecord r = {0};
    if (pc == spatial_sites[0]) {
        // cbz x8, main+0x9640b8, after the executor's XYZ stores.
        u->uc_mcontext->__ss.__pc = pc + (x[8] ? 4 : 0x14);
        if (x[8] && spatial_trace_sample(&r, SPATIAL_EMITTER)) {
            r.owner = x[19];
            r.object = x[8];
            r.caller = u->uc_mcontext->__ss.__lr;
            if (spatial_trace_read(x[19] + 0x9c, r.xyz, sizeof r.xyz) &&
                spatial_trace_read(x[19] + 0x78, &r.generation, sizeof r.generation) &&
                spatial_trace_read(x[8], r.snapshot, sizeof r.snapshot)) {
                uintptr_t child;
                if (r.snapshot[0xe8 / 8] &&
                    spatial_trace_read(r.snapshot[0xe8 / 8] + 8, &child, sizeof child))
                    (void)spatial_trace_read(child, r.linked, sizeof r.linked);
                (void)write(spatial_trace_fd, &r, sizeof r);
            }
        }
    } else if (pc == spatial_sites[1]) {
        // mov x8, #-0x80000001, after AcquireVoiceSlot assigned the node id.
        x[8] = UINT64_C(0xffffffff7fffffff);
        u->uc_mcontext->__ss.__pc = pc + 4;
        int capture = spatial_trace_sample(&r, SPATIAL_ACQUIRE);
        if (capture || spatial_live) {
            r.object = x[SPATIAL_VOICE_REG];
            if (spatial_trace_read(r.object + SPATIAL_VOICE_IDS, &r.id, 8)) {
                if (capture) spatial_trace_frames(u, r.snapshot, 8);
                uintptr_t caller;
                if (spatial_trace_read(u->uc_mcontext->__ss.__fp + 8, &caller, sizeof caller) &&
                    caller == spatial_gain_plt - SPATIAL_GAIN_PLT + SPATIAL_ACQUIRE_RETURN) {
                    // AcquireVoiceSlot's prologue saved the game's slot (x19).
                    (void)spatial_trace_read(u->uc_mcontext->__ss.__fp + 0x58, &r.owner, sizeof r.owner);
                    if (r.owner && spatial_trace_read(r.owner + 0x124, &r.generation, sizeof(uint16_t)) &&
                        spatial_live && r.id < SPATIAL_SLOT_COUNT) {
                        uint64_t binding = ((uint64_t)r.node << 32) | (r.generation + 1);
                        __atomic_store_n(&spatial_bindings[r.id], binding, __ATOMIC_RELEASE);
                    }
                }
                if (capture) (void)write(spatial_trace_fd, &r, sizeof r);
            }
        }
    } else if (pc == spatial_sites[2]) {
        // bl nn::audio::SetVoiceMixVolume (submix overload).
        u->uc_mcontext->__ss.__lr = pc + 4;
        u->uc_mcontext->__ss.__pc = spatial_gain_plt;
        if (x[21] == 0 && spatial_trace_sample(&r, SPATIAL_GAIN)) {
            r.owner = x[19];   // game's gain call argument object
            r.caller = x[22];  // game's submix object
            uintptr_t voice_info;
            if (spatial_trace_read(x[0], &voice_info, sizeof voice_info) && voice_info) {
                r.object = voice_info;
                if (spatial_trace_read(voice_info + SPATIAL_VOICE_IDS, &r.id, 8)) {
                    r.snapshot[0] = x[0]; // VoiceType
                    spatial_trace_frames(u, r.snapshot + 1, 8);
                    (void)write(spatial_trace_fd, &r, sizeof r);
                }
            }
        }
    } else if (pc == spatial_sites[3]) {
        // cbz x8 after the AAL player's renderer slot was loaded.
        u->uc_mcontext->__ss.__pc = pc + (x[8] ? 4 : 0xec);
        uintptr_t emitter;
        if (x[8] && x[SPATIAL_CHANNEL_REG] == 0 &&
            spatial_trace_read(x[19] + 0x168, &emitter, sizeof emitter) && emitter) {
            int capture = spatial_trace_sample(&r, SPATIAL_ROUTE);
            float matrix[12];
            r.owner = x[8];
            r.object = x[19];
            if ((capture || spatial_live) && spatial_trace_read(emitter, matrix, sizeof matrix) &&
                spatial_trace_read(x[8] + 0x124, &r.generation, sizeof(uint16_t))) {
                r.xyz[0] = matrix[3];
                r.xyz[1] = matrix[7];
                r.xyz[2] = matrix[11];
                if (spatial_live) spatial_publish((uint16_t)r.generation, r.xyz);
                if (capture) (void)write(spatial_trace_fd, &r, sizeof r);
            }
        }
    } else return 0;
    errno = saved_errno;
    return 1;
}

static void spatial_trace_init(void) {
    const char *path = getenv("TOTK_SPATIAL_TRACE");
    const char *output = getenv("TOTK_SPATIAL_OUTPUT");
    int render = output && !strcmp(output, "1");
    /* The master switch also disables diagnostic hooks and recording. */
    if (!render || !runtime_spatial_output_supported()) return;
    const char *limit = getenv("TOTK_SPATIAL_TRACE_LIMIT");
    if (limit && *limit) {
        char *end;
        unsigned long value = strtoul(limit, &end, 10);
        if (!*end && value >= 1 && value <= 1048576) spatial_sample_limit = (unsigned)value;
    }
    Module *main = &modules[0], *sdk = &modules[NM - 1];
    const struct { Module *module; size_t offset; uint32_t word; } sites[] = {
        {main, 0x9640a4, 0xb40000a8},
        {sdk,  0x220870, 0x92b00008},
        {main, 0x14c294, 0x94a9b3c7},
        {main, 0x3850ec, 0xb4000768},
    };
    if (strcmp(main->name, "main") || strcmp(sdk->name, "sdk")) return;
    for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; i++) {
        uint32_t found = 0;
        if (sites[i].offset + sizeof found <= sites[i].module->text_end)
            memcpy(&found, sites[i].module->base + sites[i].offset, sizeof found);
        if (found != sites[i].word) {
            fprintf(stderr, "[totk] spatial trace skipped: unexpected instruction at %s+%#zx\n",
                    sites[i].module->name, sites[i].offset);
            return;
        }
    }
    fprintf(stderr, "[totk] spatial instruction guards passed for %s; VoiceInfo ids +%#x\n",
            TOTK_GAME_VERSION, SPATIAL_VOICE_IDS);
    if (path && *path) {
        spatial_trace_fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0600);
        if (spatial_trace_fd < 0) fprintf(stderr, "[totk] spatial trace skipped: %s\n", strerror(errno));
    }
    if (spatial_trace_fd < 0 && !render) return;
    const uint32_t brk = 0xd4200000;
    for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; i++) {
        if (spatial_trace_fd < 0 && (i == 0 || i == 2)) continue;
        uint8_t *addr = sites[i].module->base + sites[i].offset;
        spatial_sites[i] = (uintptr_t)addr;
        memcpy(addr, &brk, sizeof brk);
    }
    spatial_gain_plt = (uintptr_t)main->base + SPATIAL_GAIN_PLT;
    // main+0x55c6c0 reads this listener pose chain.
    spatial_listener_global = (uintptr_t)main->base + SPATIAL_LISTENER_GLOBAL;
    const char *live = getenv("TOTK_SPATIAL_LIVE");
    spatial_live = render || (live && !strcmp(live, "1"));
    mach_timebase_info_data_t timebase;
    if (mach_timebase_info(&timebase) == KERN_SUCCESS && timebase.numer)
        spatial_listener_interval = 50000000ULL * timebase.denom / timebase.numer;
    const char *pcm = getenv("TOTK_SPATIAL_PCM");
    if (pcm && *pcm) {
        spatial_pcm_fd = open(pcm, O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0600);
        if (spatial_pcm_fd < 0)
            fprintf(stderr, "[totk] spatial PCM capture skipped: %s\n", strerror(errno));
    }
    if (spatial_trace_fd >= 0) fprintf(stderr, "[totk] spatial trace enabled: %s\n", path);
}

static uintptr_t spatial_read_listener(float matrix[12], uintptr_t *listener) {
    uintptr_t root, manager, pose;
    if (!spatial_trace_read(spatial_listener_global, &root, sizeof root) || !root ||
        !spatial_trace_read(root, &manager, sizeof manager) || !manager ||
        !spatial_trace_read(manager + 0x2c8, listener, sizeof *listener) || !*listener ||
        !spatial_trace_read(*listener + 0x78, &pose, sizeof pose) || !pose ||
        !spatial_trace_read(pose, matrix, 12 * sizeof(float))) return 0;
    return pose;
}

int runtime_spatial_listener_pose(float matrix[12]) {
    uintptr_t listener;
    if (!spatial_live || !spatial_read_listener(matrix, &listener)) return 0;
    for (int i = 0; i < 12; i++) if (!isfinite(matrix[i])) return 0;
    return 1;
}

int runtime_spatial_voice_position(uint32_t id, uint32_t node, const float listener[12], float position[3]) {
    if (id >= SPATIAL_SLOT_COUNT) return 0;
    uint64_t binding = __atomic_load_n(&spatial_bindings[id], __ATOMIC_ACQUIRE);
    if (!(uint32_t)binding || binding >> 32 != node) return 0;
    uint16_t handle = (uint16_t)((uint32_t)binding - 1);
    unsigned i = handle & (SPATIAL_SLOT_COUNT - 1);
    uint32_t seq = __atomic_load_n(&spatial_positions[i].sequence, __ATOMIC_SEQ_CST);
    if (!seq || (seq & 1) || __atomic_load_n(&spatial_positions[i].generation, __ATOMIC_SEQ_CST) != handle) return 0;
    uint32_t bits[3];
    for (int c = 0; c < 3; c++) bits[c] = __atomic_load_n(&spatial_positions[i].xyz[c], __ATOMIC_SEQ_CST);
    uint64_t ticks = __atomic_load_n(&spatial_positions[i].ticks, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&spatial_positions[i].sequence, __ATOMIC_SEQ_CST) != seq ||
        mach_absolute_time() - ticks > spatial_listener_interval * 5) return 0;
    float xyz[3];
    memcpy(xyz, bits, sizeof xyz);
    for (int c = 0; c < 3; c++) {
        if (!isfinite(xyz[c])) return 0;
        xyz[c] -= listener[4 * c + 3];
    }
    for (int c = 0; c < 3; c++) {
        position[c] = listener[c] * xyz[0] + listener[4+c] * xyz[1] + listener[8+c] * xyz[2];
        if (!isfinite(position[c])) return 0;
    }
    if (spatial_trace_fd >= 0 &&
        __atomic_exchange_n(&spatial_last_node[id], node, __ATOMIC_RELAXED) != node) {
        SpatialTraceRecord r = {.id = id, .node = node, .generation = handle};
        memcpy(r.xyz, position, sizeof r.xyz);
        if (spatial_trace_sample(&r, SPATIAL_RENDER)) (void)write(spatial_trace_fd, &r, sizeof r);
    }
    return 1;
}

void runtime_spatial_trace_listener(void) {
    if (spatial_trace_fd < 0 || !spatial_listener_interval) return;
    uint64_t now = mach_absolute_time();
    uint64_t last = __atomic_load_n(&spatial_listener_last, __ATOMIC_RELAXED);
    if (now <= last || now - last < spatial_listener_interval ||
        !__atomic_compare_exchange_n(&spatial_listener_last, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    uintptr_t listener;
    float matrix[12];
    uintptr_t pose = spatial_read_listener(matrix, &listener);
    if (!pose) return;
    SpatialTraceRecord r = {.owner = listener, .object = pose, .xyz = {matrix[3], matrix[7], matrix[11]}};
    if (!spatial_trace_sample(&r, SPATIAL_LISTENER)) return;
    memcpy(r.snapshot, matrix, sizeof matrix);
    (void)write(spatial_trace_fd, &r, sizeof r);
}

void runtime_spatial_trace_voice(uint32_t id, uint32_t node) {
    if (spatial_trace_fd < 0) return;
    SpatialTraceRecord r = {0};
    if (!spatial_trace_sample(&r, SPATIAL_REQUEST)) return;
    r.id = id;
    r.node = node;
    (void)write(spatial_trace_fd, &r, sizeof r);
}

/* A bounded offline capture of decoded mono PCM, before channel routing.
   One write keeps the header and its samples together across renderers. */
void runtime_spatial_trace_pcm(uint32_t id, uint32_t node, uint32_t rate, const float *samples, uint32_t frames) {
    if (spatial_pcm_fd < 0 || frames > 240 ||
        __atomic_load_n(&spatial_pcm_blocks, __ATOMIC_RELAXED) >= 65536) return;
    if (__atomic_fetch_add(&spatial_pcm_blocks, 1, __ATOMIC_RELAXED) >= 65536) return;
    struct {
        uint32_t id, node, rate, frames;
        float samples[240];
    } block = { .id = id, .node = node, .rate = rate, .frames = frames };
    memcpy(block.samples, samples, frames * sizeof(float));
    (void)write(spatial_pcm_fd, &block, sizeof block);
}
