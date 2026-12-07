#include "jipc_internal.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* ==========================================================
 * Internal helpers
 * ========================================================== */

#define JIPC_TRY(expr)                       \
    do {                                     \
        int rc_ = (expr);                    \
        if (rc_ != JIPC_OK) return rc_;      \
    } while (0)

static int vm_fail(jipc_vm_t *vm, jipc_status_t code, const char *msg)
{
    vm->last_error = code;
    vm->error_msg  = msg;
    vm->running    = 0;
    return (int)code;
}

static int vm_push(jipc_vm_t *vm, int64_t v)
{
    if (vm->sp >= vm->stack_size)
        return vm_fail(vm, JIPC_ERR_STACK_OVERFLOW, "stack overflow");
    vm->stack[vm->sp++] = v;
    return JIPC_OK;
}

static int vm_pop(jipc_vm_t *vm, int64_t *out)
{
    if (vm->sp == 0)
        return vm_fail(vm, JIPC_ERR_STACK_UNDERFLOW, "stack underflow");
    *out = vm->stack[--vm->sp];
    return JIPC_OK;
}

static int vm_fetch(jipc_vm_t *vm, int64_t *out)
{
    if (vm->pc >= vm->code_length)
        return vm_fail(vm, JIPC_ERR_TRUNCATED, "truncated instruction");
    *out = vm->code[vm->pc++];
    return JIPC_OK;
}

static void *vm_to_ptr(int64_t v)   { return (void *)(uintptr_t)v; }
static int64_t vm_from_ptr(void *p) { return (int64_t)(uintptr_t)p; }

static int vm_jump(jipc_vm_t *vm, int64_t target)
{
    if (target < 0 || (uint64_t)target > (uint64_t)vm->code_length)
        return vm_fail(vm, JIPC_ERR_PC, "jump target out of range");
    vm->pc = (size_t)target;
    return JIPC_OK;
}

/* ==========================================================
 * Default memory manager: calloc/free, no collection
 * ========================================================== */

static void *default_alloc(jipc_mm_t *mm, size_t size)
{
    (void)mm;
    return calloc(1, size);   /* zeroed => deterministic LOAD before STORE */
}

static void default_free(jipc_mm_t *mm, void *ptr)
{
    (void)mm;
    free(ptr);
}

static void default_collect(jipc_mm_t *mm) { (void)mm; }
static void default_destroy(jipc_mm_t *mm) { (void)mm; }

static const jipc_mm_vtable_t default_mm_vtable = {
    default_alloc,
    default_free,
    default_collect,
    default_destroy,
    NULL   /* scan_roots — not needed by the naive allocator */
};

jipc_mm_t *jipc_mm_create_default(void)
{
    jipc_mm_t *mm = (jipc_mm_t *)malloc(sizeof(jipc_mm_t));
    if (!mm) return NULL;
    mm->vtable = &default_mm_vtable;
    mm->state  = NULL;
    return mm;
}

void jipc_mm_destroy(jipc_mm_t *mm)
{
    if (!mm) return;
    if (mm->vtable && mm->vtable->destroy)
        mm->vtable->destroy(mm);
    free(mm);
}

/* ==========================================================
 * Native registry
 * ========================================================== */

int jipc_register_native(jipc_vm_t *vm, jipc_native_func_t func)
{
    if (!vm || !func) return -1;
    if (vm->native_func_count >= JIPC_MAX_NATIVE_FUNCS) return -1;
    vm->native_funcs[vm->native_func_count] = func;
    return (int)vm->native_func_count++;
}

/* ==========================================================
 * Lifecycle
 * ========================================================== */

jipc_vm_t *jipc_create(const jipc_config_t *config)
{
    if (!config || !config->memory_manager) return NULL;
    if (!config->memory_manager->vtable) return NULL;
    if (!config->memory_manager->vtable->alloc) return NULL;

    jipc_vm_t *vm = (jipc_vm_t *)calloc(1, sizeof(jipc_vm_t));
    if (!vm) return NULL;

    vm->mm         = config->memory_manager;
    vm->stack_size = config->stack_size ? config->stack_size : 1024;

    if (vm->stack_size > SIZE_MAX / sizeof(int64_t)) {
        free(vm);
        return NULL;
    }

    vm->stack = (int64_t *)malloc(sizeof(int64_t) * vm->stack_size);
    if (!vm->stack) {
        free(vm);
        return NULL;
    }

    vm->sp               = 0;
    vm->pc               = 0;
    vm->code             = NULL;
    vm->code_length      = 0;
    vm->running          = 0;
    vm->executing        = 0;
    vm->native_func_count = 0;
    vm->last_error       = JIPC_OK;
    vm->error_msg        = NULL;
    vm->error_pc         = 0;
    return vm;
}


