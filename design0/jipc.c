#include "jipc_internal.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* ==========================================
 * Default Memory Manager (Naive malloc/free)
 * ========================================== */
static void* default_alloc(jipc_mm_t* mm, size_t size) {
    (void)mm;
    return malloc(size);
}

static void default_free(jipc_mm_t* mm, void* ptr) {
    (void)mm;
    free(ptr);
}

static void default_collect(jipc_mm_t* mm) {
    (void)mm; /* No-op for naive allocator */
}

static void default_destroy(jipc_mm_t* mm) {
    (void)mm; /* No internal state to clean up */
}

static const jipc_mm_vtable_t default_mm_vtable = {
    .alloc   = default_alloc,
    .free    = default_free,
    .collect = default_collect,
    .destroy = default_destroy
};

jipc_mm_t* jipc_mm_create_default(void) {
    jipc_mm_t* mm = (jipc_mm_t*)malloc(sizeof(jipc_mm_t));
    if (mm) {
        mm->vtable = &default_mm_vtable;
        mm->state = NULL;
    }
    return mm;
}

void jipc_mm_destroy(jipc_mm_t* mm) {
    if (!mm) return;
    if (mm->vtable && mm->vtable->destroy) {
        mm->vtable->destroy(mm);
    }
    free(mm);
}

/* ==========================================
 * Native Function Registration
 * ========================================== */
int jipc_register_native(jipc_vm_t* vm, jipc_native_func_t func) {
    if (!vm || !func) return -1;
    if (vm->native_func_count >= JIPC_MAX_NATIVE_FUNCS) return -1;
    vm->native_funcs[vm->native_func_count] = func;
    return (int)vm->native_func_count++;
}

/* ==========================================
 * VM Lifecycle
 * ========================================== */
jipc_vm_t* jipc_create(const jipc_config_t* config) {
    if (!config || !config->memory_manager) return NULL;

    jipc_vm_t* vm = (jipc_vm_t*)malloc(sizeof(jipc_vm_t));
    if (!vm) return NULL;

    vm->mm = config->memory_manager;
    vm->stack_size = config->stack_size > 0 ? config->stack_size : 1024;
    vm->stack = (int64_t*)malloc(sizeof(int64_t) * vm->stack_size);

    if (!vm->stack) {
        free(vm);
        return NULL;
    }

    vm->sp = 0;
    vm->pc = 0;
    vm->code = NULL;
    vm->code_length = 0;
    vm->running = 0;

    vm->native_func_count = 0;
    memset(vm->native_funcs, 0, sizeof(vm->native_funcs));

    return vm;
}

void jipc_destroy(jipc_vm_t* vm) {
    if (!vm) return;
    if (vm->stack) free(vm->stack);
    /* The VM does not own the MM; the embedder manages its lifecycle. */
    free(vm);
}

int jipc_load(jipc_vm_t* vm, const int64_t* bytecode, size_t length) {
    if (!vm || !bytecode) return -1;
    vm->code = bytecode;
    vm->code_length = length;
    vm->pc = 0;
    vm->sp = 0;
    vm->running = 1;
    return 0;
}

void jipc_gc_collect(jipc_vm_t* vm) {
    if (vm && vm->mm && vm->mm->vtable && vm->mm->vtable->collect) {
        vm->mm->vtable->collect(vm->mm);
    }
}

/* ==========================================
 * Execution Engine
 * ========================================== */
int jipc_execute(jipc_vm_t* vm) {
    if (!vm || !vm->code || !vm->running) return -1;

    while (vm->running && vm->pc < vm->code_length) {
        int64_t op = vm->code[vm->pc++];

        switch (op) {
            case JIPC_OP_HALT:
                vm->running = 0;
                break;

            case JIPC_OP_PUSH: {
                if (vm->sp >= vm->stack_size) return -1;
                if (vm->pc >= vm->code_length) return -1;
                vm->stack[vm->sp++] = vm->code[vm->pc++];
                break;
            }

            case JIPC_OP_ADD: {
                if (vm->sp < 2) return -1;
                int64_t b = vm->stack[--vm->sp];
                int64_t a = vm->stack[--vm->sp];
                vm->stack[vm->sp++] = a + b;
                break;
            }

            case JIPC_OP_ALLOC: {
                if (vm->pc >= vm->code_length) return -1;
                size_t size = (size_t)vm->code[vm->pc++];
                void* ptr = vm->mm->vtable->alloc(vm->mm, size);
                if (!ptr) return -1;
                if (vm->sp >= vm->stack_size) return -1;
                vm->stack[vm->sp++] = (int64_t)(uintptr_t)ptr;
                break;
            }

            case JIPC_OP_GC:
                jipc_gc_collect(vm);
                break;

            case JIPC_OP_DUP: {
                if (vm->sp < 1) return -1;
                if (vm->sp >= vm->stack_size) return -1;
                vm->stack[vm->sp] = vm->stack[vm->sp - 1];
                vm->sp++;
                break;
            }

            case JIPC_OP_LOAD: {
                if (vm->sp < 1) return -1;
                int64_t* ptr = (int64_t*)(uintptr_t)vm->stack[--vm->sp];
                vm->stack[vm->sp++] = *ptr;
                break;
            }

            case JIPC_OP_STORE: {
                if (vm->sp < 2) return -1;
                int64_t val = vm->stack[--vm->sp];
                int64_t* ptr = (int64_t*)(uintptr_t)vm->stack[--vm->sp];
                *ptr = val;
                break;
            }

            case JIPC_OP_JMP: {
                if (vm->pc >= vm->code_length) return -1;
                vm->pc = (size_t)vm->code[vm->pc++];
                break;
            }

            case JIPC_OP_JZ: {
                if (vm->sp < 1) return -1;
                if (vm->pc >= vm->code_length) return -1;
                int64_t val = vm->stack[--vm->sp];
                size_t target = (size_t)vm->code[vm->pc++];
                if (val == 0) vm->pc = target;
                break;
            }

            case JIPC_OP_CALL_NATIVE: {
                if (vm->pc >= vm->code_length) return -1;
                size_t func_id = (size_t)vm->code[vm->pc++];
                if (func_id >= vm->native_func_count) return -1;

                if (vm->sp < 1) return -1;
                int argc = (int)vm->stack[--vm->sp];
                if (argc < 0) return -1;
                if (vm->sp < (size_t)argc) return -1;

                int64_t* argv = &vm->stack[vm->sp - argc];
                int64_t result = vm->native_funcs[func_id](vm, argc, argv);

                vm->sp -= argc;
                if (vm->sp >= vm->stack_size) return -1;
                vm->stack[vm->sp++] = result;
                break;
            }

            default:
                fprintf(stderr, "JIPC Error: Unknown opcode %ld at PC %zu\n",
                        (long)op, vm->pc - 1);
                return -1;
        }
    }
    return 0;
}
