/* rgOS mutex (with priority inheritance) and message queue, built on sched_block /
 * sched_wake_*. Everything here runs with interrupts off, so the scheduler state it
 * changes can't move underneath it. */
#include "kernel.h"

/* Highest priority among tasks blocked on mutex m, or 0. */
static unsigned top_waiter_prio(const mutex_t *m);

#ifndef RGOS_NO_PI
/* A task's effective priority: its own, or the highest of the tasks waiting on any mutex
 * it holds. */
static void recompute_prio(tcb_t *t) {
  unsigned p = t->base_prio;
  for (const mutex_t *m = t->held; m; m = m->next_held) {
    unsigned w = top_waiter_prio(m);
    if (w > p) p = w;
  }
  t->prio = p;
}

/* `me` is about to wait on m: lend its priority to the owner, and on along the chain if
 * that owner is itself waiting on another mutex. Stops once an owner already runs at
 * least that high. The chain is bounded by the number of tasks (no deadlock cycles in
 * this demo; a cycle would also stop, since every owner on it reaches me->prio). */
static void boost_chain(mutex_t *m, unsigned prio) {
  for (unsigned hops = 0; m && m->owner && hops < RGOS_MAX_TASKS; ++hops) {
    tcb_t *o = m->owner;
    if (o->prio >= prio) break;
    o->prio = prio;
    m = o->waiting_mutex;
  }
}
#else
static void recompute_prio(tcb_t *t) { (void)top_waiter_prio; t->prio = t->base_prio; }
static void boost_chain(mutex_t *m, unsigned prio) { (void)m; (void)prio; }
#endif

static unsigned top_waiter_prio(const mutex_t *m) {
  unsigned p = 0;
  for (unsigned i = 0; i < RGOS_MAX_TASKS; ++i) {
    const tcb_t *t = os_task(i);
    if (t && t->state == TASK_BLOCKED && t->waiting_mutex == m && t->prio > p) p = t->prio;
  }
  return p;
}

static void held_add(tcb_t *t, mutex_t *m) {
  m->next_held = t->held;
  t->held = m;
}

static void held_remove(tcb_t *t, mutex_t *m) {
  for (mutex_t **pp = &t->held; *pp; pp = &(*pp)->next_held)
    if (*pp == m) { *pp = m->next_held; m->next_held = 0; return; }
}

void mutex_lock(mutex_t *m) {
  uint64_t s = irq_save();
  tcb_t *me = sched_current();
  if (m->owner == me) os_panic("mutex", "recursive lock", (uintptr_t)m);
  if (!m->owner) {
    m->owner = me;
    held_add(me, m);
  } else {
    me->waiting_mutex = m;
    boost_chain(m, me->prio);
    while (m->owner != me) sched_block(m, 0, 0);   /* unlock hands ownership over */
    me->waiting_mutex = 0;
  }
  irq_restore(s);
}

void mutex_unlock(mutex_t *m) {
  uint64_t s = irq_save();
  tcb_t *me = sched_current();
  if (m->owner != me) os_panic("mutex", "unlock by non-owner", (uintptr_t)m);
  held_remove(me, m);
  tcb_t *next = sched_wake_one(m);   /* highest-priority waiter; clears its wait_obj */
  m->owner = next;
  if (next) {
    next->waiting_mutex = 0;
    held_add(next, m);
    recompute_prio(next);            /* inherits from whoever still waits on m */
  }
  recompute_prio(me);                /* drop back, unless other held mutexes have waiters */
  irq_restore(s);
  if (next && next->prio > me->prio) task_yield();
}

/* Shared wait loop: wait until ready() or the deadline. Every change to the queue wakes
 * all its waiters, and each re-checks its own condition. */
static int wait_for(queue_t *q, int sending, uint32_t timeout) {
  uint64_t deadline = os_ticks() + timeout;
  for (;;) {
    int ok = sending ? q->count < q->cap : q->count > 0;
    if (ok) return 0;
    if (timeout == 0) return -1;
    if (sending) q->blocked_sends++; else q->blocked_recvs++;
    int timed_out = sched_block(q, timeout != RGOS_FOREVER, deadline);
    if (timed_out && !(sending ? q->count < q->cap : q->count > 0)) return -1;
  }
}

static void after_change(queue_t *q, uint64_t s) {
  int top = sched_wake_all(q);
  irq_restore(s);
  if (top > (int)sched_current()->prio) task_yield();
}

int queue_send(queue_t *q, uint32_t v, uint32_t timeout) {
  uint64_t s = irq_save();
  if (wait_for(q, 1, timeout)) { irq_restore(s); return -1; }
  q->buf[(q->head + q->count) % q->cap] = v;
  q->count++;
  after_change(q, s);
  return 0;
}

int queue_recv(queue_t *q, uint32_t *v, uint32_t timeout) {
  uint64_t s = irq_save();
  if (wait_for(q, 0, timeout)) { irq_restore(s); return -1; }
  *v = q->buf[q->head];
  q->head = (q->head + 1) % q->cap;
  q->count--;
  after_change(q, s);
  return 0;
}
