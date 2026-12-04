/* RISC-V semihosting (used by gem5's RiscvBareMetal workload) for console output,
 * the command line, and exiting with a status code. RV64 calling convention. */
#ifndef SEMIHOST_H
#define SEMIHOST_H
#include <stdint.h>

#define SYS_WRITE0      0x04
#define SYS_GET_CMDLINE 0x15
#define SYS_EXIT        0x18
#define ADP_Stopped_ApplicationExit 0x20026

static inline long semihost(long op, void *arg)
{
    register long a0 __asm__("a0") = op;
    register void *a1 __asm__("a1") = arg;
    /* The magic sequence must be three uncompressed instructions in one page. */
    __asm__ volatile(".option push\n .option norvc\n .balign 16\n"
                     "slli x0, x0, 0x1f\n ebreak\n srai x0, x0, 7\n"
                     ".option pop"
                     : "+r"(a0) : "r"(a1) : "memory");
    return a0;
}

static inline void sh_puts(const char *s) { semihost(SYS_WRITE0, (void *)s); }

static inline __attribute__((noreturn)) void sh_exit(int code)
{
    uint64_t blk[2] = { ADP_Stopped_ApplicationExit, (uint64_t)code };
    semihost(SYS_EXIT, blk);
    for (;;) {}
}

/* Copies the command line into buf; returns length or -1. */
static inline long sh_cmdline(char *buf, long len)
{
    uint64_t blk[2] = { (uint64_t)(uintptr_t)buf, (uint64_t)len };
    if (semihost(SYS_GET_CMDLINE, blk) != 0) return -1;
    return (long)blk[1];
}

/* Small formatting helpers (no libc). */
static inline char *fmt_u(char *p, uint64_t v)
{
    char t[24]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    return p;
}
static inline char *fmt_s(char *p, const char *s) { while (*s) *p++ = *s++; return p; }

#endif
