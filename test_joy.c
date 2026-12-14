#include "joy_internal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>

static jipc_mm_t *mm;

static joy_vm_t *new_vm(void) {
    joy_vm_t *vm = joy_create(mm);
    assert(vm != NULL);
    return vm;
}

static void run_ok(joy_vm_t *vm, const char *src) {
    joy_status_t st = joy_execute_string(vm, src);
    if (st != JOY_OK) {
        fprintf(stderr, "\n  src: %s\n  error: %s\n", src, joy_error_string(vm));
        assert(st == JOY_OK);
    }
}

static int64_t peek_int(joy_vm_t *vm, size_t depth) {
    joy_value_t v;
    if (joy_stack_peek(vm, depth, &v) != JOY_OK) {
        fprintf(stderr, "\n  peek_int(depth=%" PRIu64 "): out of range\n",
                (uint64_t)depth);
        assert(0);
    }
    if (v.type != JOY_INT) {
        fprintf(stderr, "\n  peek_int(depth=%" PRIu64 "): expected integer, got type %d\n",
                (uint64_t)depth, (int)v.type);
        assert(0);
    }
    return v.data.i;
}

static int64_t top_int(joy_vm_t *vm) {
    joy_value_t v;
    if (joy_stack_peek(vm, 0, &v) != JOY_OK) {
        fprintf(stderr, "\n  top_int: empty stack\n");
        assert(0);
    }
    if (v.type != JOY_INT) {
        fprintf(stderr, "\n  top_int: expected integer, got type %d\n", (int)v.type);
        assert(0);
    }
    int64_t r = 0;
    assert(joy_stack_pop_int(vm, &r) == JOY_OK);
    return r;
}

static int64_t run_int(const char *src) {
    joy_vm_t *vm = new_vm();
    joy_status_t st = joy_execute_string(vm, src);
    if (st != JOY_OK) {
        fprintf(stderr, "\n  src: %s\n  error: %s\n", src, joy_error_string(vm));
        assert(st == JOY_OK);
    }
    int64_t result = 0;
    st = joy_stack_pop_int(vm, &result);
    assert(st == JOY_OK);
    joy_destroy(vm);
    return result;
}

static joy_value_t run_top(const char *src) {
    joy_vm_t *vm = new_vm();
    joy_status_t st = joy_execute_string(vm, src);
    if (st != JOY_OK) {
        fprintf(stderr, "\n  src: %s\n  error: %s\n", src, joy_error_string(vm));
        assert(st == JOY_OK);
    }
    joy_value_t v;
    st = joy_stack_peek(vm, 0, &v);
    assert(st == JOY_OK);
    joy_destroy(vm);
    return v;
}

/* FIXED: Peek into joy_value_t, then extract the integer */
static void run_stack_ints(const char *src, int64_t *out, size_t n) {
    joy_vm_t *vm = new_vm();
    joy_status_t st = joy_execute_string(vm, src);
    if (st != JOY_OK) {
        fprintf(stderr, "\n  src: %s\n  error: %s\n", src, joy_error_string(vm));
        assert(st == JOY_OK);
    }
    assert(joy_stack_depth(vm) == n);
    for (size_t i = 0; i < n; i++) {
        joy_value_t v;
        st = joy_stack_peek(vm, n - 1 - i, &v);
        assert(st == JOY_OK);
        assert(v.type == JOY_INT);
        out[i] = v.data.i;
    }
    joy_destroy(vm);
}

#define RUN_TEST(fn)                       \
    do {                                   \
        printf("Running %s... ", #fn);     \
        fflush(stdout);                    \
        fn();                              \
        printf("PASSED\n");                \
    } while (0)

static void test_arithmetic(void) {
    assert(run_int("1 2 +") == 3);
    assert(run_int("10 3 -") == 7);
    assert(run_int("4 5 *") == 20);
    assert(run_int("20 4 div") == 5);
    assert(run_int("-5 3 +") == -2);
}

static void test_stack_ops(void) {
    assert(run_int("1 2 swap drop") == 2);
    assert(run_int("5 dup +") == 10);
    assert(run_int("1 2 3 drop drop") == 1);
}

static void test_comparison(void) {
    joy_value_t v;
    v = run_top("1 2 <");   assert(v.type == JOY_BOOLEAN && v.data.b == 1);
    v = run_top("2 1 <");   assert(v.type == JOY_BOOLEAN && v.data.b == 0);
    v = run_top("5 5 =");   assert(v.type == JOY_BOOLEAN && v.data.b == 1);
    v = run_top("5 6 =");   assert(v.type == JOY_BOOLEAN && v.data.b == 0);
    v = run_top("3 2 >");   assert(v.type == JOY_BOOLEAN && v.data.b == 1);
}

static void test_logic(void) {
    joy_value_t v;
    v = run_top("true false and"); assert(v.type == JOY_BOOLEAN && v.data.b == 0);
    v = run_top("true false or");  assert(v.type == JOY_BOOLEAN && v.data.b == 1);
    v = run_top("true not");       assert(v.type == JOY_BOOLEAN && v.data.b == 0);
    v = run_top("false not");      assert(v.type == JOY_BOOLEAN && v.data.b == 1);
}

static void test_quotations(void) {
    assert(run_int("[1 2 +] i") == 3);
    assert(run_int("5 [dup *] i") == 25);
    
    /* Inspect list structure while VM is alive */
    joy_vm_t *vm = new_vm();
    run_ok(vm, "[1 2 +]");
    assert(joy_stack_depth(vm) == 1);
    
    joy_value_t v;
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list != NULL);
    assert(v.data.list->head.type == JOY_INT);
    assert(v.data.list->head.data.i == 1);
    
    joy_destroy(vm);
}

