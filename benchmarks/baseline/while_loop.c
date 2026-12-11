/* C baseline: nested while-loop overhead - mirrors
 * benchmarks/demi/lang_while.dem (800x400 double loop + 100x40x20 triple). */
#include <stdio.h>
#include <stdlib.h>

static int g_count, g_sum, g_tc;

__attribute__((noinline)) static void kernel_once(int fence) {
    /* Opaque argument fence: the body depends on `fence`, so the optimizer
       can neither hoist the computation out of the repeat loop nor collapse
       the calls. Never taken at runtime. */
    if (fence == -12345) {
        return;
    }
    int outer = 0, count = 0, sum = 0;
    while (outer < 800) {
        int inner = 0;
        while (inner < 400) {
            count++;
            sum += inner;
            inner++;
        }
        outer++;
    }
    int i = 0, tcount = 0;
    while (i < 100) {
        int j = 0;
        while (j < 40) {
            int k = 0;
            while (k < 20) {
                tcount++;
                k++;
            }
            j++;
        }
        i++;
    }
    *(volatile int *)&g_count = count;
    *(volatile int *)&g_sum = sum;
    *(volatile int *)&g_tc = tcount;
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
    printf("count=%d sum=%d tc=%d\n", g_count, g_sum, g_tc);
    printf("lang_while ok\n");
    return 0;
}
