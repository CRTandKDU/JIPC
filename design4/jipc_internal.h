#ifndef JIPC_INTERNAL_H
#define JIPC_INTERNAL_H

#include "jipc.h"

#define JIPC_MAX_NATIVE_FUNCS 256

/*
 * INTERNAL ONLY. Included by jipc.c and the unit tests.
 * External embedders must include jipc.h alone.
 */
struct jipc_vm {
    jipc_mm_t *mm;

    int64_t *stack;
    size_t   stack_size;
    size_t   sp;

    const int64_t *code;      /* borrowed, not owned */
    size_t         code_length;
    size_t         pc;

    int running;
    int executing;            /* re-entrancy guard */

    jipc_native_func_t native_funcs[JIPC_MAX_NATIVE_FUNCS];
    size_t             native_func_count;

    jipc_status_t last_error;
    const char   *error_msg;  /* static string, never freed */
    size_t        error_pc;
};

#endif /* JIPC_INTERNAL_H */
