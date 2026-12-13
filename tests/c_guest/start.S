    .section .text.start,"ax",@progbits
    .globl _start
_start:
    call guest_main
    li a7, 93
    ecall
    ebreak

    .section .note.GNU-stack,"",@progbits
