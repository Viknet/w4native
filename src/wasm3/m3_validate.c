//
//  m3_validate.c
//
//  w4native: a strict decoder and validator for WebAssembly 2.0 binaries
//  (without SIMD), following the specification's binary format and its
//  validation algorithm (appendix "Validation Algorithm"). It runs once over
//  the whole module before wasm3 parses it, so a malformed or invalid module
//  is rejected up front, as browsers do; wasm3's own parser and lazy compiler
//  stay as they are.
//
//  A function body using SIMD (0xFD) instructions is checked up to the first
//  one and then accepted: SIMD is not supported, and wasm3 fails only if such
//  a function is actually called.
//
//  SPDX-License-Identifier: ISC
//

#include "m3_core.h"

#include <string.h>

// value types as encoded; T_UNKNOWN is the validation algorithm's "Unknown"
enum { T_I32 = 0x7f, T_I64 = 0x7e, T_F32 = 0x7d, T_F64 = 0x7c, T_V128 = 0x7b,
       T_FUNCREF = 0x70, T_EXTERNREF = 0x6f, T_UNKNOWN = 0 };

#define MAX_TYPES       1000000
#define MAX_LOCALS      50000
#define MAX_PAGES       65536

typedef struct {
    u32         numParams, numResults;
    const u8 *  params;                 // value type bytes, from the binary
    const u8 *  results;
} VType;

typedef struct {
    u8          type;
    bool        mutable;
} VGlobal;

typedef struct {
    u8          opcode;
    const u8 *  startTypes;             // block parameters
    u32         numStart;
    const u8 *  endTypes;               // block results
    u32         numEnd;
    u32         height;
    bool        unreachable;
} VFrame;

typedef struct {
    const u8 *  p;
    const u8 *  end;

    u32         numTypes;
    VType *     types;

    u32         numFuncs, numImportedFuncs;
    u32 *       funcTypes;

    u32         numTables;
    u8 *        tableTypes;

    u32         numMemories;

    u32         numGlobals, numImportedGlobals;
    VGlobal *   globals;

    u32         numElems;
    u8 *        elemTypes;

    bool        hasDataCount;
    u32         dataCount;

    u8 *        refs;                   // C.refs: functions referenced outside function bodies

    // function body validation
    u8 *        vals;
    u32         numVals, capVals;
    VFrame *    ctrls;
    u32         numCtrls, capCtrls;
    u8 *        locals;
    u32         numLocals;
} V;

#define fail(msg)       do { result = (msg); goto _catch; } while (0)
#define check(expr)     do { result = (expr); if (result) goto _catch; } while (0)

// --- decoding -----------------------------------------------------------------------------

static M3Result  RdByte  (V * v, u8 * o)
{
    if (v->p >= v->end) return "unexpected end";
    * o = * v->p++;
    return m3Err_none;
}

static M3Result  RdU  (V * v, u64 * o, u32 bits)
{
    u64 value = 0;
    u32 shift = 0;
    u32 maxBytes = (bits + 6) / 7;
    for (u32 i = 0; ; ++i)
    {
        if (v->p >= v->end) return "unexpected end";
        if (i >= maxBytes) return "integer representation too long";
        u8 b = * v->p++;
        if (i == maxBytes - 1)
        {
            u32 usedBits = bits - shift;
            if (b & 0x80) return "integer representation too long";
            if (usedBits < 7 and (b >> usedBits) != 0) return "integer too large";
        }
        value |= (u64) (b & 0x7f) << shift;
        shift += 7;
        if (not (b & 0x80)) break;
    }
    * o = value;
    return m3Err_none;
}

static M3Result  RdS  (V * v, i64 * o, u32 bits)
{
    i64 value = 0;
    u32 shift = 0;
    u32 maxBytes = (bits + 6) / 7;
    u8 b = 0;
    for (u32 i = 0; ; ++i)
    {
        if (v->p >= v->end) return "unexpected end";
        if (i >= maxBytes) return "integer representation too long";
        b = * v->p++;
        if (i == maxBytes - 1)
        {
            if (b & 0x80) return "integer representation too long";
            // the unused high bits must all equal the sign bit
            u32 usedBits = bits - shift;            // bits of b that carry value, sign included
            if (usedBits < 7)
            {
                u8 sign = (b >> (usedBits - 1)) & 1;
                u8 upper = (b & 0x7f) >> usedBits;
                if (upper != (sign ? (0x7f >> usedBits) : 0)) return "integer too large";
            }
        }
        value |= (i64) (b & 0x7f) << shift;
        shift += 7;
        if (not (b & 0x80)) break;
    }
    if (shift < 64 and (b & 0x40))
        value |= - ((i64) 1 << shift);
    * o = value;
    return m3Err_none;
}

static M3Result  RdU32  (V * v, u32 * o)
{
    u64 x;
    M3Result r = RdU (v, & x, 32);
    * o = (u32) x;
    return r;
}

static M3Result  RdName  (V * v)
{
    M3Result result = m3Err_none;
    u32 len;
    check (RdU32 (v, & len));
    if (len > (u32) (v->end - v->p)) fail ("length out of bounds");
    // UTF-8: no overlong forms, no surrogates, at most U+10FFFF
    const u8 * s = v->p;
    const u8 * e = v->p + len;
    while (s < e)
    {
        u8 c = * s++;
        if (c < 0x80) continue;
        u32 n, cp;
        if ((c & 0xe0) == 0xc0)      { n = 1; cp = c & 0x1f; }
        else if ((c & 0xf0) == 0xe0) { n = 2; cp = c & 0x0f; }
        else if ((c & 0xf8) == 0xf0) { n = 3; cp = c & 0x07; }
        else fail ("malformed UTF-8 encoding");
        if ((u32) (e - s) < n) fail ("malformed UTF-8 encoding");
        for (u32 i = 0; i < n; ++i)
        {
            if ((s [i] & 0xc0) != 0x80) fail ("malformed UTF-8 encoding");
            cp = (cp << 6) | (s [i] & 0x3f);
        }
        s += n;
        if ((n == 1 and cp < 0x80) or (n == 2 and cp < 0x800) or (n == 3 and cp < 0x10000) or
            cp > 0x10ffff or (cp >= 0xd800 and cp < 0xe000))
            fail ("malformed UTF-8 encoding");
    }
    v->p = e;
    _catch: return result;
}

