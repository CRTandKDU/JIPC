#include "joy_internal.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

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
	  (unsigned long)vm->object_count);  joy_gc_mark(vm);
#endif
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

static int joy_frame_empty(const joy_vm_t *vm) {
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
/* void joy_dict_define(joy_vm_t *vm, int sym, joy_value_t def) { */
/*   size_t bucket = (size_t)sym % JOY_DICT_BUCKETS; */
/*   joy_dict_entry_t *entry = joy_alloc(vm, sizeof(joy_dict_entry_t)); */
/*   if (!entry) return; */
/*   entry->sym = sym; */
/*   entry->def = def; */
/*   entry->next = vm->dict[bucket]; */
/*   vm->dict[bucket] = entry; */
/*   joy_gc_register_object(vm, JOY_OBJ_DICT_ENTRY, entry); */
/* } */

joy_value_t *joy_dict_lookup(joy_vm_t *vm, int sym) {
  size_t bucket = (size_t)sym % JOY_DICT_BUCKETS;
  for (joy_dict_entry_t *e = vm->dict[bucket]; e; e = e->next) {
    if (e->sym == sym) return &e->def;
  }
  return NULL;
}

/* ============================================================
 * Parser
 * ============================================================ */
typedef struct {
  joy_vm_t *vm;
  const char *src;
  size_t pos;
} joy_parser_t;

static void skip_ws(joy_parser_t *p) {
  while (p->src[p->pos]) {
    char c = p->src[p->pos];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      p->pos++;
    } else if (c == '#') {
      while (p->src[p->pos] && p->src[p->pos] != '\n') p->pos++;
    } else {
      break;
    }
  }
}

static int parse_int(joy_parser_t *p, int64_t *out) {
  size_t start = p->pos;
  if (p->src[p->pos] == '-') p->pos++;
  if (p->src[p->pos] < '0' || p->src[p->pos] > '9') {
    p->pos = start;
    return 0;
  }
  while (p->src[p->pos] >= '0' && p->src[p->pos] <= '9') p->pos++;
  char buf[64];
  size_t len = p->pos - start;
  if (len >= sizeof(buf)) {
    p->pos = start;
    return 0;
  }
  memcpy(buf, &p->src[start], len);
  buf[len] = 0;
  *out = strtoll(buf, NULL, 10);
  return 1;
}

static int parse_char(joy_parser_t *p, char *out) {
  if (p->src[p->pos] != '\'') return 0;
  p->pos++;
    
  if (p->src[p->pos] == '\0') {
    joy_error(p->vm, JOY_ERR_PARSE, "unclosed character literal");
    return 0;
  }
    
  if (p->src[p->pos] == '\\') {
    p->pos++;
    switch (p->src[p->pos]) {
    case 'n':  *out = '\n'; break;
    case 't':  *out = '\t'; break;
    case '\\': *out = '\\'; break;
    case '\'': *out = '\''; break;
    case '0':  *out = '\0'; break;
    default:   *out = p->src[p->pos]; break;
    }
  } else {
    *out = p->src[p->pos];
  }
  p->pos++;
    
  if (p->src[p->pos] != '\'') {
    joy_error(p->vm, JOY_ERR_PARSE, "unclosed character literal");
    return 0;
  }
  p->pos++;
  return 1;
}

static int parse_string(joy_parser_t *p, char **out) {
  if (p->src[p->pos] != '"') return 0;
  p->pos++;
  size_t start = p->pos;
  while (p->src[p->pos] && p->src[p->pos] != '"') {
    if (p->src[p->pos] == '\\') p->pos++;
    p->pos++;
  }
  size_t len = p->pos - start;
  char *buf = joy_alloc(p->vm, len + 1);
  if (!buf) return 0;
  size_t j = 0;
  for (size_t i = start; i < p->pos; i++) {
    if (p->src[i] == '\\' && i + 1 < p->pos) {
      i++;
      switch (p->src[i]) {
      case 'n': buf[j++] = '\n'; break;
      case 't': buf[j++] = '\t'; break;
      case '\\': buf[j++] = '\\'; break;
      case '"': buf[j++] = '"'; break;
      default: buf[j++] = p->src[i]; break;
      }
    } else {
      buf[j++] = p->src[i];
    }
  }
  buf[j] = 0;
  p->pos++;
  *out = buf;
  return 1;
}

typedef struct {
  int is_def;
  int sym;
  joy_list_t *body;
} joy_form_t;

static joy_list_t *parse_quotation(joy_parser_t *p);
static joy_form_t parse_form(joy_parser_t *p);


static joy_value_t parse_value(joy_parser_t *p) {
  skip_ws(p);
  if (!p->src[p->pos]) return joy_make_int(0);
    
  if (p->src[p->pos] == '[') {
    return joy_make_list(parse_quotation(p));
  }
    
  int64_t i;
  if (parse_int(p, &i)) return joy_make_int(i);
    
  char c;
  if (parse_char(p, &c)) return joy_make_char(c);
    
  char *s;
  if (parse_string(p, &s)) {
    joy_value_t v = { JOY_STRING, { .s = s } };
    return v;
  }
    
  size_t start = p->pos;
  while (p->src[p->pos] && p->src[p->pos] != ' ' && p->src[p->pos] != '\t' &&
	 p->src[p->pos] != '\n' && p->src[p->pos] != '\r' &&
	 p->src[p->pos] != '[' && p->src[p->pos] != ']' &&
	 p->src[p->pos] != ';') {
    /* Stop on '=' only if followed by another '=' (i.e., '==') */
    if (p->src[p->pos] == '=' && p->src[p->pos + 1] == '=') break;
    p->pos++;
  }
  size_t len = p->pos - start;
  if (0 == len)
    {
      char msg[96];
      unsigned char uc = (unsigned char)p->src[p->pos];
      snprintf(msg, sizeof(msg),
	       "unexpected character '%c' (0x%02X) at position %lu",
	       (uc >= 32 && uc < 127) ? (char)uc : '?',
	       uc,
	       (unsigned long)p->pos);
      joy_error(p->vm, JOY_ERR_PARSE, msg);
      return joy_make_int(0);
    }
  /* if (len == 0) { */
  /*   joy_error(p->vm, JOY_ERR_PARSE, "unexpected character"); */
  /*   return joy_make_int(0); */
  /* } */
  char buf[256];
  if (len >= sizeof(buf)) len = sizeof(buf) - 1;
  memcpy(buf, &p->src[start], len);
  buf[len] = 0;
    
  /* Check for boolean literals */
  if (strcmp(buf, "true") == 0) return joy_make_bool(1);
  if (strcmp(buf, "false") == 0) return joy_make_bool(0);
    
  int sym = joy_intern(p->vm, buf);
  return joy_make_symbol(sym);
}

static joy_list_t *parse_quotation(joy_parser_t *p) {
    /*
     * Tolerate both conventions:
     *   - parse_value() has not consumed '[' yet
     *   - parse_value() has already consumed '['
     */
    if (p->src[p->pos] == '[') {
        p->pos++;
    }

    joy_vm_t *vm = p->vm;

    joy_list_t  *list = NULL;
    joy_list_t **tail = &list;

    size_t frame = joy_root_frame(vm);
    size_t list_slot = joy_root_push(vm, joy_make_list(NULL));
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, frame);
        return NULL;
    }

    for (;;) {
        skip_ws(p);

        char c = p->src[p->pos];

        if (c == '\0') {
            joy_error(vm, JOY_ERR_PARSE, "unterminated quotation");
            break;
        }

        if (c == ']') {
            p->pos++;
            break;
        }

        size_t old_pos = p->pos;

        joy_value_t v = parse_value(p);
        if (vm->last_error != JOY_OK) break;

        if (p->pos == old_pos) {
            joy_error(vm, JOY_ERR_PARSE, "parser did not advance");
            break;
        }

        /* Root v while we allocate the list cell. */
        size_t vf = joy_root_frame(vm);
        joy_root_push(vm, v);

        joy_list_t *cell = joy_list_cons(vm, v, NULL);
        if (cell) {
            *tail = cell;
            tail  = &cell->tail;
            joy_root_set(vm, list_slot, joy_make_list(list));
        }

        joy_root_release(vm, vf);

        if (!cell || vm->last_error != JOY_OK) {
            if (!cell && vm->last_error == JOY_OK) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            }
            break;
        }
    }

    joy_root_release(vm, frame);
    return list;
}

/*   if (p->src[p->pos] != '[') { */
/*     joy_error(p->vm, JOY_ERR_PARSE, "expected '['"); */
/*     return NULL; */
/*   } */
/*   p->pos++; */
/*   joy_list_t *list = NULL; */
/*   joy_list_t **tail = &list; */
/*   while (1) { */
/*     skip_ws(p); */
/*     if (!p->src[p->pos]) { */
/*       joy_error(p->vm, JOY_ERR_PARSE, "unclosed quotation"); */
/*       return list; */
/*     } */
/*     if (p->src[p->pos] == ']') { */
/*       p->pos++; */
/*       break; */
/*     } */
/*     joy_value_t v = parse_value(p); */
/*     if (p->vm->last_error != JOY_OK) return list; */
/*     *tail = joy_list_cons(p->vm, v, NULL); */
/*     if (!*tail) { */
/*       joy_error(p->vm, JOY_ERR_NOMEM, "out of memory"); */
/*       return list; */
/*     } */
/*     tail = &(*tail)->tail; */
/*     /\* Keep the partially built list reachable from the roots. *\/ */
/*     /\* joy_root_set(vm, slot, joy_make_list(list)); *\/ */
/*   } */
/*   return list; */
/* } */


