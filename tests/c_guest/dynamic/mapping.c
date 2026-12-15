#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void)
{
    const size_t page = 4096;
    unsigned char *area = mmap(0, 3 * page, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (area == MAP_FAILED) return 1;
    area[0] = 17;
    area[2 * page] = 23;
    if (mprotect(area + page, page, PROT_READ)) return 2;

    int fd = open("mapping.bin", O_RDONLY);
    struct stat stat;
    if (fd < 0 || fstat(fd, &stat) || stat.st_size != 4096 + 17) return 3;
    void *mapped = mmap(area + page, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd, page);
    if (mapped != area + page || close(fd)) return 4;
    for (size_t i = 0; i < page; ++i)
        if (area[page + i] != (i < 17 ? 42 : 0)) return 5;

    area[page] = 81;
    fd = open("mapping.bin", O_RDONLY);
    unsigned char saved = 0;
    if (fd < 0 || lseek(fd, page, SEEK_SET) != page || read(fd, &saved, 1) != 1 ||
        saved != 42 || close(fd)) return 6;
    if (munmap(area + page, page) || area[0] != 17 || area[2 * page] != 23 ||
        munmap(area, page) || munmap(area + 2 * page, page)) return 7;
    puts("dynamic mapping: ok");
    return 0;
}
