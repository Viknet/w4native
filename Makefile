# SPDX-License-Identifier: ISC
# w4native build. Needs a C compiler (gcc or clang) and GNU make.
#
#   make                 headless runner (static, no libc dependency)
#   make test            golden-hash test with the headless runner
#   make clean
#
# Variables: CC (default cc), OPT (default -O2), BUILD (output directory),
# TARGET (clang cross target, e.g. aarch64-linux-gnu).

.DEFAULT_GOAL := all
CC    ?= cc
OPT   ?= -O2
# Cross builds with clang: make CC=clang TARGET=aarch64-linux-gnu (links with lld).
ifdef TARGET
TARGET_FLAGS := --target=$(TARGET)
LD_FLAGS_TARGET := -fuse-ld=lld
ARCH  := $(firstword $(subst -, ,$(TARGET)))
else
ARCH  := $(shell $(CC) -dumpmachine | cut -d- -f1)
endif
BUILD ?= build/$(ARCH)

# --- sources -----------------------------------------------------------------
CORE_SRC  := src/core/runtime.c src/core/apu.c src/core/framebuffer.c src/core/util.c \
             src/core/backend/wasm_wasm3.c $(wildcard src/wasm3/*.c)
COMMON_SRC := src/common/bundle.c src/common/cart.c src/common/hashrun.c src/common/palette.c
LIBC_SRC  := src/libc/string.c src/libc/printf.c src/libc/math.c src/libc/stdlib.c src/libc/libgcc.c \
             $(wildcard src/libc/musl/*.c) \
             src/libc/linux/start.c src/libc/linux/stdio.c src/libc/linux/sys.c src/libc/linux/alloc.c

# --- flags -------------------------------------------------------------------
# Own headers only (src/libc/include); no system headers, no system libraries.
# -ffp-contract=off: no fused multiply-add, so audio hashes match on every CPU.
# -fno-builtin-powf: clang would turn powf(2, x) into exp2f(x), which may round
# differently; the golden hashes come from powf.
BASE_CFLAGS := $(TARGET_FLAGS) -std=gnu11 $(OPT) -ffp-contract=off -fno-math-errno -fno-builtin-powf -fno-stack-protector \
               -fno-pie -fno-plt -ffunction-sections -fdata-sections -nostdinc \
               -Isrc/libc/include -Isrc/libc/linux/include
CORE_CFLAGS   := $(BASE_CFLAGS) -Isrc/core -Isrc/wasm3 -Isrc/common -w
COMMON_CFLAGS := $(BASE_CFLAGS) -Isrc/core -Isrc/wasm3 -Isrc/common -Wall -Wextra -Wno-unused-parameter
LIBC_CFLAGS   := $(BASE_CFLAGS) -fno-builtin -w
LDFLAGS := $(TARGET_FLAGS) $(LD_FLAGS_TARGET) -static -nostdlib -no-pie -Wl,--gc-sections -Wl,--build-id=none -s
# The compiler's own helper library (libgcc / compiler-rt builtins), when installed.
LIBGCC  := $(wildcard $(shell $(CC) $(TARGET_FLAGS) -print-libgcc-file-name))

# --- objects -----------------------------------------------------------------
obj = $(patsubst %.c,$(BUILD)/obj/%.o,$(1))
CORE_OBJ   := $(call obj,$(CORE_SRC))
COMMON_OBJ := $(call obj,$(COMMON_SRC))
LIBC_OBJ   := $(call obj,$(LIBC_SRC))

$(CORE_OBJ): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CORE_CFLAGS) -MMD -c $< -o $@
$(COMMON_OBJ) $(BUILD)/obj/src/headless/main.o: $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) -MMD -c $< -o $@
$(LIBC_OBJ): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(LIBC_CFLAGS) -MMD -c $< -o $@

# --- targets -----------------------------------------------------------------
.PHONY: all headless test clean
all: headless
headless: $(BUILD)/w4native-headless

$(BUILD)/w4native-headless: $(BUILD)/obj/src/headless/main.o $(COMMON_OBJ) $(CORE_OBJ) $(LIBC_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBGCC)

test: $(BUILD)/w4native-headless
	tests/run.sh $<

clean:
	rm -rf build

-include $(shell find $(BUILD)/obj -name '*.d' 2>/dev/null)