/* Parse an unbracketed sequence of values up to ';' or end of input.
 * Used for definition bodies:  DEFINE square == dup * ;             */
static joy_list_t *parse_body(joy_parser_t *p)
{
    joy_vm_t *vm = p->vm;

    joy_list_t  *list = NULL;
    joy_list_t **tail = &list;

    /* Root the partially built body list. */
    size_t frame = joy_root_frame(vm);
    size_t slot  = joy_root_push(vm, joy_make_list(NULL));
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, frame);
        return NULL;
    }

    while (1) {
        skip_ws(p);

        if (!p->src[p->pos]) break;

        if (p->src[p->pos] == ';') {
            p->pos++;
            break;
        }

        size_t old_pos = p->pos;

        joy_value_t v = parse_value(p);
        if (vm->last_error != JOY_OK) break;

        /* Defensive: parse_value must consume something. */
        if (p->pos == old_pos) {
            joy_error(vm, JOY_ERR_PARSE, "parser did not advance");
            break;
        }

        /*
         * Root the freshly parsed value while we allocate the new cell.
         * This matters when v is itself a freshly allocated object,
         * such as a nested quotation or a string.
         */
        size_t vframe = joy_root_frame(vm);
        joy_root_push(vm, v);

        joy_list_t *cell = joy_list_cons(vm, v, NULL);
        if (cell) {
            *tail = cell;
            tail  = &cell->tail;

            /* Keep the partially built body list reachable from the roots. */
            joy_root_set(vm, slot, joy_make_list(list));
        }

        joy_root_release(vm, vframe);

        if (!cell || vm->last_error != JOY_OK) {
            if (!cell && vm->last_error == JOY_OK) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            }
            break;
        }
    }

    joy_root_release(vm, frame);
    return list;
}

/* static joy_list_t *parse_body(joy_parser_t *p) */
/* { */
/*   joy_list_t *list = NULL; */
/*   joy_list_t **tail = &list; */

/*   while (1) { */
/*     skip_ws(p); */
/*     if (!p->src[p->pos]) break; */
/*     if (p->src[p->pos] == ';') { p->pos++; break; } */

/*     joy_value_t v = parse_value(p); */
/*     if (p->vm->last_error != JOY_OK) return list; */

/*     *tail = joy_list_cons(p->vm, v, NULL); */
/*     if (!*tail) { */
/*       joy_error(p->vm, JOY_ERR_NOMEM, "out of memory"); */
/*       return list; */
/*     } */
/*     tail = &(*tail)->tail; */
/*     /\* Keep the partially built list reachable from the roots. *\/ */
/*     /\* joy_root_set(vm, slot, joy_make_list(list)); *\/ */
/*   } */
/*   return list; */
/* } */

static joy_form_t parse_form(joy_parser_t *p)
{
    joy_form_t form = { 0, -1, NULL };
    joy_vm_t  *vm   = p->vm;

    joy_list_t  *list = NULL;
    joy_list_t **tail = &list;

    size_t frame = joy_root_frame(vm);
    size_t list_slot = joy_root_push(vm, joy_make_list(NULL));
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, frame);
        return form;
    }

    while (1) {
        skip_ws(p);
        if (!p->src[p->pos]) break;

        if (p->src[p->pos] == '=' && p->src[p->pos + 1] == '=') {
            /* The name being defined is the LAST symbol before '=='.
             * Accept either   name == ...   or   DEFINE name == ...
             */
            size_t n = 0;
            joy_list_t *last = NULL;

            for (joy_list_t *q = list; q; q = q->tail) {
                last = q;
                n++;
            }

            if (!last || last->head.type != JOY_SYMBOL) {
                joy_error(vm, JOY_ERR_PARSE, "expected symbol before '=='");
                joy_root_release(vm, frame);
                return form;
            }

            if (n > 2 ||
                (n == 2 && (list->head.type != JOY_SYMBOL ||
                            strcmp(joy_symbol_name(vm, list->head.data.sym),
                                   "DEFINE") != 0))) {
                joy_error(vm, JOY_ERR_PARSE, "malformed definition header");
                joy_root_release(vm, frame);
                return form;
            }

            form.is_def = 1;
            form.sym    = last->head.data.sym;
            p->pos += 2;

            /* The header list remains rooted by list_slot while
             * parse_body() runs. */
            form.body = parse_body(p);

            joy_root_release(vm, frame);
            return form;
        }

        if (p->src[p->pos] == ';') {
            p->pos++;
            break;
        }

        joy_value_t v = parse_value(p);
        if (vm->last_error != JOY_OK) break;

        /* Root v while allocating the list cell. */
        size_t vf = joy_root_frame(vm);
        joy_root_push(vm, v);

        joy_list_t *cell = joy_list_cons(vm, v, NULL);
        if (cell) {
            *tail = cell;
            tail  = &cell->tail;
            joy_root_set(vm, list_slot, joy_make_list(list));
        }

        joy_root_release(vm, vf);

        if (!cell || vm->last_error != JOY_OK) {
            if (!cell && vm->last_error == JOY_OK) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            }
            break;
        }
    }

    form.body = list;
    joy_root_release(vm, frame);
    return form;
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
 * Primitives
 * ============================================================ */
static void prim_dup(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  joy_push(vm, v);
  joy_push(vm, v);
}

/* a b over → b a b   (copy the second value to the top) */
static void prim_over(joy_vm_t *vm) {
    if (vm->sp - vm->stack_floor < 2) {
        joy_error(vm, JOY_ERR_STACK_UNDERFLOW, "over needs two values");
        return;
    }
    joy_push(vm, vm->stack[vm->sp - 2]);
}

/* a b dup2 → a b a b   (duplicate the top pair, order preserved) */
static void prim_dup2(joy_vm_t *vm) {
    if (vm->sp - vm->stack_floor < 2) {
        joy_error(vm, JOY_ERR_STACK_UNDERFLOW, "dup2 needs two values");
        return;
    }
    joy_value_t a = vm->stack[vm->sp - 1];
    joy_value_t b = vm->stack[vm->sp - 2];
    joy_push(vm, b);
    if (vm->last_error != JOY_OK) return;
    joy_push(vm, a);
}

/* a b c rot → c a b   (bring the third value to the top) */
static void prim_rot(joy_vm_t *vm) {
    if (vm->sp - vm->stack_floor < 3) {
        joy_error(vm, JOY_ERR_STACK_UNDERFLOW, "rot needs three values");
        return;
    }
    joy_value_t a = vm->stack[vm->sp - 1];
    joy_value_t b = vm->stack[vm->sp - 2];
    joy_value_t c = vm->stack[vm->sp - 3];
    vm->stack[vm->sp - 3] = b;
    vm->stack[vm->sp - 2] = a;
    vm->stack[vm->sp - 1] = c;
}

static void prim_swap(joy_vm_t *vm) {
  joy_value_t a = joy_pop(vm);
  joy_value_t b = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  joy_push(vm, a);
  joy_push(vm, b);
}

static void prim_drop(joy_vm_t *vm) {
  joy_pop(vm);
}

static void prim_add(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (a.type != JOY_INT || b.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "+ expects integers");
    return;
  }
  joy_push(vm, joy_make_int(a.data.i + b.data.i));
}

static void prim_sub(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (a.type != JOY_INT || b.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "- expects integers");
    return;
  }
  joy_push(vm, joy_make_int(a.data.i - b.data.i));
}

static void prim_mul(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (a.type != JOY_INT || b.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "* expects integers");
    return;
  }
  joy_push(vm, joy_make_int(a.data.i * b.data.i));
}

static void prim_div(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (a.type != JOY_INT || b.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "div expects integers");
    return;
  }
  if (b.data.i == 0) {
    joy_error(vm, JOY_ERR_DIVZERO, "division by zero");
    return;
  }
  joy_push(vm, joy_make_int(a.data.i / b.data.i));
}

static void prim_eq(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  int result = 0;
  if (a.type == b.type) {
    switch (a.type) {
    case JOY_INT:     result = a.data.i == b.data.i; break;
    case JOY_CHAR:    result = a.data.c == b.data.c; break;
    case JOY_BOOLEAN: result = a.data.b == b.data.b; break;
    case JOY_SYMBOL:  result = a.data.sym == b.data.sym; break;
    case JOY_STRING:
      result = (a.data.s && b.data.s)
	? strcmp(a.data.s, b.data.s) == 0
	: (a.data.s == b.data.s);
      break;
    case JOY_LIST: {
      /* Structural equality for lists */
      joy_list_t *pa = a.data.list;
      joy_list_t *pb = b.data.list;
      result = 1;
      while (pa && pb) {
	/* Compare heads by pushing both and using recursive equality */
	if (pa->head.type != pb->head.type) { result = 0; break; }
	switch (pa->head.type) {
	case JOY_INT:     if (pa->head.data.i != pb->head.data.i) result = 0; break;
	case JOY_CHAR:    if (pa->head.data.c != pb->head.data.c) result = 0; break;
	case JOY_BOOLEAN: if (pa->head.data.b != pb->head.data.b) result = 0; break;
	case JOY_SYMBOL:  if (pa->head.data.sym != pb->head.data.sym) result = 0; break;
	case JOY_STRING:
	  if (!(pa->head.data.s && pb->head.data.s &&
		strcmp(pa->head.data.s, pb->head.data.s) == 0))
	    result = 0;
	  break;
	default: result = 0; break;  /* nested lists, primitives: unequal */
	}
	if (!result) break;
	pa = pa->tail;
	pb = pb->tail;
      }
      if (pa || pb) result = 0;  /* different lengths */
      break;
    }
    default: break;
    }
  }
  joy_push(vm, joy_make_bool(result));
}

