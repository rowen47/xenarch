#include <stdlib.h>
#include <unistd.h>

/* The demonstration uses the integer ABI without formatted libc diagnostics. */
char *argv0;

void weprintf(const char *format, ...)
{
    (void)format;
    static const char message[] = "cat: operation failed\n";
    (void)write(2, message, sizeof(message) - 1);
}

void eprintf(const char *format, ...)
{
    weprintf(format);
    exit(1);
}
