# SPDX-License-Identifier: ISC
# w4native build. Needs a C compiler (gcc or clang) and GNU make.
#
#   make                 player and headless runner
#   make player          Linux: w4native, a static binary (Wayland/X11,
#                        PulseAudio/PipeWire/ALSA, evdev gamepads), no libc needed
#                        macOS: w4native.app, universal (arm64 + x86_64), macOS 11+
#                        Windows: w4native.exe (Win32, WASAPI, XInput), no C runtime;
#                        needs clang, lld and llvm-dlltool; run make from Git Bash
#   make headless        w4native-headless (golden hashes, scripted runs)
#   make test            golden-hash test with the headless runner
#   make uefi            build/uefi/W4.efi player and Launcher.efi (needs clang and lld; any host)
#   make test-uefi       golden-hash test of W4.efi in QEMU/OVMF (needs qemu, ovmf, mtools)
#   make stick           build/stick (STICK=DIR): files for a bootable FAT32 stick
#   make spec-test       WebAssembly spec tests of wasm3 (SPEC="name ..."; downloads the
#                        suite, needs wabt or wasm-tools; development only)
#   make install         Linux: PREFIX=/usr/local (bin/, share/w4native/palettes, share/doc/w4native)
#   make clean
#
# Variables: CC (default cc), OPT (default -O2), BUILD (output directory),
# TARGET (Linux: clang cross target, e.g. aarch64-linux-gnu; Windows: x86_64-windows or
# aarch64-windows, also from Linux or macOS), UEFI_CC (default clang), DLLTOOL (default llvm-dlltool).

.DEFAULT_GOAL := all
CC      ?= cc
OPT     ?= -O2
VERSION := 0.7.0
UNAME   := $(shell uname -s)

# Windows: a TARGET such as aarch64-windows, or no TARGET in a Git Bash / MSYS2 shell.
ifneq ($(findstring windows,$(TARGET)),)
WINDOWS := 1
else ifeq ($(TARGET),)
ifneq ($(filter MINGW% MSYS% CYGWIN%,$(UNAME)),)
WINDOWS := 1
endif
endif
EXE           :=
IMPLIBS       :=
HEADLESS_LIBS :=

