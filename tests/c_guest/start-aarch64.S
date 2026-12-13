    .section .text.start,"ax",%progbits
    .globl _start
_start:
    bl guest_main
    mov x8, #93
    svc #0
    brk #0

    .section .note.GNU-stack,"",%progbits
