/* rgOS trap path: the only place a task's registers are saved or restored.
 *
 * On any trap (timer interrupt, ecall, fault) the interrupted task's x1, x3..x31, mepc
 * and mstatus are pushed as a 272-byte frame on its own stack. The C handler runs on
 * the kernel stack, may pick another task, and returns the frame to resume. No nested
 * traps: the hart clears mstatus.MIE on entry, and the handler never sets it. */
#define FRAME      272
#define F_MEPC     (31 * 8)
#define F_MSTATUS  (32 * 8)

    .section .text
    .globl  trap_entry
    .globl  trap_resume
    .align  4                    /* mtvec direct mode needs 4-byte alignment */
trap_entry:
    addi    sp, sp, -FRAME
    .irp n, 1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    sd      x\n, ((\n - 1) * 8)(sp)
    .endr
    csrr    t0, mepc
    sd      t0, F_MEPC(sp)
    csrr    t0, mstatus
    sd      t0, F_MSTATUS(sp)
    mv      a0, sp               /* frame */
    csrr    a1, mcause
    la      sp, __kstack_top
    call    trap_handler         /* returns the frame to resume in a0 */

trap_resume:                     /* also the first switch into a task (os_start) */
    mv      sp, a0
    ld      t0, F_MEPC(sp)
    csrw    mepc, t0
    ld      t0, F_MSTATUS(sp)
    csrw    mstatus, t0
    .irp n, 1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    ld      x\n, ((\n - 1) * 8)(sp)
    .endr
    addi    sp, sp, FRAME
    mret
