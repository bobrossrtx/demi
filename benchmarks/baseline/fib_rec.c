/* C baseline: recursive Fibonacci, fib(20) - mirrors benchmarks/demi/alg_fib_rec.dem */
#include <stdio.h>

static int fib(int n) {
    if (n <= 1) return n;
    return fib(n - 1) + fib(n - 2);
}

int main(void) {
    printf("%d\n", fib(20));
    printf("done\n");
    return 0;
}
