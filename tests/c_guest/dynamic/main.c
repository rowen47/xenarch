#include <stdio.h>

extern int dynamic_value(void);
extern int dynamic_global;

int main(void)
{
    int (*volatile call)(void) = dynamic_value;
    printf("main: %d %d %d\n", dynamic_global, call(), 42);
    return 0;
}
