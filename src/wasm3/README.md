# wasm3 (vendored)

From [wasm3/wasm3](https://github.com/wasm3/wasm3), commit
`d77cd814aa0bc68cb1df917580a6304d34cfb30b` (the version pinned by WASM-4),
directory `source/`: the interpreter only. The `m3_api_*` host APIs (libc,
WASI, uvwasi, tracer) are left out. MIT licence, see `LICENSE`.

w4native extends it to **WebAssembly 2.0, without SIMD**: it passes the
official 2.0 core test suite (`make spec-test`, see below). Changes are
marked `w4native` in the source.

**WebAssembly 2.0**
- Module instances as in the spec's store (`m3_env.c`, `m3_bind.c`): a memory
  belongs to a module instance (the memory header points to its `M3Memory`;
  a host-provided memory, like WASM-4's, is still the runtime's own).
  `m3_LinkMemory`, `m3_LinkGlobal`, `m3_LinkTable` and `m3_LinkWasmFunction`
  connect an instance's imports to another instance's exports, with the
  spec's type and limits checks; a function imported that way runs through a
  `CallForeign` thunk with its own memory.
- Tables (`m3_parse.c`, `m3_env.c`): the table section, table imports and
  exports, any number of `funcref`/`externref` tables; element segments in
  all eight forms, data segments in all three, the DataCount section;
  instantiation in 2.0 order with per-segment bounds checks.
- Reference types: `funcref`/`externref` values (64-bit slots, `i64` on the
  compiler's operand stack), `ref.null`, `ref.is_null`, `ref.func`, typed
  `select`.
- Instructions (`m3_compile.c`, `m3_exec.h`): `table.get/set/size/grow/fill/
  copy/init`, `elem.drop`, `memory.init`, `data.drop`, `call_indirect` on any
  table; `0xFC` sub-opcodes are read as LEB128.
- Validation (`m3_validate.c`, new, ISC): a strict decoder and validator run
  at the start of `m3_ParseModule`; malformed or invalid modules are rejected
  as browsers reject them. Function bodies with SIMD instructions are checked
  up to the first one and accepted (wasm3 fails only if such a function runs).

**Fixes**
- `Compile_Branch`: an unconditional `br` back to a loop that takes
  parameters passes the branch operands as the loop's parameters (before, the
  loop restarted with its old parameters; the tankle cart hung at load).
  Test cart: `tests/carts/loop-params.wasm`.
- `m3_exec.h`: an `f32` in the `f64` FP register is kept bit for bit
  (`d_regRead`/`d_regWrite`); converting on every move quieted signaling
  NaNs. Rounding (`ceil`, `floor`, `trunc`, `nearest`) of a NaN gives a quiet
  NaN.
- `CompileBlockStatements`: unreachable code (after `unreachable`, `br`,
  `br_table` or `return`, up to the block's `else` or `end`) is skipped, not
  compiled. The validator checks it; compiling it read missing operands from
  the enclosing block, which could reject valid modules (found by fuzzing).

**For w4native**
- `m3_exec.h`, `op_Loop`, and `m3_compile.c` (definitions): every loop
  iteration checks `w4n_interrupt`; when the host sets it, the cart traps
  with `w4n_errInterrupted`. W4.efi uses it to stop carts that hang.

Regression carts in the golden test: `tests/carts/loop-params.wasm`,
`typed-select.wasm` and `wasm2-features.wasm` (tables, references, passive
segments, bulk memory and multi-value; its text is in `tests/carts/src`).
Their hashes were checked against V8.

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

## Differential fuzzing (development only)

`scripts/fuzz-diff.sh build/x86_64/spec-runner [FIRST_SEED] [COUNT]` generates
random valid 2.0 modules without SIMD with `wasm-tools smith`, calls every
exported function in this wasm3 (`spec-runner --invoke-all`) and in V8
(`tests/spec/fuzz-v8.mjs`, Node) and compares results, traps, exported
globals and memory. Mismatching modules are kept in `build/fuzz/`. NaNs are
compared as "nan" (JavaScript numbers lose their payloads) and stack
exhaustion is not compared (the engines' limits differ). Seeds 1-600: all
600 match.
