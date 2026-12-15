CC      = gcc
CFLAGS  = -Wall -Wextra -std=c99 -g -O2 #-D JOY_GC_COLLECT_DEBUG
LDLIBS  =

MM_SRC   = jipc_mm.c
VM_SRC   = jipc_vm.c
JOY_SRC  = joy.c joy_gc.c joy_parser.c joy_prim.c

MM_HDR   = jipc_mm.h
VM_HDR   = jipc.h jipc_internal.h
JOY_HDR  = joy.h joy_internal.h

all: main test test_joy joy_repl

# JIPC bytecode VM (needs MM + VM)
main: $(MM_SRC) $(VM_SRC) main.c $(MM_HDR) $(VM_HDR)
	$(CC) $(CFLAGS) -o main $(MM_SRC) $(VM_SRC) main.c $(LDLIBS)

test: $(MM_SRC) $(VM_SRC) test_jipc.c $(MM_HDR) $(VM_HDR)
	$(CC) $(CFLAGS) -o test $(MM_SRC) $(VM_SRC) test_jipc.c $(LDLIBS)

# Joy: MM only — the bytecode engine is not linked
test_joy: $(MM_SRC) $(JOY_SRC) test_joy.c $(MM_HDR) $(JOY_HDR)
	$(CC) $(CFLAGS) -o test_joy $(MM_SRC) $(JOY_SRC) test_joy.c $(LDLIBS)

joy_repl: $(MM_SRC) $(JOY_SRC) joy_repl.c $(MM_HDR) $(JOY_HDR)
	$(CC) $(CFLAGS) -o joy_repl $(MM_SRC) $(JOY_SRC) joy_repl.c $(LDLIBS)

run_test: test
	./test

run_joy: test_joy
	./test_joy

run_repl: joy_repl
	./joy_repl

run_all: run_test run_joy

gc_stress: CFLAGS += -DJOY_GC_THRESHOLD=1
gc_stress: test_joy

clean:
	-rm -f main test test_joy joy_repl \
	       main.exe test.exe test_joy.exe joy_repl.exe *.o

.PHONY: all run_test run_joy run_repl run_all clean
