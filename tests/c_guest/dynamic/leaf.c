#include <stdio.h>

static _Thread_local int value = 7;

__attribute__((constructor)) static void initialize(void)
{
    puts("leaf init");
    value += 2;
}

int leaf_value(void)
{
    return value;
}
