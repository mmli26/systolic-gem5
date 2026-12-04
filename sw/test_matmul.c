/* Bare-metal test and benchmark for MatMulAccel on gem5 (RiscvBareMetal + semihosting).
 *
 * Command line (gem5 semihosting cmd_line):
 *   test                 correctness sweep: many sizes and outstanding limits, each result
 *                        compared with a CPU reference. Exit code 0 = all pass.
 *   bench <M> <limit>    time one M x M multiply on the CPU (i-k-j loop, -O2) and on the
 *                        accelerator; print a RESULT line; verify the result.
 */
#include <stdint.h>
#include "accel_driver.h"
#include "semihost.h"

#define MAXM ACCEL_MAX_M
static int32_t A[MAXM * MAXM], B[MAXM * MAXM], C_acc[MAXM * MAXM], C_ref[MAXM * MAXM];

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }

static inline uint64_t mcycle(void) { uint64_t c; __asm__ volatile("csrr %0, mcycle" : "=r"(c)); return c; }

static void cpu_matmul(const int32_t *a, const int32_t *b, int32_t *c, int m)
{
    for (int i = 0; i < m * m; i++) c[i] = 0;
    for (int i = 0; i < m; i++)
        for (int k = 0; k < m; k++) {
            int32_t aik = a[i * m + k];
            for (int j = 0; j < m; j++)
                c[i * m + j] = (int32_t)((uint32_t)c[i * m + j] + (uint32_t)aik * (uint32_t)b[k * m + j]);
        }
}

static void fill(int m, int full)
{
    for (int i = 0; i < m * m; i++) {
        A[i] = full ? (int32_t)rnd() : (int32_t)(rnd() % 2001) - 1000;
        B[i] = full ? (int32_t)rnd() : (int32_t)(rnd() % 2001) - 1000;
        C_acc[i] = (int32_t)0xDEADBEEF;
    }
}

static int check(int m)
{
    int bad = 0;
    for (int i = 0; i < m * m; i++) bad += C_acc[i] != C_ref[i];
    return bad;
}

static char line[256];

static int run_test(void)
{
    static const int sizes[] = {1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64};
    static const int limits[] = {1, 4, 32};
    int fails = 0, runs = 0;
    for (unsigned s = 0; s < sizeof sizes / sizeof sizes[0]; s++)
        for (unsigned l = 0; l < 3; l++) {
            int m = sizes[s];
            fill(m, (s + l) & 1);
            cpu_matmul(A, B, C_ref, m);
            int r = accel_matmul(A, B, C_acc, m, limits[l]);
            int bad = r ? m * m : check(m);
            runs++;
            fails += bad != 0;
            char *p = line;
            p = fmt_s(p, "  M="); p = fmt_u(p, m); p = fmt_s(p, " limit="); p = fmt_u(p, limits[l]);
            p = fmt_s(p, " accel_cycles="); p = fmt_u(p, accel_rd(REG_CYCLE_COUNT));
            p = fmt_s(p, bad ? " FAIL\n" : " ok\n"); *p = 0;
            sh_puts(line);
        }
    char *p = line;
    p = fmt_s(p, fails ? "TEST FAIL: " : "TEST PASS: "); p = fmt_u(p, runs - fails);
    p = fmt_s(p, "/"); p = fmt_u(p, runs); p = fmt_s(p, " runs correct, array N=");
    p = fmt_u(p, accel_array_dim()); p = fmt_s(p, "\n"); *p = 0;
    sh_puts(line);
    return fails ? 1 : 0;
}

static int run_bench(int m, int lim)
{
    fill(m, 1);
    /* warm caches equally for both runs */
    cpu_matmul(A, B, C_ref, m);
    uint64_t t0 = mcycle();
    cpu_matmul(A, B, C_ref, m);
    uint64_t t1 = mcycle();
    int r = accel_matmul(A, B, C_acc, m, lim);
    uint64_t t2 = mcycle();
    int bad = r ? m * m : check(m);
    char *p = line;
    p = fmt_s(p, "RESULT,M="); p = fmt_u(p, m);
    p = fmt_s(p, ",limit="); p = fmt_u(p, lim);
    p = fmt_s(p, ",N="); p = fmt_u(p, accel_array_dim());
    p = fmt_s(p, ",cpu_cycles="); p = fmt_u(p, t1 - t0);
    p = fmt_s(p, ",accel_call_cycles="); p = fmt_u(p, t2 - t1);
    p = fmt_s(p, ",accel_total="); p = fmt_u(p, accel_rd(REG_CYCLE_COUNT));
    p = fmt_s(p, ",load="); p = fmt_u(p, accel_rd(REG_LOAD_CYCLES));
    p = fmt_s(p, ",compute="); p = fmt_u(p, accel_rd(REG_COMPUTE_CYCLES));
    p = fmt_s(p, ",store="); p = fmt_u(p, accel_rd(REG_STORE_CYCLES));
    p = fmt_s(p, bad ? ",FAIL\n" : ",ok\n"); *p = 0;
    sh_puts(line);
    return bad ? 1 : 0;
}

static int parse_u(const char **s)
{
    int v = 0;
    while (**s == ' ') (*s)++;
    while (**s >= '0' && **s <= '9') v = v * 10 + (*(*s)++ - '0');
    return v;
}

int main(void)
{
    char cmd[128];
    long n = sh_cmdline(cmd, sizeof cmd - 1);
    if (n < 0) n = 0;
    cmd[n] = 0;
    /* skip argv[0] (the binary path) if present */
    const char *s = cmd;
    while (*s && *s != ' ') s++;
    while (*s == ' ') s++;
    if (s[0] == 'b') {
        while (*s && *s != ' ') s++;
        int m = parse_u(&s), lim = parse_u(&s);
        if (m < 1 || m > MAXM) m = 16;
        if (lim < 1) lim = 8;
        return run_bench(m, lim);
    }
    sh_puts("MatMulAccel RTL-in-gem5 correctness test (cmdline: \""); sh_puts(cmd); sh_puts("\")\n");
    return run_test();
}

void exit_with(int code) { sh_exit(code); }
