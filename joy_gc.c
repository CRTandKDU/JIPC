#include "joy_internal.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

/* ============================================================
 * Shadow root stack (protects values held only in C locals)
 * ============================================================ */
size_t joy_root_frame(joy_vm_t *vm) { return vm->root_count; }

static int roots_grow(joy_vm_t *vm) {
  size_t ncap = vm->root_cap ? vm->root_cap * 2 : 64;
  if (ncap <= vm->root_cap) return 0;
  if (ncap > SIZE_MAX / sizeof(joy_value_t)) return 0;

  joy_value_t *nr = vm->mm->vtable->alloc(vm->mm, sizeof(joy_value_t) * ncap);
  if (!nr) return 0;
  if (vm->root_count)
    memcpy(nr, vm->roots, sizeof(joy_value_t) * vm->root_count);
  if (vm->roots && vm->mm->vtable->free)
    vm->mm->vtable->free(vm->mm, vm->roots);
  vm->roots    = nr;
  vm->root_cap = ncap;
  return 1;
}

size_t joy_root_push(joy_vm_t *vm, joy_value_t v) {
  if (vm->root_count == vm->root_cap && !roots_grow(vm)) {
    joy_error(vm, JOY_ERR_NOMEM, "root stack out of memory");
    return (size_t)-1;
  }
  vm->roots[vm->root_count] = v;
  return vm->root_count++;
}

void joy_root_set(joy_vm_t *vm, size_t idx, joy_value_t v) {
  if (idx < vm->root_count) vm->roots[idx] = v;
}

void joy_root_release(joy_vm_t *vm, size_t frame) {
  if (frame <= vm->root_count) vm->root_count = frame;
}

/* ============================================================
 * Phase 4: Object tracking for GC
 * ============================================================ */
size_t joy_gc_live_objects(const joy_vm_t *vm) {
  return vm ? vm->object_count : 0;
}

size_t joy_gc_total_allocated(const joy_vm_t *vm) {
  return vm ? vm->object_count : 0;
}

void joy_gc_register_object(joy_vm_t *vm, joy_obj_type_t type, void *ptr) {
    /* Collect before adding a new tracker, not while a newborn payload
       is untracked and unrooted. */
    if (vm->object_count >= JOY_GC_THRESHOLD) {
        joy_gc_collect(vm);
    }

    joy_object_t *obj = vm->mm->vtable->alloc(vm->mm, sizeof(joy_object_t));
    if (!obj) {
        joy_error(vm, JOY_ERR_NOMEM, "out of memory for GC tracker");
        return;
    }

    obj->type   = type;
    obj->marked = 0;
    obj->ptr    = ptr;
    obj->next   = vm->objects;

    vm->objects = obj;
    vm->object_count++;
}

/* void joy_gc_register_object(joy_vm_t *vm, joy_obj_type_t type, void *ptr) { */
/*   joy_object_t *obj = vm->mm->vtable->alloc(vm->mm, sizeof(joy_object_t)); */
/*   if (!obj) return; */
/*   obj->type = type; */
/*   obj->marked = 0; */
/*   obj->ptr = ptr; */
/*   obj->next = vm->objects; */
/*   vm->objects = obj; */
/*   vm->object_count++; */
    
/*   if (vm->object_count > JOY_GC_THRESHOLD) { */
/*     joy_gc_collect(vm); */
/*   } */
/* } */

void joy_gc_collect(joy_vm_t *vm) {
#ifdef JOY_GC_COLLECT_DEBUG
  fprintf(stderr, "[gc] collect: %lu objects\n",
	  (unsigned long)vm->object_count);
#endif
  joy_gc_mark(vm);
  joy_gc_sweep(vm);
}

static void mark_value(joy_vm_t *vm, joy_value_t *v) {
  switch (v->type) {
  case JOY_STRING:
    if (v->data.s) {
      for (joy_object_t *o = vm->objects; o; o = o->next) {
	if (o->type == JOY_OBJ_STRING && o->ptr == v->data.s) {
	  o->marked = 1;
	  break;
	}
      }
    }
    break;
  case JOY_LIST:
    if (v->data.list) {
      for (joy_object_t *o = vm->objects; o; o = o->next) {
	if (o->type == JOY_OBJ_LIST && o->ptr == v->data.list) {
	  if (!o->marked) {
	    o->marked = 1;
	    joy_list_t *list = v->data.list;
	    mark_value(vm, &list->head);
	    if (list->tail) {
	      joy_value_t tail_v = { JOY_LIST, { .list = list->tail } };
	      mark_value(vm, &tail_v);
	    }
	  }
	  break;
	}
      }
    }
    break;
  default:
    break;
  }
}

void joy_gc_mark(joy_vm_t *vm) {
  /* Shadow roots: values held in C locals by running primitives */
  for (size_t i = 0; i < vm->root_count; i++) {
    mark_value(vm, &vm->roots[i]);
  }

  /* Mark stack */
  for (size_t i = 0; i < vm->sp; i++) {
    mark_value(vm, &vm->stack[i]);
  }
    
  /* Mark dictionary */
  for (size_t i = 0; i < JOY_DICT_BUCKETS; i++) {
    for (joy_dict_entry_t *e = vm->dict[i]; e; e = e->next) {
      for (joy_object_t *o = vm->objects; o; o = o->next) {
	if (o->type == JOY_OBJ_DICT_ENTRY && o->ptr == e) {
	  o->marked = 1;
	  break;
	}
      }
      mark_value(vm, &e->def);
    }
  }
    
  /* Mark symbols */
  for (size_t i = 0; i < vm->symbol_count; i++) {
    if (vm->symbols[i].name) {
      for (joy_object_t *o = vm->objects; o; o = o->next) {
	if (o->type == JOY_OBJ_SYMBOL && o->ptr == vm->symbols[i].name) {
	  o->marked = 1;
	  break;
	}
      }
    }
  }
}

void joy_gc_sweep(joy_vm_t *vm) {
  joy_object_t **obj_ptr = &vm->objects;
  while (*obj_ptr) {
    if (!(*obj_ptr)->marked) {
      joy_object_t *unreached = *obj_ptr;
      *obj_ptr = unreached->next;
            
      switch (unreached->type) {
      case JOY_OBJ_LIST:
	vm->mm->vtable->free(vm->mm, unreached->ptr);
	break;
      case JOY_OBJ_STRING:
	vm->mm->vtable->free(vm->mm, unreached->ptr);
	break;
      case JOY_OBJ_SYMBOL:
	/* Don't free symbols - they're in the symbols array */
	break;
      case JOY_OBJ_DICT_ENTRY:
	vm->mm->vtable->free(vm->mm, unreached->ptr);
	break;
      }
            
      vm->mm->vtable->free(vm->mm, unreached);
      vm->object_count--;
    } else {
      (*obj_ptr)->marked = 0;
      obj_ptr = &(*obj_ptr)->next;
    }
  }
}
