#include "jipc.h"
#include <stdio.h>

int main() {
    /* 1. Initialize Memory Manager (Swap this out for Boehm GC later) */
    jipc_mm_t* mm = jipc_mm_create_default();
    if (!mm) return 1;

    /* 2. Configure and Create VM */
    jipc_config_t config = {
        .stack_size = 256,
        .memory_manager = mm
    };
    jipc_vm_t* vm = jipc_create(&config);
    if (!vm) {
        jipc_mm_destroy(mm);
        return 1;
    }

    /* 3. Load Bytecode 
       PUSH 10
       PUSH 20
       ADD       (Leaves 30 on stack)
       ALLOC 64  (Allocates 64 bytes via MM, pushes pointer)
       GC        (Triggers Garbage Collection)
       HALT
    */
    int64_t bytecode[] = {
        JIPC_OP_PUSH, 10,
        JIPC_OP_PUSH, 20,
        JIPC_OP_ADD,
        JIPC_OP_ALLOC, 64,
        JIPC_OP_GC,
        JIPC_OP_HALT
    };
    
    jipc_load(vm, bytecode, sizeof(bytecode) / sizeof(bytecode[0]));

    /* 4. Execute */
    int result = jipc_execute(vm);
    printf("JIPC Execution finished with status: %d\n", result);

    /* 5. Cleanup */
    jipc_destroy(vm);
    jipc_mm_destroy(mm);

    return 0;
}