static void test_dip(void) {
    int64_t s[3];
    run_stack_ints("1 2 [dup] dip", s, 3);
    assert(s[0] == 1 && s[1] == 1 && s[2] == 2);

    int64_t t[2];
    run_stack_ints("10 1 [2 *] dip", t, 2);
    assert(t[0] == 20 && t[1] == 1);

    assert(run_int("7 99 [1 +] dip drop") == 8);
}

static void test_times(void) {
    assert(run_int("1 5 [1 +] times") == 6);
    assert(run_int("2 3 [dup *] times") == 256);
    assert(run_int("7 0 [1 +] times") == 7);
}

static void test_ifte(void) {
    assert(run_int("[true]  [1] [2] ifte") == 1);
    assert(run_int("[false] [1] [2] ifte") == 2);
    assert(run_int("[5 3 >] [10] [20] ifte") == 10);
    assert(run_int("[2 3 >] [10] [20] ifte") == 20);
    assert(run_int("4 [dup 2 >] [100] [200] ifte") == 100);
}

static void test_list_ops(void) {
    assert(run_int("[1 2 3] first") == 1);
    assert(run_int("[1 2 3] rest first") == 2);
    assert(run_int("1 [2 3] cons first") == 1);
    joy_value_t v;
    v = run_top("[] null");   assert(v.type == JOY_BOOLEAN && v.data.b == 1);
    v = run_top("[1] null");  assert(v.type == JOY_BOOLEAN && v.data.b == 0);
    v = run_top("[] rest");   assert(v.type == JOY_LIST && v.data.list == NULL);
}

static void test_map(void) {
    joy_vm_t *vm = new_vm();
    joy_status_t st = joy_execute_string(vm, "[1 2 3] [dup *] map");
    assert(st == JOY_OK);
    assert(joy_stack_depth(vm) == 1);

    joy_value_t v;
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    joy_list_t *p = v.data.list;
    assert(p && p->head.type == JOY_INT && p->head.data.i == 1);
    p = p->tail;
    assert(p && p->head.type == JOY_INT && p->head.data.i == 4);
    p = p->tail;
    assert(p && p->head.type == JOY_INT && p->head.data.i == 9);
    assert(p->tail == NULL);
    joy_destroy(vm);

    joy_value_t e = run_top("[] [dup *] map");
    assert(e.type == JOY_LIST && e.data.list == NULL);
}

static void test_define(void) {
    assert(run_int("DEFINE square == dup * ; 5 square") == 25);
    assert(run_int("DEFINE double == 2 * ; 7 double") == 14);
    assert(run_int("DEFINE inc == 1 + ; 10 inc inc inc") == 13);
    assert(run_int("cube == dup dup * * ; 3 cube") == 27);
    assert(run_int("DEFINE sq == dup * ; DEFINE q4 == sq sq ; 2 q4") == 16);
    assert(run_int("DEFINE sq == dup * ; [1 2 3] [sq] map first") == 1);
}

static void test_errors(void) {
    joy_vm_t *vm = new_vm();
    assert(joy_execute_string(vm, "1 2 3 + +") == JOY_OK);
    assert(joy_execute_string(vm, "drop +") == JOY_ERR_STACK_UNDERFLOW);
    assert(joy_execute_string(vm, "1 \"a\" +") == JOY_ERR_TYPE);
    assert(joy_execute_string(vm, "1 0 div") == JOY_ERR_DIVZERO);
    assert(joy_execute_string(vm, "undefined_word") == JOY_ERR_UNDEFINED);
    assert(joy_execute_string(vm, "[1 2") == JOY_ERR_PARSE);
    assert(joy_execute_string(vm, "== 1 ;") == JOY_ERR_PARSE);
    assert(joy_execute_string(vm, "6 7 +") == JOY_OK);
    assert(run_int("6 7 +") == 13);
    joy_destroy(vm);
}

