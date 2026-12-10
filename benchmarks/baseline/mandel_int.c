/* C baseline: fixed-point escape-count iteration over a positive region
 * near the parabolic boundary (c_real 0.20-0.28, c_imag 0-0.059 at 100x
 * scale, 192 iters) - mirrors benchmarks/demi/alg_mandel_int.dem. All
 * intermediates are small non-negative integers, so the arithmetic is
 * identical in 32-bit and 64-bit VM modes and here (no wrap emulation
 * needed). Escaped = points that exceed |z| > 2. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

static uint32_t g_escaped;

__attribute__((noinline)) static void kernel_once(int fence) {
    /* Opaque argument fence: the body depends on `fence`, so the optimizer
       can neither hoist the computation out of the repeat loop nor collapse
       the calls. Never taken at runtime. */
    if (fence == -12345) {
        return;
    }
    uint32_t escaped = 0;
    for (uint32_t py = 0; py < 24; py++) {
        uint32_t ci = (py * 25) / 100;
        for (uint32_t px = 0; px < 40; px++) {
            uint32_t cr = 20 + (px * 21) / 100;
            uint32_t zr = 0, zi = 0;
            uint32_t iter = 0;
            while (iter < 192) {
                uint32_t zr2 = (zr * zr) / 100;
                uint32_t zi2 = (zi * zi) / 100;
                if (zr2 + zi2 > 400) {
                    escaped++;
                    iter = 10000;           /* sentinel exit, as the Demi kernel does */
                } else {
                    uint32_t nzr = zr2 - zi2 + cr;
                    zi = (zr * zi) / 50 + ci;
                    zr = nzr;
                    iter++;
                }
            }
        }
    }
    *(volatile uint32_t *)&g_escaped = escaped;
}

/* REPEAT argv[1]: the kernel body is recomputed idempotently per repeat
 * so the harness can amortize process startup over many in-process
 * repetitions (G7). Output is identical for any repeat count. */

int main(int argc, char **argv) {
    int reps = (argc > 1) ? atoi(argv[1]) : 1;
    // volatile counter: the fence keeps -O2 from proving kernel_once
    // idempotent and collapsing the repeat loop to a single call.
    for (volatile int r = 0; r < reps; r++) {
        kernel_once((int)r);
    }
    printf("%u\n", g_escaped);
    printf("done\n");
    return 0;
}