static void prim_lt(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (a.type != JOY_INT || b.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "< expects integers");
    return;
  }
  joy_push(vm, joy_make_bool(a.data.i < b.data.i));
}

static void prim_gt(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (a.type != JOY_INT || b.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "> expects integers");
    return;
  }
  joy_push(vm, joy_make_bool(a.data.i > b.data.i));
}

static void prim_not(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (v.type != JOY_BOOLEAN) {
    joy_error(vm, JOY_ERR_TYPE, "not expects boolean");
    return;
  }
  joy_push(vm, joy_make_bool(!v.data.b));
}

static void prim_and(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (a.type != JOY_BOOLEAN || b.type != JOY_BOOLEAN) {
    joy_error(vm, JOY_ERR_TYPE, "and expects booleans");
    return;
  }
  joy_push(vm, joy_make_bool(a.data.b && b.data.b));
}

static void prim_or(joy_vm_t *vm) {
  joy_value_t b = joy_pop(vm);
  joy_value_t a = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (a.type != JOY_BOOLEAN || b.type != JOY_BOOLEAN) {
    joy_error(vm, JOY_ERR_TYPE, "or expects booleans");
    return;
  }
  joy_push(vm, joy_make_bool(a.data.b || b.data.b));
}

static void prim_first(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (v.type != JOY_LIST || !v.data.list) {
    joy_error(vm, JOY_ERR_TYPE, "first expects non-empty list");
    return;
  }
  joy_push(vm, v.data.list->head);
}

static void prim_rest(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (v.type != JOY_LIST) {
    joy_error(vm, JOY_ERR_TYPE, "rest expects list");
    return;
  }
  joy_push(vm, joy_make_list(v.data.list ? v.data.list->tail : NULL));
}

/* ============================================================
 * List primitives
 * ============================================================ */

static void prim_concat(joy_vm_t *vm) {
    joy_value_t b = joy_pop(vm);
    joy_value_t a = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (a.type != JOY_LIST || b.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "concat expects two lists");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, a);
    joy_root_push(vm, b);

    if (!a.data.list) {
        joy_push(vm, b);
    } else if (!b.data.list) {
        joy_push(vm, a);
    } else {
        joy_list_t *result = NULL;
        size_t rslot = joy_root_push(vm, joy_make_list(NULL));
        if (vm->last_error != JOY_OK) {
            joy_root_release(vm, f);
            return;
        }

        joy_list_t **tail = &result;

        for (joy_list_t *p = a.data.list;
             p && vm->last_error == JOY_OK;
             p = p->tail) {

            joy_list_t *cell = joy_list_cons(vm, p->head, NULL);
            if (!cell) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
                break;
            }

            *tail = cell;
            tail  = &cell->tail;
            joy_root_set(vm, rslot, joy_make_list(result));
        }

        if (vm->last_error == JOY_OK) {
            /* b is rooted; sharing its spine is safe. */
            *tail = b.data.list;
            joy_push(vm, joy_make_list(result));
        }
    }

    joy_root_release(vm, f);
}

static void prim_append(joy_vm_t *vm) {
    joy_value_t elem = joy_pop(vm);
    joy_value_t lv   = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (lv.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "append expects list");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, lv);
    joy_root_push(vm, elem);

    if (!lv.data.list) {
        joy_list_t *cell = joy_list_cons(vm, elem, NULL);
        if (!cell) {
            joy_error(vm, JOY_ERR_NOMEM, "out of memory");
        } else {
            joy_push(vm, joy_make_list(cell));
        }
    } else {
        joy_list_t *result = NULL;
        size_t rslot = joy_root_push(vm, joy_make_list(NULL));
        if (vm->last_error != JOY_OK) {
            joy_root_release(vm, f);
            return;
        }

        joy_list_t **tail = &result;

        for (joy_list_t *p = lv.data.list;
             p && vm->last_error == JOY_OK;
             p = p->tail) {

            joy_list_t *cell = joy_list_cons(vm, p->head, NULL);
            if (!cell) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
                break;
            }

            *tail = cell;
            tail  = &cell->tail;
            joy_root_set(vm, rslot, joy_make_list(result));
        }

        if (vm->last_error == JOY_OK) {
            joy_list_t *cell = joy_list_cons(vm, elem, NULL);
            if (!cell) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            } else {
                *tail = cell;
                joy_root_set(vm, rslot, joy_make_list(result));
            }
        }

        if (vm->last_error == JOY_OK) {
            joy_push(vm, joy_make_list(result));
        }
    }

    joy_root_release(vm, f);
}

/* static void prim_length(joy_vm_t *vm) { */
/*   joy_value_t v = joy_pop(vm); */
/*   if (vm->last_error != JOY_OK) return; */
    
/*   if (v.type != JOY_LIST) { */
/*     joy_error(vm, JOY_ERR_TYPE, "length expects list"); */
/*     return; */
/*   } */
    
/*   int64_t count = 0; */
/*   for (joy_list_t *p = v.data.list; p; p = p->tail) { */
/*     count++; */
/*   } */
/*   joy_push(vm, joy_make_int(count)); */
/* } */

static void prim_reverse(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
    
  if (v.type != JOY_LIST) {
    joy_error(vm, JOY_ERR_TYPE, "reverse expects list");
    return;
  }
    
  size_t f = joy_root_frame(vm);
  joy_root_push(vm, v);
    
  joy_list_t *result = NULL;
  for (joy_list_t *p = v.data.list; p; p = p->tail) {
    result = joy_list_cons(vm, p->head, result);
    if (!result) {
      joy_error(vm, JOY_ERR_NOMEM, "out of memory");
      joy_root_release(vm, f);
      return;
    }
  }
    
  joy_push(vm, joy_make_list(result));
  joy_root_release(vm, f);
}

/* static void prim_at(joy_vm_t *vm) { */
/*   joy_value_t idx_v = joy_pop(vm); */
/*   joy_value_t list_v = joy_pop(vm); */
/*   if (vm->last_error != JOY_OK) return; */
    
/*   if (list_v.type != JOY_LIST) { */
/*     joy_error(vm, JOY_ERR_TYPE, "at expects list"); */
/*     return; */
/*   } */
/*   if (idx_v.type != JOY_INT) { */
/*     joy_error(vm, JOY_ERR_TYPE, "at expects integer index"); */
/*     return; */
/*   } */
    
/*   int64_t idx = idx_v.data.i; */
/*   if (idx < 0) { */
/*     joy_error(vm, JOY_ERR_ARG, "at: negative index"); */
/*     return; */
/*   } */
    
/*   joy_list_t *p = list_v.data.list; */
/*   for (int64_t i = 0; i < idx && p; i++) { */
/*     p = p->tail; */
/*   } */
    
/*   if (!p) { */
/*     joy_error(vm, JOY_ERR_ARG, "at: index out of bounds"); */
/*     return; */
/*   } */
    
/*   joy_push(vm, p->head); */
/* } */

/* ============================================================
 * String primitives
 * ============================================================ */

static void prim_concatenate(joy_vm_t *vm) {
    joy_value_t b = joy_pop(vm);
    joy_value_t a = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (a.type != JOY_STRING || b.type != JOY_STRING) {
        joy_error(vm, JOY_ERR_TYPE, "concatenate expects two strings");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, a);
    joy_root_push(vm, b);

    const char *sa = a.data.s ? a.data.s : "";
    const char *sb = b.data.s ? b.data.s : "";
    size_t la = strlen(sa), lb = strlen(sb);

    if (la > SIZE_MAX - lb - 1) {
        joy_error(vm, JOY_ERR_NOMEM, "concatenate: string too long");
        joy_root_release(vm, f);
        return;
    }

    char *buf = joy_alloc(vm, la + lb + 1);
    if (!buf) {
        joy_error(vm, JOY_ERR_NOMEM, "out of memory");
        joy_root_release(vm, f);
        return;
    }
    memcpy(buf, sa, la);
    memcpy(buf + la, sb, lb);
    buf[la + lb] = '\0';

    joy_push(vm, joy_make_string(vm, buf));
    joy_free(vm, buf);
    joy_root_release(vm, f);
}

static void prim_substring(joy_vm_t *vm) {
  joy_value_t len_v = joy_pop(vm);
  joy_value_t start_v = joy_pop(vm);
  joy_value_t str_v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
    
  if (str_v.type != JOY_STRING) {
    joy_error(vm, JOY_ERR_TYPE, "substring expects string");
    return;
  }
  if (start_v.type != JOY_INT || len_v.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "substring expects integer start and length");
    return;
  }
    
  int64_t start = start_v.data.i;
  int64_t len = len_v.data.i;
  size_t slen = strlen(str_v.data.s);
    
  if (start < 0 || len < 0 || (size_t)start > slen) {
    joy_error(vm, JOY_ERR_ARG, "substring: invalid range");
    return;
  }
    
  size_t actual_len = len;
  if ((size_t)start + actual_len > slen) {
    actual_len = slen - start;
  }
    
  char *buf = malloc(actual_len + 1);
  if (!buf) {
    joy_error(vm, JOY_ERR_NOMEM, "out of memory");
    return;
  }
    
  memcpy(buf, str_v.data.s + start, actual_len);
  buf[actual_len] = '\0';
    
  joy_push(vm, joy_make_string(vm, buf));
  free(buf);
}

/* ============================================================
 * Polymorphic primitives (work on both lists and strings)
 * ============================================================ */

static void prim_length_poly(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
    
  if (v.type == JOY_LIST) {
    int64_t count = 0;
    for (joy_list_t *p = v.data.list; p; p = p->tail) count++;
    joy_push(vm, joy_make_int(count));
  } else if (v.type == JOY_STRING) {
    joy_push(vm, joy_make_int((int64_t)strlen(v.data.s)));
  } else {
    joy_error(vm, JOY_ERR_TYPE, "length expects list or string");
  }
}

