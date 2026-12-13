#define _GNU_SOURCE
#include <sys/mman.h>

int main(void)
{
    const unsigned page = 4096;
    unsigned char *mapping = mmap(0, 3 * page, PROT_READ | PROT_WRITE,
                                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED)
        return 1;
    mapping[0] = 0x17;
    mapping[page - 1] = 0x53;
    mapping[2 * page] = 0x42;
    if (mremap(mapping, 3 * page, 0, 0) != MAP_FAILED || mapping[2 * page] != 0x42)
        return 2;
    if (mremap(mapping, 3 * page, page, 0) != mapping)
        return 3;
    if (mremap(mapping, page, 3 * page, 0) != mapping)
        return 4;
    if (mapping[0] != 0x17 || mapping[page - 1] != 0x53 || mapping[2 * page] != 0)
        return 5;
    return munmap(mapping, 3 * page) != 0;
}
