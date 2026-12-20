#pragma once
#include "../../host/exit_reason.h"   /* every way out says why */
#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* A lock with explicit per-thread ownership depth. All entry/exit paths
   for this lock must use these helpers and the same thread-local depth counter.
   A failed trylock can never distinguish nesting from another thread's ownership.
   TOTK: an os_unfair_lock, not a pthread mutex: its waiters lend their priority to the owner. The game's recording
   threads (priority 46) take it to register textures and were preempted while holding it; the submit thread (97)
   then waited 1.8 ms a frame in a shrine (System Trace, TOTK 1.4.3 on the Mac, 2026-10-21). */
#include <os/lock.h>
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* A lock with explicit per-thread ownership depth. All entry/exit paths
   for this lock must use these helpers and the same thread-local depth counter.
   A failed trylock can never distinguish nesting from another thread's ownership.
   An os_unfair_lock, not a pthread mutex: its waiters lend their priority to the owner (upstream 5f5de5e: the game's
   recording threads, priority 46, were preempted while holding it and the submit thread, 97, waited 1.8 ms a frame). */
#include <os/lock.h>
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* A lock with explicit per-thread ownership depth. All entry/exit paths
   for this lock must use these helpers and the same thread-local depth counter.
   A failed trylock can never distinguish nesting from another thread's ownership.
   TOTK: an os_unfair_lock, not a pthread mutex: its waiters lend their priority to the owner. The game's recording
   threads (priority 46) take it to register textures and were preempted while holding it; the submit thread (97)
   then waited 1.8 ms a frame in a shrine (System Trace, TOTK 1.4.3 on the Mac, 2026-10-21). */
#include <os/lock.h>
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
/* A lock with explicit per-thread ownership depth. All entry/exit paths
   for this lock must use these helpers and the same thread-local depth counter.
   A failed trylock can never distinguish nesting from another thread's ownership.
   An os_unfair_lock, not a pthread mutex: its waiters lend their priority to the owner (upstream 5f5de5e: the game's
   recording threads, priority 46, were preempted while holding it and the submit thread, 97, waited 1.8 ms a frame). */
#include <os/lock.h>
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* A lock with explicit per-thread ownership depth. All entry/exit paths
   for this lock must use these helpers and the same thread-local depth counter.
   A failed trylock can never distinguish nesting from another thread's ownership.
   An os_unfair_lock, not a pthread mutex: its waiters lend their priority to the owner (upstream 5f5de5e: the game's
   recording threads, priority 46, were preempted while holding it and the submit thread, 97, waited 1.8 ms a frame). */
#include <os/lock.h>
#else
/* A normal mutex with explicit per-thread ownership depth. All entry/exit paths
   for this mutex must use these helpers and the same thread-local depth counter.
   A failed trylock can never distinguish nesting from another thread's ownership. */
#include <pthread.h>
#endif
#endif
#endif
#endif
#endif
#include <stdlib.h>

#if defined(GAME_MVDK) || defined(GAME_WONDER)
static inline int nvn_registry_enter(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static inline int nvn_registry_enter(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static inline int nvn_registry_enter(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static inline int nvn_registry_enter(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static inline int nvn_registry_enter(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
static inline int nvn_registry_enter(pthread_mutex_t *mutex, unsigned *thread_depth) {
#endif
#endif
#endif
#endif
#endif
    int outer = *thread_depth == 0;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (outer) os_unfair_lock_lock(lock);
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    if (outer) os_unfair_lock_lock(lock);
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    if (outer) os_unfair_lock_lock(lock);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    if (outer) os_unfair_lock_lock(lock);
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    if (outer) os_unfair_lock_lock(lock);
#else
    if (outer && pthread_mutex_lock(mutex)) mng_abort("exit-registry-lock", "the registry lock could not be taken");
#endif
#endif
#endif
#endif
#endif
    if (++*thread_depth == 0) mng_abort("exit-registry-lock", "the registry lock's depth count overflowed");
    return outer;
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static inline void nvn_registry_leave(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static inline void nvn_registry_leave(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
static inline void nvn_registry_leave(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static inline void nvn_registry_leave(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static inline void nvn_registry_leave(os_unfair_lock_t lock, unsigned *thread_depth) {
#else
static inline void nvn_registry_leave(pthread_mutex_t *mutex, unsigned *thread_depth) {
#endif
#endif
#endif
#endif
#endif
    if (!*thread_depth) mng_abort("exit-registry-lock", "the registry lock released by a thread that does not hold it");
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (!--*thread_depth) os_unfair_lock_unlock(lock);
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    if (!--*thread_depth) os_unfair_lock_unlock(lock);
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    if (!--*thread_depth) os_unfair_lock_unlock(lock);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    if (!--*thread_depth) os_unfair_lock_unlock(lock);
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    if (!--*thread_depth) os_unfair_lock_unlock(lock);
#else
    if (!--*thread_depth && pthread_mutex_unlock(mutex)) mng_abort("exit-registry-lock", "the registry lock could not be released");
#endif
#endif
#endif
#endif
#endif
}