void jipc_destroy(jipc_vm_t *vm)
{
    if (!vm) return;
    free(vm->stack);
    free(vm);
    /* The embedder owns the memory manager; we never destroy it. */
}

int jipc_load(jipc_vm_t *vm, const int64_t *bytecode, size_t length)
{
    if (!vm || !bytecode || length == 0) return JIPC_ERR_ARG;
    if (vm->executing)
        return vm_fail(vm, JIPC_ERR_STATE, "jipc_load during execution");

    vm->code        = bytecode;
    vm->code_length = length;
    vm->pc          = 0;
    vm->sp          = 0;
    vm->running     = 1;
    vm->last_error  = JIPC_OK;
    vm->error_msg   = NULL;
    vm->error_pc    = 0;
    return JIPC_OK;
}

void jipc_gc_collect(jipc_vm_t *vm)
{
    if (vm && vm->mm && vm->mm->vtable && vm->mm->vtable->collect)
        vm->mm->vtable->collect(vm->mm);
}

/* ==========================================================
 * Diagnostics & stack access
 * ========================================================== */

int jipc_last_error(const jipc_vm_t *vm)
{
    return vm ? (int)vm->last_error : (int)JIPC_ERR_ARG;
}

const char *jipc_error_string(const jipc_vm_t *vm)
{
    if (!vm) return "invalid VM handle";
    return vm->error_msg ? vm->error_msg : "no error";
}

size_t jipc_stack_depth(const jipc_vm_t *vm)
{
    return vm ? vm->sp : 0;
}

int jipc_stack_peek(const jipc_vm_t *vm, size_t depth_from_top, int64_t *out)
{
    if (!vm || !out) return JIPC_ERR_ARG;
    if (depth_from_top >= vm->sp) return JIPC_ERR_STACK_UNDERFLOW;
    *out = vm->stack[vm->sp - 1 - depth_from_top];
    return JIPC_OK;
}

/* ==========================================================
 * Interpreter core
 * ========================================================== */

