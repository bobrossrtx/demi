/* C baseline: nested while-loop overhead - mirrors
 * benchmarks/demi/lang_while.dem (200x100 double loop + 50x20x10 triple). */
#include <stdio.h>

int main(void) {
    int outer = 0, count = 0, sum = 0;
    while (outer < 200) {
        int inner = 0;
        while (inner < 100) {
            count++;
            sum += inner;
            inner++;
        }
        outer++;
    }
    int i = 0, tcount = 0;
    while (i < 50) {
        int j = 0;
        while (j < 20) {
            int k = 0;
            while (k < 10) {
                tcount++;
                k++;
            }
            j++;
        }
        i++;
    }
    printf("count=%d sum=%d tc=%d\n", count, sum, tcount);
    printf("lang_while ok\n");
    return 0;
}
