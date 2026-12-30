/* rgOS entry. The ROM jumps here in M-mode with interrupts off and
 * a0 = pointer to the 32-byte boot measurement (in the ROM's RAM). */
    .section .text.start, "ax"
    .globl _start
_start:
    la      sp, __kstack_top
    la      t0, __bss_start
    la      t1, __bss_end
1:  bgeu    t0, t1, 2f
    sd      zero, 0(t0)
    addi    t0, t0, 8
    j       1b
2:  call    os_main              /* a0 is still the ROM's argument; does not return */
3:  wfi
    j       3b
