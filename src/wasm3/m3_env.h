//
//  m3_env.h
//
//  Created by Steven Massey on 4/19/19.
//  Copyright © 2019 Steven Massey. All rights reserved.
//

#ifndef m3_env_h
#define m3_env_h

#include "wasm3.h"
#include "m3_code.h"
#include "m3_compile.h"

d_m3BeginExternC


//---------------------------------------------------------------------------------------------------------------------------------

typedef struct M3MemoryInfo
{
    u32     initPages;
    u32     maxPages;
    u32     pageSize;
    bool    hasMax;         // w4native: a declared maximum (maxPages may be 0)
}
M3MemoryInfo;


typedef struct M3Memory
{
    M3MemoryHeader *        mallocated;

    u32                     numPages;
    u32                     maxPages;
    u32                     pageSize;
    bool                    hasMax;         // w4native: declared maximum, for import matching
}
M3Memory;

typedef M3Memory *          IM3Memory;


//---------------------------------------------------------------------------------------------------------------------------------

typedef struct M3DataSegment
{
    const u8 *              initExpr;           // wasm code
    const u8 *              data;

    u32                     initExprSize;
    u32                     memoryRegion;
    u32                     size;
    bool                    passive;            // w4native: only for memory.init
    bool                    dropped;            // w4native: data.drop, or applied at instantiation
}
M3DataSegment;


// w4native: tables (WebAssembly 2.0). A table holds references: an
// IM3Function (funcref), a host value (externref), or 0 for null. A table
// object is shared by every module that imports it.
typedef struct M3Table
{
    u64 *                   elements;
    u32                     size;
    u32                     maxSize;
    bool                    hasMax;
    u8                      elementType;        // c_m3Type_funcref or c_m3Type_externref
}
M3Table;

typedef M3Table *           IM3Table;

typedef struct M3TableInfo                      // a module's table index
{
    M3ImportInfo            import;
    IM3Table                table;              // own or linked, from m3_LoadModule on
    IM3Table                link;               // m3_LinkTable, before m3_LoadModule
    u32                     initSize;
    u32                     maxSize;
    bool                    hasMax;
    bool                    imported;
    bool                    owned;
    u8                      elementType;
}
M3TableInfo;

enum { c_m3SegmentActive, c_m3SegmentPassive, c_m3SegmentDeclarative };

typedef struct M3ElementSegment                 // w4native: all eight binary forms
{
    bytes_t                 offsetExpr;         // active segments
    u32                     offsetExprSize;
    u32                     tableIndex;
    bytes_t                 items;              // the item vector, after its count
    u32                     count;
    u8                      mode;
    u8                      elementType;
    bool                    usesExpressions;    // items are constant expressions, not function indices

    u64 *                   refs;               // evaluated at instantiation
    u32                     numRefs;            // 0 after elem.drop
}
M3ElementSegment;

typedef struct M3Export                         // w4native: every export, by name
{
    cstr_t                  name;
    u32                     nameLength;         // names may contain NUL bytes
    u32                     index;
    u8                      kind;
}
M3Export;

//---------------------------------------------------------------------------------------------------------------------------------

typedef struct M3Global
{
    M3ImportInfo            import;

    union
    {
        i32 i32Value;
        i64 i64Value;
#if d_m3HasFloat
        f64 f64Value;
        f32 f32Value;
#endif
    };

    cstr_t                  name;
    bytes_t                 initExpr;       // wasm code
    u32                     initExprSize;
    u8                      type;
    bool                    imported;
    bool                    isMutable;
    struct M3Global *       link;           // w4native: an import linked to another module's global (m3_LinkGlobal)
}
M3Global;


