//
//  m3_bind.c
//
//  Created by Steven Massey on 4/29/19.
//  Copyright © 2019 Steven Massey. All rights reserved.
//

#include "m3_env.h"
#include "m3_exception.h"
#include "m3_info.h"


u8  ConvertTypeCharToTypeId (char i_code)
{
    switch (i_code) {
    case 'v': return c_m3Type_none;
    case 'i': return c_m3Type_i32;
    case 'I': return c_m3Type_i64;
    case 'f': return c_m3Type_f32;
    case 'F': return c_m3Type_f64;
    case '*': return c_m3Type_i32;
    }
    return c_m3Type_unknown;
}


M3Result  SignatureToFuncType  (IM3FuncType * o_functionType, ccstr_t i_signature)
{
    IM3FuncType funcType = NULL;

_try {
    if (not o_functionType)
        _throw ("null function type");

    if (not i_signature)
        _throw ("null function signature");

    cstr_t sig = i_signature;

    size_t maxNumTypes = strlen (i_signature);

    // assume min signature is "()"
    _throwif (m3Err_malformedFunctionSignature, maxNumTypes < 2);
    maxNumTypes -= 2;

    _throwif (m3Err_tooManyArgsRets, maxNumTypes > d_m3MaxSaneFunctionArgRetCount);

_   (AllocFuncType (& funcType, (u32) maxNumTypes));

    u8 * typelist = funcType->types;

    bool parsingRets = true;
    while (* sig)
    {
        char typeChar = * sig++;

        if (typeChar == '(')
        {
            parsingRets = false;
            continue;
        }
        else if ( typeChar == ' ')
            continue;
        else if (typeChar == ')')
            break;

        u8 type = ConvertTypeCharToTypeId (typeChar);

        _throwif ("unknown argument type char", c_m3Type_unknown == type);

        if (type == c_m3Type_none)
            continue;

        if (parsingRets)
        {
            _throwif ("malformed signature; return count overflow", funcType->numRets >= maxNumTypes);
            funcType->numRets++;
            *typelist++ = type;
        }
        else
        {
            _throwif ("malformed signature; arg count overflow", (u32)(funcType->numRets) + funcType->numArgs >= maxNumTypes);
            funcType->numArgs++;
            *typelist++ = type;
        }
    }

} _catch:

    if (result)
        m3_Free (funcType);

    * o_functionType = funcType;

    return result;
}


static
M3Result  ValidateSignature  (IM3Function i_function, ccstr_t i_linkingSignature)
{
    M3Result result = m3Err_none;

    IM3FuncType ftype = NULL;
_   (SignatureToFuncType (& ftype, i_linkingSignature));

    if (not AreFuncTypesEqual (ftype, i_function->funcType))
    {
        m3log (module, "expected: %s", SPrintFuncTypeSignature (ftype));
        m3log (module, "   found: %s", SPrintFuncTypeSignature (i_function->funcType));

        _throw ("function signature mismatch");
    }

    _catch:

    m3_Free (ftype);

    return result;
}


M3Result  FindAndLinkFunction      (IM3Module       io_module,
                                    ccstr_t         i_moduleName,
                                    ccstr_t         i_functionName,
                                    ccstr_t         i_signature,
                                    voidptr_t       i_function,
                                    voidptr_t       i_userdata)
{
_try {
    _throwif(m3Err_moduleNotLinked, !io_module->runtime);

    const bool wildcardModule = (strcmp (i_moduleName, "*") == 0);

    result = m3Err_functionLookupFailed;

    for (u32 i = 0; i < io_module->numFunctions; ++i)
    {
        const IM3Function f = & io_module->functions [i];

        if (f->import.moduleUtf8 and f->import.fieldUtf8)
        {
            if (strcmp (f->import.fieldUtf8, i_functionName) == 0 and
               (wildcardModule or strcmp (f->import.moduleUtf8, i_moduleName) == 0))
            {
                if (i_signature) {
_                   (ValidateSignature (f, i_signature));
                }
_               (CompileRawFunction (io_module, f, i_function, i_userdata));
            }
        }
    }
} _catch:
    return result;
}

