#include "joy.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_value(const joy_vm_t *vm, joy_value_t v) {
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
                print_value(vm, p->head);
            }
            printf("]");
            break;
        case JOY_PRIMITIVE:
            printf("<primitive>");
            break;
    }
}

static void print_stack(const joy_vm_t *vm) {
    size_t depth = joy_stack_depth(vm);
    if (depth == 0) {
        printf("Stack: (empty)\n");
        return;
    }
    printf("Stack: ");
    /* for (size_t i = 0; i < depth; i++) { */
    /*     joy_value_t v; */
    /*     if (joy_stack_peek(vm, i, &v) == JOY_OK) { */
    /*         print_value(vm, v); */
    /*         if (i < depth - 1) printf(" "); */
    /*     } */
    /* } */
    for (size_t i = depth; i > 0; i--) {
        joy_value_t v;
        if (joy_stack_peek(vm, i - 1, &v) == JOY_OK) {
            print_value(vm, v);
            if (i > 1) printf(" ");
        }
    }

    printf("\n");
}

static void stack_cb( joy_vm_t *vm, joy_value_t v ){
  print_stack( vm );
  print_value( vm, v );
  printf("\n");
}

int main(int argc, char **argv) {
    jipc_mm_t *mm = jipc_mm_create_default();
    if (!mm) {
        fprintf(stderr, "Failed to create memory manager\n");
        return 1;
    }

    /* joy_vm_t *vm = joy_create_cb(mm, stack_cb); */
    joy_vm_t *vm = joy_create(mm);
    if (!vm) {
        fprintf(stderr, "Failed to create Joy VM\n");
        jipc_mm_destroy(mm);
        return 1;
    }

    /* Load file from command line if provided */
    if (argc > 1) {
        joy_status_t st = joy_load_file(vm, argv[1]);
        if (st != JOY_OK) {
            fprintf(stderr, "Error loading %s: %s\n", argv[1], joy_error_string(vm));
            joy_destroy(vm);
            jipc_mm_destroy(mm);
            return 1;
        }
        print_stack(vm);
    }

    printf("Joy REPL - Type 'quit' to exit\n");
    printf("Enter Joy expressions to evaluate\n\n");

    char line[4096];
    while (1) {
        printf("joy> ");
        fflush(stdout);

        if (!fgets(line, sizeof(line), stdin)) {
            printf("\n");
            break;
        }

        size_t len = strlen(line);
        if (len > 0 && line[len - 1] == '\n') {
            line[--len] = '\0';
        }
        if (len > 0 && line[len - 1] == '\r') {
            line[--len] = '\0';
        }
        if (len == 0) continue;

        if (strcmp(line, "quit") == 0 || strcmp(line, "exit") == 0) {
            break;
        }

        joy_status_t status = joy_execute_string(vm, line);
        if (status != JOY_OK) {
            printf("Error: %s\n", joy_error_string(vm));
            print_stack(vm);
        } else {
            print_stack(vm);
        }
    }

    joy_destroy(vm);
    jipc_mm_destroy(mm);

    printf("Goodbye!\n");
    return 0;
}
