/* Bare-metal driver for MatMulAccel (C = A * B, int32, row-major, M x M, M <= 64). */
#ifndef ACCEL_DRIVER_H
#define ACCEL_DRIVER_H
#include <stdint.h>
#include "accel_regs.h"

#ifndef ACCEL_BASE
#define ACCEL_BASE 0x20000000UL
#endif

static inline void accel_wr(uint32_t off, uint32_t v)
{ *(volatile uint32_t *)(ACCEL_BASE + off) = v; }
static inline uint32_t accel_rd(uint32_t off)
{ return *(volatile uint32_t *)(ACCEL_BASE + off); }

static inline unsigned accel_array_dim(void) { return accel_rd(REG_PARAMS) & 0xff; }

/* Start C = A * B and wait (polling). Buffers must be in DRAM (32-bit physical
 * addresses); the memory system is coherent, so no cache maintenance is needed.
 * Returns 0 on completion, -1 on timeout. */
static inline int accel_matmul(const int32_t *a, const int32_t *b, int32_t *c,
                               uint32_t m, uint32_t outstanding)
{
    accel_wr(REG_MAT_A, (uint32_t)(uintptr_t)a);
    accel_wr(REG_MAT_B, (uint32_t)(uintptr_t)b);
    accel_wr(REG_MAT_C, (uint32_t)(uintptr_t)c);
    accel_wr(REG_MAT_SIZE, m);
    accel_wr(REG_OUTSTANDING, outstanding);
    __asm__ volatile("fence" ::: "memory");
    accel_wr(REG_CTRL, CTRL_START);
    for (uint64_t i = 0; i < 100000000ull; i++) {
        if (accel_rd(REG_STATUS) & STATUS_DONE) {
            accel_wr(REG_INT_CLEAR, 1);
            __asm__ volatile("fence" ::: "memory");
            return 0;
        }
    }
    return -1;
}
#endif
