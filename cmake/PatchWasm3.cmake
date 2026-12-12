# SPDX-License-Identifier: ISC
# Writes a fixed copy of wasm3's m3_compile.c; the pinned submodule stays untouched.
#   cmake -DSRC=<wasm3>/source/m3_compile.c -DDST=<dir>/m3_compile.c -P cmake/PatchWasm3.cmake
#
# Fix: an unconditional `br` back to a loop that takes parameters (multi-value
# block type) jumped without passing the branch operands, so the loop restarted
# with its old parameters - e.g. AssemblyScript array loops never ended (the
# tankle cart hung at load). br_if already did this; current upstream wasm3
# does the same for br.
file(READ "${SRC}" text)
set(old "        else // is c_waOp_branch
        {
    _       (EmitOp (o, op_ContinueLoop));")
set(new "        else // is c_waOp_branch
        {
            // w4native fix: the branch operands become the loop's parameters
            if (not IsStackPolymorphic (o))
            {
_               (ResolveBlockResults (o, scope, /* isBranch: */ true));
            }

    _       (EmitOp (o, op_ContinueLoop));")
string(FIND "${text}" "${old}" at)
if (at EQUAL -1)
    message(FATAL_ERROR "PatchWasm3.cmake: ${SRC} changed upstream; review the loop-branch fix")
endif ()
string(REPLACE "${old}" "${new}" text "${text}")
if (EXISTS "${DST}")
    file(READ "${DST}" current)
endif ()
if (NOT current STREQUAL text)          # keep the timestamp when nothing changed
    file(WRITE "${DST}" "${text}")
endif ()