static int vm_run(jipc_vm_t *vm)
{
    while (vm->running) {
        if (vm->pc >= vm->code_length) {  /* implicit halt at end of code */
            vm->running = 0;
            break;
        }

        size_t  op_pc = vm->pc;
        int64_t op    = vm->code[vm->pc++];
        vm->error_pc  = op_pc;

        switch (op) {

        case JIPC_OP_HALT:
            vm->running = 0;
            break;

        case JIPC_OP_PUSH: {
            int64_t imm;
            JIPC_TRY(vm_fetch(vm, &imm));
            JIPC_TRY(vm_push(vm, imm));
            break;
        }

        case JIPC_OP_ADD: {
            int64_t a, b;
            JIPC_TRY(vm_pop(vm, &b));
            JIPC_TRY(vm_pop(vm, &a));
            /* Unsigned wrap-around: defined behaviour, no signed overflow UB. */
            JIPC_TRY(vm_push(vm, (int64_t)((uint64_t)a + (uint64_t)b)));
            break;
        }

        case JIPC_OP_ALLOC: {
            int64_t raw;
            JIPC_TRY(vm_fetch(vm, &raw));
            if (raw < 0)
                return vm_fail(vm, JIPC_ERR_ARG, "ALLOC with negative size");

            size_t size  = (size_t)raw;
            size_t grain = sizeof(int64_t);
            if (size > SIZE_MAX - (grain - 1))
                return vm_fail(vm, JIPC_ERR_NOMEM, "ALLOC size overflow");
            /* Round up so that any allocated cell can hold an int64_t. */
            size = ((size + grain - 1) / grain) * grain;
            if (size == 0) size = grain;

            /* Reserve stack space first: never leak a block on overflow. */
            if (vm->sp >= vm->stack_size)
                return vm_fail(vm, JIPC_ERR_STACK_OVERFLOW, "stack overflow");

            void *p = vm->mm->vtable->alloc(vm->mm, size);
            if (!p)
                return vm_fail(vm, JIPC_ERR_NOMEM, "memory manager returned NULL");

            JIPC_TRY(vm_push(vm, vm_from_ptr(p)));
            break;
        }

        case JIPC_OP_FREE: {
            int64_t raw;
            JIPC_TRY(vm_pop(vm, &raw));
            if (raw == 0)
                return vm_fail(vm, JIPC_ERR_NULL_PTR, "FREE through NULL");
            if (vm->mm->vtable->free)
                vm->mm->vtable->free(vm->mm, vm_to_ptr(raw));
            break;
        }

        case JIPC_OP_GC:
            jipc_gc_collect(vm);
            break;

        case JIPC_OP_DUP: {
            if (vm->sp == 0)
                return vm_fail(vm, JIPC_ERR_STACK_UNDERFLOW, "DUP on empty stack");
            JIPC_TRY(vm_push(vm, vm->stack[vm->sp - 1]));
            break;
        }

        case JIPC_OP_SWAP: {
            if (vm->sp < 2)
                return vm_fail(vm, JIPC_ERR_STACK_UNDERFLOW, "SWAP needs 2 values");
            int64_t tmp          = vm->stack[vm->sp - 1];
            vm->stack[vm->sp - 1] = vm->stack[vm->sp - 2];
            vm->stack[vm->sp - 2] = tmp;
            break;
        }

        case JIPC_OP_DROP: {
            int64_t discarded;
            JIPC_TRY(vm_pop(vm, &discarded));
            (void)discarded;
            break;
        }

        case JIPC_OP_LOAD: {
            int64_t raw;
            JIPC_TRY(vm_pop(vm, &raw));
            if (raw == 0)
                return vm_fail(vm, JIPC_ERR_NULL_PTR, "LOAD through NULL");
            /* memcpy: no alignment or strict-aliasing UB at -O2. */
            int64_t value;
            memcpy(&value, vm_to_ptr(raw), sizeof(value));
            JIPC_TRY(vm_push(vm, value));
            break;
        }

        case JIPC_OP_STORE: {
            int64_t value, raw;
            JIPC_TRY(vm_pop(vm, &value));
            JIPC_TRY(vm_pop(vm, &raw));
            if (raw == 0)
                return vm_fail(vm, JIPC_ERR_NULL_PTR, "STORE through NULL");
            memcpy(vm_to_ptr(raw), &value, sizeof(value));
            break;
        }

        case JIPC_OP_JMP: {
            int64_t target;
            JIPC_TRY(vm_fetch(vm, &target));
            JIPC_TRY(vm_jump(vm, target));
            break;
        }

        case JIPC_OP_JZ: {
            int64_t cond, target;
            JIPC_TRY(vm_pop(vm, &cond));
            JIPC_TRY(vm_fetch(vm, &target));
            /* Only advance past the operand and jump when the branch is taken.
             * When not taken, pc stays right after the target operand. */
            if (cond == 0) {
                JIPC_TRY(vm_jump(vm, target));
            }
            break;
        }

        case JIPC_OP_CALL_NATIVE: {
            int64_t id_raw, argc_raw;
            JIPC_TRY(vm_fetch(vm, &id_raw));
            if (id_raw < 0 || (uint64_t)id_raw >= (uint64_t)vm->native_func_count)
                return vm_fail(vm, JIPC_ERR_NATIVE, "unknown native function id");

            JIPC_TRY(vm_pop(vm, &argc_raw));
            if (argc_raw < 0 || argc_raw > INT_MAX)
                return vm_fail(vm, JIPC_ERR_NATIVE, "invalid native argc");

            size_t argc = (size_t)argc_raw;
            if (vm->sp < argc)
                return vm_fail(vm, JIPC_ERR_STACK_UNDERFLOW, "too few native args");

            int64_t *argv = &vm->stack[vm->sp - argc];
            jipc_native_func_t fn = vm->native_funcs[(size_t)id_raw];
            if (!fn)
                return vm_fail(vm, JIPC_ERR_NATIVE, "native slot is empty");

            int64_t result = fn(vm, (int)argc, argv);

            if (vm->executing == 0)  /* native tampered with VM state */
                return vm_fail(vm, JIPC_ERR_STATE, "native corrupted VM state");

            vm->sp -= argc;
            JIPC_TRY(vm_push(vm, result));
            break;
        }

        default:
            return vm_fail(vm, JIPC_ERR_BAD_OPCODE, "unknown opcode");
        }
    }
    return JIPC_OK;
}

int jipc_execute(jipc_vm_t *vm)
{
    if (!vm) return JIPC_ERR_ARG;
    if (vm->executing)
        return vm_fail(vm, JIPC_ERR_STATE, "re-entrant jipc_execute");
    if (!vm->code || vm->code_length == 0)
        return vm_fail(vm, JIPC_ERR_STATE, "no program loaded");
    if (!vm->running)
        return vm_fail(vm, JIPC_ERR_STATE, "VM halted; call jipc_load first");

    vm->last_error = JIPC_OK;
    vm->error_msg  = NULL;
    vm->executing  = 1;
    int rc = vm_run(vm);
    vm->executing  = 0;
    return rc;
}
