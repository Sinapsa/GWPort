/* A pool of helper threads for the port's own per-picture work (the game
 * itself, from 1996, runs on one core). pool_for(items, fn, ctx) calls
 * fn(ctx, item, thread) for items 0..items-1 on the calling thread and the
 * helpers, taking items one at a time, and returns when all are done.
 * thread is 0..POOL_MAX-1 (0 the caller), for per-thread scratch. Calls
 * must not nest. Used by the water effects (fx.c) and by bflibrary's
 * LbScreenPresent through lbParallelFor (colour conversion, EPX).
 *
 * GWPORT_THREADS sets the total (1 = no helpers); default all logical
 * cores, at most POOL_MAX. */
#include <stdint.h>
#include <stdlib.h>
#include <SDL3/SDL.h>

#include "er.h"
#include "trap.h"
#include "pool.h"

static int n_helpers, started;
static SDL_Semaphore *go_sem, *done_sem;
static SDL_AtomicInt next_item;
static void (*job_fn)(void *ctx, int item, int thread);
static void *job_ctx;
static int job_items;

static void take(int thread)
{
    for (;;) {
        int i = SDL_AddAtomicInt(&next_item, 1);
        if (i >= job_items) break;
        job_fn(job_ctx, i, thread);
    }
}

static int SDLCALL helper(void *arg)
{
    int t = (int)(intptr_t)arg;
    for (;;) {
        SDL_WaitSemaphore(go_sem);
        take(t);
        SDL_SignalSemaphore(done_sem);
    }
    return 0;
}

static void start(void)
{
    started = 1;
    const char *e = getenv("GWPORT_THREADS");
    if (!e || !*e) e = getenv("GWPORT_FX_THREADS");   /* the older name */
    int n = e && *e ? atoi(e) : SDL_GetNumLogicalCPUCores();
    if (n > POOL_MAX) n = POOL_MAX;
    if (n < 1) n = 1;
    go_sem = SDL_CreateSemaphore(0);
    done_sem = SDL_CreateSemaphore(0);
    if (go_sem && done_sem)
        for (int i = 1; i < n; i++) {
            if (!SDL_CreateThread(helper, "pool", (void *)(intptr_t)i)) break;
            n_helpers++;
        }
    gw_log("pool: %d threads", n_helpers + 1);
}

void pool_for(int items, void (*fn)(void *ctx, int item, int thread), void *ctx)
{
    if (!started) start();
    if (items <= 0) return;
    job_fn = fn;
    job_ctx = ctx;
    job_items = items;
    SDL_SetAtomicInt(&next_item, 0);
    int wake = n_helpers < items - 1 ? n_helpers : items - 1;
    for (int i = 0; i < wake; i++) SDL_SignalSemaphore(go_sem);
    take(0);
    for (int i = 0; i < wake; i++) SDL_WaitSemaphore(done_sem);
}

void pool_install(void)
{
    lbParallelFor = pool_for;
}
