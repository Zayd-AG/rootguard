/* rgOS: a small preemptive priority kernel for the RootGuard stage 2 (M-mode, one hart).
 *
 * Tasks are created before os_start() into a fixed table with stacks allocated at
 * compile time; there is no heap. Every context switch goes through the trap path in
 * os/trap.S: a timer interrupt (preemption, 10 ms tick) or an `ecall` (task_yield and
 * every blocking call). Higher prio numbers run first; equal priorities round-robin. */
#ifndef RGOS_KERNEL_H
#define RGOS_KERNEL_H

#include <stddef.h>
#include <stdint.h>

#define RGOS_TICK_HZ       100u
#define RGOS_MAX_TASKS     8u
#define RGOS_STACK_BYTES   4096u
#define RGOS_CANARY_WORDS  8u                       /* guard at the low end of each stack */
#define RGOS_CANARY        0xC0DEFEEDC0DEFEEDull
#define RGOS_FOREVER       UINT32_MAX

typedef void (*task_fn)(void *arg);

typedef enum { TASK_UNUSED = 0, TASK_READY, TASK_BLOCKED, TASK_DEAD } task_state;

typedef struct tcb {
  uintptr_t sp;                 /* saved trap frame while not running */
  const char *name;
  unsigned prio;
  volatile task_state state;
  const void *wait_obj;         /* what a BLOCKED task waits on (NULL: sleep only) */
  int has_deadline;
  uint64_t wake_tick;
  uint64_t *stack_lo;           /* lowest word; RGOS_CANARY_WORDS of canary sit here */
  uint64_t switches_in;
} tcb_t;

/* ---- tasks */
int task_create(const char *name, task_fn fn, void *arg, unsigned prio);   /* index or -1 */
void task_yield(void);
void task_sleep(uint32_t ticks);
void task_sleep_until(uint64_t tick);
void task_exit(void) __attribute__((noreturn));
uint64_t os_ticks(void);
uint64_t os_switches(void);
void os_start(void) __attribute__((noreturn));
void os_panic(const char *what, const char *who, uint64_t value) __attribute__((noreturn));

/* Stack use of task i in bytes (deepest point reached, from the painted stack), or -1. */
long os_stack_used(unsigned i, const char **name);

/* ---- mutex: ownership is handed directly to the highest-priority waiter on unlock. */
typedef struct { tcb_t *owner; } mutex_t;
#define MUTEX_INIT { 0 }
void mutex_lock(mutex_t *m);
void mutex_unlock(mutex_t *m);

/* ---- message queue of 32-bit words, blocking with a timeout in ticks
 * (0 = don't block, RGOS_FOREVER = no timeout). Return 0, or -1 on timeout. */
typedef struct {
  uint32_t *buf;
  uint32_t cap, head, count;
  uint32_t blocked_sends, blocked_recvs;   /* statistics */
} queue_t;
#define QUEUE_INIT(storage) { (storage), sizeof(storage) / sizeof((storage)[0]), 0, 0, 0, 0 }
int queue_send(queue_t *q, uint32_t v, uint32_t timeout);
int queue_recv(queue_t *q, uint32_t *v, uint32_t timeout);

/* ---- kernel internals shared by sched.c, sync.c, timer.c */
uint64_t irq_save(void);
void irq_restore(uint64_t saved);
tcb_t *sched_current(void);
/* With interrupts off: block the current task on obj (optionally until deadline), switch
 * away, and return once woken. Returns 1 if it woke because the deadline passed. */
int sched_block(const void *obj, int has_deadline, uint64_t deadline);
/* With interrupts off: make every task blocked on obj ready; returns the highest
 * priority woken, or -1. */
int sched_wake_all(const void *obj);
/* With interrupts off: make the highest-priority task blocked on obj ready; or NULL. */
tcb_t *sched_wake_one(const void *obj);
void timer_init(void);
void timer_rearm(void);

#endif
