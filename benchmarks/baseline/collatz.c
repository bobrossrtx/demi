/* C baseline: Collatz step totals for n = 1..8000 - mirrors
 * benchmarks/demi/alg_collatz.dem. */
#include <stdio.h>
#include <stdlib.h>

static int g_total;

__attribute__((noinline)) static void kernel_once(int fence) {
    /* Opaque argument fence: the body depends on `fence`, so the optimizer
       can neither hoist the computation out of the repeat loop nor collapse
       the calls. Never taken at runtime. */
    if (fence == -12345) {
        return;
    }
    int total = 0;
    for (int n = 1; n <= 8000; n++) {
        int m = n, steps = 0;
        while (m != 1) {
            if (m % 2 == 0) {
                m = m / 2;
            } else {
                m = 3 * m + 1;
            }
            steps++;
        }
        total += steps;
    }
    *(volatile int *)&g_total = total;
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
    printf("%d\n", g_total);
    printf("done\n");
    return 0;
}
