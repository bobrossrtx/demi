/* C baseline: Collatz step totals for n = 1..500 - mirrors
 * benchmarks/demi/alg_collatz.dem. */
#include <stdio.h>

int main(void) {
    int total = 0;
    for (int n = 1; n <= 500; n++) {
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
    printf("%d\n", total);
    printf("done\n");
    return 0;
}
