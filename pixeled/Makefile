CC       ?= cc
ARM_CC   ?= arm-none-eabi-gcc
CFLAGS   := -std=c99 -O2 -Wall -Wextra -Werror
ARMFLAGS := -std=c99 -mcpu=arm946e-s -mthumb-interwork -msoft-float -Os -Wall -Wextra -Werror -ffreestanding

CORE_SRCS := src/palettes.c src/quantizer.c src/bmp_writer.c
CHDK_SRCS := chdk/pixeled_chdk.c
SIM_SRCS  := sim/sim_main.c

BUILD_DIR := build
OUT_DIR   := $(BUILD_DIR)/out
SIM_BIN   := $(BUILD_DIR)/pixeled_sim

.PHONY: all sim test test-lli arm-check clean

all: sim arm-check

sim: $(SIM_BIN)

$(SIM_BIN): $(CORE_SRCS) $(SIM_SRCS) src/pixeled.h src/palettes.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) $(CORE_SRCS) $(SIM_SRCS) -o $@

test: $(SIM_BIN)
	@mkdir -p $(OUT_DIR)
	./$(SIM_BIN) $(OUT_DIR)

# Sandbox-safe LLVM JIT test runner (no system ld required)
LLVM_BIN ?= /opt/homebrew/opt/llvm/bin
SDK_PATH ?= /Library/Developer/CommandLineTools/SDKs/MacOSX.sdk
test-lli:
	@rm -rf $(BUILD_DIR)/bc
	@mkdir -p $(BUILD_DIR)/bc $(OUT_DIR)
	@for f in $(CORE_SRCS) $(SIM_SRCS); do \
		bc="$(BUILD_DIR)/bc/$$(basename $$f .c).bc"; \
		$(LLVM_BIN)/clang-20 $(CFLAGS) -isysroot $(SDK_PATH) -emit-llvm -c $$f -o $$bc; \
	done
	@$(LLVM_BIN)/llvm-link $(BUILD_DIR)/bc/*.bc -o $(BUILD_DIR)/sim.bc
	@$(LLVM_BIN)/lli $(BUILD_DIR)/sim.bc $(OUT_DIR)

arm-check:
	@mkdir -p $(BUILD_DIR)/arm
	@for f in $(CORE_SRCS) $(CHDK_SRCS); do \
		obj="$(BUILD_DIR)/arm/$$(basename $$f .c).o"; \
		echo "ARM946E-S compile: $$f -> $$obj"; \
		$(ARM_CC) $(ARMFLAGS) -c $$f -o $$obj; \
	done
	@arm-none-eabi-size $(BUILD_DIR)/arm/*.o

clean:
	rm -rf $(BUILD_DIR)