//---------------------------------------------------------------------------------------------------------------------------------
typedef struct M3Module
{
    struct M3Runtime *      runtime;
    struct M3Environment *  environment;

    bytes_t                 wasmStart;
    bytes_t                 wasmEnd;

    cstr_t                  name;

    u32                     numFuncTypes;
    IM3FuncType *           funcTypes;              // array of pointers to list of FuncTypes

    u32                     numFuncImports;
    u32                     numFunctions;
    u32                     allFunctions;           // allocated functions count
    M3Function *            functions;

    i32                     startFunction;

    u32                     numDataSegments;
    M3DataSegment *         dataSegments;

    //u32                     importedGlobals;
    u32                     numGlobals;
    M3Global *              globals;

    u32                     numElementSegments;
    M3ElementSegment *      elementSegments;    // w4native

    u32                     numTables;          // w4native: imported tables first
    M3TableInfo *           tables;

    u32                     numExports;         // w4native
    M3Export *              exports;

    bool                    hasDataCount;       // w4native: the DataCount section
    u32                     dataCount;

    M3MemoryInfo            memoryInfo;
    M3ImportInfo            memoryImport;
    bool                    memoryImported;
    const char*             memoryExportName;

    // w4native: a memory per module instance. `memory` is the runtime's
    // own memory (a host-provided import, or the first module defining one),
    // a memory this module owns, or one linked from another module
    // (m3_LinkMemory, before m3_LoadModule).
    struct M3Memory *       memory;
    struct M3Memory *       memoryLink;
    bool                    memoryOwned;

    //bool                    hasWasmCodeCopy;

    struct M3Module *       next;
}
M3Module;

M3Result                    Module_AddGlobal            (IM3Module io_module, IM3Global * o_global, u8 i_type, bool i_mutable, bool i_isImported);

M3Result                    Module_PreallocFunctions    (IM3Module io_module, u32 i_totalFunctions);
M3Result                    Module_AddFunction          (IM3Module io_module, u32 i_typeIndex, IM3ImportInfo i_importInfo /* can be null */);
IM3Function                 Module_GetFunction          (IM3Module i_module, u32 i_functionIndex);

void                        Module_GenerateNames        (IM3Module i_module);

void                        FreeImportInfo              (M3ImportInfo * i_info);

//---------------------------------------------------------------------------------------------------------------------------------

typedef struct M3Environment
{
//    struct M3Runtime *      runtimes;

    IM3FuncType             funcTypes;                          // linked list of unique M3FuncType structs that can be compared using pointer-equivalence

    IM3FuncType             retFuncTypes [c_m3Type_unknown];    // w4native: c_m3Type_unknown now counts the reference types    // these 'point' to elements in the linked list above.
                                                                // the number of elements must match the basic types as per M3ValueType
    M3CodePage *            pagesReleased;

    M3SectionHandler        customSectionHandler;
}
M3Environment;

void                        Environment_Release         (IM3Environment i_environment);

// takes ownership of io_funcType and returns a pointer to the persistent version (could be same or different)
void                        Environment_AddFuncType     (IM3Environment i_environment, IM3FuncType * io_funcType);

//---------------------------------------------------------------------------------------------------------------------------------

typedef struct M3Runtime
{
    M3Compilation           compilation;

    IM3Environment          environment;

    M3CodePage *            pagesOpen;      // linked list of code pages with writable space on them
    M3CodePage *            pagesFull;      // linked list of at-capacity pages

    u32                     numCodePages;
    u32                     numActiveCodePages;

    IM3Module               modules;        // linked list of imported modules

    void *                  stack;
    void *                  originStack;
    u32                     stackSize;
    u32                     numStackSlots;
    IM3Function             lastCalled;     // last function that successfully executed

    void *                  userdata;

    M3Memory                memory;
    u32                     memoryLimit;

#if d_m3EnableStrace >= 2
    u32                     callDepth;
#endif

    M3ErrorInfo             error;
#if d_m3VerboseErrorMessages
    char                    error_message[256]; // the actual buffer. M3ErrorInfo can point to this
#endif

#if d_m3RecordBacktraces
    M3BacktraceInfo         backtrace;
#endif

	u32						newCodePageSequence;
}
M3Runtime;

void                        InitRuntime                 (IM3Runtime io_runtime, u32 i_stackSizeInBytes);
void                        Runtime_Release             (IM3Runtime io_runtime);

M3Result                    ResizeMemory                (IM3Runtime io_runtime, u32 i_numPages);
M3Result                    ResizeMemoryOf              (IM3Memory io_memory, IM3Runtime io_runtime, u32 i_numPages);

typedef void *              (* ModuleVisitor)           (IM3Module i_module, void * i_info);
void *                      ForEachModule               (IM3Runtime i_runtime, ModuleVisitor i_visitor, void * i_info);

void *                      v_FindFunction              (IM3Module i_module, const char * const i_name);

IM3CodePage                 AcquireCodePage             (IM3Runtime io_runtime);
IM3CodePage                 AcquireCodePageWithCapacity (IM3Runtime io_runtime, u32 i_lineCount);
void                        ReleaseCodePage             (IM3Runtime io_runtime, IM3CodePage i_codePage);

d_m3EndExternC

#endif // m3_env_h
