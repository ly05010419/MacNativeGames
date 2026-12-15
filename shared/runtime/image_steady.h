/* A game data image whose SHA-256 was right, but whose file is not the one it was before the hash (its size, inode or
   times). Two players' first starts ended there (2026-12-15, "RomFS changed during verification" and the add-on content's),
   with every byte read proven and nothing in the log about what had changed.
   - Only the status-change time (ctime) moved: the file's attributes were touched, not its content (a write moves the
     modification time too). The bytes are the ones the hash proved: go on.
   - Anything else: the content may be another one now: hash it again. Still moving after IMAGE_PASSES hashes: stop.
   iOS rewrites the times of a sealed app's files when they are first read: there only the size counts (romfs.c proof_equal). */
#ifndef MNG_IMAGE_STEADY_H
#define MNG_IMAGE_STEADY_H
#include <TargetConditionals.h>
#include <stdio.h>
#include <sys/stat.h>

#define IMAGE_PASSES 3

static inline int image_time_moved(const struct timespec *a, const struct timespec *b) { return a->tv_sec != b->tv_sec || a->tv_nsec != b->tv_nsec; }

/* After hash number `pass` (from 1) of the image matched: 1 = the bytes are proven, 0 = hash again, -1 = give up. */
static inline int image_steady(const char *what, const struct stat *before, const struct stat *after, int pass) {
    int size = before->st_size != after->st_size;
#if TARGET_OS_IPHONE
    int content = size, inode = 0, written = 0, born = 0, status = 0;
#else
    int inode = before->st_dev != after->st_dev || before->st_ino != after->st_ino;
    int written = image_time_moved(&before->st_mtimespec, &after->st_mtimespec);
    int born = image_time_moved(&before->st_birthtimespec, &after->st_birthtimespec);
    int status = image_time_moved(&before->st_ctimespec, &after->st_ctimespec);
    int content = size || inode || written || born;
#endif
    if (!content && !status) return 1;
    fprintf(stderr, "[data] %s: its SHA-256 is right, but during hash %d of at most %d the file's%s%s%s%s%s changed: %s\n", what, pass, IMAGE_PASSES,
            size ? " size" : "", inode ? " inode" : "", written ? " modification time" : "", born ? " creation time" : "", status ? " status time" : "",
            !content ? "its content did not, going on" : pass < IMAGE_PASSES ? "hashing it again" : "another program keeps changing it");
    return !content ? 1 : pass < IMAGE_PASSES ? 0 : -1;
}
#endif
