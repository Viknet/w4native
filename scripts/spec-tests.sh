#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# WebAssembly 2.0 spec tests for the vendored wasm3 (development only; the
# suite is not part of the repository).
#
#   scripts/spec-tests.sh RUNNER [NAME...] [--verbose]
#
#   RUNNER  build/<arch>/spec-runner (make spec-test builds it and calls this)
#   NAME    only these .wast files (e.g. table_grow call_indirect)
#
# The first run downloads test/core of the WebAssembly spec repository at the
# tag wg-2.0 into build/spec/ and converts every .wast except SIMD with wabt's
# wast2json and/or wasm-tools json-from-wast, whichever are installed; each
# set is then run. Needs curl and at least one of those tools. wast2json runs
# with its default features: --enable-all would also turn on proposals that
# change the binary encoding (compact imports).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TAG=wg-2.0
DIR="$ROOT/build/spec"
RUNNER=$(realpath "$1"); shift
VERBOSE=""; NAMES=()
for a in "$@"; do
  if [[ $a == --verbose ]]; then VERBOSE=--verbose; else NAMES+=("$a"); fi
done

CONVERTERS=()
command -v wast2json >/dev/null && CONVERTERS+=(wabt)
command -v wasm-tools >/dev/null && CONVERTERS+=(wasm-tools)
[[ ${#CONVERTERS[@]} -gt 0 ]] || { echo "needs wabt (wast2json) or wasm-tools to convert the suite" >&2; exit 1; }

if [[ ! -f $DIR/wast/$TAG.done ]]; then
  rm -rf "$DIR"; mkdir -p "$DIR/wast"
  echo "downloading WebAssembly/spec $TAG test/core..."
  curl -fsSL "https://codeload.github.com/WebAssembly/spec/tar.gz/refs/tags/$TAG" \
    | tar -xz -C "$DIR/wast" --strip-components=3 --wildcards "*/test/core/*.wast"
  rm -f "$DIR"/wast/simd_*.wast
  touch "$DIR/wast/$TAG.done"
fi

# Each converter encodes some things differently (element segment forms,
# block types by index or inline), so with both installed both sets run.
for conv in "${CONVERTERS[@]}"; do
  out="$DIR/$conv"
  [[ -f $out/done ]] && continue
  rm -rf "$out"; mkdir -p "$out"
  echo "converting $(ls "$DIR"/wast/*.wast | wc -l) files with $conv..."
  for w in "$DIR"/wast/*.wast; do
    n=$(basename "$w" .wast)
    if [[ $conv == wabt ]]; then
      wast2json "$w" -o "$out/$n.json" 2>"$out/$n.err" || echo "  $n: conversion failed (see $out/$n.err)"
    else
      wasm-tools json-from-wast "$w" -o "$out/$n.json" --wasm-dir "$out" 2>"$out/$n.err" || echo "  $n: conversion failed (see $out/$n.err)"
    fi
  done
  touch "$out/done"
done

fails=0
for conv in "${CONVERTERS[@]}"; do
  if [[ ${#NAMES[@]} -gt 0 ]]; then
    FILES=(); for n in "${NAMES[@]}"; do FILES+=("$DIR/$conv/$n.json"); done
  else
    FILES=("$DIR/$conv"/*.json)
  fi
  echo "== converted by $conv"
  tp=0; tf=0; ts=0; bad=()
  for j in "${FILES[@]}"; do
    n=$(basename "$j" .json)
    out=$(cd "$DIR/$conv" && "$RUNNER" "$j" $VERBOSE 2>&1) && rc=0 || rc=$?
    line=$(grep '^SPEC ' <<<"$out" || true)
    if [[ -z $line ]]; then
      printf '%-32s CRASH (exit %d)\n' "$n" "$rc"; bad+=("$n"); tf=$((tf + 1)); continue
    fi
    read -r _ _ _ p _ f _ s <<<"$line"
    tp=$((tp + p)); tf=$((tf + f)); ts=$((ts + s))
    if [[ $f -gt 0 ]]; then
      printf '%-32s %5d passed %5d failed %4d skipped\n' "$n" "$p" "$f" "$s"; bad+=("$n")
      [[ -n $VERBOSE || ${#FILES[@]} -le 3 ]] && grep -v '^SPEC ' <<<"$out" | head -40
    fi
  done
  echo "total ($conv): $tp passed, $tf failed, $ts skipped; files with failures: ${#bad[@]} of ${#FILES[@]}"
  fails=$((fails + tf))
done
[[ $fails -eq 0 ]]
