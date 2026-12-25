/* The cheat engine (runtime/cheats.c) on a made-up main, built as Breath of the Wild 1.9.0, every cheat of its file chosen
   (<build id>.enabled) and run once. A cheat file names main+offset as the Switch lays the modules out; here other
   things follow main (the rewrite's patch area, a key page, then the next module further on), so a store past main's
   image or a branch written into main's code that leaves the code is refused before the cheat runs, all of it. Run, its
   stores inside main went in and the rest failed: BotW 1.9.0's "武器耐久度不减" left "b main+0x21a1bd0" at main+0xb95424
   with its code cave unwritten, and the game ran another module's code there (crash reports 10 and 11, 2026-12-14).

   The made-up main: code to 0x1c64 (its padding to 0x2000, the Switch's next 4 KiB segment), read-only data to 0x3000,
   data and bss to 0x5000 (the image), the key page and the patch area after it. Checks which cheats are refused and
   why, then every byte of the memory after the run: the chosen cheats' words, and nothing of a refused one. Prints one
   JSON line; exit 1 on failure. */
#include "../../runtime/cheats.c"   /* its static state and functions */
#include <sys/mman.h>

static uint32_t heap[64];   /* the game's heap: a cheat's pointer chain ends at heap[4] */
static uint64_t world_frame, frames;
void runtime_guest_regions(uint64_t base[3], uint64_t size[3]) { for (int i = 0; i < 3; i++) base[i] = size[i] = 0; base[0] = (uintptr_t)heap; size[0] = sizeof heap; }
uint64_t mtl_world_frame(void) { return world_frame; }
uint64_t dm_nvn_frame_count(void) { return frames; }
static void tick(void) { pthread_mutex_lock(&mu); run_all(); pthread_mutex_unlock(&mu); }
uint64_t runtime_input_buttons(void) { return 0; }
int runtime_fs_save_busy(void) { return 0; }

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

#define BID "0123456789ABCDEF"
#define DIGEST "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define NOP 0xD503201Fu
enum { TEXT_END = 0x1c64, RO = 0x2000, DATA = 0x3000, IMAGE = 0x5000, PATCH = 0x6000, SIZE = 0x8000 };

/* Each section, and the words of the problem it is refused with ("" when it runs). */
static const struct { const char *name, *body, *refused; } want[] = {
    /* "武器耐久度不减" as on the Switch: the branch into a cave past main's image, then the cave */
    {"branch to a cave past the image", "04000000 00000100 140017C0\n04000000 00006000 B9400669\n04000000 00006004 17FFE840\n",
     "写进 main+0x100 的跳转跳到游戏代码之外（main+0x6000）"},
    {"a store past the image", "04000000 00005000 00000001\n", "要写的 main+0x5000 在游戏主程序之外"},
    {"a store across the image's end", "08000000 00004FFC 00000001 00000002\n", "要写的 main+0x4ffc 在游戏主程序之外"},
    {"a branch back before main", "04000000 00000110 17FFFF80\n", "写进 main+0x110 的跳转跳到游戏代码之外"},
    {"a branch into the read-only data", "04000000 00000120 14000838\n", "写进 main+0x120 的跳转跳到游戏代码之外（main+0x2200）"},
    {"its branch in the high word of 8 bytes", "08000000 00000130 140017C0 D503201F\n", "写进 main+0x134 的跳转跳到游戏代码之外（main+0x6034）"},
    /* what the Switch and this host agree on */
    {"a cave in the code's padding", "04000000 00000200 140006C0\n04000000 00001D00 B9400669\n04000000 00001D04 17FFF940\n", ""},
    {"a call inside the code", "04000000 00000300 94000010\n", ""},
    {"a plain word into the code", "04000000 00000400 52800020\n", ""},
    {"a store into the data", "04000000 00004000 00000001\n", ""},
    {"a store into the bss's last word", "04000000 00004FFC 00000002\n", ""},
    {"999999 through a pointer", "58000000 00004800\n64000000 00000000 000F423F\n", ""},
};
/* What the memory holds after the run: nops in the code, zeros elsewhere, and these words of the cheats that ran */
static const struct { unsigned off; uint32_t word; } written[] = {
    {0x200, 0x140006C0}, {0x1D00, 0xB9400669}, {0x1D04, 0x17FFF940}, {0x300, 0x94000010}, {0x400, 0x52800020},
    {0x4000, 1}, {0x4FFC, 2},
};

static void write_file(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(data, 1, n, f) != n || fclose(f)) { fprintf(stderr, "cannot write %s\n", path); exit(2); }
}

