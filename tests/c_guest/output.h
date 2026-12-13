#pragma once

static long write_stdout(const char* buffer, unsigned long size) {
#if defined(__aarch64__)
    register long result __asm__("x0") = 1;
    register const char* addr __asm__("x1") = buffer;
    register unsigned long count __asm__("x2") = size;
    register long number __asm__("x8") = 64;
    __asm__ volatile("svc #0" : "+r"(result) : "r"(addr), "r"(count), "r"(number) : "memory");
#else
    register long result __asm__("a0") = 1;
    register const char* addr __asm__("a1") = buffer;
    register unsigned long count __asm__("a2") = size;
    register long number __asm__("a7") = 64;
    __asm__ volatile("ecall" : "+r"(result) : "r"(addr), "r"(count), "r"(number) : "memory");
#endif
    return result;
}

static int emit_digest(unsigned long digest) {
    static const char digits[] = "0123456789abcdef";
    char output[17];
    for (unsigned i = 0; i < 16; ++i) {
        output[i] = digits[(digest >> ((15 - i) * 4)) & 15];
    }
    output[16] = '\n';
    return write_stdout(output, sizeof(output)) == (long)sizeof(output) ? 0 : 1;
}
