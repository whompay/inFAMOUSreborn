/* Committed-page bitmap: one bit per 64 KB page across the 4 GB guest space
 * (8 KB total). The MFC DMA guard (mfc_ea_range_committed in spu_dma.h) tests
 * these bits instead of calling VirtualQuery per transfer -- the syscall version
 * measured 94 CPU-s in a 50 s run.
 *
 * Storage lives here, in the runtime, because spu_dma.h is a header inlined into
 * whichever TU handles MFC (the runtime's spu_channels.c, or a per-game override
 * of it). It used to be defined in lbp/main.cpp, which made every other port fail
 * to link. Titles whose demand-commit fault handler seeds the bitmap just declare
 * `extern uint8_t g_vm_page_bitmap[65536/8]` and set bits; the guard treats it as
 * a self-healing cache (miss -> one VirtualQuery -> remember), so a port that
 * never seeds it is correct, just slower on first touch per page. */

unsigned char g_vm_page_bitmap[65536 / 8];

/* A page whose bit is not set: 1 = usable (committed now if it was not), 0 = not.
 * VirtualQuery walks the whole run of equal pages to report its size: 3.5 us per MB, so 0.9 ms in a run of 256 MB and 1.8 ms
 * in one of 512 MB (measured 2026-12-19). It was asked for every 64 KB page on its own, so each new page of a freshly
 * loaded part of the city stopped a job lane that long. The answer holds for the whole run, so all of it is marked:
 * guest memory is never decommitted, and PAGE_NOACCESS is only set by diagnostics.
 * VMPAGE_RUN=0: mark the one page only, as before. */
#include <stdint.h>
#include "../platform/win32_compat.h"
#include "ps3emu/ps3_ftrace.h"
#include <stdio.h>
#include <stdlib.h>
extern unsigned char* vm_base;
volatile long long g_vmpage_n, g_vmpage_ns, g_vmpage_max, g_vmpage_seeded, g_vmpage_slow;
static void vmpage_set(uint32_t pg) { __atomic_fetch_or(&g_vm_page_bitmap[pg >> 3], (unsigned char)(1u << (pg & 7)), __ATOMIC_RELAXED); }
/* [addr, addr + size) has just been committed readable and writable: every whole 64 KB page of it is marked at once, so nobody has to
 * ask for it later. The game's fault handler commits one page at a time while a part of the city loads; until 2026-12-27 those
 * pages were unknown here, and the first job lane to touch one had to ask Windows (up to 3.6 ms, see below).
 * May be called inside the fault handler: no locks, no memory. VMPAGE_MARK=0: off, as before (test). */
volatile long long g_vmpage_marked;
void spu_vm_pages_committed(uint32_t addr, uint64_t size)
{
    static int on = -1; if (on < 0) { const char* e = getenv("VMPAGE_MARK"); on = !(e && *e == '0'); }
    if (!on) return;
    const uint64_t end = ((uint64_t)addr + size) >> 16; long long n = 0;
    for (uint64_t pg = ((uint64_t)addr + 0xFFFFu) >> 16; pg < end && pg < 65536u; pg++, n++) vmpage_set((uint32_t)pg);
    __atomic_fetch_add(&g_vmpage_marked, n, __ATOMIC_RELAXED);
}
int spu_vm_page_miss(uint32_t pg)
{
    static int run = -1; if (run < 0) { const char* e = getenv("VMPAGE_RUN"); run = !(e && *e == '0'); }
    const unsigned long long t0 = ps3_ft_now();
    MEMORY_BASIC_INFORMATION mbi; unsigned char* const p = vm_base + ((uintptr_t)pg << 16);
    if (VirtualQuery(p, &mbi, sizeof mbi) == 0) return 0;
    if (mbi.State != MEM_COMMIT) { if (!VirtualAlloc(p, 0x10000, MEM_COMMIT, PAGE_READWRITE)) return 0; }
    else if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    else if (run && mbi.Protect == PAGE_READWRITE) {   /* whole 64 KB pages inside the run */
        const uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize; long long n = 0;
        for (uint32_t q = pg + 1; q < 65536u && (uintptr_t)vm_base + (((uintptr_t)q + 1) << 16) <= end; q++, n++) vmpage_set(q);
        __atomic_fetch_add(&g_vmpage_seeded, n, __ATOMIC_RELAXED);
    }
    vmpage_set(pg);
    const long long ns = (long long)(ps3_ft_now() - t0);
    __atomic_fetch_add(&g_vmpage_n, 1, __ATOMIC_RELAXED); __atomic_fetch_add(&g_vmpage_ns, ns, __ATOMIC_RELAXED);
    if (ns > 300000) __atomic_fetch_add(&g_vmpage_slow, 1, __ATOMIC_RELAXED);
    if (ns > g_vmpage_max) g_vmpage_max = ns;
    return 1;
}
