/* C baseline: count primes below 2000 by trial division - mirrors
 * benchmarks/demi/alg_primes.dem (early-exit via sentinel d = 2000). */
#include <stdio.h>

int main(void) {
    int count = 0;
    for (int n = 2; n < 2000; n++) {
        int is_prime = 1;
        for (int d = 2; d * d <= n; d++) {
            if (n % d == 0) {
                is_prime = 0;
                d = 2000;
            }
        }
        if (is_prime == 1) count++;
    }
    (void)count;
    printf("done\n");
    return 0;
}
