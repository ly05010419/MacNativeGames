/* Saves two photos the way the library in the games' own files does it (nn::album, nn::capsrv): asks the service manager for
   caps:su and caps:u, tells each its version, hands over the picture, lists the album with every list command a library here
   has (102, 140-144; 145-148 in the newer ones) and asks whether there is room for a photo and for a movie. Linked with a
   game's real ipc.c and album_service.c by test_album_service.py. */
#include "ipc.h"
#include "runtime.h"
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { W = 1280, H = 720, VERSION = 32, SAVE = 203, SAVE_WITH_DATA = 205, ROOM = 130, ALBUM_IS_FULL = 0x2cce };
static const uint32_t lists[] = {102, 140, 141, 142, 143, 144, 145, 146, 147, 148};
static uint32_t message[64];
static void *objects[16]; static uint32_t handles;
pthread_key_t runtime_keys[8];
uint32_t runtime_handle_new(int session, void *object) { (void)session; objects[++handles] = object; return handles; }
void *runtime_handle_get(uint32_t h, int session) { (void)session; return h && h <= handles ? objects[h] : NULL; }
uint64_t runtime_ipc_address(uint64_t a) { return a; }
void runtime_fail(const char *why) { printf("the game ends: %s\n", why); fflush(stdout); _exit(1); }

/* One request with its process id and buffers the library sends (libnx hipc.h, cmif.h); returns the result and the answer. */
static uint32_t ask(uint32_t session, uint32_t command, const void *data, uint32_t size, const void *picture, uint32_t bytes, const uint32_t **answer) {
    memset(message, 0, sizeof message);
    unsigned given = picture ? 2 : 0;   /* the application's own data and the picture */
    uint32_t *p = message + 2;
    *p++ = 1; p += 2;   /* the process id */
    for (unsigned i = 0; i < given; i++, p += 3) {
        uint64_t at = (uint64_t)(uintptr_t)picture; uint32_t n = i ? bytes : 0x404;
        p[0] = n; p[1] = (uint32_t)at; p[2] = (uint32_t)(at >> 32 & 15) << 28 | (uint32_t)(at >> 36) << 2;
    }
    uint32_t words = (16 + 16 + size + 3) / 4;
    message[0] = 4 | given << 20; message[1] = words | 1u << 31;
    uint32_t *payload = message + ((p - message + 3) & ~3);
    payload[0] = 0x49434653; payload[2] = command; memcpy(payload + 4, data, size);
    uint64_t r[31] = {session};
    if (!runtime_ipc_svc(0x21, r) || r[0]) runtime_fail("the request was not taken");
    unsigned special = message[1] >> 31, moved = special ? message[2] >> 5 & 15 : 0, at = 2 + special + moved;
    const uint32_t *out = message + ((at + 3) & ~3);
    if (out[0] != 0x4f434653) runtime_fail("no answer");
    *answer = moved ? message + 3 : out + 4;
    return out[2];
}
static uint32_t service(uint32_t manager, const char *name) {
    char data[8] = {0}; memcpy(data, name, strlen(name));
    const uint32_t *answer; uint64_t version[2] = {1};
    if (ask(manager, 1, data, 8, NULL, 0, &answer)) runtime_fail("no such service");
    uint32_t session = *answer;
    if (ask(session, VERSION, version, 16, NULL, 0, &answer)) runtime_fail("the version was refused");
    return session;
}
static int same_picture(const char *path, const uint8_t *want) {
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
    CGImageSourceRef file = CGImageSourceCreateWithURL(url, NULL);
    CGImageRef picture = file ? CGImageSourceCreateImageAtIndex(file, 0, NULL) : NULL;
    if (!picture || CGImageGetWidth(picture) != W || CGImageGetHeight(picture) != H) return 0;
    static uint8_t got[W * H * 4];
    CGContextRef c = CGBitmapContextCreate(got, W, H, 8, W * 4, CGImageGetColorSpace(picture), kCGImageAlphaNoneSkipLast);
    CGContextSetBlendMode(c, kCGBlendModeCopy); CGContextDrawImage(c, CGRectMake(0, 0, W, H), picture);
    for (int i = 0; i < W * H * 4; i++) if (i % 4 != 3 && got[i] != want[i]) return 0;
    return 1;
}
int main(void) {
    pthread_key_create(&runtime_keys[2], NULL); pthread_setspecific(runtime_keys[2], message);
    uint64_t r[31] = {0, (uint64_t)(uintptr_t)"sm:"};
    if (!runtime_ipc_svc(0x1f, r) || r[0]) runtime_fail("no service manager");
    uint32_t manager = (uint32_t)r[1], photos = service(manager, "caps:su"), album = service(manager, "caps:u");
    uint8_t *picture = malloc(W * H * 4), request[0x60] = {0}; const uint32_t *answer;
    for (int i = 0; i < W * H * 4; i++) picture[i] = (uint8_t)(i % 4 == 3 ? 0 : i * 7 + i / 5000);
    static const uint32_t none[8];
    if (ask(photos, SAVE, request, 0x50, picture, W * H * 4, &answer) || memcmp(answer, none, 32)) runtime_fail("the photo was refused");
    if (ask(photos, SAVE_WITH_DATA, request, 0x5c, picture, W * H * 4, &answer) || memcmp(answer, none, 32)) runtime_fail("the second photo was refused");
    if (ask(photos, SAVE, request, 0x50, picture, 100, &answer)) runtime_fail("a picture of another size was refused");
    for (unsigned i = 0; i < sizeof lists / sizeof *lists; i++) {   /* the extra movies since 1970: by number, or as a bit after the dates */
        uint64_t asked[6] = {lists[i] < 145 ? 3 : 1970 | 1 << 16 | 1 << 24, 0, lists[i] < 145 ? 0 : 1 << 3};
        if (ask(album, lists[i], asked, sizeof asked, NULL, 0, &answer) || answer[0] || answer[1]) runtime_fail("the album is not empty");
    }
    uint64_t room[3] = {0, 1 << 20};
    if (ask(album, ROOM, room, sizeof room, NULL, 0, &answer)) runtime_fail("no room for a photo");
    room[0] = 3;
    if (ask(album, ROOM, room, sizeof room, NULL, 0, &answer) != ALBUM_IS_FULL) runtime_fail("room for a movie, which cannot be made here");
    char files[1200]; snprintf(files, sizeof files, "%s/%s/*.png", getenv("HOME"), getenv("PHOTOS"));
    glob_t found = {0};   /* they are written in the background */
    for (int i = 0; i < 1000 && found.gl_pathc < 2; i++) { usleep(10000); globfree(&found); glob(files, 0, NULL, &found); }
    usleep(100000);
    for (size_t i = 0; i < found.gl_pathc; i++) printf("%s %s\n", same_picture(found.gl_pathv[i], picture) ? "photo" : "WRONG PICTURE", strrchr(found.gl_pathv[i], '/') + 1);
    return found.gl_pathc != 2;
}
