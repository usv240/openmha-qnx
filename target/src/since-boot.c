/*
 * since-boot - prints the seconds since the QNX kernel started (CLOCK_MONOTONIC), to timestamp the boot.
 * Usage: since-boot [text...]   prints "12.345 s" and the text, if any
 * Build: qcc -Vgcc_ntox86_64 -o since-boot since-boot.c
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <stdio.h>
#include <time.h>

int main(int argc, char **argv)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    printf("%7.3f s", (double)t.tv_sec + (double)t.tv_nsec / 1e9);
    for (int i = 1; i < argc; ++i)
        printf(" %s", argv[i]);
    printf("\n");
    return 0;
}
