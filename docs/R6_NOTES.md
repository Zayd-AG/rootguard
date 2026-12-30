# R6 — rgOS, the stage 2

rgOS is the stage 2 that the ROM verifies, measures and jumps to. It is a small preemptive priority kernel: M-mode, one hart, no heap. All of it is about 5 KB of code, and it is the signed payload in `build/image.flash`.

| file | what it does |
|---|---|
| `os/entry.S` | entry point: kernel stack, zero `.bss`, `os_main(a0 = measurement pointer)` |
| `os/trap.S` | the only code that saves or restores task registers: a 272-byte frame (x1, x3..x31, mepc, mstatus) on the interrupted task's stack, then the C handler on the kernel stack |
| `os/sched.c` | task table, trap dispatch, 10 ms tick, priority scheduler with round-robin, sleep, stack guards, panic |
| `os/timer.c` | CLINT `mtimecmp` on a fixed 10 ms grid; if the hart falls behind it skips ahead rather than firing back-to-back |
| `os/sync.c` | mutex (direct handoff to the highest-priority waiter) and message queue (blocking, with timeouts) |
| `os/app.c` | the demo tasks |
| `link/os.ld` | linked at `0x80200000`, the start of the ROM's load window; stacks and `.bss` are NOLOAD, so they aren't in the payload |

## Design

- **One switch path.** Every context switch is a trap. Preemption is the timer interrupt. `task_yield` is an `ecall`, and so is every blocking call (sleep, mutex, queue): it marks the task blocked with interrupts off, then `ecall`s. The trap path has no special cases, and a task resumes with its own saved `mstatus`. A task that blocked with interrupts off comes back with them off, and restores them itself.
- **Scheduling.** The highest priority among ready tasks runs. Among equals, the scan starts after the current task, so equal-priority tasks take turns each tick. `idle` (priority 0, `wfi`) is always ready.
- **Blocking.** A blocked task records what it waits on (`wait_obj`) and an optional deadline. Wakers clear `wait_obj`; the tick handler only clears the deadline. A task that wakes with `wait_obj` still set therefore knows it timed out. A queue change wakes all of that queue's waiters, and each rechecks its own condition. A mutex unlock hands ownership straight to the highest-priority waiter, so a waiter can't be starved by the unlocker re-locking.
- **Stack guards.** Each task's 4 KiB stack has 8 canary words at its low end; the rest is painted with a known pattern at creation. The kernel checks the current task's canary on every trap, and every task's canary on every tick. It also checks that a saved frame doesn't sit below the guard. Any trip prints `rgOS PANIC stack canary: <task>` and halts. The paint gives each task's deepest stack use, which the monitor reports.
- **Handoff from the ROM.** `a0` points at the 32-byte measurement in the ROM's RAM. `os_main` copies it out before creating any task, and `attest` prints it.

## The demo

| prio | task | what it shows |
|---|---|---|
| 4 | `attest` | prints the boot measurement from the ROM, then returns (task exit) |
| 3 | `producer` | sends 1, 2, 3, ... every 0.5 s; every 10th send is a burst of 6 into a 4-slot queue, so it blocks on a full queue |
| 2 | `consumer` | receives with a 2 s timeout and flags any gap or reordering |
| 2 | `monitor` | every 10 s: ticks, context switches, queue blocking counts, each task's stack use |
| 1 | `heartbeat` | prints every 1 s, on a fixed grid (`task_sleep_until`) |
| 1 | `spinner` | an infinite loop that never yields. `heartbeat` has the same priority, so it only runs because of preemption |
| 0 | `idle` | `wfi` |

All output goes through one mutex, so lines never mix.

## Tests

