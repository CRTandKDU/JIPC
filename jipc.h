#ifndef JIPC_H
#define JIPC_H

#include <stddef.h>
#include <stdint.h>
#include "jipc_mm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct jipc_vm jipc_vm_t;

typedef enum {
    JIPC_OK                  =   0,
    JIPC_ERR_ARG             =  -1,
    JIPC_ERR_NOMEM           =  -2,
    JIPC_ERR_STACK_OVERFLOW  =  -3,
    JIPC_ERR_STACK_UNDERFLOW =  -4,
    JIPC_ERR_BAD_OPCODE      =  -5,
    JIPC_ERR_TRUNCATED       =  -6,
    JIPC_ERR_PC              =  -7,
    JIPC_ERR_NATIVE          =  -8,
    JIPC_ERR_STATE           =  -9,
    JIPC_ERR_NULL_PTR        = -10
} jipc_status_t;

/* Native functions */
typedef int64_t (*jipc_native_func_t)(jipc_vm_t *vm, int argc, int64_t *argv);
int jipc_register_native(jipc_vm_t *vm, jipc_native_func_t func);

/* VM lifecycle */
typedef struct {
    size_t     stack_size;
    jipc_mm_t *memory_manager;
} jipc_config_t;

jipc_vm_t *jipc_create(const jipc_config_t *config);
void       jipc_destroy(jipc_vm_t *vm);
int        jipc_load(jipc_vm_t *vm, const int64_t *bytecode, size_t length);
int        jipc_execute(jipc_vm_t *vm);
void       jipc_gc_collect(jipc_vm_t *vm);

int         jipc_last_error(const jipc_vm_t *vm);
const char *jipc_error_string(const jipc_vm_t *vm);
size_t      jipc_stack_depth(const jipc_vm_t *vm);
int         jipc_stack_peek(const jipc_vm_t *vm, size_t depth_from_top, int64_t *out);

typedef enum {
    JIPC_OP_HALT        = 0,
    JIPC_OP_PUSH        = 1,
    JIPC_OP_ADD         = 2,
    JIPC_OP_ALLOC       = 3,
    JIPC_OP_GC          = 4,
    JIPC_OP_DUP         = 5,
    JIPC_OP_LOAD        = 6,
    JIPC_OP_STORE       = 7,
    JIPC_OP_JMP         = 8,
    JIPC_OP_JZ          = 9,
    JIPC_OP_CALL_NATIVE = 10,
    JIPC_OP_FREE        = 11,
    JIPC_OP_SWAP        = 12,
    JIPC_OP_DROP        = 13
} jipc_opcode_t;

#ifdef __cplusplus
}
#endif
#endif /* JIPC_H */
