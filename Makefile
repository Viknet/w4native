# SPDX-License-Identifier: ISC
# w4native build. Needs a C compiler (gcc or clang) and GNU make.
#
#   make                 player and headless runner (static, no libc dependency)
#   make player          w4native (Wayland/X11, PulseAudio/PipeWire/ALSA, evdev gamepads)
#   make headless        w4native-headless (golden hashes, scripted runs)
#   make install        PREFIX=/usr/local (bin/, share/w4native/palettes, share/doc/w4native)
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
VERSION := 0.2.1

# --- sources -----------------------------------------------------------------
CORE_SRC  := src/core/runtime.c src/core/apu.c src/core/framebuffer.c src/core/util.c \
             src/core/backend/wasm_wasm3.c $(wildcard src/wasm3/*.c)
COMMON_SRC := src/common/bundle.c src/common/cart.c src/common/hashrun.c src/common/palette.c
PLAYER_SRC := src/common/player.c src/common/png.c \
              src/linux/main.c src/linux/wayland.c src/linux/x11.c src/linux/pulse.c src/linux/alsa.c src/linux/evdev.c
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
COMMON_CFLAGS := $(BASE_CFLAGS) -DW4N_VERSION=\"$(VERSION)\" -Isrc/core -Isrc/wasm3 -Isrc/common -Wall -Wextra -Wno-unused-parameter
LIBC_CFLAGS   := $(BASE_CFLAGS) -fno-builtin -w
LDFLAGS := $(TARGET_FLAGS) $(LD_FLAGS_TARGET) -static -nostdlib -Wl,--gc-sections -Wl,--build-id=none -s
# The compiler's own helper library (libgcc / compiler-rt builtins), when installed.
LIBGCC  := $(wildcard $(shell $(CC) $(TARGET_FLAGS) -print-libgcc-file-name))

# --- objects -----------------------------------------------------------------
obj = $(patsubst %.c,$(BUILD)/obj/%.o,$(1))
CORE_OBJ   := $(call obj,$(CORE_SRC))
COMMON_OBJ := $(call obj,$(COMMON_SRC))
LIBC_OBJ   := $(call obj,$(LIBC_SRC))
PLAYER_OBJ := $(call obj,$(PLAYER_SRC))

$(CORE_OBJ): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CORE_CFLAGS) -MMD -c $< -o $@
$(COMMON_OBJ) $(PLAYER_OBJ) $(BUILD)/obj/src/headless/main.o: $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) -MMD -c $< -o $@
$(LIBC_OBJ): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(LIBC_CFLAGS) -MMD -c $< -o $@

# --- targets -----------------------------------------------------------------
.PHONY: all player headless test install clean
all: player headless
player: $(BUILD)/w4native
headless: $(BUILD)/w4native-headless

$(BUILD)/w4native: $(PLAYER_OBJ) $(COMMON_OBJ) $(CORE_OBJ) $(LIBC_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBGCC)
	@rm -rf $(BUILD)/palettes && cp -r palettes $(BUILD)/palettes   # runs in place with palettes

$(BUILD)/w4native-headless: $(BUILD)/obj/src/headless/main.o $(COMMON_OBJ) $(CORE_OBJ) $(LIBC_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBGCC)

test: $(BUILD)/w4native-headless
	tests/run.sh $<

PREFIX ?= /usr/local
install: $(BUILD)/w4native
	install -Dm755 $(BUILD)/w4native $(DESTDIR)$(PREFIX)/bin/w4native
	install -d $(DESTDIR)$(PREFIX)/share/w4native/palettes $(DESTDIR)$(PREFIX)/share/doc/w4native
	install -m644 palettes/*.hex palettes/CREDITS.md $(DESTDIR)$(PREFIX)/share/w4native/palettes/
	install -m644 LICENSE THIRD_PARTY_NOTICES.md README.md $(DESTDIR)$(PREFIX)/share/doc/w4native/

clean:
	rm -rf build

-include $(shell find $(BUILD)/obj -name '*.d' 2>/dev/null)
