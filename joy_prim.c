#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include "joy_internal.h"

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

/* ============================================================
 * Registration
 * ============================================================ */
int joy_register_primitive(joy_vm_t *vm, const char *name, joy_prim_fn fn) {
  if (!vm || !name || !fn) return -1;
  if (vm->prim_count >= JOY_MAX_PRIMITIVES) return -1;
  int sym = joy_intern(vm, name);
  if (sym < 0) return -1;
  joy_dict_define(vm, sym, joy_make_prim(fn));
  return sym;
}

void joy_register_all_primitives( joy_vm_t *vm ){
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
}
