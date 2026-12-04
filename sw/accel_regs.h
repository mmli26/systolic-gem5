/* MatMulAccel register map (keep in sync with chisel/src/main/scala/accel/package.scala). */
#ifndef ACCEL_REGS_H
#define ACCEL_REGS_H

#define REG_CTRL            0x00u
#define REG_STATUS          0x04u
#define REG_MAT_A           0x08u
#define REG_MAT_B           0x0Cu
#define REG_MAT_C           0x10u
#define REG_MAT_SIZE        0x14u
#define REG_CYCLE_COUNT     0x18u
#define REG_INT_CLEAR       0x1Cu
#define REG_LOAD_CYCLES     0x20u
#define REG_COMPUTE_CYCLES  0x24u
#define REG_STORE_CYCLES    0x28u
#define REG_PARAMS          0x2Cu
#define REG_OUTSTANDING     0x30u

#define CTRL_START          (1u << 0)
#define CTRL_INT_ENABLE     (1u << 2)
#define STATUS_DONE         (1u << 0)
#define STATUS_BUSY         (1u << 1)
#define STATUS_INT_PENDING  (1u << 2)

#define ACCEL_MAX_M         64

#endif
