    .option norvc
    .option norelax

    .globl _start
    .section .text
_start:
    la t0, scratch
    ld t1, 0(t0)
    bne t1, zero, failure
    li t1, 23
    sd t1, 0(t0)
    sd t1, -8(sp)
    ld t1, -8(sp)

    li a0, 1
    la a1, message
    la a2, message_end
    sub a2, a2, a1
    li a7, 64
    ecall
    bne a0, a2, failure

    ld a0, 0(t0)
    bne t1, a0, failure
    li a7, 93
    ecall

failure:
    li a0, 1
    li a7, 93
    ecall

    .section .rodata
message:
    .ascii "assembled RV64I\n"
message_end:

    .section .bss
    .balign 8
scratch:
    .zero 8

    .section .note.GNU-stack,"",@progbits