static void test_gc(void) {
    joy_vm_t *vm = new_vm();
    
    /* Allocate many objects to trigger GC */
    joy_execute_string(vm, "DEFINE make_list == [1 2 3 4 5] ;");
    for (int i = 0; i < 100; i++) {
        joy_execute_string(vm, "make_list drop");
    }
    
    size_t before = joy_gc_live_objects(vm);
    joy_gc_collect(vm);
    size_t after = joy_gc_live_objects(vm);
    
    /* GC should have freed unreachable lists */
    assert(after < before);
    
    /* VM should still work after GC */
    assert(run_int("10 20 +") == 30);
    
    joy_destroy(vm);
}

static void test_fold(void) {
    /* Sum a list */
    assert(run_int("[1 2 3 4 5] 0 [+] fold") == 15);
    
    /* Product */
    assert(run_int("[1 2 3 4] 1 [*] fold") == 24);
    
    /* Build a string (conceptually - we'll use integers) */
    assert(run_int("[10 20 30] 100 [+] fold") == 160);
    
    /* Empty list returns initial value */
    assert(run_int("[] 42 [+] fold") == 42);
}

static void test_filter(void) {
    joy_vm_t *vm = new_vm();
    
    /* Filter even numbers */
    joy_status_t st = joy_execute_string(vm, "[1 2 3 4 5 6] [dup 2 div 2 * =] filter");
    assert(st == JOY_OK);
    joy_value_t v;
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 2);
    assert(v.data.list->tail->head.data.i == 4);
    assert(v.data.list->tail->tail->head.data.i == 6);
    joy_destroy(vm);
    
    /* Filter with simple predicate */
    vm = new_vm();
    st = joy_execute_string(vm, "[1 2 3 4 5] [3 >] filter");
    assert(st == JOY_OK);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 4);
    assert(v.data.list->tail->head.data.i == 5);
    joy_destroy(vm);
    
    /* Filter empty list */
    v = run_top("[] [dup * 10 >] filter");
    assert(v.type == JOY_LIST && v.data.list == NULL);
}

static void test_linrec(void) {
    joy_vm_t *vm = new_vm();
    run_ok(vm, "DEFINE sumlist  == [null] [pop 0] [uncons] [+]       linrec ;");
    run_ok(vm, "DEFINE prodlist == [null] [pop 1] [uncons] [*]       linrec ;");
    run_ok(vm, "DEFINE lenlist  == [null] [pop 0] [uncons] [pop 1 +] linrec ;");

    run_ok(vm, "[1 2 3 4 5] sumlist");   assert(top_int(vm) == 15);
    run_ok(vm, "[1 2 3 4 5] prodlist");  assert(top_int(vm) == 120);
    run_ok(vm, "[1 2 3 4 5] lenlist");   assert(top_int(vm) == 5);
    run_ok(vm, "[] sumlist");            assert(top_int(vm) == 0);
    run_ok(vm, "[] prodlist");           assert(top_int(vm) == 1);
    run_ok(vm, "[] lenlist");            assert(top_int(vm) == 0);
    assert(joy_stack_depth(vm) == 0);
    joy_destroy(vm);
}

static void test_binrec(void) {
    joy_vm_t *vm = new_vm();
    /* R1: n -> (n-1) (n-2) ; R2: add the two results */
    run_ok(vm, "DEFINE fib == [2 <] [] [dup 1 - swap 2 -] [+] binrec ;");

    run_ok(vm, "0 fib");  assert(top_int(vm) == 0);
    run_ok(vm, "1 fib");  assert(top_int(vm) == 1);
    run_ok(vm, "2 fib");  assert(top_int(vm) == 1);
    run_ok(vm, "5 fib");  assert(top_int(vm) == 5);
    run_ok(vm, "10 fib"); assert(top_int(vm) == 55);
    assert(joy_stack_depth(vm) == 0);
    joy_destroy(vm);
}

static void test_io(void) {
    /* Test put doesn't consume the value */
    joy_vm_t *vm = new_vm();
    run_ok(vm, "42 put");
    assert(joy_stack_depth(vm) == 1);
    assert(top_int(vm) == 42);
    joy_destroy(vm);
    
    /* Test puts */
    vm = new_vm();
    run_ok(vm, "\"hello\" puts");
    assert(joy_stack_depth(vm) == 1);
    joy_destroy(vm);
    
    /* Test load */
    FILE *f = fopen("test_load.joy", "w");
    assert(f != NULL);
    fprintf(f, "DEFINE square == dup * ;\n");
    fprintf(f, "DEFINE cube == dup dup * * ;\n");
    fclose(f);
    
    vm = new_vm();
    run_ok(vm, "\"test_load.joy\" load");
    run_ok(vm, "5 square");
    assert(top_int(vm) == 25);
    run_ok(vm, "3 cube");
    assert(top_int(vm) == 27);
    joy_destroy(vm);
    
    remove("test_load.joy");
    
    /* Test load with non-existent file */
    vm = new_vm();
    joy_status_t st = joy_execute_string(vm, "\"nonexistent.joy\" load");
    assert(st == JOY_ERR_ARG);
    joy_destroy(vm);
}

