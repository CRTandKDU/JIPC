#include "jipc_internal.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* ==========================================
 * Mock Memory Manager (for tracking allocs)
 * ========================================== */
typedef struct {
    size_t alloc_count;
    size_t free_count;
    size_t collect_count;
    size_t total_bytes_allocated;
} mock_mm_state_t;

static void* mock_alloc(jipc_mm_t* mm, size_t size) {
    mock_mm_state_t* state = (mock_mm_state_t*)mm->state;
    state->alloc_count++;
    state->total_bytes_allocated += size;
    return malloc(size);
}

static void mock_free(jipc_mm_t* mm, void* ptr) {
    mock_mm_state_t* state = (mock_mm_state_t*)mm->state;
    state->free_count++;
    free(ptr);
}

static void mock_collect(jipc_mm_t* mm) {
    mock_mm_state_t* state = (mock_mm_state_t*)mm->state;
    state->collect_count++;
}

static void mock_destroy(jipc_mm_t* mm) {
    if (mm->state) free(mm->state);
}

static const jipc_mm_vtable_t mock_mm_vtable = {
    .alloc   = mock_alloc,
    .free    = mock_free,
    .collect = mock_collect,
    .destroy = mock_destroy
};

static jipc_mm_t* create_mock_mm(void) {
    jipc_mm_t* mm = (jipc_mm_t*)malloc(sizeof(jipc_mm_t));
    if (!mm) return NULL;
    mm->vtable = &mock_mm_vtable;
    mock_mm_state_t* state = (mock_mm_state_t*)calloc(1, sizeof(mock_mm_state_t));
    if (!state) {
        free(mm);
        return NULL;
    }
    mm->state = state;
    return mm;
}

/* ==========================================
 * Native Functions (for FFI testing)
 * ========================================== */
static int64_t native_multiply(jipc_vm_t* vm, int argc, int64_t* argv) {
    (void)vm;
    if (argc != 2) return 0;
    return argv[0] * argv[1];
}

/* ==========================================
 * Phase 1 Tests
 * ========================================== */
static void test_arithmetic(jipc_vm_t* vm) {
    printf("Running test_arithmetic... ");

    /* PUSH 10, PUSH 20, ADD, HALT */
    int64_t bytecode[] = {
        JIPC_OP_PUSH, 10,
        JIPC_OP_PUSH, 20,
        JIPC_OP_ADD,
        JIPC_OP_HALT
    };

    int res = jipc_load(vm, bytecode, sizeof(bytecode) / sizeof(bytecode[0]));
    assert(res == 0);
    res = jipc_execute(vm);

    assert(res == 0);
    assert(vm->sp == 1);
    assert(vm->stack[0] == 30);
    printf("PASSED\n");
}

static void test_heap_and_mock_mm(jipc_vm_t* vm, jipc_mm_t* mm) {
    printf("Running test_heap_and_mock_mm... ");

    mock_mm_state_t* state = (mock_mm_state_t*)mm->state;
    size_t allocs_before = state->alloc_count;

    /* ALLOC 64, HALT */
    int64_t bytecode[] = {
        JIPC_OP_ALLOC, 64,
        JIPC_OP_HALT
    };

    int res = jipc_load(vm, bytecode, sizeof(bytecode) / sizeof(bytecode[0]));
    assert(res == 0);
    res = jipc_execute(vm);

    assert(res == 0);
    assert(vm->sp == 1);
    assert(vm->stack[0] != 0); /* Pointer should be non-null */
    assert(state->alloc_count == allocs_before + 1);
    assert(state->total_bytes_allocated >= 64);

    /* Clean up the allocation so we don't leak in the test */
    void* ptr = (void*)(uintptr_t)vm->stack[0];
    mm->vtable->free(mm, ptr);

    printf("PASSED\n");
}

static void test_mock_mm_tracking(jipc_vm_t* vm, jipc_mm_t* mm) {
    printf("Running test_mock_mm_tracking... ");

    mock_mm_state_t* state = (mock_mm_state_t*)mm->state;
    size_t collects_before = state->collect_count;

    /* GC, HALT */
    int64_t bytecode[] = {
        JIPC_OP_GC,
        JIPC_OP_HALT
    };

    int res = jipc_load(vm, bytecode, sizeof(bytecode) / sizeof(bytecode[0]));
    assert(res == 0);
    res = jipc_execute(vm);

    assert(res == 0);
    assert(state->collect_count == collects_before + 1);

    printf("PASSED\n");
}

/* ==========================================
 * Phase 2 Tests
 * ========================================== */
