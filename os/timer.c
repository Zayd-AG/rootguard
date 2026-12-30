/* CLINT machine timer: one interrupt every 10 ms (QEMU virt mtime runs at 10 MHz). */
#include "kernel.h"
#include "platform.h"

#define TIMEBASE_HZ  10000000ull
#define INTERVAL     (TIMEBASE_HZ / RGOS_TICK_HZ)
#define MTIMECMP0    ((volatile uint64_t *)(RG_CLINT_BASE + 0x4000u))
#define MTIME        ((volatile uint64_t *)(RG_CLINT_BASE + 0xBFF8u))
#define MIE_MTIE     0x80ull

void timer_init(void) {
  *MTIMECMP0 = *MTIME + INTERVAL;          /* set before enabling, or MTIP fires at once */
  __asm__ volatile("csrs mie, %0" : : "r"(MIE_MTIE));
}

/* Next deadline on the fixed 10 ms grid; if the hart fell behind, skip ahead rather
 * than firing back-to-back to catch up. */
void timer_rearm(void) {
  uint64_t next = *MTIMECMP0 + INTERVAL, now = *MTIME;
  if (next <= now) next = now + INTERVAL;
  *MTIMECMP0 = next;
}
