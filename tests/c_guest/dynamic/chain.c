#include <stdio.h>

extern int leaf_value(void);
int dynamic_global = 5;

__attribute__((constructor)) static void initialize(void)
{
    puts("chain init");
    dynamic_global += 3;
}

__attribute__((destructor)) static void finish(void)
{
    puts("chain fini");
}

int dynamic_value(void)
{
    return dynamic_global + leaf_value();
}
