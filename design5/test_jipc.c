/*
 * JIPC unit tests.
 * Includes the INTERNAL header on purpose: white-box assertions on sp/pc.
 * Each test builds its own MM + VM, so tests are order-independent.
 */
#include "jipc_internal.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ==========================================================
 * Mock memory manager (instrumented)
 * ========================================================== */

typedef struct {
    size_t alloc_count;
    size_t free_count;
    size_t collect_count;
    size_t live_blocks;
    size_t total_bytes;
    size_t last_size;
    void  *last_ptr;
    int    fail_next_alloc;
} mock_mm_state_t;

static void *mock_alloc(jipc_mm_t *mm, size_t size)
{
    mock_mm_state_t *s = (mock_mm_state_t *)mm->state;
    if (s->fail_next_alloc) {
        s->fail_next_alloc = 0;
        return NULL;                      /* simulate OOM */
    }
    void *p = calloc(1, size);
    if (!p) return NULL;
    s->alloc_count++;
    s->live_blocks++;
    s->total_bytes += size;
    s->last_size    = size;
    s->last_ptr     = p;
    return p;
}

static void mock_free(jipc_mm_t *mm, void *ptr)
{
    mock_mm_state_t *s = (mock_mm_state_t *)mm->state;
    if (!ptr) return;
    s->free_count++;
    if (s->live_blocks) s->live_blocks--;
    free(ptr);
}

static void mock_collect(jipc_mm_t *mm)
{
    mock_mm_state_t *s = (mock_mm_state_t *)mm->state;
    s->collect_count++;
}

static void mock_destroy(jipc_mm_t *mm)
{
    free(mm->state);
    mm->state = NULL;
}

static const jipc_mm_vtable_t mock_mm_vtable = {
    mock_alloc,
    mock_free,
    mock_collect,
    mock_destroy,
    NULL   /* scan_roots */
};


static jipc_mm_t *mock_mm_create(void)
{
    jipc_mm_t *mm = (jipc_mm_t *)malloc(sizeof(jipc_mm_t));
    assert(mm != NULL);
    mock_mm_state_t *s = (mock_mm_state_t *)calloc(1, sizeof(mock_mm_state_t));
    assert(s != NULL);
    mm->vtable = &mock_mm_vtable;
    mm->state  = s;
    return mm;
}

static mock_mm_state_t *mock_state(jipc_mm_t *mm)
{
    return (mock_mm_state_t *)mm->state;
}

/* ==========================================================
 * Helpers
 * ========================================================== */

static jipc_vm_t *new_vm(jipc_mm_t *mm, size_t stack_size)
{
    jipc_config_t cfg;
    cfg.stack_size     = stack_size;
    cfg.memory_manager = mm;
    jipc_vm_t *vm = jipc_create(&cfg);
    assert(vm != NULL);
    return vm;
}

static int run_code(jipc_vm_t *vm, const int64_t *code, size_t n)
{
    int rc = jipc_load(vm, code, n);
    assert(rc == JIPC_OK);
    return jipc_execute(vm);
}

#define RUN(vm, bc) run_code((vm), (bc), sizeof(bc) / sizeof((bc)[0]))