static bool  IsValType  (u8 t)
{
    return t == T_I32 or t == T_I64 or t == T_F32 or t == T_F64 or t == T_V128 or t == T_FUNCREF or t == T_EXTERNREF;
}

static bool  IsRef  (u8 t)          { return t == T_FUNCREF or t == T_EXTERNREF; }
static bool  IsNum  (u8 t)          { return t == T_I32 or t == T_I64 or t == T_F32 or t == T_F64; }

static M3Result  RdValType  (V * v, u8 * o)
{
    M3Result result = m3Err_none;
    check (RdByte (v, o));
    if (not IsValType (* o)) fail ("malformed value type");
    _catch: return result;
}

static M3Result  RdRefType  (V * v, u8 * o)
{
    M3Result result = m3Err_none;
    check (RdByte (v, o));
    if (not IsRef (* o)) fail ("malformed reference type");
    _catch: return result;
}

static M3Result  RdLimits  (V * v, u32 * o_min, u32 * o_max, bool * o_hasMax, u32 i_bound, M3Result i_boundError)
{
    M3Result result = m3Err_none;
    u8 flag;
    check (RdByte (v, & flag));
    if (flag > 1) fail ("integer too large");
    check (RdU32 (v, o_min));
    * o_hasMax = flag == 1;
    * o_max = 0;
    if (* o_hasMax)
    {
        check (RdU32 (v, o_max));
        if (* o_min > * o_max) fail ("size minimum must not be greater than maximum");
    }
    if (* o_min > i_bound or (* o_hasMax and * o_max > i_bound)) fail (i_boundError);
    _catch: return result;
}

static M3Result  Grow  (void ** io_array, u32 i_count, u32 * io_capacity, u32 i_itemSize)
{
    if (i_count < * io_capacity) return m3Err_none;
    u32 cap = * io_capacity ? * io_capacity * 2 : 16;
    void * a = m3_Realloc ("validator", * io_array, (size_t) cap * i_itemSize, (size_t) * io_capacity * i_itemSize);
    if (not a) return m3Err_mallocFailed;
    * io_array = a;
    * io_capacity = cap;
    return m3Err_none;
}

// --- constant expressions -------------------------------------------------------------------

// One constant expression of type i_type; ref.func indices are added to C.refs
// when i_collectRefs (outside function bodies everything counts).
static M3Result  ValidateConstExpr  (V * v, u8 i_type)
{
    M3Result result = m3Err_none;
    u8 stack [2];
    u32 depth = 0;
    for (;;)
    {
        u8 op;
        check (RdByte (v, & op));
        if (op == 0x0b) break;
        u8 t;
        switch (op)
        {
        case 0x41: { i64 x; check (RdS (v, & x, 32)); t = T_I32; break; }
        case 0x42: { i64 x; check (RdS (v, & x, 64)); t = T_I64; break; }
        case 0x43: if (v->end - v->p < 4) fail ("unexpected end"); v->p += 4; t = T_F32; break;
        case 0x44: if (v->end - v->p < 8) fail ("unexpected end"); v->p += 8; t = T_F64; break;
        case 0xd0: check (RdRefType (v, & t)); break;
        case 0xd2:
        {
            u32 f;
            check (RdU32 (v, & f));
            if (f >= v->numFuncs) fail ("unknown function");
            if (not v->refs)
            {
                v->refs = m3_AllocArray (u8, v->numFuncs);
                if (not v->refs) fail (m3Err_mallocFailed);
            }
            v->refs [f] = 1;
            t = T_FUNCREF;
            break;
        }
        case 0x23:
        {
            u32 g;
            check (RdU32 (v, & g));
            // constant expressions see only imported globals
            if (g >= v->numImportedGlobals) fail ("unknown global");
            if (v->globals [g].mutable) fail ("constant expression required");
            t = v->globals [g].type;
            break;
        }
        default:
            fail ("constant expression required");
        }
        if (depth >= 1) fail ("type mismatch");
        stack [depth++] = t;
    }
    if (depth != 1 or stack [0] != i_type) fail ("type mismatch");
    _catch: return result;
}

// --- function bodies: the validation algorithm --------------------------------------------

static M3Result  PushVal  (V * v, u8 t)
{
    M3Result r = Grow ((void **) & v->vals, v->numVals, & v->capVals, 1);
    if (r) return r;
    v->vals [v->numVals++] = t;
    return m3Err_none;
}

static M3Result  PopVal  (V * v, u8 * o)
{
    VFrame * f = & v->ctrls [v->numCtrls - 1];
    if (v->numVals == f->height)
    {
        if (f->unreachable) { * o = T_UNKNOWN; return m3Err_none; }
        return "type mismatch";
    }
    * o = v->vals [--v->numVals];
    return m3Err_none;
}

static M3Result  PopExpect  (V * v, u8 i_expect)
{
    u8 actual;
    M3Result r = PopVal (v, & actual);
    if (r) return r;
    if (actual != i_expect and actual != T_UNKNOWN and i_expect != T_UNKNOWN) return "type mismatch";
    return m3Err_none;
}

static M3Result  PushVals  (V * v, const u8 * t, u32 n)
{
    for (u32 i = 0; i < n; ++i) { M3Result r = PushVal (v, t [i]); if (r) return r; }
    return m3Err_none;
}

static M3Result  PopVals  (V * v, const u8 * t, u32 n)
{
    for (u32 i = n; i > 0; --i) { M3Result r = PopExpect (v, t [i - 1]); if (r) return r; }
    return m3Err_none;
}