static void prim_at_poly(joy_vm_t *vm) {
  joy_value_t idx_v = joy_pop(vm);
  joy_value_t coll_v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
    
  if (idx_v.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "at expects integer index");
    return;
  }
    
  int64_t idx = idx_v.data.i;
  if (idx < 0) {
    joy_error(vm, JOY_ERR_ARG, "at: negative index");
    return;
  }
    
  if (coll_v.type == JOY_LIST) {
    joy_list_t *p = coll_v.data.list;
    for (int64_t i = 0; i < idx && p; i++) p = p->tail;
    if (!p) {
      joy_error(vm, JOY_ERR_ARG, "at: index out of bounds");
      return;
    }
    joy_push(vm, p->head);
  } else if (coll_v.type == JOY_STRING) {
    size_t len = strlen(coll_v.data.s);
    if ((size_t)idx >= len) {
      joy_error(vm, JOY_ERR_ARG, "at: index out of bounds");
      return;
    }
    char buf[2] = { coll_v.data.s[idx], '\0' };
    joy_push(vm, joy_make_string(vm, buf));
  } else {
    joy_error(vm, JOY_ERR_TYPE, "at expects list or string");
  }
}

/* seq i j switchij → seq'
 * Non-destructive swap of the elements/characters at positions i and j. */
static void prim_switchij(joy_vm_t *vm) {
    joy_value_t jv  = joy_pop(vm);
    joy_value_t iv  = joy_pop(vm);
    joy_value_t seq = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (iv.type != JOY_INT || jv.type != JOY_INT) {
        joy_error(vm, JOY_ERR_TYPE, "switchij expects integer indices");
        return;
    }
    if (seq.type != JOY_LIST && seq.type != JOY_STRING) {
        joy_error(vm, JOY_ERR_TYPE, "switchij expects list or string");
        return;
    }

    int64_t i = iv.data.i, j = jv.data.i;
    if (i < 0 || j < 0) {
        joy_error(vm, JOY_ERR_ARG, "switchij: negative index");
        return;
    }
    if (i == j) { joy_push(vm, seq); return; }   /* nothing to do */

    int64_t lo = (i < j) ? i : j;
    int64_t hi = (i < j) ? j : i;

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, seq);
    if (vm->last_error != JOY_OK) { joy_root_release(vm, f); return; }

    if (seq.type == JOY_LIST) {
        /* Locate both cells and capture their heads. */
        joy_list_t *pa = seq.data.list;
        for (int64_t k = 0; k < lo && pa; k++) pa = pa->tail;
        if (!pa) {
            joy_error(vm, JOY_ERR_ARG, "switchij: index out of bounds");
            joy_root_release(vm, f);
            return;
        }
        joy_value_t va = pa->head;

        joy_list_t *pb = pa;
        for (int64_t k = lo; k < hi && pb; k++) pb = pb->tail;
        if (!pb) {
            joy_error(vm, JOY_ERR_ARG, "switchij: index out of bounds");
            joy_root_release(vm, f);
            return;
        }
        joy_value_t vb = pb->head;
        joy_list_t *suffix = pb->tail;

        /* Copy cells 0..hi, substituting at lo and hi; share the rest. */
        joy_list_t *result = NULL, **tail = &result;
        size_t rslot = joy_root_push(vm, joy_make_list(NULL));
        joy_list_t *src = seq.data.list;

        for (int64_t k = 0; k <= hi; k++) {
            joy_value_t head = src->head;
            if      (k == lo) head = vb;
            else if (k == hi) head = va;
            joy_list_t *sfx = (k == hi) ? suffix : NULL;

            joy_list_t *cell = joy_list_cons(vm, head, sfx);
            if (!cell) { joy_error(vm, JOY_ERR_NOMEM, "out of memory"); break; }
            *tail = cell;
            tail  = &cell->tail;
            joy_root_set(vm, rslot, joy_make_list(result));
            src = src->tail;
        }
        if (vm->last_error == JOY_OK) joy_push(vm, joy_make_list(result));
    } else {
        const char *s = seq.data.s ? seq.data.s : "";
        size_t len = strlen(s);
        if ((size_t)hi >= len) {          /* covers lo too, since lo <= hi */
            joy_error(vm, JOY_ERR_ARG, "switchij: index out of bounds");
            joy_root_release(vm, f);
            return;
        }
        char *buf = joy_alloc(vm, len + 1);
        if (!buf) {
            joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            joy_root_release(vm, f);
            return;
        }
        memcpy(buf, s, len + 1);
        char t = buf[lo]; buf[lo] = buf[hi]; buf[hi] = t;
        joy_push(vm, joy_make_string(vm, buf));
        joy_free(vm, buf);
    }

    joy_root_release(vm, f);
}

/* seq p val set_at → seq'
 * Non-destructive update at position p.
 * List:   val may be any value.
 * String: val must be a one-character string, or a character. */
static void prim_set_at(joy_vm_t *vm) {
    joy_value_t nv  = joy_pop(vm);   /* replacement */
    joy_value_t iv  = joy_pop(vm);   /* index       */
    joy_value_t seq = joy_pop(vm);   /* sequence    */
    if (vm->last_error != JOY_OK) return;

    if (iv.type != JOY_INT) {
        joy_error(vm, JOY_ERR_TYPE, "set_at expects integer index");
        return;
    }
    if (seq.type != JOY_LIST && seq.type != JOY_STRING) {
        joy_error(vm, JOY_ERR_TYPE, "set_at expects list or string");
        return;
    }
    int64_t idx = iv.data.i;
    if (idx < 0) {
        joy_error(vm, JOY_ERR_ARG, "set_at: negative index");
        return;
    }

    /* Resolve a string replacement to a single byte before allocating. */
    char repl = 0;
    if (seq.type == JOY_STRING) {
        if (nv.type == JOY_CHAR) {
            repl = nv.data.c;
        } else if (nv.type == JOY_STRING && nv.data.s &&
                   nv.data.s[0] != '\0' && nv.data.s[1] == '\0') {
            repl = nv.data.s[0];
        } else {
            joy_error(vm, JOY_ERR_TYPE,
                      "set_at: string replacement must be one character");
            return;
        }
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, seq);
    joy_root_push(vm, nv);
    if (vm->last_error != JOY_OK) { joy_root_release(vm, f); return; }

    if (seq.type == JOY_LIST) {
        /* Bounds check: walk to the target cell. */
        joy_list_t *target = seq.data.list;
        for (int64_t i = 0; i < idx && target; i++) target = target->tail;
        if (!target) {
            joy_error(vm, JOY_ERR_ARG, "set_at: index out of bounds");
            joy_root_release(vm, f);
            return;
        }

        /* Copy cells 0..idx, substituting at idx and sharing the suffix. */
        joy_list_t *result = NULL;
        size_t rslot = joy_root_push(vm, joy_make_list(NULL));
        joy_list_t **tail = &result;
        joy_list_t *src = seq.data.list;

        for (int64_t i = 0; i <= idx; i++) {
            joy_value_t head   = (i == idx) ? nv        : src->head;
            joy_list_t *suffix = (i == idx) ? src->tail : NULL;
            joy_list_t *cell = joy_list_cons(vm, head, suffix);
            if (!cell) { joy_error(vm, JOY_ERR_NOMEM, "out of memory"); break; }
            *tail = cell;
            tail  = &cell->tail;
            joy_root_set(vm, rslot, joy_make_list(result));
            src = src->tail;
        }
        if (vm->last_error == JOY_OK) joy_push(vm, joy_make_list(result));
    } else {
        const char *s = seq.data.s ? seq.data.s : "";
        size_t len = strlen(s);
        if ((size_t)idx >= len) {
            joy_error(vm, JOY_ERR_ARG, "set_at: index out of bounds");
            joy_root_release(vm, f);
            return;
        }
        char *buf = joy_alloc(vm, len + 1);
        if (!buf) {
            joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            joy_root_release(vm, f);
            return;
        }
        memcpy(buf, s, len + 1);
        buf[idx] = repl;
        joy_push(vm, joy_make_string(vm, buf));
        joy_free(vm, buf);
    }

    joy_root_release(vm, f);
}

/* ============================================================
 * Split combinators
 * ============================================================ */

static void prim_partition(joy_vm_t *vm) {
    joy_value_t test = joy_pop(vm);
    joy_value_t val  = joy_pop(vm);
    joy_value_t coll = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (test.type != JOY_LIST) { joy_error(vm, JOY_ERR_TYPE, "partition expects quotation"); return; }
    if (coll.type != JOY_LIST) { joy_error(vm, JOY_ERR_TYPE, "partition expects list");      return; }

    int val_empty = (val.type == JOY_LIST   && !val.data.list) ||
                    (val.type == JOY_STRING && val.data.s && !val.data.s[0]);

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, coll); joy_root_push(vm, val); joy_root_push(vm, test);

    joy_list_t *no = NULL, **no_t = &no;
    joy_list_t *yes = NULL, **yes_t = &yes;
    size_t s_no  = joy_root_push(vm, joy_make_list(NULL));
    size_t s_yes = joy_root_push(vm, joy_make_list(NULL));

    for (joy_list_t *p = coll.data.list; p && vm->last_error == JOY_OK; p = p->tail) {
        joy_push(vm, p->head);
        if (!val_empty) joy_push(vm, val);
        joy_exec_list(vm, test.data.list);
        if (vm->last_error != JOY_OK) break;

        joy_value_t c = joy_pop(vm);
        if (vm->last_error != JOY_OK) break;
        if (c.type != JOY_BOOLEAN) {
            joy_error(vm, JOY_ERR_TYPE, "partition test must return boolean");
            break;
        }

        joy_list_t *cell = joy_list_cons(vm, p->head, NULL);
        if (!cell) { joy_error(vm, JOY_ERR_NOMEM, "out of memory"); break; }

        if (c.data.b) { *yes_t = cell; yes_t = &cell->tail; joy_root_set(vm, s_yes, joy_make_list(yes)); }
        else          { *no_t  = cell; no_t  = &cell->tail; joy_root_set(vm, s_no,  joy_make_list(no));  }
    }

    if (vm->last_error == JOY_OK) {
        joy_push(vm, joy_make_list(no));
        joy_push(vm, joy_make_list(yes));
    }
    joy_root_release(vm, f);
}

