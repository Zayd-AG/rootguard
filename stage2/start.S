/* Test stage 2 entry. The ROM jumps here with a0 = measurement pointer (0 in R1). */
    .section .text.start, "ax"
    .globl _start
_start:
    la      sp, __stack_top
    la      t0, __bss_start
    la      t1, __bss_end
1:  bgeu    t0, t1, 2f
    sd      zero, 0(t0)
    addi    t0, t0, 8
    j       1b
2:  call    stage2_main          /* a0 is still the ROM's argument */
3:  wfi
    j       3b