- **`make check`** runs the 36 ROM boot tests, plus 2 new ones. The overflow build adds an `overflow` task that recurses into its own stack's guard words. Each boot must end in `rgOS PANIC stack canary: overflow`, before the heartbeat's third beat. In practice it panics about 10 ms after the recursion starts, at the next tick. The reported first damaged word is word 6 of 8, so the neighbouring stack is untouched. `make check` then runs an 8-second demo check.
- **`make demo-test`** (60 s by default) boots the real signed image and checks the UART log with `tests/check_demo.py`:
  - the ROM accepted the image, and there was no panic or fault;
  - `attest` printed the same measurement the host computed when signing;
  - the heartbeat was numbered 1..N on a fixed 1 s grid with no drift, while the spinner's count kept rising (preemption at equal priority);
  - every value sent was received once, in order, and printed after its send line, with no timeouts;
  - the queue's full and empty blocking paths were both taken, and every canary was intact with every stack clear of its guard.

## Results (60 s run)

`make demo-test`: **16 / 16 checks passed**, no panic.
- 58 heartbeats; boot (ROM signature check plus QEMU start) takes the first ~1.5 s. Final run, with priority inheritance: lateness at most 12 ticks, median 2, and the same median over the first and last 10 beats (no drift). The first run, before inheritance, had at most 11 ticks.
- 228 values sent (227 in the first run) and all received in order, with no timeouts. The producer blocked on a full queue 38 times, and the consumer on an empty one 100 times (counts at the 50 s report).
- 535 context switches in 50 s (527 in the first run).
- Deepest stack use of any task: 448 of 4,032 usable bytes (producer, first run). The others were 272–416.

## What I found

- **The heartbeat is late on burst seconds, and that is correct.** The first version of the timing check demanded every beat within 2 ticks of its grid point, and it failed. In each producer burst, the producer and consumer (both higher priority) print about 12 lines. QEMU's UART output runs at roughly 4,000 characters per second here (measured from burst timestamps), so a burst takes 9–13 ticks, and the heartbeat waits. Higher-priority work delaying lower-priority work is what priority scheduling means. A later run showed that even an ordinary second costs the heartbeat about 2 ticks when it shares a tick with a producer/consumer pair. How often that happens depends on when each task first ran. So the check now asks only that lateness stays at most 15 ticks and doesn't grow over the run (the median of the last 10 beats is within 1 tick of the first 10). Never early holds by construction.
- **Priority inversion: fixed with priority inheritance** (see below).
- **The canary is a software check.** It catches a stack that grows into its guard. It can't stop a write that jumps past the guard into another task's stack. That needs PMP (another stretch goal), with tasks in U-mode.

## Priority inheritance (R6 stretch)

**The problem.** A low-priority task holds a lock that a high-priority task needs. A medium-priority task that never touches the lock is ready to run. It outranks the low task, so the low task can't finish its critical section, and the high task waits for the medium task's work too, however long that is.

**The fix (`os/sync.c`).**
- Each task has a base priority and an effective priority, and keeps a list of the mutexes it holds.
- When a task blocks on a mutex, it raises the owner's effective priority to its own. If that owner is itself waiting on another mutex, the boost carries on to that mutex's owner, and so on down the chain, stopping at an owner that already runs high enough.
- On unlock, ownership goes to the highest-priority waiter. That waiter inherits from anyone still waiting on the mutex. The unlocker's priority is recomputed from the mutexes it still holds, so it drops back to its base unless another of its locks has waiters.
- Mutex waits have no timeout, so no boost ever needs undoing when a waiter gives up.
- `-DRGOS_NO_PI` turns all of this off, for the comparison below.

**The test.** `make check` boots two builds of the same scenario (`-DRGOS_DEMO_INVERSION`, `os/app.c`):
- `pi_low` (prio 1) takes the lock and needs 5 ticks of its own CPU time to finish with it.
- One tick later, `pi_high` (prio 6) asks for the lock, and `pi_mid` (prio 5) starts 100 ticks of CPU-bound work.

| build | `pi_high` waited | `pi_low`'s highest priority |
|---|---|---|
| with inheritance | **4 ticks** (40 ms) | 6, then back to 1 |
| without (`RGOS_NO_PI`) | **104 ticks** (1.04 s), all of `pi_mid`'s work | 1 |

Both cases are boot tests, so a regression in either direction fails `make check`.

**Limit.** The boost chain follows the owner of the mutex each blocked owner waits for. A deadlock cycle is not detected: the walk stops because every owner on the cycle already has the boosted priority, but the tasks stay deadlocked.
