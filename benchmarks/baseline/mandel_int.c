/* C baseline: fixed-point Mandelbrot escape counter - mirrors
 * benchmarks/demi/alg_mandel_int.dem (24x40 grid, /100 scaling, 64 iters).
 * Arithmetic replicates the Demi VM's 32-bit semantics: DIV/MOD are
 * UNSIGNED 32-bit ops (results printed as the wrapped i32 bit pattern),
 * so the baseline computes in uint32_t. */
#include <stdio.h>
#include <stdint.h>

int main(void) {
    uint32_t escaped = 0;
    for (uint32_t py = 0; py < 24; py++) {
        uint32_t ci = (py * 11) / 40;
        ci = ci - 33;                       /* wraps like the VM's negative literal */
        for (uint32_t px = 0; px < 40; px++) {
            uint32_t cr = (px * 16) / 40;
            cr = cr - 53;
            uint32_t zr = 0, zi = 0;
            uint32_t iter = 0;
            while (iter < 64) {
                uint32_t zr2 = (zr * zr) / 100;
                uint32_t zi2 = (zi * zi) / 100;
                if (zr2 + zi2 > 400) {
                    escaped++;
                    iter = 10000;           /* sentinel exit, as the Demi kernel does */
                } else {
                    uint32_t nzr = zr2 - zi2 + cr;
                    zi = (zr * zi) / 50 + ci;
                    zr = nzr;
                    iter++;
                }
            }
        }
    }
    printf("%u\n", escaped);
    printf("done\n");
    return 0;
}