# --- sources -----------------------------------------------------------------
CORE_SRC   := src/core/runtime.c src/core/apu.c src/core/framebuffer.c src/core/util.c \
              src/core/backend/wasm_wasm3.c $(wildcard src/wasm3/*.c)
COMMON_SRC := src/common/boot.c src/common/bundle.c src/common/cart.c src/common/hashrun.c src/common/palette.c
PLAYER_COMMON_SRC := src/common/player.c src/common/png.c

# -ffp-contract=off: no fused multiply-add, so audio hashes match on every CPU.
# -fno-builtin-powf: clang would turn powf(2, x) into exp2f(x), which may round
# differently; the golden hashes come from powf.
FP_FLAGS := -ffp-contract=off -fno-math-errno -fno-builtin-powf

ifdef WINDOWS
# --- Windows: own libc over kernel32, no C runtime; clang + lld --------------
ifeq ($(origin CC),default)
CC := clang
endif
ifdef TARGET
ARCH := $(firstword $(subst -, ,$(TARGET)))
else ifeq ($(PROCESSOR_ARCHITECTURE),ARM64)
ARCH := aarch64
else
ARCH := x86_64
endif
DLLTOOL     ?= llvm-dlltool
WIN_TARGET  := --target=$(ARCH)-pc-windows-msvc
BUILD       ?= build/windows-$(ARCH)
EXE         := .exe
BASE_CFLAGS := $(WIN_TARGET) -std=gnu11 $(OPT) $(FP_FLAGS) -fno-stack-protector -mno-stack-arg-probe \
               -ffunction-sections -fdata-sections -nostdinc -Isrc/libc/include -Isrc/libc/win32/include
# The whole stack (2 MiB) is committed at start, so no stack probes (__chkstk).
LDFLAGS     := $(WIN_TARGET) -nostdlib -fuse-ld=lld -Wl,-nodefaultlib -Wl,-entry:__w4libc_start \
               -Xlinker -stack:0x200000,0x200000 -Wl,-opt:ref -Wl,-debug:none -Wl,-subsystem:console
PLAYER_SRC  := $(PLAYER_COMMON_SRC) $(wildcard src/windows/*.c)
PLAYER_OBJC :=
# The player is a GUI program (no console window); it attaches to the parent's console for text.
PLAYER_LIBS := -Wl,-subsystem:windows
# Import libraries made from src/windows/lib/*.def: no Windows SDK needed.
IMPLIBS       := $(patsubst src/windows/lib/%.def,$(BUILD)/lib/%.lib,$(wildcard src/windows/lib/*.def))
HEADLESS_LIBS := $(BUILD)/lib/kernel32.lib
LIBC_SRC    := src/libc/string.c src/libc/printf.c src/libc/math.c src/libc/stdlib.c src/libc/libgcc.c \
               $(wildcard src/libc/musl/*.c) $(wildcard src/libc/win32/*.c)
LIBGCC      :=
PLATFORM_FILES := src/windows/files.c
PLATFORM_INC   := -Isrc/windows
else ifeq ($(UNAME),Darwin)
# --- macOS: system libc (libSystem) and system frameworks --------------------
ARCH_FLAGS  ?= -arch arm64 -arch x86_64 -mmacosx-version-min=11.0
BUILD       ?= build/macos
BASE_CFLAGS := $(ARCH_FLAGS) -std=gnu11 $(OPT) $(FP_FLAGS) -ffunction-sections -fdata-sections
LDFLAGS     := $(ARCH_FLAGS) -Wl,-dead_strip
PLAYER_SRC  := $(PLAYER_COMMON_SRC)
PLAYER_OBJC := src/macos/main.m
PLAYER_LIBS := -framework Cocoa -framework QuartzCore -framework CoreVideo -framework AudioToolbox -framework GameController
LIBC_SRC    :=
LIBGCC      :=
else
# --- Linux: own libc, no system headers or libraries -------------------------
ifdef TARGET
TARGET_FLAGS    := --target=$(TARGET)
LD_FLAGS_TARGET := -fuse-ld=lld
ARCH := $(firstword $(subst -, ,$(TARGET)))
else
ARCH := $(shell $(CC) -dumpmachine | cut -d- -f1)
endif
BUILD       ?= build/$(ARCH)
BASE_CFLAGS := $(TARGET_FLAGS) -std=gnu11 $(OPT) $(FP_FLAGS) -fno-stack-protector \
               -fno-pie -fno-plt -ffunction-sections -fdata-sections -nostdinc \
               -Isrc/libc/include -Isrc/libc/linux/include
LDFLAGS     := $(TARGET_FLAGS) $(LD_FLAGS_TARGET) -static -nostdlib -Wl,--gc-sections -Wl,--build-id=none -s
PLAYER_SRC  := $(PLAYER_COMMON_SRC) src/linux/main.c src/linux/files.c src/linux/wayland.c src/linux/x11.c \
               src/linux/pulse.c src/linux/alsa.c src/linux/evdev.c
PLAYER_OBJC :=
PLAYER_LIBS :=
LIBC_SRC    := src/libc/string.c src/libc/printf.c src/libc/math.c src/libc/stdlib.c src/libc/libgcc.c \
               $(wildcard src/libc/musl/*.c) \
               src/libc/linux/start.c src/libc/linux/stdio.c src/libc/linux/sys.c src/libc/linux/alloc.c \
               src/libc/linux/setjmp.c
# The compiler's own helper library (libgcc / compiler-rt builtins), when installed.
LIBGCC      := $(wildcard $(shell $(CC) $(TARGET_FLAGS) -print-libgcc-file-name))
PLATFORM_FILES := src/linux/files.c
PLATFORM_INC   := -Isrc/linux
endif

CORE_CFLAGS   := $(BASE_CFLAGS) -Isrc/core -Isrc/wasm3 -Isrc/common -w
COMMON_CFLAGS := $(BASE_CFLAGS) -DW4N_VERSION=\"$(VERSION)\" -Isrc/core -Isrc/wasm3 -Isrc/common \
                 -Wall -Wextra -Wno-unused-parameter
LIBC_CFLAGS   := $(BASE_CFLAGS) -fno-builtin -w

# --- objects -----------------------------------------------------------------
obj = $(patsubst %.c,$(BUILD)/obj/%.o,$(1))
CORE_OBJ     := $(call obj,$(CORE_SRC))
COMMON_OBJ   := $(call obj,$(COMMON_SRC))
LIBC_OBJ     := $(call obj,$(LIBC_SRC))
PLAYER_OBJ   := $(call obj,$(PLAYER_SRC)) $(patsubst %.m,$(BUILD)/obj/%.o,$(PLAYER_OBJC))
HEADLESS_OBJ := $(BUILD)/obj/src/headless/main.o

$(CORE_OBJ): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CORE_CFLAGS) -MMD -c $< -o $@
$(COMMON_OBJ) $(call obj,$(PLAYER_SRC)) $(HEADLESS_OBJ): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) -MMD -c $< -o $@
$(LIBC_OBJ): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(LIBC_CFLAGS) -MMD -c $< -o $@
$(BUILD)/obj/%.o: %.m
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) -fobjc-arc -MMD -c $< -o $@
$(BUILD)/lib/%.lib: src/windows/lib/%.def
	@mkdir -p $(dir $@)
	$(DLLTOOL) -m $(if $(filter aarch64,$(ARCH)),arm64,i386:x86-64) -d $< -l $@

# --- UEFI (x86-64): clang + lld-link, own headers and runtime -----------------
UEFI_CC     ?= clang
UEFI_BUILD  := build/uefi
UEFI_CFLAGS := --target=x86_64-unknown-windows -std=gnu11 $(OPT) $(FP_FLAGS) -ffreestanding -fshort-wchar \
               -mno-red-zone -mno-stack-arg-probe -fno-stack-protector -ffunction-sections -fdata-sections \
               -nostdinc -Isrc/libc/include -Iuefi/include
UEFI_LDFLAGS := --target=x86_64-unknown-windows -nostdlib -fuse-ld=lld -Wl,-subsystem:efi_application \
                -Wl,-entry:_ModuleEntryPoint -Wl,-opt:ref -Wl,-debug:none
UEFI_APP_SRC := $(wildcard uefi/app/*.c)
UEFI_LAUNCHER_SRC := $(wildcard uefi/launcher/*.c)
UEFI_RT_SRC  := $(wildcard uefi/rt/*.c)
UEFI_LIBC_SRC := src/libc/string.c src/libc/printf.c src/libc/math.c src/libc/stdlib.c src/libc/libgcc.c \
                 $(wildcard src/libc/musl/*.c) src/libc/uefi/alloc.c src/libc/uefi/sys.c
UEFI_CORE_SRC := $(CORE_SRC) src/common/boot.c src/common/bundle.c src/common/hashrun.c src/common/palette.c
uobj = $(patsubst %.c,$(UEFI_BUILD)/obj/%.o,$(1))

$(call uobj,$(UEFI_APP_SRC) $(UEFI_LAUNCHER_SRC) $(UEFI_RT_SRC)): $(UEFI_BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(UEFI_CC) $(UEFI_CFLAGS) -DW4N_VERSION=\"$(VERSION)\" -Iuefi/app -Isrc/core -Isrc/common -Wall -Wno-unused-parameter -MMD -c $< -o $@
$(call uobj,$(UEFI_CORE_SRC)): $(UEFI_BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(UEFI_CC) $(UEFI_CFLAGS) -Isrc/core -Isrc/wasm3 -Isrc/common -w -MMD -c $< -o $@
$(call uobj,$(UEFI_LIBC_SRC)): $(UEFI_BUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(UEFI_CC) $(UEFI_CFLAGS) -fno-builtin -w -MMD -c $< -o $@

$(UEFI_BUILD)/W4.efi: $(call uobj,$(UEFI_APP_SRC) $(UEFI_RT_SRC) $(UEFI_CORE_SRC) $(UEFI_LIBC_SRC))
	$(UEFI_CC) $(UEFI_LDFLAGS) -o $@ $^
$(UEFI_BUILD)/Launcher.efi: $(call uobj,$(UEFI_LAUNCHER_SRC) $(UEFI_RT_SRC) src/libc/string.c)
	$(UEFI_CC) $(UEFI_LDFLAGS) -o $@ $^

# Flags and VERSION live here: rebuild everything when this file changes.
$(CORE_OBJ) $(COMMON_OBJ) $(LIBC_OBJ) $(PLAYER_OBJ) $(HEADLESS_OBJ) \
$(call uobj,$(UEFI_APP_SRC) $(UEFI_LAUNCHER_SRC) $(UEFI_RT_SRC) $(UEFI_CORE_SRC) $(UEFI_LIBC_SRC)): Makefile

# --- targets -----------------------------------------------------------------
.PHONY: all player headless uefi test test-uefi stick spec-test install clean
uefi: $(UEFI_BUILD)/W4.efi $(UEFI_BUILD)/Launcher.efi
all: player headless
headless: $(BUILD)/w4native-headless$(EXE)

$(BUILD)/w4native-headless$(EXE): $(HEADLESS_OBJ) $(COMMON_OBJ) $(CORE_OBJ) $(LIBC_OBJ) $(HEADLESS_LIBS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBGCC)

$(BUILD)/w4native$(EXE): $(PLAYER_OBJ) $(COMMON_OBJ) $(CORE_OBJ) $(LIBC_OBJ) $(IMPLIBS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBGCC) $(PLAYER_LIBS)

ifdef WINDOWS
player: $(BUILD)/w4native$(EXE)
	@rm -rf $(BUILD)/palettes && cp -r palettes $(BUILD)/palettes   # runs in place with palettes
else ifeq ($(UNAME),Darwin)
APP := $(BUILD)/w4native.app
player: $(APP)
$(APP): $(BUILD)/w4native src/macos/Info.plist
	rm -rf $@
	mkdir -p $@/Contents/MacOS $@/Contents/Resources
	cp $(BUILD)/w4native $@/Contents/MacOS/w4native
	cp -R palettes $@/Contents/Resources/palettes
	sed 's/@VERSION@/$(VERSION)/g' src/macos/Info.plist > $@/Contents/Info.plist
	codesign --force --sign - $@
else
player: $(BUILD)/w4native
	@rm -rf $(BUILD)/palettes && cp -r palettes $(BUILD)/palettes   # runs in place with palettes

PREFIX ?= /usr/local
install: $(BUILD)/w4native
	install -Dm755 $(BUILD)/w4native $(DESTDIR)$(PREFIX)/bin/w4native
	install -d $(DESTDIR)$(PREFIX)/share/w4native/palettes $(DESTDIR)$(PREFIX)/share/doc/w4native
	install -m644 palettes/*.hex palettes/CREDITS.md $(DESTDIR)$(PREFIX)/share/w4native/palettes/
	install -m644 LICENSE THIRD_PARTY_NOTICES.md README.md $(DESTDIR)$(PREFIX)/share/doc/w4native/
endif

# The menus and cart browser, driven without a window (Linux, Windows; tests/menu)
ifneq ($(UNAME),Darwin)
MENU_TEST     := $(BUILD)/menu-test$(EXE)
MENU_TEST_OBJ := $(BUILD)/obj/tests/menu/menu-test.o
$(MENU_TEST_OBJ): $(BUILD)/obj/%.o: %.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) $(PLATFORM_INC) -MMD -c $< -o $@
$(MENU_TEST): $(MENU_TEST_OBJ) $(call obj,$(PLAYER_COMMON_SRC) $(PLATFORM_FILES)) $(COMMON_OBJ) $(CORE_OBJ) $(LIBC_OBJ) $(IMPLIBS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBGCC)
endif

test: $(BUILD)/w4native-headless$(EXE) $(MENU_TEST)
	tests/run.sh $<
ifneq ($(MENU_TEST),)
	rm -rf $(BUILD)/menu-test-out && $(MENU_TEST) . $(BUILD)/menu-test-out
endif


# WebAssembly spec tests of wasm3 (development only: downloads the suite)
SPEC_OBJ := $(BUILD)/obj/tests/spec/runner.o
$(SPEC_OBJ): $(BUILD)/obj/%.o: %.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(BASE_CFLAGS) -Isrc/wasm3 -Wall -Wno-unused-parameter -MMD -c $< -o $@
$(BUILD)/spec-runner$(EXE): $(SPEC_OBJ) $(call obj,$(wildcard src/wasm3/*.c)) $(LIBC_OBJ) $(HEADLESS_LIBS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBGCC)
spec-test: $(BUILD)/spec-runner$(EXE)
	scripts/spec-tests.sh $< $(SPEC)

test-uefi: $(UEFI_BUILD)/W4.efi
	tests/run-uefi.sh $<

STICK ?= build/stick
stick: uefi
	scripts/make-stick.sh $(STICK)

clean:
	rm -rf build

-include $(shell find $(BUILD)/obj $(UEFI_BUILD)/obj -name '*.d' 2>/dev/null)
