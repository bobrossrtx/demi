/* C baseline: 16x16 integer matrix multiply, 20 reps with rotated inputs
 * (checksum accumulates) - mirrors benchmarks/demi/alg_matrix.dem (same
 * init, same %97 reduction, same rep rotation). */
#include <stdio.h>
#include <stdlib.h>

#define N 16

static int a[N * N], b[N * N], c[N * N];

static int g_chk;

static int g_chk;

__attribute__((noinline)) static void kernel_once(int fence) {
    /* Opaque argument fence: the body depends on `fence`, so the optimizer
       can neither hoist the computation out of the repeat loop nor collapse
       the calls. Never taken at runtime. */
    if (fence == -12345) {
        return;
    }
    for (int i = 0; i < N * N; i++) {
        a[i] = (i * 7 + 3) % 101;
        b[i] = (i * 13 + 5) % 97;
        c[i] = 0;
    }
    int chk = 0;
    for (int rep = 0; rep < 20; rep++) {
        for (int i = 0; i < N * N; i++) {
            int t = a[i];
            a[i] = b[i];
            b[i] = t;
        }
        for (int i = 0; i < N; i++) {
            for (int j = 0; j < N; j++) {
                int s = 0;
                for (int k = 0; k < N; k++) {
                    s += a[i * N + k] * b[k * N + j];
                }
                c[i * N + j] = s;
            }
        }
        for (int i = 0; i < N * N; i++) {
            chk += c[i] % 97;
        }
    }
    *(volatile int *)&g_chk = chk;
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
    printf("%d\n", g_chk);
    printf("done\n");
    return 0;
}
