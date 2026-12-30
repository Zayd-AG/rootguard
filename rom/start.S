/* RootGuard ROM reset vector (M-mode, RV64), executing in place from flash.
 *
 * Entered from QEMU's reset stub with a0 = mhartid, a1 = device-tree pointer.
 * Only hart 0 boots; any other hart parks in wfi with interrupts off.
 */
    .section .text.start, "ax"
    .globl _start
_start:
    /* No interrupts during boot: clear mstatus.MIE and every mie enable bit. */
    csrw    mie, zero
    csrci   mstatus, 0x8

    /* Any trap during boot is fatal: point mtvec (direct mode) at the handler. */
    la      t0, rom_trap_entry
    csrw    mtvec, t0

    /* Park every hart except 0. */
    csrr    t0, mhartid
    bnez    t0, park

    /* gp-relative addressing is not used (no __global_pointer$); set the stack. */
    la      sp, __stack_top

    /* Copy .data from flash to RAM (8-byte aligned at both ends, see rom.ld). */
    la      t0, __data_start
    la      t1, __data_end
    la      t2, __data_load
5:  bgeu    t0, t1, 6f
    ld      t3, 0(t2)
    sd      t3, 0(t0)
    addi    t0, t0, 8
    addi    t2, t2, 8
    j       5b
6:
    /* .data includes .ramfunc code (the fuse writer): make the copy fetchable. */
    fence.i
    /* Zero .bss (8-byte aligned at both ends, see rom.ld). */
    la      t0, __bss_start
    la      t1, __bss_end
1:  bgeu    t0, t1, 2f
    sd      zero, 0(t0)
    addi    t0, t0, 8
    j       1b
2:
    /* rom_main(hartid, dtb) never returns; halt if it ever does. */
    call    rom_main
park:
    wfi
    j       park

/* Trap entry: everything a ROM might hit here (illegal instruction, access fault,
 * misaligned access) is a bug or an attack, so report and halt. Runs on the boot
 * stack; mtvec must be 4-byte aligned. */
    .align  2
    .globl  rom_trap_entry
rom_trap_entry:
    la      sp, __stack_top
    csrr    a0, mcause
    csrr    a1, mepc
    csrr    a2, mtval
    call    rom_trap
3:  wfi
    j       3b
