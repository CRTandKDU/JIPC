#ifndef JOY_PRIM_H
#define JOY_PRIM_H

joy_status_t joy_load_file(joy_vm_t *vm, const char *filename);
int joy_register_primitive(joy_vm_t *vm, const char *name, joy_prim_fn fn);
void joy_register_all_primitives( joy_vm_t *vm );

#endif /* JOY_PRIM_H */
