#ifndef JIPC_H
#define JIPC_H

#include <stddef.h>
#include <stdint.h>

typedef struct jipc_vm jipc_vm_t;

/* ==========================================
 * Memory Manager / GC Interface
 * ========================================== */
typedef struct jipc_mm jipc_mm_t;

typedef struct jipc_mm_vtable {
    void* (*alloc)(jipc_mm_t* mm, size_t size);
    void  (*free)(jipc_mm_t* mm, void* ptr);
    void  (*collect)(jipc_mm_t* mm);
    void  (*destroy)(jipc_mm_t* mm);
} jipc_mm_vtable_t;

struct jipc_mm {
    const jipc_mm_vtable_t* vtable;
    void* state;
};

/* ==========================================
 * Native Function Interface (FFI)
 * ========================================== */
/* Signature for C functions exposed to the VM */
typedef int64_t (*jipc_native_func_t)(jipc_vm_t* vm, int argc, int64_t* argv);

/* Register a native function. Returns a unique ID to be used in CALL_NATIVE */
int jipc_register_native(jipc_vm_t* vm, jipc_native_func_t func);

/* ==========================================
 * VM Configuration & API
 * ========================================== */
typedef struct {
    size_t stack_size;
    jipc_mm_t* memory_manager;
} jipc_config_t;

jipc_vm_t* jipc_create(const jipc_config_t* config);
void       jipc_destroy(jipc_vm_t* vm);
int        jipc_load(jipc_vm_t* vm, const int64_t* bytecode, size_t length);
int        jipc_execute(jipc_vm_t* vm);
void       jipc_gc_collect(jipc_vm_t* vm);

jipc_mm_t* jipc_mm_create_default(void);
void       jipc_mm_destroy(jipc_mm_t* mm);

/* ==========================================
 * Instruction Set (Phase 2)
 * ========================================== */
typedef enum {
    JIPC_OP_HALT = 0,
    JIPC_OP_PUSH,
    JIPC_OP_ADD,
    JIPC_OP_ALLOC,
    JIPC_OP_GC,
    
    /* Phase 2 Additions */
    JIPC_OP_DUP,          /* Duplicate top of stack */
    JIPC_OP_LOAD,         /* Pop ptr, push *ptr */
    JIPC_OP_STORE,        /* Pop val, pop ptr, *ptr = val */
    JIPC_OP_JMP,          /* Unconditional jump to absolute PC */
    JIPC_OP_JZ,           /* Pop val, jump to absolute PC if val == 0 */
    JIPC_OP_CALL_NATIVE   /* Pop argc, pop args, call native func, push result */
} jipc_opcode_t;

#endif /* JIPC_H */
