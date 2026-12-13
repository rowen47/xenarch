#include "output.h"

enum { size = 16, samples = 256 };
static unsigned values[samples];
static unsigned left[size][size], right[size][size], product[size][size];

static void sort(void) {
    for (unsigned i = 1; i < samples; ++i) {
        const unsigned key = values[i];
        unsigned hole = i;
        while (hole != 0 && values[hole - 1] > key) {
            values[hole] = values[hole - 1];
            --hole;
        }
        values[hole] = key;
    }
}

static void matrix(void) {
    for (unsigned i = 0; i < size; ++i) {
        for (unsigned j = 0; j < size; ++j) {
            unsigned total = 0;
            for (unsigned k = 0; k < size; ++k) total += left[i][k] * right[k][j];
            product[i][j] = total;
        }
    }
}

__attribute__((noinline))
static unsigned long fold(unsigned begin, unsigned count) {
    if (count == 1) return values[begin];
    const unsigned half = count / 2;
    const unsigned long first = fold(begin, half);
    const unsigned long second = fold(begin + half, count - half);
    return (first * 1099511628211UL) ^ second;
}

int guest_main(void) {
    unsigned seed = 0x5a17e321;
    for (unsigned round = 0; round < 8; ++round) {
        for (unsigned i = 0; i < samples; ++i) {
            seed = 1664525U * seed + 1013904223U;
            values[i] = seed;
        }
        sort();
        if (round == 0) {
            for (unsigned r = 0; r < size; ++r) {
                for (unsigned c = 0; c < size; ++c) {
                    left[r][c] = values[r * size + c] & 255;
                    right[c][r] = values[r * size + c] >> 24;
                }
            }
        }
        matrix();
        seed ^= product[round][round];
    }
    unsigned long digest = fold(0, samples);
    for (unsigned r = 0; r < size; ++r) {
        for (unsigned c = 0; c < size; ++c) {
            digest = (digest ^ product[r][c]) * 1099511628211UL;
        }
    }
    return emit_digest(digest);
}
