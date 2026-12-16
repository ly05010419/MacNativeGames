#pragma once
/* Closing a file system handle (2026-12-14, after PR #2564).
 *
 * fs_host.c (files and directories), romfs.c and aoc_romfs.c check a handle and free its slot under one lock, so two
 * closes of one handle cannot both pass the check: the second used to read the slot after the first had freed it and
 * close descriptor 0, or the descriptor of a file another thread had just opened in the slot.
 *
 * A close of a handle that is not open still ends the game. Going on, as PR #2564 had it, leaves the game with a file
 * some other close took away, and sends no report. The reason says what the slot last held and which threads closed
 * it, so a report of "close invalid file handle" names the double close, not only that there was one.
 *
 * A host file's descriptor can be 0: open() returns the lowest free descriptor, and 0 is free once standard input is
 * closed. fs_host.c keeps whether a file slot is open in a HandleNote, not as "fd > 0", which took such a file for a
 * free slot (tests/test_file_handles.py). */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

_Noreturn void runtime_fail(const char *message);

/* One slot of fs_host.c's file or directory table. */
typedef struct {
    int open;            /* the slot holds an open handle (for files, the table's only record of it) */
    uint64_t closer;     /* the thread that closed it last (handle_thread), 0 before the first close */
    char held[96];       /* the end of the game's path it was opened with, "" when it was never opened */
} HandleNote;

/* This thread's id, as crash reports and sample show it. */
static inline uint64_t handle_thread(void) {
    uint64_t id = 0;
    pthread_threadid_np(NULL, &id);
    return id;
}

/* The end of a path: its file name and the folders just above it. */
static inline void handle_held(char *out, size_t cap, const char *path) {
    size_t n = path ? strlen(path) : 0, keep = cap - 4;
    snprintf(out, cap, "%s%s", n > keep ? "..." : "", path ? path + (n > keep ? n - keep : 0) : "");
}
static inline void handle_note_open(HandleNote *note, const char *path) {
    note->open = 1;
    note->closer = 0;
    handle_held(note->held, sizeof note->held, path);
}
static inline void handle_note_close(HandleNote *note) {
    note->open = 0;
    note->closer = handle_thread();
}

/* Ends the game for a close of h. held: what its slot last held, "" when it never held anything, NULL when h is
   outside the table; closer: the thread that closed it, 0 when the table does not keep it. */
_Noreturn static inline void handle_close_fail(const char *what, uint64_t h, const char *held, uint64_t closer) {
    static char message[512];
    char tail[160];   /* the end of a long RomFS path, so the threads still fit */
    unsigned long long handle = (unsigned long long)h, self = (unsigned long long)handle_thread();
    if (held && *held) { handle_held(tail, sizeof tail, held); held = tail; }
    if (!held)
        snprintf(message, sizeof message, "%s %#llx: outside its table (thread %#llx)", what, handle, self);
    else if (!*held)
        snprintf(message, sizeof message, "%s %#llx: never opened (thread %#llx)", what, handle, self);
    else if (closer)
        snprintf(message, sizeof message, "%s %#llx: already closed: it held %s and thread %#llx closed it (this close: thread %#llx)",
                 what, handle, held, (unsigned long long)closer, self);
    else
        snprintf(message, sizeof message, "%s %#llx: already closed: it held %s (this close: thread %#llx)", what, handle, held, self);
    runtime_fail(message);
}