#define RUN_TEST(fn)                       \
    do {                                   \
        printf("Running %s... ", #fn);     \
        fflush(stdout);                    \
        fn();                              \
        printf("PASSED\n");                \
    } while (0)

/* ==========================================================
 * Native functions used by the FFI tests
 * ========================================================== */

static int64_t native_mul(jipc_vm_t *vm, int argc, int64_t *argv)
{
    (void)vm;
    if (argc != 2) return -1;
    return argv[0] * argv[1];
}

static int64_t native_sum(jipc_vm_t *vm, int argc, int64_t *argv)
{
    (void)vm;
    int64_t acc = 0;
    for (int i = 0; i < argc; i++) acc += argv[i];
    return acc;
}

/* Proves a native can use the PUBLIC API on the opaque handle. */
static int64_t native_depth(jipc_vm_t *vm, int argc, int64_t *argv)
{
    (void)argc;
    (void)argv;
    return (int64_t)jipc_stack_depth(vm);
}

/* ==========================================================
 * Tests: arithmetic & stack
 * ========================================================== */

static void test_arithmetic(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 256);

    const int64_t bc[] = {
        JIPC_OP_PUSH, 10,
        JIPC_OP_PUSH, 20,
        JIPC_OP_ADD,
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc) == JIPC_OK);
    assert(vm->sp == 1);
    assert(vm->stack[0] == 30);
    assert(vm->running == 0);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_public_stack_api(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 16);

    const int64_t bc[] = {
        JIPC_OP_PUSH, 11,
        JIPC_OP_PUSH, 22,
        JIPC_OP_PUSH, 33,
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc) == JIPC_OK);
    assert(jipc_stack_depth(vm) == 3);

    int64_t v = 0;
    assert(jipc_stack_peek(vm, 0, &v) == JIPC_OK && v == 33);
    assert(jipc_stack_peek(vm, 2, &v) == JIPC_OK && v == 11);
    assert(jipc_stack_peek(vm, 3, &v) == JIPC_ERR_STACK_UNDERFLOW);
    assert(jipc_last_error(vm) == JIPC_OK);
    assert(strcmp(jipc_error_string(vm), "no error") == 0);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_swap_drop(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 16);

    const int64_t bc[] = {
        JIPC_OP_PUSH, 1,
        JIPC_OP_PUSH, 2,
        JIPC_OP_SWAP,        /* 2 1 */
        JIPC_OP_PUSH, 99,
        JIPC_OP_DROP,        /* 2 1 */
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc) == JIPC_OK);
    assert(vm->sp == 2);
    assert(vm->stack[0] == 2);
    assert(vm->stack[1] == 1);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_stack_overflow(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 2);      /* only two slots */

    const int64_t bc[] = {
        JIPC_OP_PUSH, 1,
        JIPC_OP_PUSH, 2,
        JIPC_OP_PUSH, 3,                /* overflow */
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc) == JIPC_ERR_STACK_OVERFLOW);
    assert(vm->sp == 2);
    assert(vm->running == 0);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_stack_underflow(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 8);

    const int64_t add_empty[] = { JIPC_OP_ADD, JIPC_OP_HALT };
    assert(RUN(vm, add_empty) == JIPC_ERR_STACK_UNDERFLOW);

    const int64_t dup_empty[] = { JIPC_OP_DUP, JIPC_OP_HALT };
    assert(RUN(vm, dup_empty) == JIPC_ERR_STACK_UNDERFLOW);

    const int64_t swap_one[] = { JIPC_OP_PUSH, 1, JIPC_OP_SWAP, JIPC_OP_HALT };
    assert(RUN(vm, swap_one) == JIPC_ERR_STACK_UNDERFLOW);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

/* ==========================================================
 * Tests: malformed programs
 * ========================================================== */

static void test_truncated_program(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 8);

    const int64_t bc[] = { JIPC_OP_PUSH };   /* missing immediate */
    assert(RUN(vm, bc) == JIPC_ERR_TRUNCATED);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_unknown_opcode(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 8);

    const int64_t bc[] = { 9999, JIPC_OP_HALT };
    assert(RUN(vm, bc) == JIPC_ERR_BAD_OPCODE);
    assert(vm->error_pc == 0);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_bad_jump_target(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 8);

    const int64_t too_big[] = { JIPC_OP_JMP, 500, JIPC_OP_HALT };
    assert(RUN(vm, too_big) == JIPC_ERR_PC);

    const int64_t negative[] = { JIPC_OP_JMP, -1, JIPC_OP_HALT };
    assert(RUN(vm, negative) == JIPC_ERR_PC);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_null_pointer_access(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 8);

    const int64_t load_null[] = { JIPC_OP_PUSH, 0, JIPC_OP_LOAD, JIPC_OP_HALT };
    assert(RUN(vm, load_null) == JIPC_ERR_NULL_PTR);

    const int64_t free_null[] = { JIPC_OP_PUSH, 0, JIPC_OP_FREE, JIPC_OP_HALT };
    assert(RUN(vm, free_null) == JIPC_ERR_NULL_PTR);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

/* ==========================================================
 * Tests: pluggable memory manager
 * ========================================================== */

