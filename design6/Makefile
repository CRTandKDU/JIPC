CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -g -O2

all: main test test_joy joy_repl

main: jipc.c main.c jipc.h jipc_internal.h
	$(CC) $(CFLAGS) -o main jipc.c main.c

test: jipc.c test_jipc.c jipc.h jipc_internal.h
	$(CC) $(CFLAGS) -o test jipc.c test_jipc.c

test_joy: jipc.c joy.c test_joy.c jipc.h jipc_internal.h joy.h joy_internal.h
	$(CC) $(CFLAGS) -o test_joy jipc.c joy.c test_joy.c

run_test: test
	./test

run_joy: test_joy
	./test_joy

joy_repl: jipc.c joy.c joy_repl.c jipc.h jipc_internal.h joy.h
	$(CC) $(CFLAGS) -o joy_repl jipc.c joy.c joy_repl.c

run_repl: joy_repl
	./joy_repl

clean:
ifeq ($(OS),Windows_NT)
	del main.exe test.exe test_joy.exe *.o
else
	rm -f main test test_joy *.o
endif

.PHONY: all run_test run_joy clean

