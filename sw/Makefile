# Bare-metal RV64 program for gem5 (RiscvBareMetal workload), built with clang/lld.
CC      := clang
CFLAGS  := --target=riscv64-unknown-elf -march=rv64im_zicsr -mabi=lp64 -mcmodel=medany \
           -O2 -ffreestanding -fno-builtin -nostdlib -Wall -Wextra -fuse-ld=lld \
           -Wl,--no-relax -T link.ld

all: test_matmul.elf
test_matmul.elf: crt0.S test_matmul.c accel_driver.h accel_regs.h semihost.h link.ld
	$(CC) $(CFLAGS) crt0.S test_matmul.c -o $@
clean:
	rm -f *.elf *.o
.PHONY: all clean
