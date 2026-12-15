#ifndef JOY_INTERNAL_H
#define JOY_INTERNAL_H

#include "joy.h"

#define JOY_STACK_SIZE     1024
#define JOY_DICT_BUCKETS   127
#define JOY_MAX_SYMBOLS    1024
#define JOY_MAX_PRIMITIVES 256
#ifndef JOY_GC_THRESHOLD
#define JOY_GC_THRESHOLD   1000
#endif
#define JOY_MAX_REC_DEPTH  1000

typedef struct {
  char *name;
  int   id;
} joy_symbol_t;

typedef struct joy_dict_entry {
  int                    sym;
  joy_value_t            def;
  struct joy_dict_entry *next;
} joy_dict_entry_t;

typedef struct joy_prim_entry {
  char       *name;
  joy_prim_fn fn;
} joy_prim_entry_t;

typedef enum {
  JOY_OBJ_LIST,
  JOY_OBJ_STRING,
  JOY_OBJ_SYMBOL,
  JOY_OBJ_DICT_ENTRY
} joy_obj_type_t;

typedef struct joy_object {
  joy_obj_type_t     type;
  int                marked;
  void              *ptr;
  struct joy_object *next;
} joy_object_t;

struct joy_vm {
  jipc_mm_t   *mm;
  joy_value_t *stack;
  size_t       stack_size;
  size_t       sp;
  size_t       stack_floor;   /* lowest index the running program may pop */
  
  joy_symbol_t      symbols[JOY_MAX_SYMBOLS];
  size_t            symbol_count;
  joy_dict_entry_t *dict[JOY_DICT_BUCKETS];
  joy_prim_entry_t  prims[JOY_MAX_PRIMITIVES];
  size_t            prim_count;

  joy_status_t last_error;
  const char  *error_msg;

  /* GC tracking */
  joy_object_t *objects;
  size_t        object_count;

  /* Shadow root stack: values held only in C locals during primitives */
  joy_value_t *roots;
  size_t       root_count;
  size_t       root_cap;

  /* Native recursion guard */
  size_t rec_depth;

  /* Callback handling */
  struct joy_vm *thisvm;
  joy_vm_cb_ptr cb;
};

int         joy_intern(joy_vm_t *vm, const char *name);
void       *joy_alloc(joy_vm_t *vm, size_t size);
void        joy_free(joy_vm_t *vm, void *ptr);

joy_value_t joy_make_int(int64_t i);
joy_value_t joy_make_char(char c);
joy_value_t joy_make_string(joy_vm_t *vm, const char *s);
joy_value_t joy_make_symbol(int sym);
joy_value_t joy_make_bool(int b);
joy_value_t joy_make_list(joy_list_t *list);
joy_value_t joy_make_prim(joy_prim_fn fn);

joy_list_t *joy_list_cons(joy_vm_t *vm, joy_value_t head, joy_list_t *tail);
void        joy_push(joy_vm_t *vm, joy_value_t v);
int         joy_frame_empty(const joy_vm_t *vm);
joy_value_t joy_pop(joy_vm_t *vm);
void        joy_error(joy_vm_t *vm, joy_status_t code, const char *msg);

void         joy_exec_list(joy_vm_t *vm, joy_list_t *list);
void         joy_dict_define(joy_vm_t *vm, int sym, joy_value_t def);
joy_value_t *joy_dict_lookup(joy_vm_t *vm, int sym);

/* GC */
void joy_gc_mark(joy_vm_t *vm);
void joy_gc_sweep(joy_vm_t *vm);
void joy_gc_collect(joy_vm_t *vm);
void joy_gc_register_object(joy_vm_t *vm, joy_obj_type_t type, void *ptr);

/* Shadow roots */
size_t joy_root_frame(joy_vm_t *vm);
size_t joy_root_push(joy_vm_t *vm, joy_value_t v);   /* returns slot index */
void   joy_root_set(joy_vm_t *vm, size_t idx, joy_value_t v);
void   joy_root_release(joy_vm_t *vm, size_t frame);

#endif
