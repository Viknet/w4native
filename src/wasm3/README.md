# wasm3 (vendored)

From [wasm3/wasm3](https://github.com/wasm3/wasm3), commit
`d77cd814aa0bc68cb1df917580a6304d34cfb30b` (the version pinned by WASM-4),
directory `source/`: the interpreter only. The `m3_api_*` host APIs (libc,
WASI, uvwasi, tracer) are left out. MIT licence, see `LICENSE`.

Changes, marked `w4native` in the source:

- `m3_compile.c`, `Compile_Branch`: an unconditional `br` back to a loop that
  takes parameters now passes the branch operands as the loop's parameters.
  Before, the loop restarted with its old parameters, so loops such as
  AssemblyScript's array loops never ended (the tankle cart hung at load).
  `br_if` already did this; current upstream wasm3 does the same for `br`.
  Test cart: `tests/carts/loop-params.wasm`.
- `m3_compile.c`, `Compile_SelectTyped`: typed `select` (opcode `0x1c`,
  `select t` from the reference-types proposal) compiles like `select`.
  wasm3 had no entry for it, so carts whose compiler emits it (franca: the
  mandelbrot cart on wasm4.org) failed to compile `update` and showed
  nothing. Test cart: `tests/carts/typed-select.wasm`.
- `m3_exec.h`, `op_Loop`, and `m3_compile.c` (definitions): every loop
  iteration checks `w4n_interrupt`; when the host sets it, the cart traps
  with `w4n_errInterrupted`. W4.efi uses it to stop carts that hang.

## Spec tests (development only)

`make spec-test` runs the official WebAssembly core test suite (tag `wg-2.0`
of the spec repository, SIMD left out) against this wasm3 with
`tests/spec/runner.c`. The suite is not part of the repository:
`scripts/spec-tests.sh` downloads it into `build/spec/` and converts it with
wabt's `wast2json` and/or `wasm-tools json-from-wast`, whichever are
installed, and runs each converted set (they encode some constructs
differently). `make spec-test SPEC="table_grow call_indirect"` runs only
those files; `scripts/spec-tests.sh build/x86_64/spec-runner NAME --verbose`
lists every failure.
