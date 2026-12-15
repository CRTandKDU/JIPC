#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include "joy_internal.h"
#include "joy_parser.h"

/* ============================================================
 * Parser
 * ============================================================ */
 void skip_ws(joy_parser_t *p) {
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

 int parse_int(joy_parser_t *p, int64_t *out) {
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

 int parse_char(joy_parser_t *p, char *out) {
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

 int parse_string(joy_parser_t *p, char **out) {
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

 joy_list_t *parse_quotation(joy_parser_t *p);
 joy_form_t parse_form(joy_parser_t *p);


 joy_value_t parse_value(joy_parser_t *p) {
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

 joy_list_t *parse_quotation(joy_parser_t *p) {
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



/* Parse an unbracketed sequence of values up to ';' or end of input.
 * Used for definition bodies:  DEFINE square == dup * ;             */
 joy_list_t *parse_body(joy_parser_t *p)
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


joy_form_t parse_form(joy_parser_t *p)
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

