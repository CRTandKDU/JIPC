# Compiler and flags
CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -g -O2

# Source files
VM_SRC = jipc.c
MAIN_SRC = main.c
TEST_SRC = test_jipc.c

# Targets
all: main test

main: $(VM_SRC) $(MAIN_SRC) jipc.h
	$(CC) $(CFLAGS) -o main $(VM_SRC) $(MAIN_SRC)

test: $(VM_SRC) $(TEST_SRC) jipc.h
	$(CC) $(CFLAGS) -o test $(VM_SRC) $(TEST_SRC)

run_test: test
	./test

clean:
ifeq ($(OS),Windows_NT)
	del main.exe test.exe *.o
else
	rm -f main test *.o
endif

.PHONY: all run_test clean