static void test_type_conversion(void) {
    joy_vm_t *vm;
    
    /* Character to integer */
    vm = new_vm();
    run_ok(vm, "'A' ord");
    assert(top_int(vm) == 65);
    joy_destroy(vm);
    
    vm = new_vm();
    run_ok(vm, "'a' ord");
    assert(top_int(vm) == 97);
    joy_destroy(vm);
    
    vm = new_vm();
    run_ok(vm, "'\\n' ord");
    assert(top_int(vm) == 10);
    joy_destroy(vm);
    
    /* Integer to character */
    vm = new_vm();
    run_ok(vm, "65 chr");
    joy_value_t v;
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_CHAR);
    assert(v.data.c == 'A');
    joy_destroy(vm);
    
    /* Round-trip */
    vm = new_vm();
    run_ok(vm, "65 chr ord");
    assert(top_int(vm) == 65);
    joy_destroy(vm);
}

static void test_list_extras(void) {
    /* concat */
    joy_vm_t *vm = new_vm();
    run_ok(vm, "[1 2 3] [4 5 6] concat");
    joy_value_t v;
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 1);
    assert(v.data.list->tail->tail->tail->head.data.i == 4);
    joy_destroy(vm);
    
    /* append */
    vm = new_vm();
    run_ok(vm, "[1 2 3] 4 append");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    joy_list_t *p = v.data.list;
    assert(p->head.data.i == 1);
    p = p->tail->tail->tail;
    assert(p->head.data.i == 4);
    joy_destroy(vm);
    
    /* length */
    assert(run_int("[1 2 3 4 5] length") == 5);
    assert(run_int("[] length") == 0);
    
    /* reverse */
    vm = new_vm();
    run_ok(vm, "[1 2 3] reverse");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.data.list->head.data.i == 3);
    assert(v.data.list->tail->tail->head.data.i == 1);
    joy_destroy(vm);
    
    /* at */
    assert(run_int("[10 20 30 40] 0 at") == 10);
    assert(run_int("[10 20 30 40] 2 at") == 30);
    assert(run_int("[10 20 30 40] 3 at") == 40);
}

static void test_string_primitives(void) {
    joy_vm_t *vm;
    joy_value_t v;
    
    /* concatenate */
    vm = new_vm();
    run_ok(vm, "\"Hello\" \"world\" concatenate");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "Helloworld") == 0);
    joy_destroy(vm);

    /* identities */
    vm = new_vm();
    run_ok(vm, "\"a\" \"b\" concatenate");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(strcmp(v.data.s, "ab") == 0);
    joy_destroy(vm);

    vm = new_vm();
    run_ok(vm, "\"\" \"abc\" concatenate");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(strcmp(v.data.s, "abc") == 0);
    joy_destroy(vm);

    vm = new_vm();
    run_ok(vm, "\"abc\" \"\" concatenate");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(strcmp(v.data.s, "abc") == 0);
    joy_destroy(vm);    /* concatenate */

    
    /* length on strings */
    vm = new_vm();
    run_ok(vm, "\"Hello\" length");
    assert(top_int(vm) == 5);
    joy_destroy(vm);
    
    /* at on strings */
    vm = new_vm();
    run_ok(vm, "\"abcde\" 2 at");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "c") == 0);
    joy_destroy(vm);
    
    /* substring */
    vm = new_vm();
    run_ok(vm, "\"abcde\" 1 3 substring");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "bcd") == 0);
    joy_destroy(vm);
    
    /* = on strings */
    vm = new_vm();
    run_ok(vm, "\"abc\" \"abc\" =");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_BOOLEAN);
    assert(v.data.b == 1);
    joy_destroy(vm);
    
    vm = new_vm();
    run_ok(vm, "\"abc\" \"def\" =");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_BOOLEAN);
    assert(v.data.b == 0);
    joy_destroy(vm);
}

