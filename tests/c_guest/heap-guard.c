#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(void)
{
    const unsigned page = 4096;
    const uintptr_t heap = (uintptr_t)syscall(SYS_brk, 0);
    if (!heap || heap % page || (uintptr_t)syscall(SYS_brk, heap + 2 * page) != heap + 2 * page)
        return 1;
    if ((uintptr_t)mmap((void *)heap, page, PROT_NONE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != heap)
        return 2;
    *(volatile unsigned char *)(heap + page) = 1;
    if (*(volatile unsigned char *)(heap + page) != 1) return 3;
    if (write(1, "guard installed\n", 16) != 16) return 4;
    *(volatile unsigned char *)heap = 2;
    return 5;
}
