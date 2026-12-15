#ifndef JOY_GC_H
#define JOY_GC_H

size_t joy_root_frame(joy_vm_t *vm);
size_t joy_root_push(joy_vm_t *vm, joy_value_t v);
void joy_root_set(joy_vm_t *vm, size_t idx, joy_value_t v);
void joy_root_release(joy_vm_t *vm, size_t frame);
size_t joy_gc_live_objects(const joy_vm_t *vm);
size_t joy_gc_total_allocated(const joy_vm_t *vm);
void joy_gc_register_object(joy_vm_t *vm, joy_obj_type_t type, void *ptr);
void joy_gc_collect(joy_vm_t *vm);
void joy_gc_mark(joy_vm_t *vm);
void joy_gc_sweep(joy_vm_t *vm);

#endif /* JOY_GC_H */