static void test_split(void) {
    joy_vm_t *vm;
    joy_value_t v;
    
    /* split on lists */
    vm = new_vm();
    run_ok(vm, "[1 2 3 2 5] 2 [>] split");
    assert(joy_stack_depth(vm) == 2);
    
    /* post list (top of stack) */
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 3);
    
    /* pre list */
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 1);
    assert(v.data.list->tail->head.data.i == 2);
    joy_destroy(vm);

    /* split on lists */
    vm = new_vm();
    run_ok(vm, "[1 2 6 3 4 5] [] [dup 2 > swap 5 < and] split");
    assert(joy_stack_depth(vm) == 2);
    
    /* post list (top of stack) */
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 3);
    
    /* pre list */
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 1);
    assert(v.data.list->tail->head.data.i == 2);
    joy_destroy(vm);

    /* split on lists */
    vm = new_vm();
    run_ok(vm, "[1 2 6 3 4 5] [2 5] [swap [i] dip dup [>] dip swap [swap >] dip and] split");
    assert(joy_stack_depth(vm) == 2);
    
    /* post list (top of stack) */
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 3);
    
    /* pre list */
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 1);
    assert(v.data.list->tail->head.data.i == 2);
    joy_destroy(vm);

    /* split on strings */
    vm = new_vm();
    run_ok(vm, "\"abcde\" \"c\" [=] split");
    assert(joy_stack_depth(vm) == 2);
    
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "cde") == 0);
    
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "ab") == 0);
    joy_destroy(vm);
}

static void test_splitat(void) {
    joy_vm_t *vm;
    joy_value_t v;
    
    /* splitat on lists */
    vm = new_vm();
    run_ok(vm, "[1 2 3 4 1 2 3 4] 3 splitat");
    assert(joy_stack_depth(vm) == 2);
    
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 4);
    
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 1);
    assert(v.data.list->tail->head.data.i == 2);
    assert(v.data.list->tail->tail->head.data.i == 3);
    joy_destroy(vm);
    
    /* splitat on strings */
    vm = new_vm();
    run_ok(vm, "\"abcdeabcde\" 4 splitat");
    assert(joy_stack_depth(vm) == 2);
    
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "eabcde") == 0);
    
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "abcd") == 0);
    joy_destroy(vm);
}

static void test_cons_duality(void) {
    joy_vm_t *vm;
    joy_value_t v;

    /* uncons swons == id :  [1 2 3] → [2 3] 1 → [1 2 3] */
    vm = new_vm();
    run_ok(vm, "[1 2 3] uncons swons");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 1);
    assert(v.data.list->tail->head.data.i == 2);
    assert(v.data.list->tail->tail->head.data.i == 3);
    assert(v.data.list->tail->tail->tail == NULL);
    joy_destroy(vm);

    /* unswons cons == id :  [1 2 3] → 1 [2 3] → [1 2 3] */
    vm = new_vm();
    run_ok(vm, "[1 2 3] unswons cons");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list->head.data.i == 1);
    joy_destroy(vm);

    /* swons uncons == id :  [2 3] 1 → [1 2 3] → [2 3] 1   (int on top) */
    vm = new_vm();
    run_ok(vm, "[2 3] 1 swons uncons");
    assert(joy_stack_depth(vm) == 2);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_INT && v.data.i == 1);
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list->head.data.i == 2);
    joy_destroy(vm);

    /* cons unswons == id :  1 [2 3] → [1 2 3] → 1 [2 3]   (list on top) */
    vm = new_vm();
    run_ok(vm, "1 [2 3] cons unswons");
    assert(joy_stack_depth(vm) == 2);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list->head.data.i == 2);
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_INT && v.data.i == 1);
    joy_destroy(vm);
}

static void test_fold_string(void) {
    assert(run_int("\"hello\" 0 [pop 1 +] fold") == 5);
    assert(run_int("\"\" 0 [pop 1 +] fold") == 0);
    assert(run_int("\"\" 42 [+] fold") == 42);
    assert(run_int("\"123\" 0 [integer +] fold") == 6);   /* or [int +] */

    /* list behaviour must be unchanged */
    assert(run_int("[1 2 3 4 5] 0 [+] fold") == 15);
    assert(run_int("[] 42 [+] fold") == 42);

    /* string folded into a list of one-char strings */
    joy_vm_t *vm = new_vm();
    run_ok(vm, "\"abc\" [] [swap cons] fold");
    joy_value_t v;
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.type == JOY_STRING);
    assert(strcmp(v.data.list->head.data.s, "c") == 0);
    assert(strcmp(v.data.list->tail->head.data.s, "b") == 0);
    assert(strcmp(v.data.list->tail->tail->head.data.s, "a") == 0);
    assert(v.data.list->tail->tail->tail == NULL);
    joy_destroy(vm);
}

