/* Hardware interrupt emulation.
 *
 * The game installs a protected-mode handler for IRQ0 (int 08h) and programs
 * the PIT for its tick rate. A high-priority thread delivers ticks: it briefly
 * suspends the game thread, but only while that thread is executing game code
 * (not inside Windows, SDL or our emulation code), runs the handler, then
 * resumes it. The handler therefore runs atomically with respect to the game,
 * as on real hardware. */
#include "trap.h"

#include <mmsystem.h>

void irq_invoke(void *handler);
extern uint8_t iret_stub[];

uint32_t dos_get_vector(int n);
extern uint32_t g_code_base, g_code_size;

static HANDLE game_thread;
/* held while game code runs on a helper thread (IRQ0 handler, sound callbacks),
 * so two of them never run at once */
static CRITICAL_SECTION game_cs;
static volatile uint32_t pit_divisor = 65536;
static volatile LONG pending_ticks;

/* PIT channel 0 programming (ports 0x43 / 0x40) */
static int pit_lohi_state;
static uint32_t pit_latch;

void pit_write(uint16_t port, uint8_t v)
{
    if (port == 0x43) {
        if ((v & 0xC0) == 0)          /* channel 0 */
            pit_lohi_state = (v & 0x30) == 0x30 ? 0 : -1;
        return;
    }
    if (port == 0x40 && pit_lohi_state >= 0) {
        if (pit_lohi_state == 0) {
            pit_latch = v;
            pit_lohi_state = 1;
        } else {
            uint32_t d = pit_latch | (uint32_t)v << 8;
            pit_divisor = d ? d : 65536;
            pit_lohi_state = 0;
            gw_log("PIT channel 0: divisor %u (%.1f Hz)", (unsigned)pit_divisor, 1193182.0 / pit_divisor);
        }
    }
}

/* set while the game thread waits in a safe place outside game code: S.EXE's
 * frame present (s_exe.c), reached from its retrace polling, between two of
 * its instructions as on real hardware */
volatile int g_irq_safe;

static int in_game_code(uint32_t eip)
{
    return eip - g_code_base < g_code_size || g_irq_safe;
}

static DWORD WINAPI timer_thread(LPVOID arg)
{
    LARGE_INTEGER freq, now, next;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&next);
    timeBeginPeriod(1);
    for (;;) {
        double period = (double)pit_divisor / 1193182.0;
        next.QuadPart += (LONGLONG)(period * freq.QuadPart);
        for (;;) {
            QueryPerformanceCounter(&now);
            LONGLONG left = next.QuadPart - now.QuadPart;
            if (left <= 0) break;
            DWORD ms = (DWORD)(left * 1000 / freq.QuadPart);
            Sleep(ms > 1 ? ms - 1 : 0);
        }
        /* don't build up an unbounded backlog after a stall */
        QueryPerformanceCounter(&now);
        if (now.QuadPart - next.QuadPart > freq.QuadPart / 10)
            next = now;

        uint32_t handler = dos_get_vector(0x08);
        if (!handler)
            continue;
        static int dbg;
        if (!dbg++) {
            extern uint32_t g_data_base;
            gw_log("timer: old vector saved by game = %04x:%08x", *(uint16_t *)(uintptr_t)(g_data_base + 0xbba0),
                   *(uint32_t *)(uintptr_t)(g_data_base + 0xbb9c));
        }
        InterlockedIncrement(&pending_ticks);
        /* deliver when the game thread is in game code; retry briefly otherwise */
        EnterCriticalSection(&game_cs);
        for (int attempt = 0; attempt < 50 && pending_ticks > 0; attempt++) {
            if (SuspendThread(game_thread) == (DWORD)-1)
                break;
            CONTEXT ctx;
            ctx.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(game_thread, &ctx) && in_game_code(ctx.Eip)) {
                while (pending_ticks > 0) {
                    irq_invoke((void *)(uintptr_t)handler);
                    InterlockedDecrement(&pending_ticks);
                }
            }
            ResumeThread(game_thread);
            if (pending_ticks > 0)
                Sleep(0);
        }
        LeaveCriticalSection(&game_cs);
        if (pending_ticks > 8) pending_ticks = 8;
    }
    return 0;
}

/* Run fn on the calling thread while the game thread is stopped in game code,
 * like an interrupt handler. Retries for a while; returns 0 if it never got
 * the chance (the game thread stayed outside game code). */
int irq_call_in_game(void (*fn)(void))
{
    int done = 0;
    EnterCriticalSection(&game_cs);
    for (int attempt = 0; attempt < 200 && !done; attempt++) {
        if (SuspendThread(game_thread) == (DWORD)-1)
            break;
        CONTEXT ctx;
        ctx.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(game_thread, &ctx) && in_game_code(ctx.Eip)) {
            fn();
            done = 1;
        }
        ResumeThread(game_thread);
        if (!done)
            Sleep(0);
    }
    LeaveCriticalSection(&game_cs);
    return done;
}

__attribute__((constructor)) static void game_cs_init(void)
{
    InitializeCriticalSection(&game_cs);
}

void irq_init(void)
{
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &game_thread,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0);
    HANDLE t = CreateThread(NULL, 1 << 20, timer_thread, NULL, 0, NULL);
    SetThreadPriority(t, THREAD_PRIORITY_TIME_CRITICAL);
}

uint32_t irq_default_vector(void)
{
    return (uint32_t)(uintptr_t)iret_stub;
}