static M3Result  PushCtrl  (V * v, u8 op, const u8 * in, u32 nIn, const u8 * out, u32 nOut)
{
    M3Result r = Grow ((void **) & v->ctrls, v->numCtrls, & v->capCtrls, sizeof (VFrame));
    if (r) return r;
    VFrame * f = & v->ctrls [v->numCtrls++];
    f->opcode = op; f->startTypes = in; f->numStart = nIn; f->endTypes = out; f->numEnd = nOut;
    f->height = v->numVals; f->unreachable = false;
    return PushVals (v, in, nIn);
}

static M3Result  PopCtrl  (V * v, VFrame * o)
{
    if (v->numCtrls == 0) return "type mismatch";
    VFrame f = v->ctrls [v->numCtrls - 1];
    M3Result r = PopVals (v, f.endTypes, f.numEnd);
    if (r) return r;
    if (v->numVals != f.height) return "type mismatch";
    v->numCtrls--;
    * o = f;
    return m3Err_none;
}

static void  LabelTypes  (VFrame * f, const u8 ** o_types, u32 * o_n)
{
    if (f->opcode == 0x03) { * o_types = f->startTypes; * o_n = f->numStart; }
    else                   { * o_types = f->endTypes;   * o_n = f->numEnd; }
}

static void  Unreachable  (V * v)
{
    VFrame * f = & v->ctrls [v->numCtrls - 1];
    v->numVals = f->height;
    f->unreachable = true;
}

static M3Result  RdBlockType  (V * v, const u8 ** o_in, u32 * o_nIn, const u8 ** o_out, u32 * o_nOut)
{
    M3Result result = m3Err_none;
    if (v->p >= v->end) fail ("unexpected end");
    u8 b = * v->p;
    * o_in = NULL; * o_nIn = 0;
    if (b == 0x40) { v->p++; * o_out = NULL; * o_nOut = 0; }
    else if (IsValType (b)) { * o_out = v->p++; * o_nOut = 1; }    // the type byte in the binary
    else
    {
        i64 x;
        check (RdS (v, & x, 33));
        if (x < 0 or (u64) x >= v->numTypes) fail ("unknown type");
        VType * t = & v->types [x];
        * o_in = t->params; * o_nIn = t->numParams;
        * o_out = t->results; * o_nOut = t->numResults;
    }
    _catch: return result;
}

static M3Result  RdMemArg  (V * v, u32 i_naturalAlignLog2)
{
    M3Result result = m3Err_none;
    u32 align, offset;
    check (RdU32 (v, & align));
    check (RdU32 (v, & offset));
    if (align >= 32) fail ("malformed memop flags");
    if (align > i_naturalAlignLog2) fail ("alignment must not be larger than natural");
    if (v->numMemories == 0) fail ("unknown memory 0");
    _catch: return result;
}

static M3Result  RdLabel  (V * v, u32 * o)
{
    M3Result result = m3Err_none;
    check (RdU32 (v, o));
    if (* o >= v->numCtrls) fail ("unknown label");
    _catch: return result;
}

static M3Result  RdTableIndex  (V * v, u32 * o)
{
    M3Result result = m3Err_none;
    check (RdU32 (v, o));
    if (* o >= v->numTables) fail ("unknown table");
    _catch: return result;
}

static M3Result  RdZeroByte  (V * v)
{
    M3Result result = m3Err_none;
    u8 b;
    check (RdByte (v, & b));
    if (b != 0) fail ("zero byte expected");
    _catch: return result;
}

// numeric opcodes 0x45..0xc4: operand and result types
static bool  NumericSig  (u8 op, u8 * in1, u8 * in2, u8 * out)
{
    * in2 = 0;
    if (op == 0x45) { * in1 = T_I32; * out = T_I32; return true; }                             // i32.eqz
    if (op >= 0x46 and op <= 0x4f) { * in1 = * in2 = T_I32; * out = T_I32; return true; }      // i32 compare
    if (op == 0x50) { * in1 = T_I64; * out = T_I32; return true; }                             // i64.eqz
    if (op >= 0x51 and op <= 0x5a) { * in1 = * in2 = T_I64; * out = T_I32; return true; }
    if (op >= 0x5b and op <= 0x60) { * in1 = * in2 = T_F32; * out = T_I32; return true; }
    if (op >= 0x61 and op <= 0x66) { * in1 = * in2 = T_F64; * out = T_I32; return true; }
    if (op >= 0x67 and op <= 0x69) { * in1 = T_I32; * out = T_I32; return true; }              // clz ctz popcnt
    if (op >= 0x6a and op <= 0x78) { * in1 = * in2 = T_I32; * out = T_I32; return true; }
    if (op >= 0x79 and op <= 0x7b) { * in1 = T_I64; * out = T_I64; return true; }
    if (op >= 0x7c and op <= 0x8a) { * in1 = * in2 = T_I64; * out = T_I64; return true; }
    if (op >= 0x8b and op <= 0x91) { * in1 = T_F32; * out = T_F32; return true; }
    if (op >= 0x92 and op <= 0x98) { * in1 = * in2 = T_F32; * out = T_F32; return true; }
    if (op >= 0x99 and op <= 0x9f) { * in1 = T_F64; * out = T_F64; return true; }
    if (op >= 0xa0 and op <= 0xa6) { * in1 = * in2 = T_F64; * out = T_F64; return true; }
    switch (op)
    {
    case 0xa7: * in1 = T_I64; * out = T_I32; return true;                     // i32.wrap_i64
    case 0xa8: case 0xa9: * in1 = T_F32; * out = T_I32; return true;
    case 0xaa: case 0xab: * in1 = T_F64; * out = T_I32; return true;
    case 0xac: case 0xad: * in1 = T_I32; * out = T_I64; return true;
    case 0xae: case 0xaf: * in1 = T_F32; * out = T_I64; return true;
    case 0xb0: case 0xb1: * in1 = T_F64; * out = T_I64; return true;
    case 0xb2: case 0xb3: * in1 = T_I32; * out = T_F32; return true;
    case 0xb4: case 0xb5: * in1 = T_I64; * out = T_F32; return true;
    case 0xb6: * in1 = T_F64; * out = T_F32; return true;
    case 0xb7: case 0xb8: * in1 = T_I32; * out = T_F64; return true;
    case 0xb9: case 0xba: * in1 = T_I64; * out = T_F64; return true;
    case 0xbb: * in1 = T_F32; * out = T_F64; return true;
    case 0xbc: * in1 = T_F32; * out = T_I32; return true;
    case 0xbd: * in1 = T_F64; * out = T_I64; return true;
    case 0xbe: * in1 = T_I32; * out = T_F32; return true;
    case 0xbf: * in1 = T_I64; * out = T_F64; return true;
    case 0xc0: case 0xc1: * in1 = T_I32; * out = T_I32; return true;
    case 0xc2: case 0xc3: case 0xc4: * in1 = T_I64; * out = T_I64; return true;
    }
    return false;
}

