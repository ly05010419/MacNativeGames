/* What Tears of the Kingdom reads with the texture pack and the player's mods, run by tests/test_texture_pack_with_mods.py
   with the game's own romfs.c: "<path>\t<the file it is served from>" for each path of the arguments ("original": the
   RomFS image), or "ended\t<the reason>" and "notice\t<the words on the screen>".
   Arguments: the folder of romfs.bin and runtime-index.bin, then the paths. TEST_SETTINGS: the folder of the settings.
   TEST_OUTPUT=<w>x<h>[-scene-<sw>x<sh>]: the output (and scene) size, when it is one that needs bigger heaps. */
#include <CoreFoundation/CoreFoundation.h>
static SInt32 shown_notice(CFTimeInterval timeout, CFOptionFlags flags, CFURLRef icon, CFURLRef sound, CFURLRef localization,
                           CFStringRef header, CFStringRef message, CFStringRef button);
#define CFUserNotificationDisplayNotice shown_notice
#include HANDLE_SOURCE
#undef CFUserNotificationDisplayNotice

static SInt32 shown_notice(CFTimeInterval timeout, CFOptionFlags flags, CFURLRef icon, CFURLRef sound, CFURLRef localization,
                           CFStringRef header, CFStringRef message, CFStringRef button) {
    (void)timeout; (void)flags; (void)icon; (void)sound; (void)localization; (void)header; (void)button;
    char text[4000];
    CFStringGetCString(message, text, sizeof text, kCFStringEncodingUTF8);
    for (char *c = text; *c; c++) if (*c == '\n') *c = ' ';
    printf("notice\t%s\n", text);
    return 0;
}
_Noreturn void runtime_fail(const char *message) {   /* as mng_fail does after the reason is written (exit_reason.h) */
    printf("ended\t%s\n", message);
    if (mng_exit_notice_hook) mng_exit_notice_hook(message);
    exit(0);
}
int runtime_setting_word(const char *name, char *word, size_t size) {   /* gamepad.m: a file beside controls.txt, as it is */
    char path[2048];
    snprintf(path, sizeof path, "%s/%s", getenv("TEST_SETTINGS"), name);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    word[fread(word, 1, size - 1, f)] = 0;
    fclose(f);
    return 1;
}
static int test_output(unsigned size[4]) {
    const char *set = getenv("TEST_OUTPUT");
    return set ? sscanf(set, "%ux%u-scene-%ux%u", size, size + 1, size + 2, size + 3) : 0;
}
uint64_t runtime_output_res_extra_bytes(void) { unsigned size[4]; return test_output(size) > 0; }
int runtime_output_res(unsigned *w, unsigned *h) { unsigned size[4] = {1920, 1080}; int n = test_output(size); *w = size[0]; *h = size[1]; return n > 0; }
int runtime_render_res(unsigned *w, unsigned *h) { unsigned size[4] = {0}; int n = test_output(size); *w = size[2]; *h = size[3]; return n == 4; }

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    char path[2048];
    snprintf(path, sizeof path, "%s/runtime-index.bin", argv[1]);
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) return 2;
    index_size = (size_t)st.st_size;
    index_bytes = malloc(index_size);
    if (read(fd, index_bytes, index_size) != (ssize_t)index_size) return 2;
    memcpy(&file_count, index_bytes + 8, 8);
    memcpy(&strings_offset, index_bytes + 16, 8);
    snprintf(path, sizeof path, "%s/romfs.bin", argv[1]);
    if ((image_fd = open(path, O_RDONLY)) < 0) return 2;
    romfs_image_sha256 = "";
    overlay_init();
    for (int i = 2; i < argc; i++) {
        uint64_t index = file_index(argv[i]);
        uint32_t slot = index == UINT64_MAX ? 0 : overlay_slot(index);
        printf("%s\t%s\n", argv[i], index == UINT64_MAX ? "missing" : slot ? overlays[slot - 1].path : "original");
    }
    return 0;
}
