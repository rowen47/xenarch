#include <stdint.h>
#include <unistd.h>

static _Thread_local volatile uint64_t initialized = 0x1122334455667788ULL;
static _Thread_local volatile uint64_t zeroed[96] __attribute__((aligned(64)));

int main(void)
{
    static const char message[] = "static TLS ok\n";
    if (initialized != 0x1122334455667788ULL || ((uintptr_t)zeroed & 63) != 0)
        return 1;
    for (unsigned i = 0; i < 96; ++i) {
        if (zeroed[i] != 0)
            return 2;
        zeroed[i] = i + 1;
    }
    initialized ^= zeroed[95];
    if (initialized != 0x11223344556677e8ULL)
        return 3;
    return write(1, message, sizeof(message) - 1) != sizeof(message) - 1;
}
