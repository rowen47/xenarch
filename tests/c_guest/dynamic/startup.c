#include <stdio.h>
#include <sys/auxv.h>

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    if (!getauxval(AT_BASE) || !getauxval(AT_ENTRY) || !getauxval(AT_PHDR) ||
        getauxval(AT_PHENT) != 56 || !getauxval(AT_PHNUM)) return 2;
    printf("dynamic startup: %s\n", argv[1]);
    return 0;
}
