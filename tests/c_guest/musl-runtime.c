#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    unsigned char *data = calloc(1031, 1);
    if (!data) return 2;
    for (unsigned i = 0; i < 1031; ++i) {
        if (data[i]) return 3;
        data[i] = (unsigned char)(i + 1);
    }
    unsigned char *larger = realloc(data, 192 * 1024);
    if (!larger) {
        free(data);
        return 4;
    }
    for (unsigned i = 0; i < 1031; ++i) {
        if (larger[i] != (unsigned char)(i + 1)) return 5;
    }
    larger[191 * 1024] = 99;
    unsigned char *largest = realloc(larger, 384 * 1024);
    if (!largest) {
        free(larger);
        return 8;
    }
    if (largest[17] != 18 || largest[191 * 1024] != 99) return 9;
    unsigned sum = largest[17] + largest[191 * 1024];
    free(largest);
    FILE *in = fopen(argv[1], "r");
    if (!in) return 6;
    unsigned value;
    char word[8];
    if (fscanf(in, "%u %7s", &value, word) != 2 || fclose(in)) return 7;
    return printf("%u %s %u\n", value, word, sum) < 0;
}
