#ifndef JOY_H
#define JOY_H

#include <stddef.h>
#include <stdint.h>
#include "jipc.h"

typedef struct joy_vm joy_vm_t;


typedef enum {
    JOY_OK = 0,
    JOY_ERR_ARG,
    JOY_ERR_NOMEM,
    JOY_ERR_PARSE,
    JOY_ERR_STACK_UNDERFLOW,
    JOY_ERR_STACK_OVERFLOW,
    JOY_ERR_TYPE,
    JOY_ERR_UNDEFINED,
    JOY_ERR_DIVZERO,
} joy_status_t;

typedef enum {
    JOY_INT,
    JOY_CHAR,
    JOY_STRING,
    JOY_SYMBOL,
    JOY_BOOLEAN,
    JOY_LIST,
    JOY_PRIMITIVE,
} joy_type_t;

typedef struct joy_list joy_list_t;
typedef struct joy_value joy_value_t;
typedef void (*joy_prim_fn)(joy_vm_t *vm);

struct joy_value {
    joy_type_t type;
    union {
        int64_t i;
        char c;
        char *s;
        int sym;
        int b;
        joy_list_t *list;
        joy_prim_fn prim;
    } data;
};

struct joy_list {
    joy_value_t head;
    joy_list_t *tail;
};

typedef void (*joy_vm_cb_ptr)(joy_vm_t *, joy_value_t );

joy_vm_t *joy_create(jipc_mm_t *mm);
joy_vm_t *joy_create_cb(jipc_mm_t *mm, joy_vm_cb_ptr func);
void joy_destroy(joy_vm_t *vm);

joy_status_t joy_execute_string(joy_vm_t *vm, const char *src);
joy_status_t joy_execute_list(joy_vm_t *vm, joy_list_t *program);

size_t joy_stack_depth(const joy_vm_t *vm);
joy_status_t joy_stack_peek(const joy_vm_t *vm, size_t depth, joy_value_t *out);
joy_status_t joy_stack_pop_int(joy_vm_t *vm, int64_t *out);

/* Symbol inspection (public API) */
const char *joy_symbol_name(const joy_vm_t *vm, int sym);

const char *joy_error_string(joy_vm_t *vm);
int joy_register_primitive(joy_vm_t *vm, const char *name, joy_prim_fn fn);

/* Phase 4: GC statistics */
size_t joy_gc_live_objects(const joy_vm_t *vm);
size_t joy_gc_total_allocated(const joy_vm_t *vm);

/* File loading */
joy_status_t joy_load_file(joy_vm_t *vm, const char *filename);

#endif
