/* rgOS demo application.
 *
 *   prio 4  attest     prints the boot measurement the ROM handed over, then exits
 *   prio 3  producer   sends 1, 2, 3, ... every 0.5 s; every 10th, a burst that fills the queue
 *   prio 2  consumer   receives with a 2 s timeout and checks the sequence has no gaps
 *   prio 2  monitor    every 10 s: ticks, context switches, queue stats, stack use
 *   prio 1  heartbeat  every 1 s, on a fixed grid
 *   prio 1  spinner    never yields: only preemption lets heartbeat (same priority) run
 *   prio 0  idle       wfi
 * All output goes through one mutex, so lines never interleave mid-line.
 * Build with -DRGOS_DEMO_OVERFLOW to add a task that runs off the end of its stack. */
#include "kernel.h"
#include "uart.h"

static uint8_t g_measurement[32];
static int g_have_measurement;
static mutex_t g_print = MUTEX_INIT;
static uint32_t g_qstore[4];
static queue_t g_q = QUEUE_INIT(g_qstore);
static volatile uint64_t g_spins;

static void put_dec_w(uint64_t v, unsigned width, char pad) {
  char b[20];
  unsigned n = 0;
  do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < sizeof b);
  while (width > n) { uart_putc(pad); --width; }
  while (n) uart_putc(b[--n]);
}

/* "[  12.34] name: " under the print lock; log_end() finishes the line and unlocks. */
static void log_begin(const char *who) {
  mutex_lock(&g_print);
  uint64_t t = os_ticks();
  uart_puts("[");
  put_dec_w(t / RGOS_TICK_HZ, 4, ' ');
  uart_putc('.');
  put_dec_w(t % RGOS_TICK_HZ, 2, '0');
  uart_puts("] ");
  uart_puts(who);
  uart_puts(": ");
}

static void log_end(void) {
  uart_puts("\n");
  mutex_unlock(&g_print);
}

static void attest(void *arg) {
  (void)arg;
  log_begin("attest");
  if (g_have_measurement) {
    uart_puts("boot measurement ");
    for (unsigned i = 0; i < sizeof g_measurement; ++i) uart_put_byte(g_measurement[i]);
  } else {
    uart_puts("no measurement from the ROM");
  }
  log_end();
}                                 /* returns: task_exit */

static void producer(void *arg) {
  (void)arg;
  uint32_t n = 0;
  uint64_t next = os_ticks();
  for (;;) {
    next += RGOS_TICK_HZ / 2;
    task_sleep_until(next);
    unsigned burst = (n + 1) % 10 == 0 ? 6 : 1;    /* 6 > queue depth 4: the sender blocks */
    for (unsigned k = 0; k < burst; ++k) {
      queue_send(&g_q, ++n, RGOS_FOREVER);
      log_begin("producer");
      uart_puts("sent ");
      uart_put_dec(n);
      log_end();
    }
  }
}

static void consumer(void *arg) {
  (void)arg;
  uint32_t expect = 1, v;
  for (;;) {
    if (queue_recv(&g_q, &v, 2 * RGOS_TICK_HZ)) {
      log_begin("consumer");
      uart_puts("timeout");
      log_end();
      continue;
    }
    log_begin("consumer");
    uart_puts("got ");
    uart_put_dec(v);
    if (v != expect) {
      uart_puts(" OUT OF ORDER, expected ");
      uart_put_dec(expect);
    }
    log_end();
    expect = v + 1;
  }
}

static void heartbeat(void *arg) {
  (void)arg;
  uint64_t next = os_ticks();
  for (uint64_t n = 1;; ++n) {
    next += RGOS_TICK_HZ;
    task_sleep_until(next);
    log_begin("heartbeat");
    uart_puts("beat ");
    uart_put_dec(n);
    uart_puts(", spinner at ");
    uart_put_dec(g_spins);
    log_end();
  }
}

static void spinner(void *arg) {
  (void)arg;
  for (;;) g_spins++;             /* no yield, no sleep */
}

static void monitor(void *arg) {
  (void)arg;
  uint64_t next = os_ticks();
  for (;;) {
    next += 10 * RGOS_TICK_HZ;
    task_sleep_until(next);
    log_begin("monitor");
    uart_puts("ticks ");
    uart_put_dec(os_ticks());
    uart_puts(", switches ");
    uart_put_dec(os_switches());
    uart_puts(", queue blocked sends ");
    uart_put_dec(g_q.blocked_sends);
    uart_puts(" recvs ");
    uart_put_dec(g_q.blocked_recvs);
    uart_puts(", canaries ok, stack bytes used:");
    const char *name;
    long used;
    for (unsigned i = 0; (used = os_stack_used(i, &name)) >= 0; ++i) {
      uart_puts(" ");
      uart_puts(name);
      uart_puts("=");
      uart_put_dec((uint64_t)used);
    }
    log_end();
  }
}

static void idle(void *arg) {
  (void)arg;
  for (;;) __asm__ volatile("wfi");
}

#ifdef RGOS_DEMO_OVERFLOW
/* Recursion that runs too deep. It stops inside the guard words, so its own writes hit
 * only its canary, not the neighbouring stack. The kernel notices at the next tick or
 * switch (canary changed, or a saved frame below the guard) and halts. A software guard
 * like this can't stop a write that jumps past the guard; that needs PMP (a stretch goal). */
static uintptr_t g_ovf_floor;
static void __attribute__((noinline)) deep(unsigned n) {
  volatile uint8_t buf[96];
  for (unsigned i = 0; i < sizeof buf; ++i) buf[i] = (uint8_t)n;
  if ((uintptr_t)buf > g_ovf_floor + sizeof buf) deep(n + 1);
}

static void overflow(void *arg) {
  (void)arg;
  /* The deepest frame's buffer stays at least 16 bytes above the stack's low end. */
  g_ovf_floor = (uintptr_t)sched_current()->stack_lo + 48;
  task_sleep(RGOS_TICK_HZ);       /* let the demo start first */
  log_begin("overflow");
  uart_puts("recursing past the end of my stack");
  log_end();
  deep(0);
  for (;;) {}                     /* the canary is gone; wait for the kernel to notice */
}
#endif

void os_main(uint64_t measurement_ptr);
void os_main(uint64_t measurement_ptr) {
  if (measurement_ptr) {          /* copy it out of the ROM's RAM before anything else */
    const volatile uint8_t *m = (const volatile uint8_t *)(uintptr_t)measurement_ptr;
    for (unsigned i = 0; i < sizeof g_measurement; ++i) g_measurement[i] = m[i];
    g_have_measurement = 1;
  }
  uart_puts("rgOS: start, tick ");
  uart_put_dec(1000 / RGOS_TICK_HZ);
  uart_puts(" ms\n");
  task_create("idle", idle, 0, 0);          /* index 0: runs first, then the tick preempts it */
  task_create("attest", attest, 0, 4);
  task_create("producer", producer, 0, 3);
  task_create("consumer", consumer, 0, 2);
  task_create("monitor", monitor, 0, 2);
  task_create("heartbeat", heartbeat, 0, 1);
  task_create("spinner", spinner, 0, 1);
#ifdef RGOS_DEMO_OVERFLOW
  task_create("overflow", overflow, 0, 1);
#endif
  os_start();
}
