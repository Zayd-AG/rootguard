/* rgOS mutex and message queue, built on sched_block / sched_wake_*. */
#include "kernel.h"

void mutex_lock(mutex_t *m) {
  uint64_t s = irq_save();
  tcb_t *me = sched_current();
  if (m->owner == me) os_panic("mutex", "recursive lock", (uintptr_t)m);
  if (!m->owner) m->owner = me;
  else
    while (m->owner != me) sched_block(m, 0, 0);   /* unlock hands ownership over */
  irq_restore(s);
}

void mutex_unlock(mutex_t *m) {
  uint64_t s = irq_save();
  tcb_t *me = sched_current();
  if (m->owner != me) os_panic("mutex", "unlock by non-owner", (uintptr_t)m);
  tcb_t *next = sched_wake_one(m);
  m->owner = next;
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
