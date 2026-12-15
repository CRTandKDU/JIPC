#ifndef JOY_PARSER_H
#define JOY_PARSER_H

typedef struct {
  joy_vm_t *vm;
  const char *src;
  size_t pos;
} joy_parser_t;

typedef struct {
  int is_def;
  int sym;
  joy_list_t *body;
} joy_form_t;

void skip_ws(joy_parser_t *p);
joy_form_t parse_form(joy_parser_t *p);

#endif /* JOY_PARSER_H */
