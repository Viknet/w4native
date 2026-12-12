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
// Every module instance gets its own wasm3 runtime (wasm3 keeps one memory
// per runtime); a function imported from a registered instance is linked
// through a trampoline that calls into that instance's runtime.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m3_env.h"
#include "m3_function.h"
#include "wasm3.h"

// --- a small JSON reader ------------------------------------------------------

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;

typedef struct Json Json;
struct Json {
    JType   type;
    char*   str;            // J_STR; also object member name in key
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
    IM3Runtime runtime;
    IM3Module  module;
    char*      bytes;             // wasm3 keeps pointers into the module bytes
} Instance;

static IM3Environment env;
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

// A function imported from another instance: call it in its own runtime.
static m3ApiRawFunction (trampoline) {
    IM3Function target = (IM3Function)_ctx->userdata;
    u32 nArgs = target->funcType->numArgs, nRets = target->funcType->numRets;
    const void* args[64];
    const void* rets[64];
    if (nArgs > 64 || nRets > 64) m3ApiTrap("too many arguments for the trampoline");
    for (u32 i = 0; i < nArgs; i++) args[i] = &_sp[nRets + i];
    M3Result r = m3_Call(target, nArgs, args);
    if (r) return r;
    for (u32 i = 0; i < nRets; i++) rets[i] = &_sp[i];
    return m3_GetResults(target, nRets, rets);
}

static int sameFuncType (IM3FuncType a, IM3FuncType b) {
    if (a->numArgs != b->numArgs || a->numRets != b->numRets) return 0;
    return !memcmp(a->types, b->types, a->numArgs + a->numRets);
}

static IM3Function findExport (Instance* in, const char* field) {
    IM3Module m = in->module;
    for (u32 i = 0; i < m->numFunctions; i++) {
        IM3Function f = &m->functions[i];
        for (u32 n = 0; n < f->numNames; n++) {
            if (f->names[n] && !strcmp(f->names[n], field)) return f;
        }
    }
    return NULL;
}

// Link every import; returns NULL or why the module is unlinkable.
static const char* linkImports (Instance* in) {
    IM3Module m = in->module;
    for (u32 i = 0; i < m->numFunctions; i++) {
        IM3Function f = &m->functions[i];
        if (!f->import.moduleUtf8) continue;
        const char* mod = f->import.moduleUtf8;
        const char* field = f->import.fieldUtf8;
        M3Result r;
        if (!strcmp(mod, "spectest")) {
            if (strncmp(field, "print", 5) != 0) return "unknown spectest function";
            static const struct { const char* name; const char* sig; } prints[] = {
                { "print", "v()" }, { "print_i32", "v(i)" }, { "print_i64", "v(I)" }, { "print_f32", "v(f)" },
                { "print_f64", "v(F)" }, { "print_i32_f32", "v(if)" }, { "print_f64_f64", "v(FF)" },
            };
            const char* sig = NULL;
            for (size_t p = 0; p < sizeof(prints) / sizeof(prints[0]); p++) {
                if (!strcmp(field, prints[p].name)) sig = prints[p].sig;
            }
            if (!sig) return "unknown spectest function";
            r = m3_LinkRawFunction(m, mod, field, sig, spectestPrint);
        } else {
            Instance* from = findRegistered(mod);
            if (!from) return "unknown import module";
            IM3Function target = findExport(from, field);
            if (!target) return "unknown import";
            if (!sameFuncType(target->funcType, f->funcType)) return "incompatible import type";
            r = m3_LinkRawFunctionEx(m, mod, field, NULL, trampoline, target);
        }
        if (r && r != m3Err_functionLookupFailed) return r;
    }
    for (u32 i = 0; i < m->numGlobals; i++) {
        IM3Global g = &m->globals[i];
        if (!g->imported) continue;
        const char* mod = g->import.moduleUtf8;
        const char* field = g->import.fieldUtf8;
        if (!strcmp(mod, "spectest")) {
            if (!strcmp(field, "global_i32") && g->type == c_m3Type_i32) g->i32Value = 666;
            else if (!strcmp(field, "global_i64") && g->type == c_m3Type_i64) g->i64Value = 666;
            else if (!strcmp(field, "global_f32") && g->type == c_m3Type_f32) g->f32Value = 666.6f;
            else if (!strcmp(field, "global_f64") && g->type == c_m3Type_f64) g->f64Value = 666.6;
            else return "unknown spectest global";
        } else {
            Instance* from = findRegistered(mod);
            if (!from) return "unknown import module";
            IM3Global src = m3_FindGlobal(from->module, field);
            if (!src) return "unknown import";
            if (src->type != g->type || src->isMutable != g->isMutable) return "incompatible import type";
            g->i64Value = src->i64Value;      // a copy: sharing mutable globals needs engine support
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
    out->runtime = m3_NewRuntime(env, 64 * 1024, NULL);
    r = m3_LoadModule(out->runtime, out->module);
    if (r) {
        m3_FreeModule(out->module);
        out->module = NULL;
        *why = r;
        return LOAD_MALFORMED;
    }
    const char* link = linkImports(out);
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
    Instance* in = findInstance(jstr(action, "module"));
    if (!in || !in->module) {
        o.error = "no such module instance";
        return o;
    }
    if (type && !strcmp(type, "get")) {
        IM3Global g = m3_FindGlobal(in->module, field);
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
    IM3Function f = NULL;
    M3Result r = m3_FindFunction(&f, in->runtime, field);
    if (r || !f) {
        o.error = r ? r : "no such function";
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
    m3_ResetErrorInfo(in->runtime);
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

int main (int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s FILE.json [--verbose]\n", argv[0]);
        return 2;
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
    for (int i = 0; commands && i < commands->count; i++) command(commands->items[i]);

    printf("SPEC %s passed %d failed %d skipped %d\n", slash ? slash + 1 : file, passed, failed, skipped);
    return failed ? 1 : 0;
}
