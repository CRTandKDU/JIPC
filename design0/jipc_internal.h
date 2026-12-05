#ifndef JIPC_INTERNAL_H
#define JIPC_INTERNAL_H

#include "jipc.h"

#define JIPC_MAX_NATIVE_FUNCS 256

struct jipc_vm {
    jipc_mm_t* mm;
    int64_t* stack;
    size_t stack_size;
    size_t sp;
    const int64_t* code;
    size_t code_length;
    size_t pc;
    int running;
    
    /* Phase 2: Native Function Registry */
    jipc_native_func_t native_funcs[JIPC_MAX_NATIVE_FUNCS];
    size_t native_func_count;
};

#endif /* JIPC_INTERNAL_H */