static void prim_split(joy_vm_t *vm) {
    joy_value_t test = joy_pop(vm);
    joy_value_t val  = joy_pop(vm);
    joy_value_t coll = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (test.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "split expects quotation as test");
        return;
    }

    /* Check if val is empty - if so, don't push it */
    int val_is_empty = 0;
    if (val.type == JOY_LIST && val.data.list == NULL) {
        val_is_empty = 1;
    } else if (val.type == JOY_STRING && val.data.s && val.data.s[0] == '\0') {
        val_is_empty = 1;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, coll);
    joy_root_push(vm, val);
    joy_root_push(vm, test);
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    if (coll.type == JOY_LIST) {
        /*
         * The partially built prefix must remain reachable while:
         *   - the test quotation executes and may allocate/collect,
         *   - joy_list_cons() allocates the next cell.
         */
        joy_list_t *pre = NULL;
        size_t preslot = joy_root_push(vm, joy_make_list(NULL));
        if (vm->last_error != JOY_OK) {
            joy_root_release(vm, f);
            return;
        }

        joy_list_t **pre_tail = &pre;
        joy_list_t  *post     = coll.data.list;

        while (post && vm->last_error == JOY_OK) {
            joy_push(vm, post->head);
            if (vm->last_error != JOY_OK) break;

            if (!val_is_empty) {
                joy_push(vm, val);
                if (vm->last_error != JOY_OK) break;
            }

            joy_exec_list(vm, test.data.list);
            if (vm->last_error != JOY_OK) break;

            joy_value_t cond = joy_pop(vm);
            if (vm->last_error != JOY_OK) break;

            if (cond.type != JOY_BOOLEAN) {
                joy_error(vm, JOY_ERR_TYPE, "split test must return boolean");
                break;
            }

            if (cond.data.b) break;

            joy_list_t *cell = joy_list_cons(vm, post->head, NULL);
            if (!cell) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
                break;
            }

            *pre_tail = cell;
            pre_tail  = &cell->tail;
            joy_root_set(vm, preslot, joy_make_list(pre));

            post = post->tail;
        }

        if (vm->last_error == JOY_OK) {
            joy_push(vm, joy_make_list(pre));
            joy_push(vm, joy_make_list(post));
        }
    } else if (coll.type == JOY_STRING) {
        const char *s = coll.data.s ? coll.data.s : "";
        size_t len = strlen(s);
        size_t split_pos = len;

        for (size_t i = 0; i < len && vm->last_error == JOY_OK; i++) {
            char buf[2] = { s[i], '\0' };

            joy_value_t ch = joy_make_string(vm, buf);
            if (vm->last_error != JOY_OK) break;

            joy_push(vm, ch);
            if (vm->last_error != JOY_OK) break;

            if (!val_is_empty) {
                joy_push(vm, val);
                if (vm->last_error != JOY_OK) break;
            }

            joy_exec_list(vm, test.data.list);
            if (vm->last_error != JOY_OK) break;

            joy_value_t cond = joy_pop(vm);
            if (vm->last_error != JOY_OK) break;

            if (cond.type != JOY_BOOLEAN) {
                joy_error(vm, JOY_ERR_TYPE, "split test must return boolean");
                break;
            }

            if (cond.data.b) {
                split_pos = i;
                break;
            }
        }

        if (vm->last_error == JOY_OK) {
            char *pre  = malloc(split_pos + 1);
            char *post = malloc(len - split_pos + 1);

            if (!pre || !post) {
                if (pre)  free(pre);
                if (post) free(post);
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            } else {
                memcpy(pre, s, split_pos);
                pre[split_pos] = '\0';

                memcpy(post, s + split_pos, len - split_pos);
                post[len - split_pos] = '\0';

                joy_push(vm, joy_make_string(vm, pre));
                if (vm->last_error == JOY_OK) {
                    joy_push(vm, joy_make_string(vm, post));
                }

                free(pre);
                free(post);
            }
        }
    } else {
        joy_error(vm, JOY_ERR_TYPE, "split expects list or string");
    }

    joy_root_release(vm, f);
}

static void prim_splitat(joy_vm_t *vm) {
    joy_value_t idx_v = joy_pop(vm);
    joy_value_t coll  = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (idx_v.type != JOY_INT) {
        joy_error(vm, JOY_ERR_TYPE, "splitat expects integer index");
        return;
    }
    if (coll.type != JOY_LIST && coll.type != JOY_STRING) {
        joy_error(vm, JOY_ERR_TYPE, "splitat expects list or string");
        return;
    }

    int64_t idx = idx_v.data.i;
    if (idx < 0) {
        joy_error(vm, JOY_ERR_ARG, "splitat: negative index");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, coll);

    if (coll.type == JOY_LIST) {
        joy_list_t *pre = NULL;
        size_t preslot = joy_root_push(vm, joy_make_list(NULL));
        if (vm->last_error != JOY_OK) {
            joy_root_release(vm, f);
            return;
        }

        joy_list_t **pre_tail = &pre;
        joy_list_t  *post     = coll.data.list;

        for (int64_t i = 0; i < idx && post && vm->last_error == JOY_OK; i++) {
            joy_list_t *cell = joy_list_cons(vm, post->head, NULL);
            if (!cell) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
                break;
            }

            *pre_tail = cell;
            pre_tail  = &cell->tail;
            joy_root_set(vm, preslot, joy_make_list(pre));

            post = post->tail;
        }

        if (vm->last_error == JOY_OK) {
            joy_push(vm, joy_make_list(pre));
            joy_push(vm, joy_make_list(post));
        }
    } else {
        const char *s = coll.data.s ? coll.data.s : "";
        size_t len = strlen(s);
        size_t split_pos = (size_t)idx;
        if (split_pos > len) split_pos = len;

        char *pre  = malloc(split_pos + 1);
        char *post = malloc(len - split_pos + 1);

        if (!pre || !post) {
            if (pre)  free(pre);
            if (post) free(post);
            joy_error(vm, JOY_ERR_NOMEM, "out of memory");
        } else {
            memcpy(pre, s, split_pos);
            pre[split_pos] = '\0';

            memcpy(post, s + split_pos, len - split_pos);
            post[len - split_pos] = '\0';

            joy_push(vm, joy_make_string(vm, pre));
            joy_push(vm, joy_make_string(vm, post));

            free(pre);
            free(post);
        }
    }

    joy_root_release(vm, f);
}

/* ============================================================
 * Type inspection and conversion
 * ============================================================ */

static void prim_type(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
    
  const char *type_name;
  switch (v.type) {
  case JOY_INT:       type_name = "integer"; break;
  case JOY_CHAR:      type_name = "character"; break;
  case JOY_STRING:    type_name = "string"; break;
  case JOY_SYMBOL:    type_name = "symbol"; break;
  case JOY_BOOLEAN:   type_name = "boolean"; break;
  case JOY_LIST:      type_name = "list"; break;
  case JOY_PRIMITIVE: type_name = "primitive"; break;
  default:            type_name = "unknown"; break;
  }
    
  joy_push(vm, joy_make_string(vm, type_name));
}

static void prim_string(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
    
  char buf[256];
  switch (v.type) {
  case JOY_INT:
    snprintf(buf, sizeof(buf), "%" PRId64, v.data.i);
    joy_push(vm, joy_make_string(vm, buf));
    break;
  case JOY_CHAR:
    buf[0] = v.data.c;
    buf[1] = '\0';
    joy_push(vm, joy_make_string(vm, buf));
    break;
  case JOY_STRING:
    joy_push(vm, v);  // already a string
    break;
  case JOY_BOOLEAN:
    joy_push(vm, joy_make_string(vm, v.data.b ? "true" : "false"));
    break;
  default:
    joy_error(vm, JOY_ERR_TYPE, "string: cannot convert this type");
    break;
  }
}

static void prim_integer(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
    
  if (v.type == JOY_INT) {
    joy_push(vm, v);
  } else if (v.type == JOY_STRING) {
    char *endptr;
    int64_t i = strtoll(v.data.s, &endptr, 10);
    if (*endptr != '\0') {
      joy_error(vm, JOY_ERR_ARG, "integer: invalid string");
      return;
    }
    joy_push(vm, joy_make_int(i));
  } else if (v.type == JOY_CHAR) {
    joy_push(vm, joy_make_int((int64_t)v.data.c));
  } else {
    joy_error(vm, JOY_ERR_TYPE, "integer: cannot convert this type");
  }
}

static void prim_ord(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (v.type != JOY_CHAR) {
    joy_error(vm, JOY_ERR_TYPE, "ord expects character");
    return;
  }
  joy_push(vm, joy_make_int((int64_t)(unsigned char)v.data.c));
}

