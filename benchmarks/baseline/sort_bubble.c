/* C baseline: bubble sort 64 elements + sortedness check - mirrors
 * benchmarks/demi/alg_sort_bubble.dem. */
#include <stdio.h>

#define LEN 64

static int a[LEN];

int main(void) {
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
    printf(inv == 0 ? "done\n" : "BAD\n");
    return 0;
}
