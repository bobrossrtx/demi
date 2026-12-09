/* C baseline: 16x16 integer matrix multiply with checksum - mirrors
 * benchmarks/demi/alg_matrix.dem (same init, same %97 reduction). */
#include <stdio.h>

#define N 16

static int a[N * N], b[N * N], c[N * N];

int main(void) {
    for (int i = 0; i < N * N; i++) {
        a[i] = (i * 7 + 3) % 101;
        b[i] = (i * 13 + 5) % 97;
        c[i] = 0;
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
    int chk = 0;
    for (int i = 0; i < N * N; i++) {
        chk += c[i] % 97;
    }
    printf("%d\n", chk);
    printf("done\n");
    return 0;
}
