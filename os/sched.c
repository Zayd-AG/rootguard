/* rgOS scheduler: task table, trap dispatch, tick handling, stack guards. */
#include "kernel.h"
#include "uart.h"

#define MSTATUS_MIE   0x8ull
#define MSTATUS_INIT  0x1880ull      /* MPP = M, MPIE = 1: mret enters the task with MIE on */
#define FRAME_WORDS   34u            /* matches trap.S: x1..x31 (x2 slot unused), mepc, mstatus, pad */
#define F_RA          0u
#define F_A0          9u
#define F_MEPC        31u
#define F_MSTATUS     32u
#define STACK_WORDS   (RGOS_STACK_BYTES / 8u)
#define PAINT         0xA5A5A5A5A5A5A5A5ull
#define MCAUSE_INT    (1ull << 63)
#define IRQ_M_TIMER   7u
#define EXC_ECALL_M   11u

extern void trap_entry(void);
extern void trap_resume(uintptr_t frame) __attribute__((noreturn));

static tcb_t g_tasks[RGOS_MAX_TASKS];
static uint64_t g_stacks[RGOS_MAX_TASKS][STACK_WORDS] __attribute__((aligned(16)));
static unsigned g_ntasks;
static unsigned g_cur;               /* index of the running task */
static int g_started;
static volatile uint64_t g_ticks;
static uint64_t g_switches;

uint64_t irq_save(void) {
  uint64_t s;
  __asm__ volatile("csrrci %0, mstatus, 8" : "=r"(s) : : "memory");
  return s;
}

void irq_restore(uint64_t saved) {
  if (saved & MSTATUS_MIE) __asm__ volatile("csrsi mstatus, 8" : : : "memory");
}

tcb_t *sched_current(void) { return &g_tasks[g_cur]; }
tcb_t *os_task(unsigned i) { return i < g_ntasks ? &g_tasks[i] : 0; }
uint64_t os_ticks(void) { return g_ticks; }
uint64_t os_switches(void) { return g_switches; }

void os_panic(const char *what, const char *who, uint64_t value) {
  __asm__ volatile("csrci mstatus, 8");
  uart_puts("\nrgOS PANIC ");
  uart_puts(what);
  uart_puts(": ");
  uart_puts(who ? who : "?");
  uart_puts(" ");
  uart_put_hex(value);
  uart_puts("\n");
  for (;;) __asm__ volatile("wfi");
}

int task_create(const char *name, task_fn fn, void *arg, unsigned prio) {
  if (g_started || g_ntasks >= RGOS_MAX_TASKS) return -1;
  unsigned i = g_ntasks++;
  uint64_t *st = g_stacks[i];
  for (unsigned w = 0; w < STACK_WORDS; ++w) st[w] = w < RGOS_CANARY_WORDS ? RGOS_CANARY : PAINT;
  uint64_t *frame = st + STACK_WORDS - FRAME_WORDS;
  for (unsigned w = 0; w < FRAME_WORDS; ++w) frame[w] = 0;
  frame[F_RA] = (uint64_t)(uintptr_t)task_exit;      /* returning from fn ends the task */
  frame[F_A0] = (uint64_t)(uintptr_t)arg;
  frame[F_MEPC] = (uint64_t)(uintptr_t)fn;
  frame[F_MSTATUS] = MSTATUS_INIT;
  tcb_t *t = &g_tasks[i];
  t->sp = (uintptr_t)frame;
  t->name = name;
  t->prio = prio;
  t->base_prio = prio;
  t->held = 0;
  t->waiting_mutex = 0;
  t->wait_obj = 0;
  t->has_deadline = 0;
  t->stack_lo = st;
  t->state = TASK_READY;
  return (int)i;
}

static void check_stack(const tcb_t *t) {
  if (t->state == TASK_UNUSED) return;
  for (unsigned w = 0; w < RGOS_CANARY_WORDS; ++w)
    if (t->stack_lo[w] != RGOS_CANARY) os_panic("stack canary", t->name, w);
}

/* Highest-priority ready task; among equals, the first one after the current task,
 * so tasks of one priority take turns (the current one is considered last). */
static void schedule(void) {
  unsigned best = g_cur;
  int found = 0;
  for (unsigned k = 1; k <= g_ntasks; ++k) {
    unsigned i = (g_cur + k) % g_ntasks;
    if (g_tasks[i].state != TASK_READY) continue;
    if (!found || g_tasks[i].prio > g_tasks[best].prio) { best = i; found = 1; }
  }
  if (!found) os_panic("scheduler", "no ready task", g_ticks);   /* idle is always ready */
  if (best != g_cur) { g_switches++; g_tasks[best].switches_in++; }
  g_cur = best;
}