M3Result  m3_LinkRawFunctionEx  (IM3Module            io_module,
                                const char * const    i_moduleName,
                                const char * const    i_functionName,
                                const char * const    i_signature,
                                M3RawCall             i_function,
                                const void *          i_userdata)
{
    return FindAndLinkFunction (io_module, i_moduleName, i_functionName, i_signature, (voidptr_t)i_function, i_userdata);
}

M3Result  m3_LinkRawFunction  (IM3Module            io_module,
                              const char * const    i_moduleName,
                              const char * const    i_functionName,
                              const char * const    i_signature,
                              M3RawCall             i_function)
{
    return FindAndLinkFunction (io_module, i_moduleName, i_functionName, i_signature, (voidptr_t)i_function, NULL);
}



// w4native: linking module instances to each other (WebAssembly 2.0 store
// semantics). Memories and globals are linked after m3_ParseModule and before
// m3_LoadModule; functions after m3_LoadModule. Each returns
// m3Err_importTypeMismatch when the export doesn't match the import's type.

M3Result  m3_LinkWasmFunction  (IM3Module io_module, const char * i_moduleName, const char * i_fieldName, IM3Function i_target)
{
_try {
    _throwif (m3Err_moduleNotLinked, !io_module->runtime);
    result = m3Err_functionLookupFailed;

    for (u32 i = 0; i < io_module->numFunctions; ++i)
    {
        const IM3Function f = & io_module->functions [i];

        if (f->import.moduleUtf8 and f->import.fieldUtf8 and
            strcmp (f->import.moduleUtf8, i_moduleName) == 0 and strcmp (f->import.fieldUtf8, i_fieldName) == 0)
        {
            _throwif (m3Err_importTypeMismatch, not AreFuncTypesEqual (f->funcType, i_target->funcType));
_           (CompileForeignFunction (io_module, f, i_target));
        }
    }
} _catch:
    return result;
}


static bool  LimitsMatch  (u32 i_size, bool i_hasMax, u32 i_max, u32 i_importMin, bool i_importHasMax, u32 i_importMax)
{
    if (i_size < i_importMin) return false;
    if (i_importHasMax and (not i_hasMax or i_max > i_importMax)) return false;
    return true;
}


M3Result  m3_LinkMemory  (IM3Module io_module, IM3Memory i_memory)
{
    if (not io_module->memoryImported) return m3Err_memoryLookupFailed;
    const M3MemoryInfo * want = & io_module->memoryInfo;
    if (not LimitsMatch (i_memory->numPages, i_memory->hasMax, i_memory->maxPages, want->initPages, want->hasMax, want->maxPages))
        return m3Err_importTypeMismatch;
    io_module->memoryLink = i_memory;
    return m3Err_none;
}


M3Result  m3_LinkGlobal  (IM3Global io_import, IM3Global i_target)
{
    while (i_target->link) i_target = i_target->link;
    if (not io_import->imported) return m3Err_globalLookupFailed;
    if (io_import->type != i_target->type or io_import->isMutable != i_target->isMutable)
        return m3Err_importTypeMismatch;
    io_import->link = i_target;
    return m3Err_none;
}


IM3Memory  m3_GetModuleMemory  (IM3Module i_module)
{
    return i_module->memory;
}


M3Result  m3_LinkTable  (IM3Module io_module, uint32_t i_tableIndex, struct M3Table * i_table)
{
    if (i_tableIndex >= io_module->numTables or not io_module->tables [i_tableIndex].imported)
        return m3Err_functionLookupFailed;
    M3TableInfo * want = & io_module->tables [i_tableIndex];
    if (want->elementType != i_table->elementType or
        not LimitsMatch (i_table->size, i_table->hasMax, i_table->maxSize, want->initSize, want->hasMax, want->maxSize))
        return m3Err_importTypeMismatch;
    want->link = i_table;
    return m3Err_none;
}


struct M3Table *  m3_GetModuleTable  (IM3Module i_module, uint32_t i_tableIndex)
{
    return i_tableIndex < i_module->numTables ? i_module->tables [i_tableIndex].table : NULL;
}