static void test_infra(void) {
    joy_vm_t *vm;
    joy_value_t v;

    /* [1 2 3] [+] infra → [1 5] */
    vm = new_vm();
    run_ok(vm, "[1 2 3] [+] infra");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list->head.data.i == 1);
    assert(v.data.list->tail->head.data.i == 5);
    assert(v.data.list->tail->tail == NULL);
    joy_destroy(vm);

    /* identity and empty cases */
    assert(run_int("[1 2 3] [] infra length") == 3);
    assert(run_int("[] [1 2 +] infra first") == 3);
    assert(run_int("[] [] infra length") == 0);
    assert(run_int("[1 2 3] [dup *] infra 2 at") == 9);

    /* caller's stack preserved: 99 [1 2] [+] infra → 99 [3] */
    vm = new_vm();
    run_ok(vm, "99 [1 2] [+] infra");
    assert(joy_stack_depth(vm) == 2);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list->head.data.i == 3);
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_INT && v.data.i == 99);
    joy_destroy(vm);

    vm = new_vm();
    run_ok(vm, "99 [1 2] [+] infra");
    assert(joy_stack_depth(vm) == 2);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list->head.data.i == 3);
    assert(peek_int(vm, 1) == 99);
    joy_destroy(vm);

    /* the floor: P must not reach into the caller's stack */
    vm = new_vm();
    assert(joy_execute_string(vm, "99 [1] [+] infra") == JOY_ERR_STACK_UNDERFLOW);
    joy_destroy(vm);

    /* nested infra */
    assert(run_int("[[1 2 3]] [[+] infra] infra first length") == 2);
    assert(run_int("[[1 2 3]] [[+] infra] infra first first") == 1);
}

static void test_set_at(void) {
    joy_vm_t *vm;
    joy_value_t v;
    joy_list_t *p;

    /* [1 2 3 4] 2 100 set_at → [1 2 100 4] */
    vm = new_vm();
    run_ok(vm, "[1 2 3 4] 2 100 set_at");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    p = v.data.list;
    assert(p && p->head.data.i == 1);   p = p->tail;
    assert(p && p->head.data.i == 2);   p = p->tail;
    assert(p && p->head.data.i == 100); p = p->tail;
    assert(p && p->head.data.i == 4);
    assert(p->tail == NULL);
    joy_destroy(vm);

    /* "Hallo" 1 "e" set_at → "Hello" */
    vm = new_vm();
    run_ok(vm, "\"Hallo\" 1 \"e\" set_at");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "Hello") == 0);
    joy_destroy(vm);

    /* character literal accepted as well */
    vm = new_vm();
    run_ok(vm, "\"Hallo\" 1 'e' set_at");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(strcmp(v.data.s, "Hello") == 0);
    joy_destroy(vm);

    /* endpoints */
    assert(run_int("[1 2 3] 0 9 set_at first") == 9);
    assert(run_int("[1 2 3] 2 9 set_at 2 at") == 9);

    /* persistence: the original must be untouched */
    vm = new_vm();
    run_ok(vm, "[1 2 3] dup 0 99 set_at");
    assert(joy_stack_depth(vm) == 2);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list->head.data.i == 99);
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list->head.data.i == 1);
    joy_destroy(vm);

    vm = new_vm();
    run_ok(vm, "\"Hallo\" dup 1 \"e\" set_at");
    assert(joy_stack_depth(vm) == 2);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(strcmp(v.data.s, "Hello") == 0);
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(strcmp(v.data.s, "Hallo") == 0);
    joy_destroy(vm);

    /* errors */
    vm = new_vm();
    assert(joy_execute_string(vm, "[1 2 3] 3 9 set_at")   == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "[1 2 3] -1 9 set_at")  == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "[] 0 9 set_at")        == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "\"abc\" 3 \"z\" set_at") == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "\"\" 0 \"z\" set_at")    == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "\"abc\" 0 \"zz\" set_at") == JOY_ERR_TYPE);
    joy_destroy(vm);
}

