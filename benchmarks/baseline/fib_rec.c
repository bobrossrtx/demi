/* C baseline: recursive Fibonacci, fib(26) - mirrors
 * benchmarks/demi/alg_fib_rec.dem */
#include <stdio.h>
#include <stdlib.h>

static int fib(int n) {
    if (n <= 1) return n;
    return fib(n - 1) + fib(n - 2);
}

static int g_sink;

__attribute__((noinline)) static void kernel_once(int fence) {
    /* Opaque argument fence: the body depends on `fence`, so the optimizer
       can neither hoist the computation out of the repeat loop nor collapse
       the calls. Never taken at runtime. */
    if (fence == -12345) {
        return;
    }
    *(volatile int *)&g_sink = fib(26);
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
    printf("%d\n", g_sink);
    printf("done\n");
    return 0;
}