static void test_heap_alloc_free(void)
{
    jipc_mm_t *mm = mock_mm_create();
    jipc_vm_t *vm = new_vm(mm, 32);
    mock_mm_state_t *s = mock_state(mm);

    const int64_t bc[] = {
        JIPC_OP_ALLOC, 64,
        JIPC_OP_FREE,
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc) == JIPC_OK);
    assert(vm->sp == 0);
    assert(s->alloc_count == 1);
    assert(s->free_count == 1);
    assert(s->live_blocks == 0);
    assert(s->last_size == 64);
    assert(s->total_bytes == 64);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_alloc_rounding(void)
{
    jipc_mm_t *mm = mock_mm_create();
    jipc_vm_t *vm = new_vm(mm, 32);
    mock_mm_state_t *s = mock_state(mm);

    const int64_t bc[] = {
        JIPC_OP_ALLOC, 1,          /* must be rounded to a full cell */
        JIPC_OP_DUP,
        JIPC_OP_PUSH, 1234,
        JIPC_OP_STORE,
        JIPC_OP_LOAD,
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc) == JIPC_OK);
    assert(s->last_size == sizeof(int64_t));
    assert(vm->sp == 1);
    assert(vm->stack[0] == 1234);

    mock_free(mm, s->last_ptr);    /* test owns the block */
    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_alloc_failure(void)
{
    jipc_mm_t *mm = mock_mm_create();
    jipc_vm_t *vm = new_vm(mm, 32);
    mock_mm_state_t *s = mock_state(mm);

    s->fail_next_alloc = 1;
    const int64_t bc[] = { JIPC_OP_ALLOC, 8, JIPC_OP_HALT };
    assert(RUN(vm, bc) == JIPC_ERR_NOMEM);
    assert(s->alloc_count == 0);
    assert(vm->sp == 0);

    /* VM recovers on the next load. */
    const int64_t ok[] = { JIPC_OP_PUSH, 7, JIPC_OP_HALT };
    assert(RUN(vm, ok) == JIPC_OK);
    assert(vm->stack[0] == 7);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_gc_hook(void)
{
    jipc_mm_t *mm = mock_mm_create();
    jipc_vm_t *vm = new_vm(mm, 32);
    mock_mm_state_t *s = mock_state(mm);

    const int64_t bc[] = { JIPC_OP_GC, JIPC_OP_GC, JIPC_OP_HALT };
    assert(RUN(vm, bc) == JIPC_OK);
    assert(s->collect_count == 2);

    jipc_gc_collect(vm);           /* host-triggered collection */
    assert(s->collect_count == 3);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

/* ==========================================================
 * Tests: memory access & control flow
 * ========================================================== */

static void test_memory_and_control_flow(void)
{
    jipc_mm_t *mm = mock_mm_create();
    jipc_vm_t *vm = new_vm(mm, 32);
    mock_mm_state_t *s = mock_state(mm);

    /*  0 ALLOC 8      [p]
     *  2 DUP          [p p]
     *  3 PUSH value   [p p v]
     *  5 STORE        [p]        *p = v
     *  6 DUP          [p p]
     *  7 LOAD         [p v]
     *  8 JZ 14        [p]        if v == 0 goto 14
     * 10 PUSH 1       [p 1]
     * 12 JMP 16
     * 14 PUSH 0       [p 0]
     * 16 SWAP         [val p]
     * 17 FREE         [val]
     * 18 HALT
     */
    int64_t bc[] = {
        JIPC_OP_ALLOC, 8,
        JIPC_OP_DUP,
        JIPC_OP_PUSH, 99,
        JIPC_OP_STORE,
        JIPC_OP_DUP,
        JIPC_OP_LOAD,
        JIPC_OP_JZ, 14,
        JIPC_OP_PUSH, 1,
        JIPC_OP_JMP, 16,
        JIPC_OP_PUSH, 0,
        JIPC_OP_SWAP,
        JIPC_OP_FREE,
        JIPC_OP_HALT
    };

    /* Branch not taken: 99 != 0 */
    assert(RUN(vm, bc) == JIPC_OK);
    assert(vm->sp == 1);
    assert(vm->stack[0] == 1);

    /* Branch taken: store 0 instead */
    bc[4] = 0;
    assert(RUN(vm, bc) == JIPC_OK);
    assert(vm->sp == 1);
    assert(vm->stack[0] == 0);

    assert(s->alloc_count == 2);
    assert(s->free_count == 2);
    assert(s->live_blocks == 0);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_loop(void)
{
    jipc_mm_t *mm = mock_mm_create();
    jipc_vm_t *vm = new_vm(mm, 64);
    mock_mm_state_t *s = mock_state(mm);

    /* Two cells in one 16-byte block: [0] = counter, [8] = accumulator.
     * Sum 10 five times => 50.
     *
     *  0 ALLOC 16          [p]
     *  2 DUP  3 PUSH 5  5 STORE      counter = 5
     *  6 DUP  7 PUSH 8  9 ADD 10 PUSH 0 12 STORE   acc = 0
     * loop (13):
     * 13 DUP 14 LOAD 15 JZ 36        if counter == 0 goto end
     * 17 DUP 18 DUP 19 LOAD 20 PUSH -1 22 ADD 23 STORE   counter--
     * 24 DUP 25 PUSH 8 27 ADD        [p p+8]
     * 28 DUP 29 LOAD 30 PUSH 10 32 ADD 33 STORE   acc += 10
     * 34 JMP 13
     * end (36):
     * 36 DUP 37 PUSH 8 39 ADD 40 LOAD  [p acc]
     * 41 SWAP 42 FREE                  [acc]
     * 43 HALT
     */
    const int64_t bc[] = {
        JIPC_OP_ALLOC, 16,           // 0, 1
        JIPC_OP_DUP,                 // 2
        JIPC_OP_PUSH, 5,             // 3, 4
        JIPC_OP_STORE,               // 5
        JIPC_OP_DUP,                 // 6
        JIPC_OP_PUSH, 8,             // 7, 8
        JIPC_OP_ADD,                 // 9
        JIPC_OP_PUSH, 0,             // 10, 11
        JIPC_OP_STORE,               // 12
        /* 13: loop */
        JIPC_OP_DUP,                 // 13
        JIPC_OP_LOAD,                // 14
        JIPC_OP_JZ, 36,              // 15, 16
        JIPC_OP_DUP,                 // 17
        JIPC_OP_DUP,                 // 18
        JIPC_OP_LOAD,                // 19
        JIPC_OP_PUSH, -1,            // 20, 21
        JIPC_OP_ADD,                 // 22
        JIPC_OP_STORE,               // 23
        JIPC_OP_DUP,                 // 24
        JIPC_OP_PUSH, 8,             // 25, 26
        JIPC_OP_ADD,                 // 27
        JIPC_OP_DUP,                 // 28
        JIPC_OP_LOAD,                // 29
        JIPC_OP_PUSH, 10,            // 30, 31
        JIPC_OP_ADD,                 // 32
        JIPC_OP_STORE,               // 33
        JIPC_OP_JMP, 13,             // 34, 35
        /* 36: end */
        JIPC_OP_DUP,                 // 36
        JIPC_OP_PUSH, 8,             // 37, 38
        JIPC_OP_ADD,                 // 39
        JIPC_OP_LOAD,                // 40
        JIPC_OP_SWAP,                // 41
        JIPC_OP_FREE,                // 42
        JIPC_OP_HALT                 // 43
    };

    assert(RUN(vm, bc) == JIPC_OK);
    assert(vm->sp == 1);
    assert(vm->stack[0] == 50);
    assert(s->alloc_count == 1);
    assert(s->free_count == 1);
    assert(s->live_blocks == 0);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}



/* ==========================================================
 * Tests: native FFI
 * ========================================================== */

static void test_native_ffi(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 64);

    int mul   = jipc_register_native(vm, native_mul);
    int sum   = jipc_register_native(vm, native_sum);
    int depth = jipc_register_native(vm, native_depth);
    assert(mul == 0 && sum == 1 && depth == 2);
    assert(vm->native_func_count == 3);

    const int64_t bc_mul[] = {
        JIPC_OP_PUSH, 6,
        JIPC_OP_PUSH, 7,
        JIPC_OP_PUSH, 2,             /* argc */
        JIPC_OP_CALL_NATIVE, 0,
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc_mul) == JIPC_OK);
    assert(vm->sp == 1 && vm->stack[0] == 42);

    const int64_t bc_sum[] = {
        JIPC_OP_PUSH, 1,
        JIPC_OP_PUSH, 2,
        JIPC_OP_PUSH, 3,
        JIPC_OP_PUSH, 4,
        JIPC_OP_PUSH, 4,
        JIPC_OP_CALL_NATIVE, 1,
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc_sum) == JIPC_OK);
    assert(vm->sp == 1 && vm->stack[0] == 10);

    /* Zero-argument call. */
    const int64_t bc_zero[] = {
        JIPC_OP_PUSH, 0,
        JIPC_OP_CALL_NATIVE, 1,
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc_zero) == JIPC_OK);
    assert(vm->sp == 1 && vm->stack[0] == 0);

    /* Native reads the VM through the public API: argc is already popped,
     * so the two remaining arguments are visible => depth == 2. */
    const int64_t bc_depth[] = {
        JIPC_OP_PUSH, 111,
        JIPC_OP_PUSH, 222,
        JIPC_OP_PUSH, 2,
        JIPC_OP_CALL_NATIVE, 2,
        JIPC_OP_HALT
    };
    assert(RUN(vm, bc_depth) == JIPC_OK);
    assert(vm->sp == 1 && vm->stack[0] == 2);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_native_errors(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 16);

    assert(jipc_register_native(vm, NULL) == -1);
    assert(jipc_register_native(vm, native_mul) == 0);

    const int64_t bad_id[] = {
        JIPC_OP_PUSH, 0, JIPC_OP_CALL_NATIVE, 42, JIPC_OP_HALT
    };
    assert(RUN(vm, bad_id) == JIPC_ERR_NATIVE);

    const int64_t neg_argc[] = {
        JIPC_OP_PUSH, -1, JIPC_OP_CALL_NATIVE, 0, JIPC_OP_HALT
    };
    assert(RUN(vm, neg_argc) == JIPC_ERR_NATIVE);

    const int64_t few_args[] = {
        JIPC_OP_PUSH, 5, JIPC_OP_CALL_NATIVE, 0, JIPC_OP_HALT
    };
    assert(RUN(vm, few_args) == JIPC_ERR_STACK_UNDERFLOW);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

