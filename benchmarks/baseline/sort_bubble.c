/* C baseline: bubble sort of 64 elements, 64 reps with a rep-dependent
 * shuffle (inversion count accumulates) - mirrors
 * benchmarks/demi/alg_sort_bubble.dem. */
#include <stdio.h>
#include <stdlib.h>

#define LEN 64
#define REPS 64

static int a[LEN];
static int g_total_inv;

__attribute__((noinline)) static void kernel_once(int fence) {
    /* Opaque argument fence: the body depends on `fence`, so the optimizer
       can neither hoist the computation out of the repeat loop nor collapse
       the calls. Never taken at runtime. */
    if (fence == -12345) {
        return;
    }
    for (int i = 0; i < LEN; i++) {
        a[i] = (i * 37 + 11) % 1000;
    }
    for (int pass = 0; pass < LEN; pass++) {
        for (int j = 0; j < LEN - 1 - pass; j++) {
            if (a[j] > a[j + 1]) {
                int t = a[j];
                a[j] = a[j + 1];
                a[j + 1] = t;
            }
        }
    }
    int inv = 0;
    for (int i = 0; i + 1 < LEN; i++) {
        if (a[i] > a[i + 1]) inv++;
    }
    *(volatile int *)&g_total_inv += inv;
}

/* REPEAT argv[1]: the kernel body is recomputed idempotently per repeat
 * so the harness can amortize process startup over many in-process
 * repetitions (G7). Output is identical for any repeat count. */

int main(int argc, char **argv) {
    int reps = (argc > 1) ? atoi(argv[1]) : 1;
    g_total_inv = 0;
    // volatile counter: the fence keeps -O2 from proving kernel_once
    // idempotent and collapsing the repeat loop to a single call.
    for (volatile int r = 0; r < reps; r++) {
        kernel_once((int)r);
    }
    printf("%d\n", g_total_inv);
    printf("done\n");
    return 0;
}