static void on_tick(void) {
  timer_rearm();
  uint64_t now = ++g_ticks;
  for (unsigned i = 0; i < g_ntasks; ++i) {
    tcb_t *t = &g_tasks[i];
    check_stack(t);
    if (t->state == TASK_BLOCKED && t->has_deadline && now >= t->wake_tick) {
      t->state = TASK_READY;   /* wait_obj stays set: the waker sees it timed out */
      t->has_deadline = 0;
    }
  }
}

uintptr_t trap_handler(uint64_t *frame, uint64_t mcause);
uintptr_t trap_handler(uint64_t *frame, uint64_t mcause) {
  tcb_t *cur = &g_tasks[g_cur];
  cur->sp = (uintptr_t)frame;
  if ((uintptr_t)frame < (uintptr_t)(cur->stack_lo + RGOS_CANARY_WORDS))
    os_panic("stack overflow", cur->name, (uintptr_t)frame);
  check_stack(cur);
  if (mcause & MCAUSE_INT) {
    if ((mcause & 0xFFu) != IRQ_M_TIMER) os_panic("unexpected interrupt", cur->name, mcause);
    on_tick();
  } else if (mcause == EXC_ECALL_M) {
    frame[F_MEPC] += 4;          /* resume after the ecall */
  } else {
    uint64_t tval;
    __asm__ volatile("csrr %0, mtval" : "=r"(tval));
    uart_puts("\nrgOS fault: mcause ");
    uart_put_hex(mcause);
    uart_puts(" mepc ");
    uart_put_hex(frame[F_MEPC]);
    uart_puts(" mtval ");
    uart_put_hex(tval);
    os_panic("fault", cur->name, mcause);
  }
  schedule();
  return g_tasks[g_cur].sp;
}

void task_yield(void) { __asm__ volatile("ecall" : : : "memory"); }

int sched_block(const void *obj, int has_deadline, uint64_t deadline) {
  tcb_t *me = &g_tasks[g_cur];
  me->wait_obj = obj;
  me->has_deadline = has_deadline;
  me->wake_tick = deadline;
  me->state = TASK_BLOCKED;
  task_yield();                  /* comes back READY, interrupts still off */
  int timed_out = me->wait_obj != 0;   /* a waker clears wait_obj; a timeout does not */
  me->wait_obj = 0;
  me->has_deadline = 0;
  return obj ? timed_out : 1;
}

int sched_wake_all(const void *obj) {
  int top = -1;
  for (unsigned i = 0; i < g_ntasks; ++i) {
    tcb_t *t = &g_tasks[i];
    if (t->state == TASK_BLOCKED && t->wait_obj == obj) {
      t->wait_obj = 0;
      t->has_deadline = 0;
      t->state = TASK_READY;
      if ((int)t->prio > top) top = (int)t->prio;
    }
  }
  return top;
}

tcb_t *sched_wake_one(const void *obj) {
  tcb_t *best = 0;
  for (unsigned i = 0; i < g_ntasks; ++i) {
    tcb_t *t = &g_tasks[i];
    if (t->state == TASK_BLOCKED && t->wait_obj == obj && (!best || t->prio > best->prio)) best = t;
  }
  if (best) { best->wait_obj = 0; best->has_deadline = 0; best->state = TASK_READY; }
  return best;
}

void task_sleep_until(uint64_t tick) {
  uint64_t s = irq_save();
  if (tick > g_ticks) sched_block(0, 1, tick);
  irq_restore(s);
}

void task_sleep(uint32_t ticks) {
  if (ticks == 0) { task_yield(); return; }
  task_sleep_until(os_ticks() + ticks);
}

void task_exit(void) {
  irq_save();
  g_tasks[g_cur].state = TASK_DEAD;
  task_yield();
  for (;;) {}                    /* never scheduled again */
}

long os_stack_used(unsigned i, const char **name) {
  if (i >= g_ntasks) return -1;
  const uint64_t *st = g_tasks[i].stack_lo;
  unsigned w = RGOS_CANARY_WORDS;
  while (w < STACK_WORDS && st[w] == PAINT) ++w;
  if (name) *name = g_tasks[i].name;
  return (long)((STACK_WORDS - w) * 8u);
}

void os_start(void) {
  if (g_ntasks == 0) os_panic("os_start", "no tasks", 0);
  g_started = 1;
  __asm__ volatile("csrw mtvec, %0" : : "r"((uintptr_t)trap_entry));
  timer_init();
  g_cur = 0;
  g_tasks[0].switches_in = 1;
  trap_resume(g_tasks[0].sp);
}
