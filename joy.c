#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include "joy_internal.h"
#include "joy_gc.h"
#include "joy_parser.h"
#include "joy_prim.h"

/* ============================================================
 * Memory management (via injected MM)
 * ============================================================ */
void *joy_alloc(joy_vm_t *vm, size_t size) {
  return vm->mm->vtable->alloc(vm->mm, size);
}

void joy_free(joy_vm_t *vm, void *ptr) {
  if (vm->mm->vtable->free) vm->mm->vtable->free(vm->mm, ptr);
}

/* ============================================================
 * Error handling
 * ============================================================ */
void joy_error(joy_vm_t *vm, joy_status_t code, const char *msg) {
  if (vm->last_error == JOY_OK) {
    vm->last_error = code;
    vm->error_msg = msg;
  }
}

/* ============================================================
 * Symbol table
 * ============================================================ */
int joy_intern(joy_vm_t *vm, const char *name) {
  for (size_t i = 0; i < vm->symbol_count; i++) {
    if (strcmp(vm->symbols[i].name, name) == 0) return vm->symbols[i].id;
  }
  if (vm->symbol_count >= JOY_MAX_SYMBOLS) return -1;
  size_t len = strlen(name) + 1;
  char *copy = joy_alloc(vm, len);
  if (!copy) return -1;
  memcpy(copy, name, len);
  int id = (int)vm->symbol_count;
  vm->symbols[id].name = copy;
  vm->symbols[id].id = id;
  vm->symbol_count++;
  joy_gc_register_object(vm, JOY_OBJ_SYMBOL, copy);
  return id;
}

const char *joy_symbol_name(const joy_vm_t *vm, int sym) {
  if (sym < 0 || sym >= (int)vm->symbol_count) return "?";
  return vm->symbols[sym].name;
}

/* ============================================================
 * Value constructors
 * ============================================================ */
joy_value_t joy_make_int(int64_t i) {
  joy_value_t v = { JOY_INT, { .i = i } };
  return v;
}

joy_value_t joy_make_char(char c) {
  joy_value_t v = { JOY_CHAR, { .c = c } };
  return v;
}

joy_value_t joy_make_string(joy_vm_t *vm, const char *s) {
    size_t len = strlen(s) + 1;
    char *copy = vm->mm->vtable->alloc(vm->mm, len);
    if (!copy) {
        joy_error(vm, JOY_ERR_NOMEM, "out of memory");
        return joy_make_int(0);
    }

    memcpy(copy, s, len);

    joy_value_t v = { JOY_STRING, { .s = copy } };

    /* Root the newborn string before GC registration. */
    size_t f = joy_root_frame(vm);
    joy_root_push(vm, v);
    joy_gc_register_object(vm, JOY_OBJ_STRING, copy);
    joy_root_release(vm, f);

    return v;
}
/* joy_value_t joy_make_string(joy_vm_t *vm, const char *s) { */
/*     size_t len = strlen(s) + 1; */
/*     char *copy = joy_alloc(vm, len); */
/*     if (!copy) { joy_error(vm, JOY_ERR_NOMEM, "out of memory"); return joy_make_int(0); } */
/*     memcpy(copy, s, len); */

/*     joy_value_t v = { JOY_STRING, { .s = copy } }; */
/*     size_t f = joy_root_frame(vm); */
/*     joy_root_push(vm, v);                                  /\* root before registering *\/ */
/*     joy_gc_register_object(vm, JOY_OBJ_STRING, copy); */
/*     joy_root_release(vm, f); */
/*     return v; */
/* } */

joy_value_t joy_make_symbol(int sym) {
  joy_value_t v = { JOY_SYMBOL, { .sym = sym } };
  return v;
}

joy_value_t joy_make_bool(int b) {
  joy_value_t v = { JOY_BOOLEAN, { .b = b ? 1 : 0 } };
  return v;
}

joy_value_t joy_make_list(joy_list_t *list) {
  joy_value_t v = { JOY_LIST, { .list = list } };
  return v;
}

