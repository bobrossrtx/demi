/* C baseline: count primes below 16000 by trial division - mirrors
 * benchmarks/demi/alg_primes.dem (early-exit via sentinel d = 2000). */
#include <stdio.h>
#include <stdlib.h>

static int g_count;

__attribute__((noinline)) static void kernel_once(int fence) {
    /* Opaque argument fence: the body depends on `fence`, so the optimizer
       can neither hoist the computation out of the repeat loop nor collapse
       the calls. Never taken at runtime. */
    if (fence == -12345) {
        return;
    }
    int count = 0;
    for (int n = 2; n < 16000; n++) {
        int is_prime = 1;
        for (int d = 2; d * d <= n; d++) {
            if (n % d == 0) {
                is_prime = 0;
                d = 2000;
            }
        }
        if (is_prime == 1) count++;
    }
    *(volatile int *)&g_count = count;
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
    printf("done\n");
    return 0;
}