static void prim_chr(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
    
  if (v.type != JOY_INT) {
    joy_error(vm, JOY_ERR_TYPE, "chr expects integer");
    return;
  }
    
  if (v.data.i < 0 || v.data.i > 255) {
    joy_error(vm, JOY_ERR_ARG, "chr: value out of range");
    return;
  }
    
  joy_push(vm, joy_make_char((char)v.data.i));
}

static void prim_cons(joy_vm_t *vm) {
    joy_value_t lv   = joy_pop(vm);
    joy_value_t elem = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (lv.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "cons expects list");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, lv);
    joy_root_push(vm, elem);
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    joy_list_t *cell = joy_list_cons(vm, elem, lv.data.list);
    if (!cell) {
        if (vm->last_error == JOY_OK) {
            joy_error(vm, JOY_ERR_NOMEM, "out of memory");
        }
    } else {
        joy_push(vm, joy_make_list(cell));
    }

    joy_root_release(vm, f);
}

static void prim_uncons(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (v.type != JOY_LIST) {
    joy_error(vm, JOY_ERR_TYPE, "uncons expects list");
    return;
  }
  joy_list_t *list = v.data.list;
  if (!list) {
    joy_error(vm, JOY_ERR_TYPE, "uncons on empty list");
    return;
  }
  joy_push(vm, joy_make_list(list->tail));
  joy_push(vm, list->head);
}

static void prim_null(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (v.type != JOY_LIST) {
    joy_error(vm, JOY_ERR_TYPE, "null expects list");
    return;
  }
  joy_push(vm, joy_make_bool(v.data.list == NULL));
}

/* ============================================================
 * Combinators
 * ============================================================ */
/* ============================================================
 * Combinators (all GC-rooted)
 * ============================================================ */

static void prim_id(joy_vm_t *vm) { (void)vm; }

static void prim_i(joy_vm_t *vm) {
    joy_value_t q = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (q.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "i expects quotation");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, q);
    if (vm->last_error == JOY_OK) {
        joy_exec_list(vm, q.data.list);
    }
    joy_root_release(vm, f);
}

static void prim_dip(joy_vm_t *vm) {
    joy_value_t q = joy_pop(vm);
    joy_value_t x = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (q.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "dip expects quotation");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, q);
    joy_root_push(vm, x);
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    joy_exec_list(vm, q.data.list);

    if (vm->last_error == JOY_OK) {
        joy_push(vm, x);
    }

    joy_root_release(vm, f);
}

static void prim_times(joy_vm_t *vm) {
    joy_value_t q = joy_pop(vm);
    joy_value_t n = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (q.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "times expects quotation");
        return;
    }
    if (n.type != JOY_INT) {
        joy_error(vm, JOY_ERR_TYPE, "times expects integer");
        return;
    }
    if (n.data.i < 0) {
        joy_error(vm, JOY_ERR_ARG, "times: negative count");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, q);
    if (vm->last_error == JOY_OK) {
        for (int64_t i = 0; i < n.data.i && vm->last_error == JOY_OK; i++) {
            joy_exec_list(vm, q.data.list);
        }
    }
    joy_root_release(vm, f);
}

static void prim_ifte(joy_vm_t *vm) {
    joy_value_t qelse = joy_pop(vm);
    joy_value_t qthen = joy_pop(vm);
    joy_value_t qif   = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (qif.type   != JOY_LIST ||
        qthen.type != JOY_LIST ||
        qelse.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "ifte expects three quotations");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, qif);
    joy_root_push(vm, qthen);
    joy_root_push(vm, qelse);
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    joy_exec_list(vm, qif.data.list);
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    joy_value_t cond = joy_pop(vm);
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    if (cond.type != JOY_BOOLEAN) {
        joy_error(vm, JOY_ERR_TYPE, "ifte test must return boolean");
        joy_root_release(vm, f);
        return;
    }

    if (cond.data.b) {
        joy_exec_list(vm, qthen.data.list);
    } else {
        joy_exec_list(vm, qelse.data.list);
    }

    joy_root_release(vm, f);
}

static void prim_map(joy_vm_t *vm) {
    joy_value_t q  = joy_pop(vm);
    joy_value_t lv = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (q.type  != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "map expects quotation");
        return;
    }
    if (lv.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "map expects list");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, q);
    joy_root_push(vm, lv);

    joy_list_t *result = NULL;
    size_t rslot = joy_root_push(vm, joy_make_list(NULL));
    size_t vslot = joy_root_push(vm, joy_make_int(0));
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    joy_list_t **tail = &result;

    for (joy_list_t *p = lv.data.list;
         p && vm->last_error == JOY_OK;
         p = p->tail) {

        joy_push(vm, p->head);
        if (vm->last_error != JOY_OK) break;

        joy_exec_list(vm, q.data.list);
        if (vm->last_error != JOY_OK) break;

        joy_value_t v = joy_pop(vm);
        if (vm->last_error != JOY_OK) break;

        /* Root the produced value while allocating the result cell. */
        joy_root_set(vm, vslot, v);

        joy_list_t *cell = joy_list_cons(vm, v, NULL);
        if (!cell) {
            if (vm->last_error == JOY_OK) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            }
            break;
        }

        *tail = cell;
        tail  = &cell->tail;
        joy_root_set(vm, rslot, joy_make_list(result));
    }

    if (vm->last_error == JOY_OK) {
        joy_push(vm, joy_make_list(result));
    }

    joy_root_release(vm, f);
}

/* L1 L2 [Q] map2
 * Zip two lists: for each pair (x from L1, y from L2), push x, push y,
 * execute Q, and collect the new top of stack into the result list.
 * Q therefore sees y on top and x beneath it (x is the left operand).
 * The two lists must have the same length. */
static void prim_map2(joy_vm_t *vm) {
    joy_value_t q  = joy_pop(vm);
    joy_value_t l2 = joy_pop(vm);
    joy_value_t l1 = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (q.type  != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "map2 expects quotation");
        return;
    }
    if (l1.type != JOY_LIST || l2.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "map2 expects two lists");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, q);
    joy_root_push(vm, l1);
    joy_root_push(vm, l2);

    joy_list_t *result = NULL;
    size_t rslot = joy_root_push(vm, joy_make_list(NULL));
    size_t vslot = joy_root_push(vm, joy_make_int(0));
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    joy_list_t **tail = &result;

    joy_list_t *p1 = l1.data.list;
    joy_list_t *p2 = l2.data.list;

    for (; p1 && p2 && vm->last_error == JOY_OK;
         p1 = p1->tail, p2 = p2->tail) {

        joy_push(vm, p1->head);
        if (vm->last_error != JOY_OK) break;

        joy_push(vm, p2->head);
        if (vm->last_error != JOY_OK) break;

        joy_exec_list(vm, q.data.list);
        if (vm->last_error != JOY_OK) break;

        joy_value_t v = joy_pop(vm);
        if (vm->last_error != JOY_OK) break;

        /* Root the produced value while allocating the result cell. */
        joy_root_set(vm, vslot, v);

        joy_list_t *cell = joy_list_cons(vm, v, NULL);
        if (!cell) {
            if (vm->last_error == JOY_OK) {
                joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            }
            break;
        }

        *tail = cell;
        tail  = &cell->tail;
        joy_root_set(vm, rslot, joy_make_list(result));
    }

    if (vm->last_error == JOY_OK && (p1 || p2)) {
        joy_error(vm, JOY_ERR_ARG, "map2: lists must be the same length");
    }

    if (vm->last_error == JOY_OK) {
        joy_push(vm, joy_make_list(result));
    }

    joy_root_release(vm, f);
}

/* [seq] [init] [op] fold   — seq is a list or a string.
 * List:   each element is the list item.
 * String: each element is a one-character string (as with at/split). */
static void prim_fold(joy_vm_t *vm) {
  joy_value_t q    = joy_pop(vm);
  joy_value_t init = joy_pop(vm);
  joy_value_t seq  = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;

  if (q.type != JOY_LIST) {
    joy_error(vm, JOY_ERR_TYPE, "fold expects quotation");
    return;
  }
  if (seq.type != JOY_LIST && seq.type != JOY_STRING) {
    joy_error(vm, JOY_ERR_TYPE, "fold expects list or string");
    return;
  }

  size_t f = joy_root_frame(vm);
  joy_root_push(vm, q);
  joy_root_push(vm, seq);
  size_t aslot = joy_root_push(vm, init);
  if (vm->last_error != JOY_OK) { joy_root_release(vm, f); return; }

  joy_value_t acc = init;

  if (seq.type == JOY_LIST) {
    for (joy_list_t *p = seq.data.list; p && vm->last_error == JOY_OK; p = p->tail) {
      joy_push(vm, acc);
      joy_push(vm, p->head);
      joy_exec_list(vm, q.data.list);
      if (vm->last_error != JOY_OK) break;
      acc = joy_pop(vm);
      joy_root_set(vm, aslot, acc);
    }
  } else {
    const char *s = seq.data.s ? seq.data.s : "";
    for (size_t i = 0; s[i] && vm->last_error == JOY_OK; i++) {
      char buf[2] = { s[i], '\0' };
      joy_push(vm, acc);
      joy_push(vm, joy_make_string(vm, buf));
      if (vm->last_error != JOY_OK) break;
      joy_exec_list(vm, q.data.list);
      if (vm->last_error != JOY_OK) break;
      acc = joy_pop(vm);
      joy_root_set(vm, aslot, acc);
    }
  }

  if (vm->last_error == JOY_OK) joy_push(vm, acc);
  joy_root_release(vm, f);
}