static void test_switchij(void) {
    joy_vm_t *vm;
    joy_value_t v;
    joy_list_t *p;

    /* [1 2 3 4 5] 1 4 switchij → [1 5 3 4 2] */
    vm = new_vm();
    run_ok(vm, "[1 2 3 4 5] 1 4 switchij");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    p = v.data.list;
    assert(p && p->head.data.i == 1); p = p->tail;
    assert(p && p->head.data.i == 5); p = p->tail;
    assert(p && p->head.data.i == 3); p = p->tail;
    assert(p && p->head.data.i == 4); p = p->tail;
    assert(p && p->head.data.i == 2);
    assert(p->tail == NULL);
    joy_destroy(vm);

    /* "abcd" 0 2 switchij → "cbad" */
    vm = new_vm();
    run_ok(vm, "\"abcd\" 0 2 switchij");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_STRING);
    assert(strcmp(v.data.s, "cbad") == 0);
    joy_destroy(vm);

    /* index order is irrelevant */
    vm = new_vm();
    run_ok(vm, "[1 2 3 4 5] 4 1 switchij");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.data.list->tail->head.data.i == 5);
    joy_destroy(vm);

    /* adjacent, endpoints, and self-swap */
    assert(run_int("[1 2 3] 0 1 switchij first") == 2);
    assert(run_int("[1 2 3] 0 2 switchij 2 at") == 1);
    assert(run_int("[1 2 3] 1 1 switchij 1 at") == 2);
    assert(run_int("[1 2 3] 1 1 switchij length") == 3);

    vm = new_vm();
    run_ok(vm, "\"abcd\" 0 3 switchij");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(strcmp(v.data.s, "dbca") == 0);
    joy_destroy(vm);

    /* persistence: original untouched */
    vm = new_vm();
    run_ok(vm, "[1 2 3] dup 0 2 switchij");
    assert(joy_stack_depth(vm) == 2);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.data.list->head.data.i == 3);
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(v.data.list->head.data.i == 1);
    joy_destroy(vm);

    vm = new_vm();
    run_ok(vm, "\"abcd\" dup 0 2 switchij");
    assert(joy_stack_depth(vm) == 2);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(strcmp(v.data.s, "cbad") == 0);
    assert(joy_stack_peek(vm, 1, &v) == JOY_OK);
    assert(strcmp(v.data.s, "abcd") == 0);
    joy_destroy(vm);

    /* an involution: swapping twice restores the original */
    vm = new_vm();
    run_ok(vm, "[1 2 3 4 5] 1 4 switchij 1 4 switchij");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    p = v.data.list;
    for (int64_t k = 1; k <= 5; k++) { assert(p && p->head.data.i == k); p = p->tail; }
    assert(p == NULL);
    joy_destroy(vm);

    /* errors */
    vm = new_vm();
    assert(joy_execute_string(vm, "[1 2 3] 0 3 switchij")   == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "[1 2 3] -1 2 switchij")  == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "[] 0 1 switchij")        == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "\"abc\" 0 3 switchij")   == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "\"\" 0 1 switchij")      == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "[1 2 3] 0 \"x\" switchij") == JOY_ERR_TYPE);
    joy_destroy(vm);
}

static void test_stack_shuffles(void) {
    joy_vm_t *vm;

    /* 1 2 over → array [1 2 1], top = 1 */
    vm = new_vm();
    run_ok(vm, "1 2 over");
    assert(joy_stack_depth(vm) == 3);
    assert(peek_int(vm, 0) == 1);
    assert(peek_int(vm, 1) == 2);
    assert(peek_int(vm, 2) == 1);
    joy_destroy(vm);

    /* 1 2 dup2 → array [1 2 1 2], top = 2 */
    vm = new_vm();
    run_ok(vm, "1 2 dup2");
    assert(joy_stack_depth(vm) == 4);
    assert(peek_int(vm, 0) == 2);
    assert(peek_int(vm, 1) == 1);
    assert(peek_int(vm, 2) == 2);
    assert(peek_int(vm, 3) == 1);
    joy_destroy(vm);

    /* 1 2 3 rot → array [2 3 1], top = 1 */
    vm = new_vm();
    run_ok(vm, "1 2 3 rot");
    assert(joy_stack_depth(vm) == 3);
    assert(peek_int(vm, 0) == 1);
    assert(peek_int(vm, 1) == 3);
    assert(peek_int(vm, 2) == 2);
    joy_destroy(vm);

    /* over drop == id */
    vm = new_vm();
    run_ok(vm, "1 2 over drop");
    assert(joy_stack_depth(vm) == 2);
    assert(peek_int(vm, 0) == 2);
    assert(peek_int(vm, 1) == 1);
    joy_destroy(vm);

    /* rot rot rot == id */
    vm = new_vm();
    run_ok(vm, "1 2 3 rot rot rot");
    assert(peek_int(vm, 0) == 3);
    assert(peek_int(vm, 1) == 2);
    assert(peek_int(vm, 2) == 1);
    joy_destroy(vm);

    /* underflow */
    vm = new_vm();
    assert(joy_execute_string(vm, "1 over")  == JOY_ERR_STACK_UNDERFLOW);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "1 dup2")  == JOY_ERR_STACK_UNDERFLOW);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "1 2 rot") == JOY_ERR_STACK_UNDERFLOW);
    joy_destroy(vm);

    /* infra isolation */
    vm = new_vm();
    assert(joy_execute_string(vm, "99 [1] [over] infra") == JOY_ERR_STACK_UNDERFLOW);
    joy_destroy(vm);
}

