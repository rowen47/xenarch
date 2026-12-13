#include <stdint.h>
#include <string.h>
#include <unistd.h>

_Alignas(4096) static unsigned char source[8192], destination[8192];

int main(void)
{
    static const unsigned lengths[] = {
        0, 1, 2, 3, 4, 7, 8, 15, 16, 17, 31, 32, 33, 64, 65,
        95, 96, 97, 127, 128, 129, 159, 160, 161, 257, 1024,
    };
    for (unsigned i = 0; i < sizeof(source); ++i)
        source[i] = (unsigned char)((i * 29U) ^ (i >> 4));
    for (unsigned offset = 0; offset < 16; ++offset) {
        unsigned char *out = destination + 4096 - 16 + offset;
        const unsigned char *in = source + 4096 - 8 + ((offset * 3) & 15);
        for (unsigned n = 0; n < sizeof(lengths) / sizeof(lengths[0]); ++n) {
            const unsigned length = lengths[n];
            const unsigned char fill = (n & 1) ? 0 : 0xa7;
            out[-1] = out[length] = 0x5a;
            if (memset(out, fill, length) != out) return 1;
            for (unsigned i = 0; i < length; ++i)
                if (out[i] != fill) return 2;
            if (out[-1] != 0x5a || out[length] != 0x5a) return 3;
            if (memcpy(out, in, length) != out) return 4;
            for (unsigned i = 0; i < length; ++i)
                if (out[i] != in[i]) return 5;
            if (out[-1] != 0x5a || out[length] != 0x5a) return 6;
        }
    }
    static const char witness[] = "stock memcpy and memset ok\n";
    return write(1, witness, sizeof(witness) - 1) != sizeof(witness) - 1;
}