static M3Result  ValidateBody  (V * v, u32 i_funcIndex, const u8 * i_bodyEnd)
{
    M3Result result = m3Err_none;
    VType * ft = & v->types [v->funcTypes [i_funcIndex]];

    // locals: parameters, then the declared ones
    u32 numGroups;
    u64 total = ft->numParams;
    const u8 * save = v->p;
    check (RdU32 (v, & numGroups));
    for (u32 i = 0; i < numGroups; ++i)
    {
        u32 n; u8 t;
        check (RdU32 (v, & n));
        check (RdValType (v, & t));
        total += n;
        if (total > MAX_LOCALS) fail ("too many locals");
    }
    m3_Free (v->locals);
    v->locals = m3_AllocArray (u8, total ? total : 1);
    if (not v->locals) fail (m3Err_mallocFailed);
    v->numLocals = (u32) total;
    memcpy (v->locals, ft->params, ft->numParams);
    v->p = save;
    check (RdU32 (v, & numGroups));
    {
        u32 at = ft->numParams;
        for (u32 i = 0; i < numGroups; ++i)
        {
            u32 n; u8 t;
            check (RdU32 (v, & n));
            check (RdValType (v, & t));
            memset (v->locals + at, t, n);
            at += n;
        }
    }

    v->numVals = 0;
    v->numCtrls = 0;
    check (PushCtrl (v, 0x02, NULL, 0, ft->results, ft->numResults));

    while (v->numCtrls)
    {
        if (v->p >= i_bodyEnd) fail ("unexpected end");
        u8 op = * v->p++;
        u8 a, b, t;
        u32 x, y;
        VFrame frame;

        switch (op)
        {
        case 0x00: Unreachable (v); break;
        case 0x01: break;
        case 0x02: case 0x03: case 0x04:                        // block loop if
        {
            const u8 * in; u32 nIn; const u8 * out; u32 nOut;
            check (RdBlockType (v, & in, & nIn, & out, & nOut));
            if (op == 0x04) check (PopExpect (v, T_I32));
            check (PopVals (v, in, nIn));
            check (PushCtrl (v, op, in, nIn, out, nOut));
            break;
        }
        case 0x05:                                              // else
            check (PopCtrl (v, & frame));
            if (frame.opcode != 0x04) fail ("else without if");
            check (PushCtrl (v, 0x05, frame.startTypes, frame.numStart, frame.endTypes, frame.numEnd));
            break;
        case 0x0b:                                              // end
            check (PopCtrl (v, & frame));
            // an if without else must have matching parameters and results
            if (frame.opcode == 0x04)
            {
                if (frame.numStart != frame.numEnd or (frame.numEnd and memcmp (frame.startTypes, frame.endTypes, frame.numEnd)))
                    fail ("type mismatch");
            }
            check (PushVals (v, frame.endTypes, frame.numEnd));
            break;
        case 0x0c:                                              // br
        {
            const u8 * lt; u32 n;
            check (RdLabel (v, & x));
            LabelTypes (& v->ctrls [v->numCtrls - 1 - x], & lt, & n);
            check (PopVals (v, lt, n));
            Unreachable (v);
            break;
        }
        case 0x0d:                                              // br_if
        {
            const u8 * lt; u32 n;
            check (RdLabel (v, & x));
            check (PopExpect (v, T_I32));
            LabelTypes (& v->ctrls [v->numCtrls - 1 - x], & lt, & n);
            check (PopVals (v, lt, n));
            check (PushVals (v, lt, n));
            break;
        }
        case 0x0e:                                              // br_table
        {
            u32 count;
            check (RdU32 (v, & count));
            if (count > (u32) (i_bodyEnd - v->p)) fail ("unexpected end");
            const u8 * targets = v->p;
            for (u32 i = 0; i <= count; ++i) check (RdLabel (v, & x));      // x = default
            check (PopExpect (v, T_I32));
            const u8 * dt; u32 dn;
            LabelTypes (& v->ctrls [v->numCtrls - 1 - x], & dt, & dn);
            const u8 * after = v->p;
            v->p = targets;
            for (u32 i = 0; i < count; ++i)
            {
                const u8 * lt; u32 n;
                check (RdU32 (v, & y));
                LabelTypes (& v->ctrls [v->numCtrls - 1 - y], & lt, & n);
                if (n != dn) fail ("type mismatch");
                // pop and re-push with this label's types (checks each one)
                u32 height = v->numVals;
                u8 popped [64];
                if (n > 64) fail ("type mismatch");
                for (u32 k = n; k > 0; --k)
                {
                    check (PopVal (v, & popped [k - 1]));
                    if (popped [k - 1] != lt [k - 1] and popped [k - 1] != T_UNKNOWN) fail ("type mismatch");
                }
                for (u32 k = 0; k < n; ++k) check (PushVal (v, popped [k]));
                (void) height;
            }
            v->p = after;
            check (PopVals (v, dt, dn));
            Unreachable (v);
            break;
        }
        case 0x0f:                                              // return
            check (PopVals (v, v->ctrls [0].endTypes, v->ctrls [0].numEnd));
            Unreachable (v);
            break;
        case 0x10:                                              // call
        {
            check (RdU32 (v, & x));
            if (x >= v->numFuncs) fail ("unknown function");
            VType * ct = & v->types [v->funcTypes [x]];
            check (PopVals (v, ct->params, ct->numParams));
            check (PushVals (v, ct->results, ct->numResults));
            break;
        }
        case 0x11:                                              // call_indirect
        {
            check (RdU32 (v, & y));
            if (y >= v->numTypes) fail ("unknown type");
            check (RdTableIndex (v, & x));
            if (v->tableTypes [x] != T_FUNCREF) fail ("type mismatch");
            check (PopExpect (v, T_I32));
            VType * ct = & v->types [y];
            check (PopVals (v, ct->params, ct->numParams));
            check (PushVals (v, ct->results, ct->numResults));
            break;
        }
        case 0x1a: check (PopVal (v, & a)); break;              // drop
        case 0x1b:                                              // select
            check (PopExpect (v, T_I32));
            check (PopVal (v, & a));
            check (PopVal (v, & b));
            if (not (IsNum (a) or a == T_V128 or a == T_UNKNOWN) or not (IsNum (b) or b == T_V128 or b == T_UNKNOWN))
                fail ("type mismatch");
            if (a != b and a != T_UNKNOWN and b != T_UNKNOWN) fail ("type mismatch");
            check (PushVal (v, a == T_UNKNOWN ? b : a));
            break;
        case 0x1c:                                              // select t
        {
            u32 n;
            check (RdU32 (v, & n));
            if (n != 1) fail ("invalid result arity");
            check (RdValType (v, & t));
            check (PopExpect (v, T_I32));
            check (PopExpect (v, t));
            check (PopExpect (v, t));
            check (PushVal (v, t));
            break;
        }
        case 0x20: case 0x21: case 0x22:                        // local.get/set/tee
            check (RdU32 (v, & x));
            if (x >= v->numLocals) fail ("unknown local");
            t = v->locals [x];
            if (op == 0x20) check (PushVal (v, t));
            else
            {
                check (PopExpect (v, t));
                if (op == 0x22) check (PushVal (v, t));
            }
            break;
        case 0x23: case 0x24:                                   // global.get/set
            check (RdU32 (v, & x));
            if (x >= v->numGlobals) fail ("unknown global");
            t = v->globals [x].type;
            if (op == 0x23) check (PushVal (v, t));
            else
            {
                if (not v->globals [x].mutable) fail ("global is immutable");
                check (PopExpect (v, t));
            }
            break;
        case 0x25: case 0x26:                                   // table.get/set
            check (RdTableIndex (v, & x));
            t = v->tableTypes [x];
            if (op == 0x25) { check (PopExpect (v, T_I32)); check (PushVal (v, t)); }
            else { check (PopExpect (v, t)); check (PopExpect (v, T_I32)); }
            break;
        case 0x28: case 0x2c: case 0x2d: case 0x2e: case 0x2f:  // i32 loads
            check (RdMemArg (v, op == 0x28 ? 2 : (op <= 0x2d ? 0 : 1)));
            check (PopExpect (v, T_I32)); check (PushVal (v, T_I32)); break;
        case 0x29: case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35:    // i64 loads
            check (RdMemArg (v, op == 0x29 ? 3 : (op <= 0x31 ? 0 : (op <= 0x33 ? 1 : 2))));
            check (PopExpect (v, T_I32)); check (PushVal (v, T_I64)); break;
        case 0x2a: check (RdMemArg (v, 2)); check (PopExpect (v, T_I32)); check (PushVal (v, T_F32)); break;
        case 0x2b: check (RdMemArg (v, 3)); check (PopExpect (v, T_I32)); check (PushVal (v, T_F64)); break;
        case 0x36: case 0x3a: case 0x3b:                        // i32 stores
            check (RdMemArg (v, op == 0x36 ? 2 : (op == 0x3a ? 0 : 1)));
            check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32)); break;
        case 0x37: case 0x3c: case 0x3d: case 0x3e:             // i64 stores
            check (RdMemArg (v, op == 0x37 ? 3 : (op == 0x3c ? 0 : (op == 0x3d ? 1 : 2))));
            check (PopExpect (v, T_I64)); check (PopExpect (v, T_I32)); break;
        case 0x38: check (RdMemArg (v, 2)); check (PopExpect (v, T_F32)); check (PopExpect (v, T_I32)); break;
        case 0x39: check (RdMemArg (v, 3)); check (PopExpect (v, T_F64)); check (PopExpect (v, T_I32)); break;
        case 0x3f: case 0x40:                                   // memory.size/grow
            check (RdZeroByte (v));
            if (v->numMemories == 0) fail ("unknown memory");
            if (op == 0x40) check (PopExpect (v, T_I32));
            check (PushVal (v, T_I32));
            break;
        case 0x41: { i64 c; check (RdS (v, & c, 32)); check (PushVal (v, T_I32)); break; }
        case 0x42: { i64 c; check (RdS (v, & c, 64)); check (PushVal (v, T_I64)); break; }
        case 0x43: if (i_bodyEnd - v->p < 4) fail ("unexpected end"); v->p += 4; check (PushVal (v, T_F32)); break;
        case 0x44: if (i_bodyEnd - v->p < 8) fail ("unexpected end"); v->p += 8; check (PushVal (v, T_F64)); break;
        case 0xd0: check (RdRefType (v, & t)); check (PushVal (v, t)); break;      // ref.null
        case 0xd1:                                              // ref.is_null
            check (PopVal (v, & a));
            if (not IsRef (a) and a != T_UNKNOWN) fail ("type mismatch");
            check (PushVal (v, T_I32));
            break;
        case 0xd2:                                              // ref.func
            check (RdU32 (v, & x));
            if (x >= v->numFuncs) fail ("unknown function");
            if (not v->refs [x]) fail ("undeclared function reference");
            check (PushVal (v, T_FUNCREF));
            break;
        case 0xfc:
        {
            u32 sub;
            check (RdU32 (v, & sub));
            switch (sub)
            {
            case 0: case 1: check (PopExpect (v, T_F32)); check (PushVal (v, T_I32)); break;
            case 2: case 3: check (PopExpect (v, T_F64)); check (PushVal (v, T_I32)); break;
            case 4: case 5: check (PopExpect (v, T_F32)); check (PushVal (v, T_I64)); break;
            case 6: case 7: check (PopExpect (v, T_F64)); check (PushVal (v, T_I64)); break;
            case 8:                                             // memory.init
                check (RdU32 (v, & x));
                check (RdZeroByte (v));
                if (v->numMemories == 0) fail ("unknown memory 0");
                if (not v->hasDataCount) fail ("data count section required");
                if (x >= v->dataCount) fail ("unknown data segment");
                check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32));
                break;
            case 9:                                             // data.drop
                check (RdU32 (v, & x));
                if (not v->hasDataCount) fail ("data count section required");
                if (x >= v->dataCount) fail ("unknown data segment");
                break;
            case 10:                                            // memory.copy
                check (RdZeroByte (v)); check (RdZeroByte (v));
                if (v->numMemories == 0) fail ("unknown memory 0");
                check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32));
                break;
            case 11:                                            // memory.fill
                check (RdZeroByte (v));
                if (v->numMemories == 0) fail ("unknown memory 0");
                check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32));
                break;
            case 12:                                            // table.init elem table
                check (RdU32 (v, & y));
                check (RdTableIndex (v, & x));
                if (y >= v->numElems) fail ("unknown elem segment");
                if (v->elemTypes [y] != v->tableTypes [x]) fail ("type mismatch");
                check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32));
                break;
            case 13:                                            // elem.drop
                check (RdU32 (v, & y));
                if (y >= v->numElems) fail ("unknown elem segment");
                break;
            case 14:                                            // table.copy dest src
                check (RdTableIndex (v, & x));
                check (RdTableIndex (v, & y));
                if (v->tableTypes [x] != v->tableTypes [y]) fail ("type mismatch");
                check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32)); check (PopExpect (v, T_I32));
                break;
            case 15:                                            // table.grow
                check (RdTableIndex (v, & x));
                check (PopExpect (v, T_I32)); check (PopExpect (v, v->tableTypes [x])); check (PushVal (v, T_I32));
                break;
            case 16:                                            // table.size
                check (RdTableIndex (v, & x));
                check (PushVal (v, T_I32));
                break;
            case 17:                                            // table.fill
                check (RdTableIndex (v, & x));
                check (PopExpect (v, T_I32)); check (PopExpect (v, v->tableTypes [x])); check (PopExpect (v, T_I32));
                break;
            default:
                fail ("illegal opcode");
            }
            break;
        }
        case 0xfd:                                              // SIMD: not supported, see the top
            v->p = i_bodyEnd;
            goto _catch;
        default:
        {
            u8 in1, in2, out;
            if (not NumericSig (op, & in1, & in2, & out)) fail ("illegal opcode");
            if (in2) check (PopExpect (v, in2));
            check (PopExpect (v, in1));
            check (PushVal (v, out));
        }
        }
    }
    if (v->p != i_bodyEnd) fail ("END opcode expected");

    _catch: return result;
}