static void test_map2(void) {
    joy_vm_t *vm;
    joy_value_t v;
    joy_list_t *p;

    /* [1 2 3] [10 20 30] [+] map2 → [11 22 33] */
    vm = new_vm();
    run_ok(vm, "[1 2 3] [10 20 30] [+] map2");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    p = v.data.list;
    assert(p && p->head.data.i == 11); p = p->tail;
    assert(p && p->head.data.i == 22); p = p->tail;
    assert(p && p->head.data.i == 33);
    assert(p->tail == NULL);
    joy_destroy(vm);

    /* order: L1 is the left operand → L1 - L2 */
    vm = new_vm();
    run_ok(vm, "[10 20 30] [1 2 3] [-] map2");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    p = v.data.list;
    assert(p && p->head.data.i == 9);  p = p->tail;
    assert(p && p->head.data.i == 18); p = p->tail;
    assert(p && p->head.data.i == 27);
    assert(p->tail == NULL);
    joy_destroy(vm);

    /* empty lists → empty list */
    vm = new_vm();
    run_ok(vm, "[] [] [+] map2");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list == NULL);
    joy_destroy(vm);

    /* works on strings too */
    vm = new_vm();
    run_ok(vm, "[\"a\" \"b\"] [\"c\" \"d\"] [concatenate] map2");
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    p = v.data.list;
    assert(p && p->head.type == JOY_STRING && strcmp(p->head.data.s, "ac") == 0);
    p = p->tail;
    assert(p && p->head.type == JOY_STRING && strcmp(p->head.data.s, "bd") == 0);
    assert(p->tail == NULL);
    joy_destroy(vm);

    /* mismatched lengths → error */
    vm = new_vm();
    assert(joy_execute_string(vm, "[1 2] [1] [+] map2") == JOY_ERR_ARG);
    joy_destroy(vm);
    vm = new_vm();
    assert(joy_execute_string(vm, "[1] [1 2] [+] map2") == JOY_ERR_ARG);
    joy_destroy(vm);
}

static void test_stack_primitive(void) {
    joy_vm_t *vm;
    joy_value_t v;
    joy_list_t *p;

    /* 1 2 3 stack → [1 2 3], bottom first */
    vm = new_vm();
    run_ok(vm, "1 2 3 stack");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    p = v.data.list;
    assert(p && p->head.data.i == 1); p = p->tail;
    assert(p && p->head.data.i == 2); p = p->tail;
    assert(p && p->head.data.i == 3);
    assert(p->tail == NULL);
    joy_destroy(vm);

    /* empty stack → [] */
    vm = new_vm();
    run_ok(vm, "stack");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST && v.data.list == NULL);
    joy_destroy(vm);

    /* stack length == original depth */
    assert(run_int("1 2 3 4 stack length") == 4);

    /* stack i is the identity for self-quoting data */
    vm = new_vm();
    run_ok(vm, "1 2 3 stack i");
    assert(joy_stack_depth(vm) == 3);
    assert(peek_int(vm, 0) == 3);
    assert(peek_int(vm, 1) == 2);
    assert(peek_int(vm, 2) == 1);
    joy_destroy(vm);

    /* infra isolation: captures only the temporary frame */
    vm = new_vm();
    run_ok(vm, "[1 2 3] [stack length] infra");
    assert(joy_stack_depth(vm) == 1);
    assert(joy_stack_peek(vm, 0, &v) == JOY_OK);
    assert(v.type == JOY_LIST);
    assert(v.data.list && v.data.list->head.data.i == 3);
    assert(v.data.list->tail == NULL);
    joy_destroy(vm);
}

int main(void) {
    mm = jipc_mm_create_default();
    assert(mm != NULL);

    printf("=== Joy Language Test Suite ===\n");
    RUN_TEST(test_gc);
    RUN_TEST(test_arithmetic);
    RUN_TEST(test_stack_ops);
    RUN_TEST(test_comparison);
    RUN_TEST(test_logic);
    RUN_TEST(test_quotations);
    RUN_TEST(test_dip);
    RUN_TEST(test_times);
    RUN_TEST(test_ifte);
    RUN_TEST(test_list_ops);
    RUN_TEST(test_map);
    RUN_TEST(test_define);
    RUN_TEST(test_errors);

    RUN_TEST(test_fold);
    RUN_TEST(test_filter);
    RUN_TEST(test_linrec);
    RUN_TEST(test_binrec);

    RUN_TEST(test_io);

    RUN_TEST(test_list_extras);
    RUN_TEST(test_type_conversion);

    RUN_TEST(test_string_primitives);
    RUN_TEST(test_split);
    RUN_TEST(test_splitat);
    RUN_TEST(test_cons_duality);

    RUN_TEST(test_fold_string);
    RUN_TEST(test_infra);
    RUN_TEST(test_set_at);
    RUN_TEST(test_switchij);
    RUN_TEST(test_stack_shuffles);
    RUN_TEST(test_map2);
    RUN_TEST(test_stack_primitive);
      
    printf("===============================\nAll tests passed!\n");

    jipc_mm_destroy(mm);
    return 0;
}
