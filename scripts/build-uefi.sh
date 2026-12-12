#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# Build W4.efi (UEFI x86-64) with EDK2.
#
#   scripts/build-uefi.sh [-b DEBUG|RELEASE] [extra EDK2 build args...]   (default DEBUG)
#   scripts/build-uefi.sh shell      also build the UEFI Shell (for tests/run-uefi.sh)
#
# EDK2_DIR points to an edk2 checkout (tag edk2-stable202611, submodules and
# BaseTools built). If unset and third_party/edk2 is missing, it is fetched
# there (shallow, ~400 MB) and BaseTools are built once.
# Output: build-uefi/Build/W4Pkg/<TARGET>_GCC/X64/W4.efi
#         build-uefi/Build/Shell/RELEASE_GCC/X64/ShellPkg/Application/Shell/Shell/OUTPUT/Shell.efi
set -eo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EDK2_TAG=edk2-stable202611
EDK2_DIR="${EDK2_DIR:-$ROOT/third_party/edk2}"

if [[ ! -f $EDK2_DIR/edksetup.sh ]]; then
  echo "fetching $EDK2_TAG into $EDK2_DIR" >&2
  git clone --depth 1 --branch "$EDK2_TAG" https://github.com/tianocore/edk2.git "$EDK2_DIR"
  git -C "$EDK2_DIR" submodule update --init --depth 1 --recommend-shallow
fi
if [[ ! -x $EDK2_DIR/BaseTools/Source/C/bin/GenFw ]]; then
  make -C "$EDK2_DIR/BaseTools" -j"$(nproc)"
fi

export WORKSPACE="$ROOT/build-uefi"
# wasm3's m3_compile.c and m3_exec.h with a fix and a loop interrupt (see cmake/PatchWasm3.cmake)
command -v cmake >/dev/null || { echo "cmake is needed (to prepare a fixed wasm3 source)" >&2; exit 1; }
mkdir -p "$WORKSPACE/wasm3"
cmake -DSRC="$ROOT/third_party/wasm4/runtimes/native/vendor/wasm3/source/m3_compile.c" \
      -DDST="$WORKSPACE/wasm3/m3_compile.c" -P "$ROOT/cmake/PatchWasm3.cmake"
export EDK_TOOLS_PATH="$EDK2_DIR/BaseTools"
export PACKAGES_PATH="$EDK2_DIR:$ROOT/uefi"
export PYTHON_COMMAND=python3
export CONF_PATH="$WORKSPACE/Conf"
mkdir -p "$CONF_PATH"

ARGS=("$@"); set --          # edksetup.sh must not see our arguments
cd "$EDK2_DIR"
set +e                       # edksetup.sh is not set -e clean
# shellcheck disable=SC1091
source edksetup.sh >/dev/null || { echo "edksetup.sh failed" >&2; exit 1; }
set -e
if [[ ${ARGS[0]:-} == shell ]]; then
  build -p ShellPkg/ShellPkg.dsc -m ShellPkg/Application/Shell/Shell.inf -a X64 -t GCC -b RELEASE -n "$(nproc)"
else
  TARGET=(-b DEBUG)
  for a in "${ARGS[@]}"; do [[ $a == -b ]] && TARGET=(); done   # -b given: only that one
  build -p W4Pkg/W4Pkg.dsc -a X64 -t GCC "${TARGET[@]}" -n "$(nproc)" "${ARGS[@]}"
fi