// --- the module ---------------------------------------------------------------------------

M3Result  m3_ValidateModule  (const u8 * i_bytes, u32 i_size)
{
    M3Result result = m3Err_none;
    V vv; V * v = & vv;
    memset (v, 0, sizeof (V));
    v->p = i_bytes;
    v->end = i_bytes + i_size;

    u32 numFuncDecls = 0;
    bool haveFuncSection = false, haveCodeSection = false;
    u32 numDataSegments = 0;
    bool haveDataSection = false;
    const u8 * codeSection = NULL; const u8 * codeEnd = NULL;
    u32 numExports = 0;
    struct { const u8 * name; u32 len; } * exportNames = NULL;

    if (i_size < 4 or memcmp (i_bytes, "\0asm", 4) != 0) fail ("magic header not detected");
    if (i_size < 8) fail ("unexpected end");
    if (memcmp (i_bytes + 4, "\1\0\0\0", 4) != 0) fail ("unknown binary version");
    v->p += 8;

    // section order (2.0): type import function table memory global export start element datacount code data
    static const u8 order [13] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 10 };
    u8 last = 0;

    while (v->p < v->end)
    {
        u8 id;
        u32 size;
        check (RdByte (v, & id));
        if (id > 12) fail ("malformed section id");
        check (RdU32 (v, & size));
        if (size > (u32) (v->end - v->p)) fail ("section size mismatch");
        const u8 * sectionEnd = v->p + size;
        const u8 * savedEnd = v->end;
        v->end = sectionEnd;

        if (id != 0)
        {
            if (order [id] <= last) fail ("unexpected content after last section");
            last = order [id];
        }

        u32 n;
        switch (id)
        {
        case 0:                                                 // custom: only its name is checked
            check (RdName (v));
            v->p = sectionEnd;
            break;
        case 1:
            check (RdU32 (v, & n));
            if (n > MAX_TYPES) fail ("too many types");
            v->types = m3_AllocArray (VType, n ? n : 1);
            if (not v->types) fail (m3Err_mallocFailed);
            for (u32 i = 0; i < n; ++i)
            {
                u8 form;
                check (RdByte (v, & form));
                if (form != 0x60) fail ("integer representation too long");
                VType * t = & v->types [i];
                check (RdU32 (v, & t->numParams));
                if (t->numParams > (u32) (v->end - v->p)) fail ("unexpected end");
                t->params = v->p;
                for (u32 k = 0; k < t->numParams; ++k) { u8 vt; check (RdValType (v, & vt)); }
                check (RdU32 (v, & t->numResults));
                if (t->numResults > (u32) (v->end - v->p)) fail ("unexpected end");
                t->results = v->p;
                for (u32 k = 0; k < t->numResults; ++k) { u8 vt; check (RdValType (v, & vt)); }
            }
            v->numTypes = n;
            break;
        case 2:
            check (RdU32 (v, & n));
            for (u32 i = 0; i < n; ++i)
            {
                check (RdName (v));
                check (RdName (v));
                u8 kind;
                check (RdByte (v, & kind));
                switch (kind)
                {
                case 0:
                {
                    u32 t;
                    check (RdU32 (v, & t));
                    if (t >= v->numTypes) fail ("unknown type");
                    {
                        u32 * a = m3_ReallocArray (u32, v->funcTypes, v->numFuncs + 1, v->numFuncs);
                        if (not a) fail (m3Err_mallocFailed);
                        v->funcTypes = a;
                    }
                    v->funcTypes [v->numFuncs++] = t;
                    v->numImportedFuncs++;
                    break;
                }
                case 1:
                {
                    u8 rt; u32 mn, mx; bool hm;
                    check (RdRefType (v, & rt));
                    check (RdLimits (v, & mn, & mx, & hm, 0xffffffffu, "table size"));
                    u8 * a = m3_ReallocArray (u8, v->tableTypes, v->numTables + 1, v->numTables);
                    if (not a) fail (m3Err_mallocFailed);
                    v->tableTypes = a;
                    v->tableTypes [v->numTables++] = rt;
                    break;
                }
                case 2:
                {
                    u32 mn, mx; bool hm;
                    check (RdLimits (v, & mn, & mx, & hm, MAX_PAGES, "memory size must be at most 65536 pages (4GiB)"));
                    v->numMemories++;
                    break;
                }
                case 3:
                {
                    u8 gt, mut;
                    check (RdValType (v, & gt));
                    check (RdByte (v, & mut));
                    if (mut > 1) fail ("malformed mutability");
                    VGlobal * a = m3_ReallocArray (VGlobal, v->globals, v->numGlobals + 1, v->numGlobals);
                    if (not a) fail (m3Err_mallocFailed);
                    v->globals = a;
                    v->globals [v->numGlobals].type = gt;
                    v->globals [v->numGlobals].mutable = mut;
                    v->numGlobals++;
                    v->numImportedGlobals++;
                    break;
                }
                default:
                    fail ("malformed import kind");
                }
            }
            break;
        case 3:
        {
            haveFuncSection = true;
            check (RdU32 (v, & n));
            if (n > (u32) (v->end - v->p)) fail ("unexpected end");
            u32 * a = m3_ReallocArray (u32, v->funcTypes, v->numFuncs + n, v->numFuncs);
            if (not a and v->numFuncs + n) fail (m3Err_mallocFailed);
            v->funcTypes = a;
            for (u32 i = 0; i < n; ++i)
            {
                u32 t;
                check (RdU32 (v, & t));
                if (t >= v->numTypes) fail ("unknown type");
                v->funcTypes [v->numFuncs++] = t;
            }
            numFuncDecls = n;
            break;
        }
        case 4:
            check (RdU32 (v, & n));
            for (u32 i = 0; i < n; ++i)
            {
                u8 rt; u32 mn, mx; bool hm;
                check (RdRefType (v, & rt));
                check (RdLimits (v, & mn, & mx, & hm, 0xffffffffu, "table size"));
                u8 * a = m3_ReallocArray (u8, v->tableTypes, v->numTables + 1, v->numTables);
                if (not a) fail (m3Err_mallocFailed);
                v->tableTypes = a;
                v->tableTypes [v->numTables++] = rt;
            }
            break;
        case 5:
            check (RdU32 (v, & n));
            for (u32 i = 0; i < n; ++i)
            {
                u32 mn, mx; bool hm;
                check (RdLimits (v, & mn, & mx, & hm, MAX_PAGES, "memory size must be at most 65536 pages (4GiB)"));
                v->numMemories++;
            }
            break;
        case 6:
        {
            check (RdU32 (v, & n));
            // function references in global initializers count for C.refs;
            // C.refs must exist before any ref.func: allocate it now
            if (not v->refs)
            {
                v->refs = m3_AllocArray (u8, v->numFuncs ? v->numFuncs : 1);
                if (not v->refs) fail (m3Err_mallocFailed);
            }
            for (u32 i = 0; i < n; ++i)
            {
                u8 gt, mut;
                check (RdValType (v, & gt));
                check (RdByte (v, & mut));
                if (mut > 1) fail ("malformed mutability");
                check (ValidateConstExpr (v, gt));
                VGlobal * a = m3_ReallocArray (VGlobal, v->globals, v->numGlobals + 1, v->numGlobals);
                if (not a) fail (m3Err_mallocFailed);
                v->globals = a;
                v->globals [v->numGlobals].type = gt;
                v->globals [v->numGlobals].mutable = mut;
                v->numGlobals++;
            }
            break;
        }
        case 7:
            if (not v->refs)
            {
                v->refs = m3_AllocArray (u8, v->numFuncs ? v->numFuncs : 1);
                if (not v->refs) fail (m3Err_mallocFailed);
            }
            check (RdU32 (v, & n));
            if (n > (u32) (v->end - v->p)) fail ("unexpected end");
            exportNames = m3_Malloc ("validator", (size_t) (n ? n : 1) * sizeof (* exportNames));
            if (not exportNames) fail (m3Err_mallocFailed);
            for (u32 i = 0; i < n; ++i)
            {
                const u8 * nameStart = v->p;
                check (RdName (v));
                {
                    const u8 * q = nameStart; V tmp = * v; tmp.p = q; u32 len;
                    check (RdU32 (& tmp, & len));
                    exportNames [i].name = tmp.p; exportNames [i].len = len;
                    for (u32 k = 0; k < i; ++k)
                        if (exportNames [k].len == len and memcmp (exportNames [k].name, tmp.p, len) == 0)
                            fail ("duplicate export name");
                }
                u8 kind; u32 index;
                check (RdByte (v, & kind));
                check (RdU32 (v, & index));
                switch (kind)
                {
                case 0: if (index >= v->numFuncs) fail ("unknown function"); v->refs [index] = 1; break;
                case 1: if (index >= v->numTables) fail ("unknown table"); break;
                case 2: if (index >= v->numMemories) fail ("unknown memory"); break;
                case 3: if (index >= v->numGlobals) fail ("unknown global"); break;
                default: fail ("malformed export kind");
                }
            }
            numExports = n;
            break;
        case 8:
        {
            u32 f;
            check (RdU32 (v, & f));
            if (f >= v->numFuncs) fail ("unknown function");
            VType * t = & v->types [v->funcTypes [f]];
            if (t->numParams or t->numResults) fail ("start function");
            break;
        }
        case 9:
        {
            if (not v->refs)
            {
                v->refs = m3_AllocArray (u8, v->numFuncs ? v->numFuncs : 1);
                if (not v->refs) fail (m3Err_mallocFailed);
            }
            check (RdU32 (v, & n));
            v->elemTypes = m3_AllocArray (u8, n ? n : 1);
            if (not v->elemTypes) fail (m3Err_mallocFailed);
            for (u32 i = 0; i < n; ++i)
            {
                u32 flags;
                check (RdU32 (v, & flags));
                if (flags > 7) fail ("malformed elements segment kind");
                u32 table = 0;
                u8 et = T_FUNCREF;
                bool active = not (flags & 1);
                if (active)
                {
                    if (flags & 2) check (RdU32 (v, & table));
                    if (table >= v->numTables) fail ("unknown table");
                    check (ValidateConstExpr (v, T_I32));
                }
                if (flags & 3)
                {
                    if (flags & 4) check (RdRefType (v, & et));
                    else
                    {
                        u8 kind;
                        check (RdByte (v, & kind));
                        if (kind != 0) fail ("malformed element kind");
                    }
                }
                u32 count;
                check (RdU32 (v, & count));
                if (count > (u32) (v->end - v->p)) fail ("unexpected end");
                for (u32 e = 0; e < count; ++e)
                {
                    if (flags & 4) check (ValidateConstExpr (v, et));
                    else
                    {
                        u32 f;
                        check (RdU32 (v, & f));
                        if (f >= v->numFuncs) fail ("unknown function");
                        v->refs [f] = 1;
                    }
                }
                if (active and v->tableTypes [table] != et) fail ("type mismatch");
                v->elemTypes [i] = et;
            }
            v->numElems = n;
            break;
        }
        case 12:
            check (RdU32 (v, & v->dataCount));
            v->hasDataCount = true;
            break;
        case 10:
            haveCodeSection = true;
            check (RdU32 (v, & n));
            if (n != numFuncDecls) fail ("function and code section have inconsistent lengths");
            codeSection = v->p;
            codeEnd = sectionEnd;
            v->p = sectionEnd;                      // bodies are checked after the data section
            break;
        case 11:
            haveDataSection = true;
            check (RdU32 (v, & n));
            if (v->hasDataCount and n != v->dataCount) fail ("data count and data section have inconsistent lengths");
            for (u32 i = 0; i < n; ++i)
            {
                u32 flags;
                check (RdU32 (v, & flags));
                if (flags > 2) fail ("malformed data segment kind");
                if (flags != 1)
                {
                    u32 memory = 0;
                    if (flags == 2) check (RdU32 (v, & memory));
                    if (memory >= v->numMemories) fail ("unknown memory");
                    check (ValidateConstExpr (v, T_I32));
                }
                u32 len;
                check (RdU32 (v, & len));
                if (len > (u32) (v->end - v->p)) fail ("unexpected end of section or function");
                v->p += len;
            }
            numDataSegments = n;
            break;
        }

        if (v->p != sectionEnd) fail ("section size mismatch");
        v->end = savedEnd;
    }

    if (v->numMemories > 1) fail ("multiple memories");     // WebAssembly 2.0: one memory, imported or defined
    if (haveFuncSection != haveCodeSection and numFuncDecls) fail ("function and code section have inconsistent lengths");
    if (v->hasDataCount and not haveDataSection and v->dataCount) fail ("data count and data section have inconsistent lengths");
    (void) numDataSegments; (void) numExports;

    if (not v->refs)
    {
        v->refs = m3_AllocArray (u8, v->numFuncs ? v->numFuncs : 1);
        if (not v->refs) fail (m3Err_mallocFailed);
    }

    // function bodies, now that every section is known
    if (codeSection)
    {
        const u8 * savedEnd = v->end;
        v->p = codeSection;
        v->end = codeEnd;
        for (u32 i = 0; i < numFuncDecls; ++i)
        {
            u32 size;
            check (RdU32 (v, & size));
            if (size > (u32) (v->end - v->p)) fail ("unexpected end of section or function");
            const u8 * bodyEnd = v->p + size;
            const u8 * outerEnd = v->end;
            v->end = bodyEnd;
            check (ValidateBody (v, v->numImportedFuncs + i, bodyEnd));
            v->p = bodyEnd;
            v->end = outerEnd;
        }
        v->end = savedEnd;
    }

    _catch:
    m3_Free (v->types);
    m3_Free (v->funcTypes);
    m3_Free (v->tableTypes);
    m3_Free (v->globals);
    m3_Free (v->elemTypes);
    m3_Free (v->refs);
    m3_Free (v->vals);
    m3_Free (v->ctrls);
    m3_Free (v->locals);
    m3_Free (exportNames);
    return result;
}
