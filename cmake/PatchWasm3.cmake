# SPDX-License-Identifier: ISC
# Writes fixed copies of wasm3's m3_compile.c and m3_exec.h (next to it);
# the pinned submodule stays untouched.
#   cmake -DSRC=<wasm3>/source/m3_compile.c -DDST=<dir>/m3_compile.c -P cmake/PatchWasm3.cmake
#
# Fix: an unconditional `br` back to a loop that takes parameters (multi-value
# block type) jumped without passing the branch operands, so the loop restarted
# with its old parameters - e.g. AssemblyScript array loops never ended (the
# tankle cart hung at load). br_if already did this; current upstream wasm3
# does the same for br.
#
# Addition: w4n_interrupt, a flag checked on every loop iteration, lets the
# host stop a cart stuck in an endless loop (W4.efi's hung-cart guard).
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
string(APPEND text "
// w4native: set by the host (from a timer or interrupt) to stop a cart that
// hangs; checked by op_Loop in the patched m3_exec.h next to this file.
volatile int w4n_interrupt = 0;
const char w4n_errInterrupted[] = \"[trap] stopped by the host (not responding)\";
")

function(write_if_changed path content)  # keep the timestamp when nothing changed
    set(current "")
    if (EXISTS "${path}")
        file(READ "${path}" current)
    endif ()
    if (NOT current STREQUAL content)
        file(WRITE "${path}" "${content}")
    endif ()
endfunction()
write_if_changed("${DST}" "${text}")

# m3_exec.h, next to the patched m3_compile.c (its only includer, with
# #include "m3_exec.h", so this copy wins over the original):
# every pass through a wasm loop checks w4n_interrupt, so the host can stop
# a cart stuck in an endless loop. One load and branch per iteration.
get_filename_component(srcdir "${SRC}" DIRECTORY)
get_filename_component(dstdir "${DST}" DIRECTORY)
file(READ "${srcdir}/m3_exec.h" exec)
set(old "        _mem = memory->mallocated;
    }
    while (r == _pc);")
set(new "        _mem = memory->mallocated;

        // w4native: the host asked to stop the cart
        if (M3_UNLIKELY (w4n_interrupt) && r == _pc)
            r = (m3ret_t) w4n_errInterrupted;
    }
    while (r == _pc);")
string(FIND "${exec}" "${old}" at)
if (at EQUAL -1)
    message(FATAL_ERROR "PatchWasm3.cmake: ${srcdir}/m3_exec.h changed upstream; review the loop interrupt")
endif ()
string(REPLACE "${old}" "${new}" exec "${exec}")
set(decl "#include <limits.h>")
string(FIND "${exec}" "${decl}" at)
if (at EQUAL -1)
    message(FATAL_ERROR "PatchWasm3.cmake: ${srcdir}/m3_exec.h changed upstream (includes)")
endif ()
string(REPLACE "${decl}" "${decl}

extern volatile int w4n_interrupt;          // w4native, see m3_compile.c
extern const char   w4n_errInterrupted [];" exec "${exec}")
write_if_changed("${dstdir}/m3_exec.h" "${exec}")