static void test_native_registry_full(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    jipc_vm_t *vm = new_vm(mm, 8);

    for (int i = 0; i < JIPC_MAX_NATIVE_FUNCS; i++)
        assert(jipc_register_native(vm, native_mul) == i);
    assert(jipc_register_native(vm, native_mul) == -1);
    assert(vm->native_func_count == JIPC_MAX_NATIVE_FUNCS);

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
}

/* ==========================================================
 * Tests: API contract / lifecycle
 * ========================================================== */

static void test_lifecycle_contract(void)
{
    jipc_mm_t *mm = jipc_mm_create_default();
    assert(mm != NULL);

    assert(jipc_create(NULL) == NULL);

    jipc_config_t bad;
    bad.stack_size     = 8;
    bad.memory_manager = NULL;
    assert(jipc_create(&bad) == NULL);

    jipc_vm_t *vm = new_vm(mm, 8);

    /* Executing without a program is a state error, not a crash. */
    assert(jipc_execute(vm) == JIPC_ERR_STATE);
    assert(jipc_load(vm, NULL, 0) == JIPC_ERR_ARG);

    /* jipc_load resets the stack between runs. */
    const int64_t bc[] = { JIPC_OP_PUSH, 5, JIPC_OP_HALT };
    assert(RUN(vm, bc) == JIPC_OK);
    assert(RUN(vm, bc) == JIPC_OK);
    assert(vm->sp == 1);

    /* Re-running a halted VM without reload is rejected. */
    assert(jipc_execute(vm) == JIPC_ERR_STATE);

    /* NULL-safe teardown. */
    jipc_destroy(NULL);
    jipc_destroy(vm);
    jipc_mm_destroy(mm);
    jipc_mm_destroy(NULL);
}

/* ==========================================================
 * Runner
 * ========================================================== */

int main(void)
{
    printf("=== JIPC VM Test Suite (Phase 2) ===\n");

    RUN_TEST(test_arithmetic);
    RUN_TEST(test_public_stack_api);
    RUN_TEST(test_swap_drop);
    RUN_TEST(test_stack_overflow);
    RUN_TEST(test_stack_underflow);
    RUN_TEST(test_truncated_program);
    RUN_TEST(test_unknown_opcode);
    RUN_TEST(test_bad_jump_target);
    RUN_TEST(test_null_pointer_access);
    RUN_TEST(test_heap_alloc_free);
    RUN_TEST(test_alloc_rounding);
    RUN_TEST(test_alloc_failure);
    RUN_TEST(test_gc_hook);
    RUN_TEST(test_memory_and_control_flow);
    RUN_TEST(test_loop);
    RUN_TEST(test_native_ffi);
    RUN_TEST(test_native_errors);
    RUN_TEST(test_native_registry_full);
    RUN_TEST(test_lifecycle_contract);

    printf("====================================\nAll tests passed!\n");
    return 0;
}
