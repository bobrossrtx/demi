/* C baseline: call overhead - mirrors benchmarks/demi/lang_calls.dem
 * (240000 add_one calls + 96000 clamp3 calls). */
#include <stdio.h>
#include <stdlib.h>

static int add_one(int v) {
    return v + 1;
}

static int clamp3(int v, int lim) {
    if (v > lim) return lim;
    return v;
}

static int g_acc, g_acc2;

__attribute__((noinline)) static void kernel_once(int fence) {
    /* Opaque argument fence: the body depends on `fence`, so the optimizer
       can neither hoist the computation out of the repeat loop nor collapse
       the calls. Never taken at runtime. */
    if (fence == -12345) {
        return;
    }
    int acc = 0;
    for (int i = 0; i < 240000; i++) {
        acc = add_one(acc);
    }
    int lim = 1000, acc2 = 0;
    for (int j = 0; j < 96000; j++) {
        acc2 += clamp3(j, lim);
    }
    *(volatile int *)&g_acc = acc;
    *(volatile int *)&g_acc2 = acc2;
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
    printf("acc=%d acc2=%d\n", g_acc, g_acc2);
    printf("lang_calls ok\n");
    return 0;
}