static void prim_filter(joy_vm_t *vm) {
  joy_value_t q  = joy_pop(vm);
  joy_value_t lv = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (q.type  != JOY_LIST) { joy_error(vm, JOY_ERR_TYPE, "filter expects quotation"); return; }
  if (lv.type != JOY_LIST) { joy_error(vm, JOY_ERR_TYPE, "filter expects list");      return; }

  size_t f = joy_root_frame(vm);
  joy_root_push(vm, q);
  joy_root_push(vm, lv);
  joy_list_t *result = NULL;
  size_t rslot = joy_root_push(vm, joy_make_list(NULL));
  joy_list_t **tail = &result;

  for (joy_list_t *p = lv.data.list; p && vm->last_error == JOY_OK; p = p->tail) {
    joy_push(vm, p->head);
    joy_exec_list(vm, q.data.list);
    if (vm->last_error != JOY_OK) break;
    joy_value_t c = joy_pop(vm);
    if (vm->last_error != JOY_OK) break;
    if (c.type != JOY_BOOLEAN) {
      joy_error(vm, JOY_ERR_TYPE, "filter predicate must yield boolean");
      break;
    }
    if (c.data.b) {
      *tail = joy_list_cons(vm, p->head, NULL);
      if (!*tail) { joy_error(vm, JOY_ERR_NOMEM, "out of memory"); break; }
      tail = &(*tail)->tail;
      joy_root_set(vm, rslot, joy_make_list(result));
    }
  }
  if (vm->last_error == JOY_OK) joy_push(vm, joy_make_list(result));
  joy_root_release(vm, f);
}

/* stack → [S]
 * Capture the entire current stack as a list (bottom element first),
 * empty the stack, and push that list back. Inside `infra` it captures
 * only the current frame (from stack_floor up), preserving isolation. */
static void prim_stack(joy_vm_t *vm) {
    size_t base = vm->stack_floor;

    size_t f = joy_root_frame(vm);
    joy_list_t *result = NULL;
    size_t rslot = joy_root_push(vm, joy_make_list(NULL));
    joy_list_t **tail = &result;

    for (size_t i = base; i < vm->sp; i++) {
        joy_list_t *cell = joy_list_cons(vm, vm->stack[i], NULL);
        if (!cell) {
            joy_error(vm, JOY_ERR_NOMEM, "out of memory");
            joy_root_release(vm, f);
            return;
        }
        *tail = cell;
        tail  = &cell->tail;
        joy_root_set(vm, rslot, joy_make_list(result));
    }

    vm->sp = base;                       /* empty the (frame's) stack */
    joy_push(vm, joy_make_list(result));
    joy_root_release(vm, f);
}

/* L [P] infra → L'
 * Run P with L's elements as a temporary stack; push the resulting
 * stack as a list. The caller's stack is protected by a floor. */
static void prim_infra(joy_vm_t *vm) {
    joy_value_t q  = joy_pop(vm);
    joy_value_t lv = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (q.type  != JOY_LIST) { joy_error(vm, JOY_ERR_TYPE, "infra expects quotation"); return; }
    if (lv.type != JOY_LIST) { joy_error(vm, JOY_ERR_TYPE, "infra expects list");      return; }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, q);
    joy_root_push(vm, lv);
    if (vm->last_error != JOY_OK) { joy_root_release(vm, f); return; }

    size_t base        = vm->sp;      /* frame boundary */
    size_t saved_floor = vm->stack_floor;

    /* Install the list as the temporary stack: head becomes the bottom. */
    for (joy_list_t *p = lv.data.list; p; p = p->tail) {
        joy_push(vm, p->head);
        if (vm->last_error != JOY_OK) break;
    }

    if (vm->last_error == JOY_OK) {
        vm->stack_floor = base;       /* P cannot reach below base */
        joy_exec_list(vm, q.data.list);
        vm->stack_floor = saved_floor;
    }

    /* Harvest bottom → top into a list, preserving order. */
    joy_list_t *result = NULL;
    if (vm->last_error == JOY_OK) {
        size_t rslot = joy_root_push(vm, joy_make_list(NULL));
        joy_list_t **tail = &result;
        for (size_t i = base; i < vm->sp; i++) {
            joy_list_t *cell = joy_list_cons(vm, vm->stack[i], NULL);
            if (!cell) { joy_error(vm, JOY_ERR_NOMEM, "out of memory"); break; }
            *tail = cell;
            tail  = &cell->tail;
            joy_root_set(vm, rslot, joy_make_list(result));
        }
    }

    vm->sp          = base;           /* discard the temporary stack */
    vm->stack_floor = saved_floor;

    if (vm->last_error == JOY_OK) joy_push(vm, joy_make_list(result));
    joy_root_release(vm, f);
}

/* ---- linear recursion -------------------------------------
 * X [B] [T] [R1] [R2] linrec
 *   B is run on X and consumes it; X is then restored.
 *   true  -> T on X
 *   false -> R1 on X yields Y Z (Z on top);
 *            recurse on Y, then push Z and run R2.
 * ---------------------------------------------------------- */
static void linrec_run(joy_vm_t *vm, joy_value_t B, joy_value_t T,
                       joy_value_t R1, joy_value_t R2)
{
  if (vm->last_error != JOY_OK) return;
  if (vm->rec_depth >= JOY_MAX_REC_DEPTH) {
    joy_error(vm, JOY_ERR_STACK_OVERFLOW, "linrec recursion too deep");
    return;
  }
  if (joy_frame_empty(vm)) {
    joy_error(vm, JOY_ERR_STACK_UNDERFLOW, "linrec needs a value");
    return;
  }

  joy_value_t x = vm->stack[vm->sp - 1];   /* peek; B consumes it */
  size_t f = joy_root_frame(vm);
  joy_root_push(vm, B); joy_root_push(vm, T);
  joy_root_push(vm, R1); joy_root_push(vm, R2);
  joy_root_push(vm, x);
  if (vm->last_error != JOY_OK) { joy_root_release(vm, f); return; }

  vm->rec_depth++;

  joy_exec_list(vm, B.data.list);
  if (vm->last_error != JOY_OK) goto done;

  joy_value_t cond = joy_pop(vm);
  if (vm->last_error != JOY_OK) goto done;
  if (cond.type != JOY_BOOLEAN) {
    joy_error(vm, JOY_ERR_TYPE, "linrec test must yield boolean");
    goto done;
  }

  joy_push(vm, x);                        /* restore the aggregate */
  if (vm->last_error != JOY_OK) goto done;

  if (cond.data.b) {
    joy_exec_list(vm, T.data.list);
  } else {
    joy_exec_list(vm, R1.data.list);    /* X -> Y Z */
    if (vm->last_error != JOY_OK) goto done;

    joy_value_t z = joy_pop(vm);
    if (vm->last_error != JOY_OK) goto done;

    size_t f2 = joy_root_frame(vm);
    joy_root_push(vm, z);
    linrec_run(vm, B, T, R1, R2);       /* recurse on Y */
    if (vm->last_error == JOY_OK) {
      joy_push(vm, z);
      joy_exec_list(vm, R2.data.list);
    }
    joy_root_release(vm, f2);
  }

 done:
  vm->rec_depth--;
  joy_root_release(vm, f);
}

static void prim_linrec(joy_vm_t *vm) {
  joy_value_t R2 = joy_pop(vm);
  joy_value_t R1 = joy_pop(vm);
  joy_value_t T  = joy_pop(vm);
  joy_value_t B  = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (B.type != JOY_LIST || T.type != JOY_LIST ||
      R1.type != JOY_LIST || R2.type != JOY_LIST) {
    joy_error(vm, JOY_ERR_TYPE, "linrec expects four quotations");
    return;
  }
  linrec_run(vm, B, T, R1, R2);
}

/* ---- binary recursion -------------------------------------
 * X [B] [T] [R1] [R2] binrec
 *   R1 on X yields Y Z; recurse on Y then on Z; R2 combines.
 * ---------------------------------------------------------- */
static void binrec_run(joy_vm_t *vm, joy_value_t B, joy_value_t T,
                       joy_value_t R1, joy_value_t R2)
{
  if (vm->last_error != JOY_OK) return;
  if (vm->rec_depth >= JOY_MAX_REC_DEPTH) {
    joy_error(vm, JOY_ERR_STACK_OVERFLOW, "binrec recursion too deep");
    return;
  }
  if (joy_frame_empty(vm)) {
    joy_error(vm, JOY_ERR_STACK_UNDERFLOW, "binrec needs a value");
    return;
  }

  joy_value_t x = vm->stack[vm->sp - 1];
  size_t f = joy_root_frame(vm);
  joy_root_push(vm, B); joy_root_push(vm, T);
  joy_root_push(vm, R1); joy_root_push(vm, R2);
  joy_root_push(vm, x);
  if (vm->last_error != JOY_OK) { joy_root_release(vm, f); return; }

  vm->rec_depth++;

  joy_exec_list(vm, B.data.list);
  if (vm->last_error != JOY_OK) goto done;

  joy_value_t cond = joy_pop(vm);
  if (vm->last_error != JOY_OK) goto done;
  if (cond.type != JOY_BOOLEAN) {
    joy_error(vm, JOY_ERR_TYPE, "binrec test must yield boolean");
    goto done;
  }

  joy_push(vm, x);
  if (vm->last_error != JOY_OK) goto done;

  if (cond.data.b) {
    joy_exec_list(vm, T.data.list);
  } else {
    joy_exec_list(vm, R1.data.list);    /* X -> Y Z */
    if (vm->last_error != JOY_OK) goto done;

    joy_value_t z = joy_pop(vm);
    joy_value_t y = joy_pop(vm);
    if (vm->last_error != JOY_OK) goto done;

    size_t f2 = joy_root_frame(vm);
    joy_root_push(vm, y); joy_root_push(vm, z);

    joy_push(vm, y);
    binrec_run(vm, B, T, R1, R2);
    if (vm->last_error == JOY_OK) {
      joy_push(vm, z);
      binrec_run(vm, B, T, R1, R2);
    }
    if (vm->last_error == JOY_OK)
      joy_exec_list(vm, R2.data.list);

    joy_root_release(vm, f2);
  }

 done:
  vm->rec_depth--;
  joy_root_release(vm, f);
}

