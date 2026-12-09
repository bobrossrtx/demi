/* C baseline: call overhead - mirrors benchmarks/demi/lang_calls.dem
 * (5000 add_one calls + 2000 clamp3 calls). */
#include <stdio.h>

static int add_one(int v) {
    return v + 1;
}

static int clamp3(int v, int lim) {
    if (v > lim) return lim;
    return v;
}

int main(void) {
    int acc = 0;
    for (int i = 0; i < 5000; i++) {
        acc = add_one(acc);
    }
    int lim = 1000, acc2 = 0;
    for (int j = 0; j < 2000; j++) {
        acc2 += clamp3(j, lim);
    }
    printf("acc=%d acc2=%d\n", acc, acc2);
    printf("lang_calls ok\n");
    return 0;
}