joy_value_t joy_make_prim(joy_prim_fn fn) {
  joy_value_t v = { JOY_PRIMITIVE, { .prim = fn } };
  return v;
}

/* ============================================================
 * List operations
 * ============================================================ */
joy_list_t *joy_list_cons(joy_vm_t *vm, joy_value_t head, joy_list_t *tail) {
  joy_list_t *cell = joy_alloc(vm, sizeof(joy_list_t));
  if (!cell) return NULL;
  cell->head = head;
  cell->tail = tail;
  joy_gc_register_object(vm, JOY_OBJ_LIST, cell);
  return cell;
}

/* ============================================================
 * Stack operations
 * ============================================================ */
void joy_push(joy_vm_t *vm, joy_value_t v) {
  if (vm->sp >= vm->stack_size) {
    joy_error(vm, JOY_ERR_STACK_OVERFLOW, "stack overflow");
    return;
  }
  vm->stack[vm->sp++] = v;
}

int joy_frame_empty(const joy_vm_t *vm) {
    return vm->sp <= vm->stack_floor;
}

joy_value_t joy_pop(joy_vm_t *vm) {
  if (joy_frame_empty(vm)) {
    joy_error(vm, JOY_ERR_STACK_UNDERFLOW, "stack underflow");
    return joy_make_int(0);
  }
  return vm->stack[--vm->sp];
}

/* ============================================================
 * Dictionary
 * ============================================================ */
void joy_dict_define(joy_vm_t *vm, int sym, joy_value_t def) {
    size_t f = joy_root_frame(vm);
    joy_root_push(vm, def);

    size_t bucket = (size_t)sym % JOY_DICT_BUCKETS;

    joy_dict_entry_t *entry =
        vm->mm->vtable->alloc(vm->mm, sizeof(joy_dict_entry_t));
    if (!entry) {
        joy_error(vm, JOY_ERR_NOMEM, "out of memory");
        joy_root_release(vm, f);
        return;
    }

    entry->sym  = sym;
    entry->def  = def;
    entry->next = vm->dict[bucket];
    vm->dict[bucket] = entry;

    joy_gc_register_object(vm, JOY_OBJ_DICT_ENTRY, entry);

    joy_root_release(vm, f);
}

joy_value_t *joy_dict_lookup(joy_vm_t *vm, int sym) {
  size_t bucket = (size_t)sym % JOY_DICT_BUCKETS;
  for (joy_dict_entry_t *e = vm->dict[bucket]; e; e = e->next) {
    if (e->sym == sym) return &e->def;
  }
  return NULL;
}

/* ============================================================
 * Executor
 * ============================================================ */
static void joy_exec_list_inner(joy_vm_t *vm, joy_list_t *list);

void joy_exec_list(joy_vm_t *vm, joy_list_t *list) {
    size_t f = joy_root_frame(vm);
    joy_root_push(vm, joy_make_list(list));
    if (vm->last_error == JOY_OK) {
        joy_exec_list_inner(vm, list);
    }
    joy_root_release(vm, f);
}

void joy_exec_list_inner(joy_vm_t *vm, joy_list_t *list) {
  for (joy_list_t *p = list; p; p = p->tail) {
    if (vm->last_error != JOY_OK) return;
    joy_value_t v = p->head;

    /* Callback execution point */
    if( vm->cb ){
      vm->cb( vm->thisvm, v );
    }

    switch (v.type) {
    case JOY_PRIMITIVE:
      v.data.prim(vm);
      break;
    case JOY_SYMBOL: {
      joy_value_t *def = joy_dict_lookup(vm, v.data.sym);
      if (!def) {
	joy_error(vm, JOY_ERR_UNDEFINED, joy_symbol_name(vm, v.data.sym));
	return;
      }
      if (def->type == JOY_LIST) {
	joy_exec_list(vm, def->data.list);
      } else if (def->type == JOY_PRIMITIVE) {
	def->data.prim(vm);
      } else {
	joy_push(vm, *def);
      }
      break;
    }
    default:
      joy_push(vm, v);
      break;
    }
  }
}