static void prim_binrec(joy_vm_t *vm) {
  joy_value_t R2 = joy_pop(vm);
  joy_value_t R1 = joy_pop(vm);
  joy_value_t T  = joy_pop(vm);
  joy_value_t B  = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (B.type != JOY_LIST || T.type != JOY_LIST ||
      R1.type != JOY_LIST || R2.type != JOY_LIST) {
    joy_error(vm, JOY_ERR_TYPE, "binrec expects four quotations");
    return;
  }
  binrec_run(vm, B, T, R1, R2);
}

/* ============================================================
 * I/O primitives
 * ============================================================ */

static void joy_print_value_internal(joy_vm_t *vm, joy_value_t v) {
  switch (v.type) {
  case JOY_INT:
    printf("%" PRId64, v.data.i);
    break;
  case JOY_CHAR:
    if (v.data.c == '\n')      printf("'\\n'");
    else if (v.data.c == '\t') printf("'\\t'");
    else if (v.data.c == '\\') printf("'\\\\'");
    else if (v.data.c == '\'') printf("'\\''");
    else                       printf("'%c'", v.data.c);
    break;
  case JOY_STRING:
    printf("\"%s\"", v.data.s ? v.data.s : "");
    break;
  case JOY_SYMBOL:
    printf("%s", joy_symbol_name(vm, v.data.sym));
    break;
  case JOY_BOOLEAN:
    printf("%s", v.data.b ? "true" : "false");
    break;
  case JOY_LIST:
    printf("[");
    for (joy_list_t *p = v.data.list; p; p = p->tail) {
      if (p != v.data.list) printf(" ");
      joy_print_value_internal(vm, p->head);
    }
    printf("]");
    break;
  case JOY_PRIMITIVE:
    printf("<primitive>");
    break;
  }
}

static void prim_put(joy_vm_t *vm) {
  if (joy_frame_empty(vm)) {
    joy_error(vm, JOY_ERR_STACK_UNDERFLOW, "put: stack underflow");
    return;
  }
  joy_value_t v = vm->stack[vm->sp - 1];  /* peek, don't pop */
  joy_print_value_internal(vm, v);
  fflush(stdout);
}

static void prim_puts(joy_vm_t *vm) {
  prim_put(vm);
  if (vm->last_error == JOY_OK) {
    printf("\n");
    fflush(stdout);
  }
}

static void prim_getchar(joy_vm_t *vm) {
  int c = getchar();
  if (c == EOF) {
    joy_push(vm, joy_make_bool(0));  /* false = EOF */
  } else {
    joy_push(vm, joy_make_char((char)c));
  }
}

joy_status_t joy_load_file(joy_vm_t *vm, const char *filename) {
  if (!vm || !filename) return JOY_ERR_ARG;
    
  FILE *f = fopen(filename, "r");
  if (!f) {
    joy_error(vm, JOY_ERR_ARG, "load: cannot open file");
    return vm->last_error;
  }
    
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fseek(f, 0, SEEK_SET);
    
  if (size < 0) {
    fclose(f);
    joy_error(vm, JOY_ERR_ARG, "load: cannot determine file size");
    return vm->last_error;
  }
    
  char *buf = joy_alloc(vm, (size_t)size + 1);
  if (!buf) {
    fclose(f);
    joy_error(vm, JOY_ERR_NOMEM, "load: out of memory");
    return vm->last_error;
  }
    
  size_t nread = fread(buf, 1, (size_t)size, f);
  buf[nread] = '\0';
  fclose(f);
    
  joy_status_t st = joy_execute_string(vm, buf);
  joy_free(vm, buf);
    
  return st;
}

static void prim_load(joy_vm_t *vm) {
  joy_value_t v = joy_pop(vm);
  if (vm->last_error != JOY_OK) return;
  if (v.type != JOY_STRING) {
    joy_error(vm, JOY_ERR_TYPE, "load expects string");
    return;
  }
    
  size_t f = joy_root_frame(vm);
  joy_root_push(vm, v);
  joy_load_file(vm, v.data.s);
  joy_root_release(vm, f);
}

/* S X swons → [X|S]   (mirror of cons) */
static void prim_swons(joy_vm_t *vm) {
    joy_value_t elem = joy_pop(vm);
    joy_value_t lv   = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;

    if (lv.type != JOY_LIST) {
        joy_error(vm, JOY_ERR_TYPE, "swons expects list");
        return;
    }

    size_t f = joy_root_frame(vm);
    joy_root_push(vm, lv);
    joy_root_push(vm, elem);
    if (vm->last_error != JOY_OK) {
        joy_root_release(vm, f);
        return;
    }

    joy_list_t *cell = joy_list_cons(vm, elem, lv.data.list);
    if (!cell) {
        if (vm->last_error == JOY_OK) {
            joy_error(vm, JOY_ERR_NOMEM, "out of memory");
        }
    } else {
        joy_push(vm, joy_make_list(cell));
    }

    joy_root_release(vm, f);
}

/* [X|S] unswons → X S   (mirror of uncons) */
static void prim_unswons(joy_vm_t *vm) {
    joy_value_t v = joy_pop(vm);
    if (vm->last_error != JOY_OK) return;
    if (v.type != JOY_LIST || !v.data.list) {
        joy_error(vm, JOY_ERR_TYPE, "unswons expects non-empty list");
        return;
    }
    joy_push(vm, v.data.list->head);
    joy_push(vm, joy_make_list(v.data.list->tail));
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
    
  joy_register_primitive(vm, "dup", prim_dup);
  joy_register_primitive(vm, "over", prim_over);
  joy_register_primitive(vm, "dup2", prim_dup2);
  joy_register_primitive(vm, "rot", prim_rot);
  joy_register_primitive(vm, "swap", prim_swap);
  joy_register_primitive(vm, "drop", prim_drop);
  joy_register_primitive(vm, "pop", prim_drop);  // Add this line
  joy_register_primitive(vm, "+", prim_add);
  joy_register_primitive(vm, "-", prim_sub);
  joy_register_primitive(vm, "*", prim_mul);
  joy_register_primitive(vm, "div", prim_div);
  joy_register_primitive(vm, "=", prim_eq);
  joy_register_primitive(vm, "<", prim_lt);
  joy_register_primitive(vm, ">", prim_gt);
  joy_register_primitive(vm, "not", prim_not);
  joy_register_primitive(vm, "and", prim_and);
  joy_register_primitive(vm, "or", prim_or);
  joy_register_primitive(vm, "first", prim_first);
  joy_register_primitive(vm, "rest", prim_rest);
  joy_register_primitive(vm, "cons", prim_cons);
    
  joy_register_primitive(vm, "concat", prim_concat);
  joy_register_primitive(vm, "append", prim_append);
  joy_register_primitive(vm, "length", prim_length_poly);
  joy_register_primitive(vm, "reverse", prim_reverse);
  joy_register_primitive(vm, "at", prim_at_poly);
  joy_register_primitive(vm, "set_at", prim_set_at);
  joy_register_primitive(vm, "switchij", prim_switchij);
  joy_register_primitive(vm, "type", prim_type);
  joy_register_primitive(vm, "string", prim_string);
  joy_register_primitive(vm, "integer", prim_integer);
  joy_register_primitive(vm, "ord", prim_ord);
  joy_register_primitive(vm, "chr", prim_chr);
  joy_register_primitive(vm, "uncons", prim_uncons);
  joy_register_primitive(vm, "id", prim_id);

  joy_register_primitive(vm, "swons",   prim_swons);
  joy_register_primitive(vm, "unswons", prim_unswons);  

  joy_register_primitive(vm, "concatenate", prim_concatenate);
  joy_register_primitive(vm, "substring", prim_substring);
  joy_register_primitive(vm, "split", prim_split);
  joy_register_primitive(vm, "splitat", prim_splitat);
  joy_register_primitive(vm, "partition", prim_partition);
  
  joy_register_primitive(vm, "null", prim_null);
  joy_register_primitive(vm, "i", prim_i);
  joy_register_primitive(vm, "dip", prim_dip);
  joy_register_primitive(vm, "times", prim_times);
  joy_register_primitive(vm, "ifte", prim_ifte);
  joy_register_primitive(vm, "map", prim_map);
  joy_register_primitive(vm, "map2", prim_map2);
  
  joy_register_primitive(vm, "fold", prim_fold);
  joy_register_primitive(vm, "filter", prim_filter);
  joy_register_primitive(vm, "linrec", prim_linrec);
  joy_register_primitive(vm, "binrec", prim_binrec);

  joy_register_primitive(vm, "infra", prim_infra);    
  joy_register_primitive(vm, "stack", prim_stack);
  
  joy_register_primitive(vm, "put", prim_put);
  joy_register_primitive(vm, "puts", prim_puts);
  joy_register_primitive(vm, "getchar", prim_getchar);
  joy_register_primitive(vm, "load", prim_load);
    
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

int joy_register_primitive(joy_vm_t *vm, const char *name, joy_prim_fn fn) {
  if (!vm || !name || !fn) return -1;
  if (vm->prim_count >= JOY_MAX_PRIMITIVES) return -1;
  int sym = joy_intern(vm, name);
  if (sym < 0) return -1;
  joy_dict_define(vm, sym, joy_make_prim(fn));
  return sym;
}
