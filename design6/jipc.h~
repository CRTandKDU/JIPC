#ifndef JIPC_H
#define JIPC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==========================================================
 * Opaque handles
 * ========================================================== */
typedef struct jipc_vm jipc_vm_t;
typedef struct jipc_mm jipc_mm_t;

/* ==========================================================
 * Status codes
 * ========================================================== */
typedef enum {
    JIPC_OK                  =   0,
    JIPC_ERR_ARG             =  -1,  /* bad argument / API misuse          */
    JIPC_ERR_NOMEM           =  -2,  /* allocator returned NULL            */
    JIPC_ERR_STACK_OVERFLOW  =  -3,
    JIPC_ERR_STACK_UNDERFLOW =  -4,
    JIPC_ERR_BAD_OPCODE      =  -5,
    JIPC_ERR_TRUNCATED       =  -6,  /* program ended mid-instruction      */
    JIPC_ERR_PC              =  -7,  /* jump target out of range           */
    JIPC_ERR_NATIVE          =  -8,  /* bad native id / argc               */
    JIPC_ERR_STATE           =  -9,  /* not loaded, halted, or re-entrant  */
    JIPC_ERR_NULL_PTR        = -10   /* LOAD/STORE/FREE through NULL       */
} jipc_status_t;

/* ==========================================================
 * Pluggable memory manager / GC interface
 *
 * Only `alloc` is mandatory. `free`, `collect` and `destroy`
 * may be NULL (e.g. a pure tracing GC that never frees
 * explicitly). The embedder owns the jipc_mm_t lifetime; the
 * VM never destroys it.
 * ========================================================== */
typedef struct jipc_mm_vtable {
    void *(*alloc)(jipc_mm_t *mm, size_t size);
    void  (*free)(jipc_mm_t *mm, void *ptr);
    void  (*collect)(jipc_mm_t *mm);
    void  (*destroy)(jipc_mm_t *mm);
} jipc_mm_vtable_t;

struct jipc_mm {
    const jipc_mm_vtable_t *vtable;
    void                   *state;   /* MM-private data */
};

jipc_mm_t *jipc_mm_create_default(void);   /* calloc/free, collect = no-op */
void       jipc_mm_destroy(jipc_mm_t *mm);

/* ==========================================================
 * Native (host C) functions
 * ========================================================== */
typedef int64_t (*jipc_native_func_t)(jipc_vm_t *vm, int argc, int64_t *argv);

/* Returns the native id (>= 0) used by JIPC_OP_CALL_NATIVE, or -1. */
int jipc_register_native(jipc_vm_t *vm, jipc_native_func_t func);

/* ==========================================================
 * VM lifecycle & execution
 * ========================================================== */
typedef struct {
    size_t     stack_size;        /* 0 => 1024 slots */
    jipc_mm_t *memory_manager;    /* required, borrowed */
} jipc_config_t;

jipc_vm_t *jipc_create(const jipc_config_t *config);
void       jipc_destroy(jipc_vm_t *vm);

/* Borrow bytecode (must outlive execution). Resets PC and stack. */
int  jipc_load(jipc_vm_t *vm, const int64_t *bytecode, size_t length);
int  jipc_execute(jipc_vm_t *vm);
void jipc_gc_collect(jipc_vm_t *vm);

/* Diagnostics & result access (safe for external embedders). */
int         jipc_last_error(const jipc_vm_t *vm);
const char *jipc_error_string(const jipc_vm_t *vm);
size_t      jipc_stack_depth(const jipc_vm_t *vm);
/* depth_from_top: 0 == top of stack. Writes result to *out. */
int         jipc_stack_peek(const jipc_vm_t *vm, size_t depth_from_top, int64_t *out);

/* ==========================================================
 * Instruction set
 * Values 0..10 are frozen (Phase 1/2 bytecode compatibility).
 * ========================================================== */
typedef enum {
    JIPC_OP_HALT        = 0,
    JIPC_OP_PUSH        = 1,   /* PUSH imm                       */
    JIPC_OP_ADD         = 2,   /* a b -- a+b                     */
    JIPC_OP_ALLOC       = 3,   /* ALLOC nbytes -- ptr            */
    JIPC_OP_GC          = 4,
    JIPC_OP_DUP         = 5,   /* v -- v v                       */
    JIPC_OP_LOAD        = 6,   /* ptr -- *ptr                    */
    JIPC_OP_STORE       = 7,   /* ptr val --                     */
    JIPC_OP_JMP         = 8,   /* JMP abs_pc                     */
    JIPC_OP_JZ          = 9,   /* cond -- ; jump if cond == 0    */
    JIPC_OP_CALL_NATIVE = 10,  /* a1..aN N -- result ; CALL id   */
    JIPC_OP_FREE        = 11,  /* ptr --                         */
    JIPC_OP_SWAP        = 12,  /* a b -- b a                     */
    JIPC_OP_DROP        = 13   /* v --                           */
} jipc_opcode_t;

#ifdef __cplusplus
}
#endif
#endif /* JIPC_H */
