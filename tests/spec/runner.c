// SPDX-License-Identifier: ISC
// WebAssembly spec test runner for w4native's wasm3 (development only).
//
//   spec-runner FILE.json [--verbose]
//
// FILE.json is a .wast script converted by wabt's wast2json or wasm-tools
// json-from-wast (scripts/spec-tests.sh does that); the modules it names
// are read from the same folder. Prints one summary line per file:
//
//   SPEC file.json passed N failed N skipped N
//
// and the failures (line numbers refer to the .wast file). Exit status 1
// when anything failed.
//
// All module instances live in one wasm3 runtime, like the spec's store; a
// memory, global or function imported from a registered instance is linked
// to that instance's export (m3_LinkMemory, m3_LinkGlobal,
// m3_LinkWasmFunction).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m3_env.h"
#include "m3_function.h"
#include "m3_compile.h"
#include "m3_exec_defs.h"
#include "wasm3.h"

// --- a small JSON reader ------------------------------------------------------

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;

typedef struct Json Json;
struct Json {
    JType   type;
    char*   str;            // J_STR; also object member name in key
    size_t  len;            // J_STR: length (strings may contain NUL)
    double  num;
    Json**  items;          // J_ARR, J_OBJ
    char**  keys;           // J_OBJ
    int     count;
};

static const char* jp;

static void jskip (void) {
    while (*jp == ' ' || *jp == '\n' || *jp == '\r' || *jp == '\t') jp++;
}

static Json* jnew (JType t) {
    Json* j = calloc(1, sizeof(Json));
    j->type = t;
    return j;
}