int main(void) {
    char work[] = "/tmp/cheat-engine-probe-XXXXXX", path[1200];
    if (!mkdtemp(work) || chdir(work)) { perror("work folder"); return 2; }
    mkdir("extracted", 0755); mkdir("extracted/" TOTK_GAME_DIR, 0755); mkdir("extracted/" TOTK_GAME_DIR "/exefs", 0755);
    write_file("extracted/" TOTK_GAME_DIR "/exefs/main.build-id", BID "0000000000000000", 32);
    uint8_t record[8 + 64 + 4] = "MNGWORD1" DIGEST;   /* the rewrite record: bound to the image, no word of the app's own */
    write_file("extracted/" TOTK_GAME_DIR "/exefs/main.rewritten-words", record, sizeof record);
    mkdir("data", 0755); mkdir("data/profile", 0755); mkdir("data/cheats", 0755);
    char file[8192] = "[made up " BID "]\n\n", chosen[2048] = "";
    for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
        snprintf(file + strlen(file), sizeof file - strlen(file), "[%s]\n%s\n", want[i].name, want[i].body);
        snprintf(chosen + strlen(chosen), sizeof chosen - strlen(chosen), "%s\n", want[i].name);   /* every cheat chosen */
    }
    write_file("data/cheats/" BID ".txt", file, strlen(file));
    write_file("data/cheats/" BID ".enabled", chosen, strlen(chosen));
    snprintf(path, sizeof path, "%s/data/profile", work);
    setenv("TOTK_PROFILE_DIR", path, 1);

    uint8_t *mem = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0), expect[SIZE];
    if (mem == MAP_FAILED) { perror("mmap"); return 2; }
    memset(expect, 0, sizeof expect);
    uint64_t chain = (uintptr_t)&heap[4]; memcpy(mem + 0x4800, &chain, 8); memcpy(expect + 0x4800, &chain, 8);
    for (unsigned off = 0; off < TEXT_END; off += 4) { uint32_t nop = NOP; memcpy(mem + off, &nop, 4); memcpy(expect + off, &nop, 4); }
    for (size_t i = 0; i < sizeof written / sizeof *written; i++) memcpy(expect + written[i].off, &written[i].word, 4);
    Module m = {.name = "main", .digest = DIGEST, .file_size = SIZE, .size = SIZE, .text_end = TEXT_END, .ro_off = RO,
                .data_off = DATA, .patch_off = PATCH, .key_off = IMAGE, .base = mem};
    runtime_cheats_snapshot(&m);
    runtime_cheats_patched(&m);
    runtime_cheats_start();
    CHECK(runtime_cheats_code_ok(), "the made-up main has no rewrite record or no writable view");
    pthread_mutex_lock(&mu);   /* one run of the chosen cheats, as the engine's tick does it */
    run_all();
    pthread_mutex_unlock(&mu);

    int seen = 0;
    for (int k = 0; k < runtime_cheats_count(); k++) {
        const char *name = runtime_cheats_name(k);
        for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
            if (strcmp(name, want[i].name)) continue;
            seen++;
            char problem_text[PROBLEM];
            runtime_cheats_problem(k, problem_text, sizeof problem_text);
            int st = runtime_cheats_state(k);
            if (*want[i].refused)
                CHECK((st & CHEAT_REFUSED) && !(st & CHEAT_ON) && strstr(problem_text, want[i].refused),
                      "\"%s\": state %#x, \"%s\" (wanted refused: \"%s\")", name, st, problem_text, want[i].refused);
            else
                CHECK(!(st & CHEAT_REFUSED) && (st & CHEAT_ON) && !problem_text[0], "\"%s\": state %#x, \"%s\" (wanted on)", name, st, problem_text);
        }
    }
    CHECK(seen == (int)(sizeof want / sizeof *want), "%d of %zu sections read", seen, sizeof want / sizeof *want);
    for (unsigned off = 0; off < SIZE; off += 4) {
        uint32_t got, wanted;
        memcpy(&got, mem + off, 4); memcpy(&wanted, expect + off, 4);
        CHECK(got == wanted, "main+%#x holds %#x after the run, not %#x", off, got, wanted);
    }
    /* The heap is written once the world is entered, or after HEAP_FRAMES frames; never while the game starts. */
    CHECK(heap[4] == 0, "the heap was written while the game was starting (%u)", heap[4]);
    frames = HEAP_FRAMES - 1; tick(); CHECK(heap[4] == 0, "the heap was written at frame %d", HEAP_FRAMES - 1);
    frames = 700; world_frame = 700; tick(); CHECK(heap[4] == 999999, "the heap was not written in the world (%u)", heap[4]);
    for (int i = 0; i < 64; i++) CHECK(i == 4 || !heap[i], "heap[%d] was written", i);
    printf("{\"probe\":\"cheat-engine\",\"status\":\"%s\",\"checks\":%d,\"failures\":%d}\n", failures ? "fail" : "pass", checks, failures);
    return failures ? 1 : 0;
}