joy_status_t joy_execute_list(joy_vm_t *vm, joy_list_t *program) {
  vm->last_error = JOY_OK;
  vm->error_msg = NULL;
  joy_exec_list(vm, program);
  return vm->last_error;
}

joy_status_t joy_execute_string(joy_vm_t *vm, const char *src) {
  joy_parser_t parser = { vm, src, 0 };
  vm->last_error = JOY_OK;
  vm->error_msg = NULL;
    
  while (1) {
    skip_ws(&parser);
    if (!parser.src[parser.pos]) break;
    if (vm->last_error != JOY_OK) return vm->last_error;
        
    joy_form_t form = parse_form(&parser);
    if (vm->last_error != JOY_OK) return vm->last_error;
        
    if (form.is_def) {
      joy_dict_define(vm, form.sym, joy_make_list(form.body));
    } else if (form.body) {
      joy_exec_list(vm, form.body);
    }
  }
  return vm->last_error;
}


/* ============================================================
 * Lifecycle
 * ============================================================ */
joy_vm_t *joy_create(jipc_mm_t *mm) {
  if (!mm || !mm->vtable || !mm->vtable->alloc) return NULL;
  joy_vm_t *vm = mm->vtable->alloc(mm, sizeof(joy_vm_t));
  if (!vm) return NULL;
  memset(vm, 0, sizeof(joy_vm_t));
  vm->mm = mm;
  vm->stack_size = JOY_STACK_SIZE;
  vm->stack = mm->vtable->alloc(mm, sizeof(joy_value_t) * vm->stack_size);
  if (!vm->stack) {
    mm->vtable->free(mm, vm);
    return NULL;
  }

  vm->cb = NULL;
  vm->thisvm = NULL;

  joy_register_all_primitives( vm );

  return vm;
}

joy_vm_t *joy_create_cb(jipc_mm_t *mm, joy_vm_cb_ptr func)
{
  joy_vm_t *vm = joy_create( mm );
  if( vm ){
    vm->cb = func;
    vm->thisvm = vm;
  }
  return vm;
}

void joy_destroy(joy_vm_t *vm) {
  if (!vm) return;
  jipc_mm_t *mm = vm->mm;
    
  /* Free all tracked objects */
  joy_object_t *obj = vm->objects;
  while (obj) {
    joy_object_t *next = obj->next;
    if (obj->type != JOY_OBJ_SYMBOL) {
      mm->vtable->free(mm, obj->ptr);
    }
    mm->vtable->free(mm, obj);
    obj = next;
  }
    
  if (vm->stack) mm->vtable->free(mm, vm->stack);

  if (vm->roots && mm->vtable->free) mm->vtable->free(mm, vm->roots);
    
  mm->vtable->free(mm, vm);
}

/* ============================================================
 * Public API
 * ============================================================ */
size_t joy_stack_depth(const joy_vm_t *vm) {
  return vm ? vm->sp : 0;
}

joy_status_t joy_stack_peek(const joy_vm_t *vm, size_t depth, joy_value_t *out) {
  if (!vm || !out) return JOY_ERR_ARG;
  if (depth >= vm->sp) return JOY_ERR_STACK_UNDERFLOW;
  *out = vm->stack[vm->sp - 1 - depth];
  return JOY_OK;
}

joy_status_t joy_stack_pop_int(joy_vm_t *vm, int64_t *out) {
  if (!vm || !out) return JOY_ERR_ARG;
  if (joy_frame_empty(vm)) return JOY_ERR_STACK_UNDERFLOW;
  joy_value_t v = vm->stack[--vm->sp];
  if (v.type != JOY_INT) return JOY_ERR_TYPE;
  *out = v.data.i;
  return JOY_OK;
}

const char *joy_error_string(joy_vm_t *vm) {
  if (!vm) return "invalid VM";
  return vm->error_msg ? vm->error_msg : "no error";
}