static void jput (char** out, size_t* len, size_t* cap, unsigned cp) {
    char buf[4];
    int n;
    if (cp < 0x80) { buf[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { buf[0] = (char)(0xc0 | cp >> 6); buf[1] = (char)(0x80 | (cp & 63)); n = 2; }
    else if (cp < 0x10000) { buf[0] = (char)(0xe0 | cp >> 12); buf[1] = (char)(0x80 | (cp >> 6 & 63)); buf[2] = (char)(0x80 | (cp & 63)); n = 3; }
    else { buf[0] = (char)(0xf0 | cp >> 18); buf[1] = (char)(0x80 | (cp >> 12 & 63)); buf[2] = (char)(0x80 | (cp >> 6 & 63)); buf[3] = (char)(0x80 | (cp & 63)); n = 4; }
    if (*len + n + 1 > *cap) *out = realloc(*out, *cap = (*cap + n + 1) * 2);
    memcpy(*out + *len, buf, n);
    *len += n;
}

static unsigned jhex4 (void) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = *jp++;
        v = v * 16 + (unsigned)(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0');
    }
    return v;
}

static size_t jlastLength;

static char* jstring (void) {
    size_t len = 0, cap = 16;
    char*  out = malloc(cap);
    jp++;                                          // opening quote
    while (*jp && *jp != '"') {
        if (*jp == '\\') {
            jp++;
            char c = *jp++;
            unsigned cp = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : (unsigned char)c;
            if (c == 'u') {
                cp = jhex4();
                if (cp >= 0xd800 && cp < 0xdc00 && jp[0] == '\\' && jp[1] == 'u') {
                    jp += 2;
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (jhex4() - 0xdc00);
                }
            }
            jput(&out, &len, &cap, cp);
        } else {
            if (len + 2 > cap) out = realloc(out, cap *= 2);
            out[len++] = *jp++;
        }
    }
    if (*jp == '"') jp++;
    out[len] = 0;
    jlastLength = len;
    return out;
}

static Json* jvalue (void) {
    jskip();
    Json* j;
    if (*jp == '{' || *jp == '[') {
        int obj = *jp++ == '{';
        j = jnew(obj ? J_OBJ : J_ARR);
        int cap = 0;
        jskip();
        while (*jp && *jp != (obj ? '}' : ']')) {
            if (j->count == cap) {
                cap = cap * 2 + 4;
                j->items = realloc(j->items, cap * sizeof(Json*));
                if (obj) j->keys = realloc(j->keys, cap * sizeof(char*));
            }
            if (obj) {
                jskip();
                j->keys[j->count] = jstring();
                jskip();
                if (*jp == ':') jp++;
            }
            j->items[j->count++] = jvalue();
            jskip();
            if (*jp == ',') jp++;
            jskip();
        }
        if (*jp) jp++;
    } else if (*jp == '"') {
        j = jnew(J_STR);
        j->str = jstring();
        j->len = jlastLength;
    } else if (!strncmp(jp, "true", 4) || !strncmp(jp, "false", 5)) {
        j = jnew(J_BOOL);
        j->num = *jp == 't';
        jp += *jp == 't' ? 4 : 5;
    } else if (!strncmp(jp, "null", 4)) {
        j = jnew(J_NULL);
        jp += 4;
    } else {
        j = jnew(J_NUM);
        char* end;
        j->num = (double)strtol(jp, &end, 10);
        jp = end;
        while (*jp == '.' || (*jp >= '0' && *jp <= '9') || *jp == 'e' || *jp == 'E' || *jp == '+' || *jp == '-') jp++;
    }
    return j;
}

static Json* jget (const Json* o, const char* key) {
    if (!o || o->type != J_OBJ) return NULL;
    for (int i = 0; i < o->count; i++) {
        if (!strcmp(o->keys[i], key)) return o->items[i];
    }
    return NULL;
}

static const char* jstr (const Json* o, const char* key) {
    Json* v = jget(o, key);
    return v && v->type == J_STR ? v->str : NULL;
}

static char* copyString (const char* s) {
    size_t n = strlen(s) + 1;
    return memcpy(malloc(n), s, n);
}

// --- files ----------------------------------------------------------------------

static char* readFile (const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* data = malloc((size_t)n + 1);
    if (data && fread(data, 1, (size_t)n, f) != (size_t)n) {
        free(data);
        data = NULL;
    }
    fclose(f);
    if (data) data[n] = 0;
    if (size) *size = (size_t)n;
    return data;
}

static char dirPrefix[1024];

static char* pathOf (const char* name) {
    static char path[2048];
    snprintf(path, sizeof(path), "%s%s", dirPrefix, name);
    return path;
}

// --- values -----------------------------------------------------------------------

// externref values the script passes are host numbers; wasm3 holds them as
// N + 1 so that 0 stays the null reference.
#define EXTERN_BIAS 1

typedef enum { V_I32, V_I64, V_F32, V_F64, V_FUNCREF, V_EXTERNREF, V_OTHER } VType;

typedef struct {
    VType    type;
    uint64_t bits;
    int      nan;                 // expected: 1 canonical NaN, 2 arithmetic NaN
    int      anyRef;              // expected: any non-null reference
} Value;

static VType vtype (const char* t) {
    if (!t) return V_OTHER;
    if (!strcmp(t, "i32")) return V_I32;
    if (!strcmp(t, "i64")) return V_I64;
    if (!strcmp(t, "f32")) return V_F32;
    if (!strcmp(t, "f64")) return V_F64;
    if (!strcmp(t, "funcref")) return V_FUNCREF;
    if (!strcmp(t, "externref")) return V_EXTERNREF;
    return V_OTHER;
}

static Value parseValue (const Json* j) {
    Value v = { vtype(jstr(j, "type")), 0, 0, 0 };
    const char* s = jstr(j, "value");
    if (!s) {
        v.anyRef = 1;
    } else if (!strcmp(s, "nan:canonical")) {
        v.nan = 1;
    } else if (!strcmp(s, "nan:arithmetic")) {
        v.nan = 2;
    } else if (!strcmp(s, "null")) {
        v.bits = 0;
    } else {
        v.bits = strtoull(s, NULL, 10);
        if (v.type == V_EXTERNREF) v.bits += EXTERN_BIAS;
    }
    return v;
}

static int matches (const Value* want, uint64_t got) {
    switch (want->type) {
    case V_I32: return (uint32_t)got == (uint32_t)want->bits;
    case V_I64: return got == want->bits;
    case V_F32: {
        uint32_t g = (uint32_t)got;
        if (want->nan == 1) return (g & 0x7fffffff) == 0x7fc00000;
        if (want->nan == 2) return (g & 0x7fc00000) == 0x7fc00000;
        return g == (uint32_t)want->bits;
    }
    case V_F64:
        if (want->nan == 1) return (got & 0x7fffffffffffffffull) == 0x7ff8000000000000ull;
        if (want->nan == 2) return (got & 0x7ff8000000000000ull) == 0x7ff8000000000000ull;
        return got == want->bits;
    case V_FUNCREF:
    case V_EXTERNREF:
        return want->anyRef ? got != 0 : got == want->bits;
    default:
        return 0;
    }
}

static void formatValue (char* out, size_t n, VType t, uint64_t bits) {
    switch (t) {
    case V_I32: snprintf(out, n, "i32:%u", (unsigned)(uint32_t)bits); break;
    case V_F32: snprintf(out, n, "f32:0x%08x", (unsigned)(uint32_t)bits); break;
    case V_F64: snprintf(out, n, "f64:0x%016llx", (unsigned long long)bits); break;
    default:    snprintf(out, n, "%s:%llu", t == V_I64 ? "i64" : "ref", (unsigned long long)bits); break;
    }
}

// --- instances --------------------------------------------------------------------

typedef struct {
    char*      name;              // "$M" or NULL
    char*      registeredAs;      // after "register"
    IM3Module  module;
    char*      bytes;             // wasm3 keeps pointers into the module bytes
} Instance;

static IM3Environment env;
static IM3Runtime     store;
static Instance       instances[4096];
static int            numInstances;
static Instance*      current;

static Instance* findInstance (const char* name) {
    if (!name) return current;
    for (int i = numInstances - 1; i >= 0; i--) {
        if (instances[i].name && !strcmp(instances[i].name, name)) return &instances[i];
    }
    return NULL;
}

static Instance* findRegistered (const char* as) {
    for (int i = numInstances - 1; i >= 0; i--) {
        if (instances[i].registeredAs && !strcmp(instances[i].registeredAs, as)) return &instances[i];
    }
    return NULL;
}

// spectest host functions: print* do nothing (the output isn't checked).
static m3ApiRawFunction (spectestPrint) {
    m3ApiSuccess();
}

static size_t fieldLength = (size_t)-1;      // set when the name comes from JSON (may hold NULs)

static int findExportIndex (Instance* in, const char* field, uint8_t kind, uint32_t* index) {
    IM3Module m = in->module;
    size_t n = fieldLength != (size_t)-1 ? fieldLength : strlen(field);
    for (u32 i = 0; i < m->numExports; i++) {
        if (m->exports[i].kind == kind && m->exports[i].nameLength == n && !memcmp(m->exports[i].name, field, n)) {
            *index = m->exports[i].index;
            return 1;
        }
    }
    return 0;
}

static IM3Function findExport (Instance* in, const char* field) {
    uint32_t index;
    if (!findExportIndex(in, field, 0, &index) || index >= in->module->numFunctions) return NULL;
    return &in->module->functions[index];
}

static IM3Global findExportedGlobal (Instance* in, const char* field) {
    uint32_t index;
    if (!findExportIndex(in, field, 3, &index) || index >= in->module->numGlobals) return NULL;
    return &in->module->globals[index];
}

// spectest's exports, as a module instance of its own. Assembled by wat2wasm from
//   (module
//     (table (export "table") 10 20 funcref)
//     (memory (export "memory") 1 2)
//     (global (export "global_i32") i32 (i32.const 666))
//     (global (export "global_i64") i64 (i64.const 666))
//     (global (export "global_f32") f32 (f32.const 666.6))
//     (global (export "global_f64") f64 (f64.const 666.6)))
static Instance spectest;

static void makeSpectest (void) {
    static const unsigned char wasm[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x04, 0x05, 0x01, 0x70, 0x01, 0x0a, 0x14, 0x05,
        0x04, 0x01, 0x01, 0x01, 0x02, 0x06, 0x21, 0x04, 0x7f, 0x00, 0x41, 0x9a, 0x05, 0x0b, 0x7e, 0x00,
        0x42, 0x9a, 0x05, 0x0b, 0x7d, 0x00, 0x43, 0x66, 0xa6, 0x26, 0x44, 0x0b, 0x7c, 0x00, 0x44, 0xcd,
        0xcc, 0xcc, 0xcc, 0xcc, 0xd4, 0x84, 0x40, 0x0b, 0x07, 0x46, 0x06, 0x05, 0x74, 0x61, 0x62, 0x6c,
        0x65, 0x01, 0x00, 0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00, 0x0a, 0x67, 0x6c, 0x6f,
        0x62, 0x61, 0x6c, 0x5f, 0x69, 0x33, 0x32, 0x03, 0x00, 0x0a, 0x67, 0x6c, 0x6f, 0x62, 0x61, 0x6c,
        0x5f, 0x69, 0x36, 0x34, 0x03, 0x01, 0x0a, 0x67, 0x6c, 0x6f, 0x62, 0x61, 0x6c, 0x5f, 0x66, 0x33,
        0x32, 0x03, 0x02, 0x0a, 0x67, 0x6c, 0x6f, 0x62, 0x61, 0x6c, 0x5f, 0x66, 0x36, 0x34, 0x03, 0x03,
    };
    M3Result r = m3_ParseModule(env, &spectest.module, wasm, sizeof(wasm));
    if (!r) r = m3_LoadModule(store, spectest.module);
    if (r) {
        fprintf(stderr, "spectest module: %s\n", r);
        exit(2);
    }
    spectest.registeredAs = "spectest";
}

// Link the imports that must be in place before instantiation (memories,
// globals); returns NULL or why the module is unlinkable.
static const char* linkDataImports (Instance* in) {
    IM3Module m = in->module;
    uint32_t index;
    if (m->memoryImported) {
        Instance* from = !strcmp(m->memoryImport.moduleUtf8, "spectest") ? &spectest : findRegistered(m->memoryImport.moduleUtf8);
        if (!from) return "unknown import module";
        if (!findExportIndex(from, m->memoryImport.fieldUtf8, 2, &index)) return "unknown import";
        if (m3_LinkMemory(m, m3_GetModuleMemory(from->module))) return "incompatible import type";
    }
    for (u32 i = 0; i < m->numTables; i++) {
        M3TableInfo* t = &m->tables[i];
        if (!t->imported) continue;
        Instance* from = !strcmp(t->import.moduleUtf8, "spectest") ? &spectest : findRegistered(t->import.moduleUtf8);
        if (!from) return "unknown import module";
        if (!findExportIndex(from, t->import.fieldUtf8, 1, &index)) return "unknown import";
        if (m3_LinkTable(m, i, m3_GetModuleTable(from->module, index))) return "incompatible import type";
    }
    for (u32 i = 0; i < m->numGlobals; i++) {
        IM3Global g = &m->globals[i];
        if (!g->imported) continue;
        Instance* from = !strcmp(g->import.moduleUtf8, "spectest") ? &spectest : findRegistered(g->import.moduleUtf8);
        if (!from) return "unknown import module";
        IM3Global src = findExportedGlobal(from, g->import.fieldUtf8);
        if (!src) return "unknown import";
        if (m3_LinkGlobal(g, src)) return "incompatible import type";
    }
    return NULL;
}

// Link function imports (after m3_LoadModule).
static const char* linkFunctionImports (Instance* in) {
    IM3Module m = in->module;
    for (u32 i = 0; i < m->numFunctions; i++) {
        IM3Function f = &m->functions[i];
        if (!f->import.moduleUtf8) continue;
        const char* mod = f->import.moduleUtf8;
        const char* field = f->import.fieldUtf8;
        M3Result r;
        if (!strcmp(mod, "spectest")) {
            static const struct { const char* name; const char* sig; } prints[] = {
                { "print", "v()" }, { "print_i32", "v(i)" }, { "print_i64", "v(I)" }, { "print_f32", "v(f)" },
                { "print_f64", "v(F)" }, { "print_i32_f32", "v(if)" }, { "print_f64_f64", "v(FF)" },
            };
            const char* sig = NULL;
            for (size_t p = 0; p < sizeof(prints) / sizeof(prints[0]); p++) {
                if (!strcmp(field, prints[p].name)) sig = prints[p].sig;
            }
            if (!sig) return "unknown import";
            r = m3_LinkRawFunction(m, mod, field, sig, spectestPrint);
            if (r == m3Err_functionLookupFailed) r = NULL;
            if (r) return "incompatible import type";
        } else {
            Instance* from = findRegistered(mod);
            if (!from) return "unknown import module";
            IM3Function target = findExport(from, field);
            if (!target) return "unknown import";
            r = m3_LinkWasmFunction(m, mod, field, target);
            if (r) return "incompatible import type";
        }
    }
    return NULL;
}

typedef enum { LOAD_OK, LOAD_MALFORMED, LOAD_UNLINKABLE, LOAD_TRAP } LoadResult;

// Parse, link and instantiate a module file into a new instance.
static LoadResult loadModule (const char* file, Instance* out, const char** why) {
    size_t size;
    memset(out, 0, sizeof(*out));
    out->bytes = readFile(pathOf(file), &size);
    if (!out->bytes) {
        *why = "cannot read the module file";
        return LOAD_MALFORMED;
    }
    M3Result r = m3_ParseModule(env, &out->module, (const uint8_t*)out->bytes, (u32)size);
    if (r) {
        *why = r;
        return LOAD_MALFORMED;
    }
    const char* link = linkDataImports(out);
    if (link) {
        *why = link;
        return LOAD_UNLINKABLE;
    }
    r = m3_LoadModule(store, out->module);
    if (r && strncmp(r, "[trap]", 6) != 0) {
        *why = r;
        return LOAD_MALFORMED;
    }
    // A trap while applying segments still leaves a linked instance: its
    // functions may already be in an imported table.
    link = linkFunctionImports(out);
    if (r) {
        *why = r;
        return LOAD_TRAP;
    }
    if (link) {
        *why = link;
        return LOAD_UNLINKABLE;
    }
    r = m3_CompileModule(out->module);
    if (r) {
        *why = r;
        return LOAD_MALFORMED;
    }
    r = m3_RunStart(out->module);
    if (r) {
        *why = r;
        return LOAD_TRAP;
    }
    return LOAD_OK;
}

// --- actions ----------------------------------------------------------------------

typedef struct {
    int      ok;                  // 0: trapped or failed
    const char* error;
    int      count;
    uint64_t values[64];
} Outcome;

static Outcome runAction (const Json* action) {
    Outcome o = { 0 };
    const char* type = jstr(action, "type");
    const char* field = jstr(action, "field");
    Json* fieldJ = jget(action, "field");
    fieldLength = fieldJ ? fieldJ->len : (size_t)-1;
    Instance* in = findInstance(jstr(action, "module"));
    if (!in || !in->module) {
        o.error = "no such module instance";
        return o;
    }
    if (type && !strcmp(type, "get")) {
        IM3Global g = findExportedGlobal(in, field);
        fieldLength = (size_t)-1;
        while (g && g->link) g = g->link;
        if (!g) {
            o.error = "no such global";
            return o;
        }
        o.ok = 1;
        o.count = 1;
        o.values[0] = (uint64_t)g->i64Value;
        if (g->type == c_m3Type_i32 || g->type == c_m3Type_f32) o.values[0] &= 0xffffffffull;
        return o;
    }
    IM3Function f = findExport(in, field);
    fieldLength = (size_t)-1;
    M3Result r;
    if (!f) {
        o.error = "no such function";
        return o;
    }
    if (!f->compiled && (r = CompileFunction(f)) != NULL) {
        o.error = r;
        return o;
    }
    Json* args = jget(action, "args");
    int n = args ? args->count : 0;
    uint64_t argv[64];
    const void* argp[64];
    if (n > 64) {
        o.error = "too many arguments";
        return o;
    }
    for (int i = 0; i < n; i++) {
        Value v = parseValue(args->items[i]);
        argv[i] = v.bits;
        argp[i] = &argv[i];
    }
    m3_ResetErrorInfo(store);
    r = m3_Call(f, (uint32_t)n, argp);
    if (r) {
        o.error = r;
        return o;
    }
    o.count = (int)m3_GetRetCount(f);
    const void* retp[64];
    for (int i = 0; i < o.count && i < 64; i++) {
        o.values[i] = 0;
        retp[i] = &o.values[i];
    }
    r = m3_GetResults(f, (uint32_t)o.count, retp);
    if (r) {
        o.error = r;
        return o;
    }
    o.ok = 1;
    return o;
}

// --- the script ---------------------------------------------------------------------

static int passed, failed, skipped, verbose;

static void fail (int line, const char* what, const char* detail) {
    failed++;
    if (verbose || failed <= 20) printf("  FAIL line %d: %s%s%s\n", line, what, detail ? ": " : "", detail ? detail : "");
}

static void pass (void) { passed++; }

static void command (const Json* c) {
    const char* type = jstr(c, "type");
    Json* lineJ = jget(c, "line");
    int line = lineJ ? (int)lineJ->num : 0;
    const char* why = NULL;

    if (!strcmp(type, "module")) {
        if (numInstances == (int)(sizeof(instances) / sizeof(instances[0]))) {
            fail(line, "module", "too many instances");
            return;
        }
        Instance* in = &instances[numInstances++];
        // wasm-tools: a module given as text names its binary separately
        const char* file = jstr(c, "binary_filename") ? jstr(c, "binary_filename") : jstr(c, "filename");
        LoadResult lr = loadModule(file, in, &why);
        const char* name = jstr(c, "name");
        in->name = name ? copyString(name) : NULL;
        current = in;
        if (lr != LOAD_OK) {
            fail(line, "module did not load", why);
            in->module = lr == LOAD_TRAP || lr == LOAD_UNLINKABLE ? in->module : NULL;
        } else {
            pass();
        }
    } else if (!strcmp(type, "register")) {
        Instance* in = findInstance(jstr(c, "name"));
        if (in) in->registeredAs = copyString(jstr(c, "as"));
    } else if (!strcmp(type, "action")) {
        Outcome o = runAction(jget(c, "action"));
        if (o.ok) pass();
        else fail(line, "action failed", o.error);
    } else if (!strcmp(type, "assert_return")) {
        Outcome o = runAction(jget(c, "action"));
        Json* expected = jget(c, "expected");
        if (!o.ok) {
            fail(line, "assert_return: trapped or failed", o.error);
            return;
        }
        int n = expected ? expected->count : 0;
        if (n != o.count) {
            fail(line, "assert_return: wrong number of results", NULL);
            return;
        }
        for (int i = 0; i < n; i++) {
            Value want = parseValue(expected->items[i]);
            if (want.type == V_OTHER) {
                skipped++;
                return;
            }
            if (!matches(&want, o.values[i])) {
                char got[64], exp[64], msg[160];
                formatValue(got, sizeof(got), want.type, o.values[i]);
                if (want.nan) snprintf(exp, sizeof(exp), "%s", want.nan == 1 ? "nan:canonical" : "nan:arithmetic");
                else formatValue(exp, sizeof(exp), want.type, want.bits);
                snprintf(msg, sizeof(msg), "result %d: got %s, expected %s", i, got, exp);
                fail(line, "assert_return", msg);
                return;
            }
        }
        pass();
    } else if (!strcmp(type, "assert_trap") || !strcmp(type, "assert_exhaustion")) {
        Outcome o = runAction(jget(c, "action"));
        if (o.ok) fail(line, type, "did not trap");
        else pass();
    } else if (!strcmp(type, "assert_invalid") || !strcmp(type, "assert_malformed")) {
        const char* mt = jstr(c, "module_type");
        if (mt && strcmp(mt, "binary") != 0) {
            skipped++;                  // text-format errors: a .wat parser's job
            return;
        }
        Instance tmp;
        LoadResult lr = loadModule(jstr(c, "filename"), &tmp, &why);
        if (lr == LOAD_MALFORMED) pass();
        else fail(line, type, lr == LOAD_OK ? "module was accepted" : "rejected only when linking or starting");
    } else if (!strcmp(type, "assert_unlinkable")) {
        Instance tmp;
        LoadResult lr = loadModule(jstr(c, "filename"), &tmp, &why);
        if (lr == LOAD_UNLINKABLE) pass();
        else fail(line, type, lr == LOAD_OK ? "module linked" : why);
    } else if (!strcmp(type, "assert_uninstantiable")) {
        Instance tmp;
        LoadResult lr = loadModule(jstr(c, "filename"), &tmp, &why);
        if (lr == LOAD_TRAP) pass();
        else fail(line, type, lr == LOAD_OK ? "module instantiated" : why);
    } else {
        skipped++;
        if (verbose) printf("  skip line %d: %s\n", line, type);
    }
}

// --- differential fuzzing (scripts/fuzz-diff.sh) ----------------------------------

static uint64_t fnv64 (uint64_t h, const uint8_t* p, size_t n) {
    while (n--) h = (h ^ *p++) * 0x100000001b3ull;
    return h;
}

// --invoke-all FILE.wasm: instantiate a module without imports, call every
// exported function in export order with fixed arguments, print each result
// (bits) or "trap"; then every exported global and a hash of the memory.
// tests/spec/fuzz-v8.mjs prints the same for V8.
// JavaScript numbers can't carry NaN payloads, so NaNs print as "nan" (the
// spec suite checks exact NaN bits).
static void printValue (u8 t, uint64_t v) {
    if (t == c_m3Type_f32 && ((uint32_t)v & 0x7fffffff) > 0x7f800000) printf(" nan");
    else if (t == c_m3Type_f64 && (v & 0x7fffffffffffffffull) > 0x7ff0000000000000ull) printf(" nan");
    else if (t == c_m3Type_i32 || t == c_m3Type_f32) printf(" %08x", (unsigned)(uint32_t)v);
    else if (t == c_m3Type_funcref || t == c_m3Type_externref) printf(" %s", v ? "ref" : "null");
    else printf(" %016llx", (unsigned long long)v);
}

static void printName (const M3Export* e) {         // hex: names may hold any bytes
    for (u32 i = 0; i < e->nameLength; i++) printf("%02x", (unsigned)(uint8_t)e->name[i]);
}

static int invokeAll (const char* file) {
    Instance in;
    const char* why = NULL;
    dirPrefix[0] = 0;
    LoadResult lr = loadModule(file, &in, &why);
    if (lr == LOAD_MALFORMED || lr == LOAD_UNLINKABLE) { printf("load error\n"); fprintf(stderr, "load error: %s\n", why); return 0; }
    if (lr == LOAD_TRAP) {                  // no instance to call into (as in V8)
        printf("start: trap\n");
        return 0;
    }
    IM3Module m = in.module;
    for (u32 e = 0; e < m->numExports; e++) {
        if (m->exports[e].kind != 0) continue;
        IM3Function f = &m->functions[m->exports[e].index];
        printName(&m->exports[e]);
        printf(":");
        M3Result r = f->compiled ? NULL : CompileFunction(f);
        u32 nArgs = f->funcType->numArgs, nRets = f->funcType->numRets;
        uint64_t args[64] = {0}, rets[64] = {0};
        const void* argp[64]; const void* retp[64];
        for (u32 i = 0; i < nArgs && i < 64; i++) {
            u8 t = f->funcType->types[nRets + i];
            if (t == c_m3Type_i32) args[i] = 1;
            else if (t == c_m3Type_i64) args[i] = 2;
            else if (t == c_m3Type_f32) { float x = 3.5f; memcpy(&args[i], &x, 4); }
            else if (t == c_m3Type_f64) { double x = 4.25; memcpy(&args[i], &x, 8); }
            argp[i] = &args[i];
        }
        if (!r) r = m3_Call(f, nArgs, argp);
        if (r) {
            printf(strstr(r, "stack overflow") ? " exhaustion\n" : " trap\n");
            continue;
        }
        for (u32 i = 0; i < nRets && i < 64; i++) retp[i] = &rets[i];
        m3_GetResults(f, nRets, retp);
        for (u32 i = 0; i < nRets; i++) printValue(f->funcType->types[i], rets[i]);
        printf("\n");
    }
    for (u32 e = 0; e < m->numExports; e++) {
        if (m->exports[e].kind == 3) {
            IM3Global g = &m->globals[m->exports[e].index];
            while (g->link) g = g->link;
            printf("global "); printName(&m->exports[e]);
            printf(":");
            printValue(g->type, (uint64_t)g->i64Value);
            printf("\n");
        } else if (m->exports[e].kind == 2 && m->memory && m->memory->mallocated) {
            printf("memory "); printName(&m->exports[e]);
            printf(": %u pages, %016llx\n", m->memory->numPages,
                   (unsigned long long)fnv64(0xcbf29ce484222325ull, m3MemData(m->memory->mallocated), m->memory->mallocated->length));
        }
    }
    return 0;
}

int main (int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s FILE.json [--verbose]\n       %s --invoke-all FILE.wasm\n", argv[0], argv[0]);
        return 2;
    }
    if (!strcmp(argv[1], "--invoke-all") && argc > 2) {
        env = m3_NewEnvironment();
        store = m3_NewRuntime(env, 64 * 1024, NULL);
        makeSpectest();
        return invokeAll(argv[2]);
    }
    verbose = argc > 2 && !strcmp(argv[2], "--verbose");
    const char* file = argv[1];
    const char* slash = strrchr(file, '/');
    if (slash) snprintf(dirPrefix, sizeof(dirPrefix), "%.*s", (int)(slash - file + 1), file);

    char* text = readFile(file, NULL);
    if (!text) {
        fprintf(stderr, "cannot read %s\n", file);
        return 2;
    }
    jp = text;
    Json* root = jvalue();
    Json* commands = jget(root, "commands");
    env = m3_NewEnvironment();
    store = m3_NewRuntime(env, 64 * 1024, NULL);
    makeSpectest();
    for (int i = 0; commands && i < commands->count; i++) command(commands->items[i]);

    printf("SPEC %s passed %d failed %d skipped %d\n", slash ? slash + 1 : file, passed, failed, skipped);
    return failed ? 1 : 0;
}