static void test_memory_and_control_flow(jipc_vm_t* vm) {
    printf("Running test_memory_and_control_flow... ");

    /*
     * Bytecode logic:
     *  0: ALLOC 8         -> pushes ptr
     *  2: DUP             -> [ptr, ptr]
     *  3: PUSH 99         -> [ptr, ptr, 99]
     *  5: STORE           -> [ptr], *ptr = 99
     *  6: LOAD            -> [99]
     *  7: JZ 13           -> if 99==0 jump to 13 (won't happen)
     *  9: PUSH 1          -> [1]
     * 10: JMP 15          -> jump to end
     * 12: PUSH 0          -> fail label (dead code here)
     * 14: HALT
     * 15: HALT            -> end label
     */
    int64_t bytecode[] = {
        JIPC_OP_ALLOC, 8,       /* 0, 1 */
        JIPC_OP_DUP,            /* 2 */
        JIPC_OP_PUSH, 99,       /* 3, 4 */
        JIPC_OP_STORE,          /* 5 */
        JIPC_OP_LOAD,           /* 6 */
        JIPC_OP_JZ, 12,         /* 7, 8  -> target 12 */
        JIPC_OP_PUSH, 1,        /* 9 */
        JIPC_OP_JMP, 14,        /* 10, 11 -> target 14 */
        JIPC_OP_PUSH, 0,        /* 12 (fail) */
        JIPC_OP_HALT,           /* 13 */
        JIPC_OP_HALT            /* 14 (end) */
    };

    int res = jipc_load(vm, bytecode, sizeof(bytecode) / sizeof(bytecode[0]));
    assert(res == 0);
    res = jipc_execute(vm);

    assert(res == 0);
    assert(vm->sp == 1);
    assert(vm->stack[0] == 1); /* Took the success branch */

    /* Clean up the allocation */
    /* Note: we lost the pointer in the test since LOAD replaced it.
     * In a real program the GC would handle this. For the test we
     * accept the small leak since we only care about control flow. */

    printf("PASSED\n");
}

static void test_jz_taken(jipc_vm_t* vm) {
    printf("Running test_jz_taken... ");

    /*
     * PUSH 0
     * JZ 5        -> should jump to index 5
     * PUSH 999    -> skipped
     * HALT        -> skipped
     * PUSH 42     -> index 5: lands here
     * HALT
     */
    int64_t bytecode[] = {
        JIPC_OP_PUSH, 0,    /* 0, 1 */
        JIPC_OP_JZ, 5,      /* 2, 3 */
        JIPC_OP_PUSH, 999,  /* 4 (skipped) */
        JIPC_OP_HALT,       /* 5 (target) */
        JIPC_OP_PUSH, 42,   /* 6 */
        JIPC_OP_HALT        /* 7 */
    };

    /* Wait - the JZ target is 5, which is the HALT at index 5.
     * Let me re-index carefully:
     *   0: PUSH
     *   1: 0
     *   2: JZ
     *   3: 5  (target)
     *   4: PUSH (skipped)
     *   5: 999 (skipped)
     *   6: HALT (this is index 6, not 5!)
     *
     * Let me rewrite with correct indexing.
     */
    int64_t bc[] = {
        JIPC_OP_PUSH, 0,    /* 0, 1 */
        JIPC_OP_JZ, 6,      /* 2, 3 -> jump to index 6 */
        JIPC_OP_PUSH, 999,  /* 4, 5 (skipped) */
        JIPC_OP_PUSH, 42,   /* 6, 7 (land here) */
        JIPC_OP_HALT        /* 8 */
    };

    int res = jipc_load(vm, bc, sizeof(bc) / sizeof(bc[0]));
    assert(res == 0);
    res = jipc_execute(vm);

    assert(res == 0);
    assert(vm->sp == 1);
    assert(vm->stack[0] == 42);
    printf("PASSED\n");
}

static void test_native_ffi(jipc_vm_t* vm) {
    printf("Running test_native_ffi... ");

    int mul_id = jipc_register_native(vm, native_multiply);
    assert(mul_id >= 0);

    /*
     * PUSH 6
     * PUSH 7
     * PUSH 2      (argc)
     * CALL_NATIVE mul_id
     * HALT
     */
    int64_t bytecode[] = {
        JIPC_OP_PUSH, 6,
        JIPC_OP_PUSH, 7,
        JIPC_OP_PUSH, 2,
        JIPC_OP_CALL_NATIVE, mul_id,
        JIPC_OP_HALT
    };

    int res = jipc_load(vm, bytecode, sizeof(bytecode) / sizeof(bytecode[0]));
    assert(res == 0);
    res = jipc_execute(vm);

    assert(res == 0);
    assert(vm->sp == 1);
    assert(vm->stack[0] == 42); /* 6 * 7 */
    printf("PASSED\n");
}

/* ==========================================
 * Main
 * ========================================== */
int main(void) {
    printf("=== JIPC VM Test Suite ===\n");

    jipc_mm_t* mm = create_mock_mm();
    assert(mm != NULL);

    jipc_config_t config = {
        .stack_size = 256,
        .memory_manager = mm
    };
    jipc_vm_t* vm = jipc_create(&config);
    assert(vm != NULL);

    /* Phase 1 */
    test_arithmetic(vm);
    test_heap_and_mock_mm(vm, mm);
    test_mock_mm_tracking(vm, mm);

    /* Phase 2 */
    test_memory_and_control_flow(vm);
    test_jz_taken(vm);
    test_native_ffi(vm);

    printf("==========================\n");
    printf("All tests passed!\n");

    jipc_destroy(vm);
    jipc_mm_destroy(mm);
    return 0;
}
