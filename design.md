# Design Document: Joy Interpreter in Plain C (JIPC)

## 1. Introduction
This document outlines the architecture, design, and implementation strategy for **JIPC** (Joy Interpreter in Plain C), an interpreter for the Joy concatenative functional programming language. 

### 1.1 Objectives
- Implement a compliant, efficient interpreter for the Joy programming language.
- Use **plain, unadorned C** (C11 standard) with zero external dependencies (no Flex/Bison, no GMP, no third-party garbage collectors).
- Ensure strict compilation and successful execution on two distinct toolchains:
  1. `gcc (x86_64-posix-seh, Built by strawberryperl.com project) 8.3.0` (Windows)
  2. `gcc (GCC) 17.0.0 20261004 (experimental)` (Linux/Unix)

### 1.2 Design Philosophy
- **Portability First**: Strict adherence to ISO C11 (`-std=c11`). No GNU extensions (`-pedantic`), no compiler-specific attributes, and no undefined behavior. This guarantees compatibility between GCC 8.3.0 and the experimental GCC 17.0.0.
- **Simplicity**: Data structures and algorithms will be kept straightforward to aid readability, maintainability, and ease of debugging.
- **Concatenative Semantics**: Faithful implementation of Joy’s point-free, stack-based evaluation model, where juxtaposition denotes composition and functions operate on a shared data stack.

---

## 2. Language Feature Scope (Initial Target)
The interpreter will support the core subset of Joy required for Turing completeness and practical scripting:
- **Data Types**: Integers (`int`), Floats (`double`), Characters (`char`), Strings (null-terminated byte strings), Lists/Quotations (heterogeneous sequences of Joy values).
- **Primitive Operations**: `dup`, `drop`, `swap`, `over`, `rot`, `popd`, `push`, arithmetic (`+`, `-`, `*`, `/`, `%`), comparison (`=`, `<`, `>`), and logical operators (`and`, `or`, `not`).
- **Core Combinators**: `i`, `dip`, `times`, `map`, `fold`, `filter`, `ifte` (if-then-else), `while`, `null`, `first`, `rest`, `cons`, `list`.
- **Definitions**: Ability to define new words (e.g., `DEFINE square == dup * ;`).

---

## 3. Architecture

The interpreter is divided into four primary subsystems: **Lexer**, **Parser**, **Evaluator**, and **Memory Manager**.

### 3.1 Lexical Analysis (Lexer)
- **Input**: Raw character stream (from file or REPL).
- **Output**: Stream of `Token` structs.
- **Token Types**: `TOKEN_INT`, `TOKEN_FLOAT`, `TOKEN_CHAR`, `TOKEN_STRING`, `TOKEN_SYMBOL`, `TOKEN_LBRACKET`, `TOKEN_RBRACKET`, `TOKEN_SEMICOLON`, `TOKEN_EOF`.
- **Implementation**: A hand-written, single-pass, state-machine lexer using `<ctype.h>` functions. No look-ahead beyond a single character is required.

### 3.2 Parsing
- Joy’s syntax is minimal. Parsing primarily involves grouping tokens enclosed in `[` and `]` into nested `Quotation` (List) data structures.
- **Top-level**: A sequence of parsed `JoyValue` items.
- **Definitions**: When `DEFINE` (or `==`) is encountered, the parser binds a `TOKEN_SYMBOL` to the subsequent parsed `Quotation` in the Environment.

### 3.3 Evaluation Model
- **Stack-Based**: Evaluation revolves around a primary **Data Stack**.
- **Call Stack**: A secondary stack to manage execution context for combinators like `dip` and user-defined recursive functions.
- **Environment**: A symbol table (hash table or sorted array for simplicity) mapping string names to `Quotation` values.
- **Evaluation Loop**: 
  1. Pop a `JoyValue` from the current instruction stream (or quotation).
  2. If it is a primitive, execute its C function, mutating the Data Stack.
  3. If it is a quotation, push it to the Data Stack (unless invoked by a combinator like `i`, which pushes its contents to the instruction stream).
  4. If it is a symbol, look it up in the Environment and push its bound value or execute it.

---

## 4. Data Structures

All structures will be defined using standard C11 types (`<stdint.h>`, `<stdbool.h>`).

```c
typedef enum {
    TYPE_INT,
    TYPE_FLOAT,
    TYPE_CHAR,
    TYPE_STRING,
    TYPE_LIST,      // Heterogeneous list (used for data)
    TYPE_QUOTATION, // Heterogeneous list (used for code)
    TYPE_PRIMITIVE  // Built-in C function pointer
} JoyType;

// Forward declaration for linked structures
struct JoyValue;

typedef struct JoyValue {
    JoyType type;
    bool marked; // For garbage collection
    union {
        int64_t int_val;
        double float_val;
        char char_val;
        char *string_val;
        struct JoyList *list_val; // Points to a linked list of JoyValue
        void (*prim_val)(void);   // Function pointer for primitives
    } data;
} JoyValue;

typedef struct JoyList {
    JoyValue head;
    struct JoyList *tail; // NULL-terminated linked list
    bool marked;          // For garbage collection
} JoyList;

typedef struct {
    JoyValue *items;
    size_t capacity;
    size_t top; // Index of the top element
} JoyStack;

typedef struct EnvNode {
    char *name;
    JoyValue *definition; // Typically a TYPE_QUOTATION
    struct EnvNode *next;
} EnvNode;
```
*Note: `TYPE_LIST` and `TYPE_QUOTATION` may share the same underlying `JoyList` structure, differentiated only by context and printing behavior, optimizing memory and code reuse.*

---

## 5. Memory Management

To remain "plain unadorned C" without external dependencies like Boehm GC, JIPC will implement a **simple, portable Mark-and-Sweep Garbage Collector**.

- **Root Set**: The Data Stack, the Call Stack, and the global Environment.
- **Mark Phase**: Traverse all roots. For each `JoyValue`, if it is a `TYPE_STRING`, `TYPE_LIST`, or `TYPE_QUOTATION`, set its `marked` flag to `true`. Recursively mark all elements in linked lists.
- **Sweep Phase**: Iterate through a globally maintained linked list of all allocated heap objects (`JoyList` nodes and `char*` strings). Free any object where `marked == false`. Reset `marked` to `false` for surviving objects.
- **Trigger**: GC is invoked when the number of allocated heap objects exceeds a threshold, or explicitly via a `gc` primitive.

---

## 6. Build System & Compiler Compatibility

To guarantee compilation on both GCC 8.3.0 (Windows/Strawberry Perl) and GCC 17.0.0 (Experimental), the build process will enforce strict standard compliance.

### 6.1 Compiler Flags
```makefile
CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic -Wstrict-prototypes -Wmissing-prototypes
# Optional for debugging: -g -fsanitize=address,undefined
```

### 6.2 Portability Guards
- Use `<stdint.h>` (`int64_t`, `size_t`) instead of `long` or `int` for value sizes to ensure consistent 64-bit behavior across Windows (LLP64) and Linux (LP64).
- Avoid Variable Length Arrays (VLAs), as they are optional in C11 and may be deprecated/removed in future GCC versions (like GCC 17). Use dynamic allocation (`malloc`/`realloc`) for dynamic arrays.
- Use `#ifdef _WIN32` only if absolutely necessary for line-ending handling (`\r\n` vs `\n`) in the REPL, otherwise rely on standard C text-mode file operations.

---

## 7. Development Phases

### Phase 1: Foundation & Data Structures
- Implement `JoyValue`, `JoyStack`, and basic stack operations (`push`, `pop`, `peek`).
- Implement a minimal memory allocator with a stub GC (or simple `malloc`/`free` initially, deferring full GC to Phase 4).

### Phase 2: Lexing & Parsing
- Implement the hand-written lexer.
- Implement the recursive descent parser for quotations `[ ... ]`.
- Write unit tests for tokenization and parsing of nested lists.

### Phase 3: Core Primitives & Evaluation Loop
- Implement the main `eval(JoyValue *instr, JoyStack *stack, EnvNode *env)` loop.
- Implement stack manipulation primitives (`dup`, `swap`, `drop`, `over`).
- Implement arithmetic and comparison primitives.

### Phase 4: Combinators & Quotations
- Implement `i`, `dip`, `times`, `ifte`.
- Implement list processing: `cons`, `first`, `rest`, `null`, `list`.
- Implement the full Mark-and-Sweep Garbage Collector.

### Phase 5: User Definitions & Standard Library
- Implement the `DEFINE` (or `==`) mechanism.
- Add higher-level combinators: `map`, `fold`, `filter`, `while`.
- Add I/O primitives: `put`, `putchar`, `getchar`.

### Phase 6: Cross-Compiler Validation & Polish
- Compile and run the full test suite on GCC 8.3.0 (Windows).
- Compile and run the full test suite on GCC 17.0.0 (Linux).
- Resolve any warnings or undefined behavior flagged by `-Wpedantic` or sanitizers.

---

## 8. Testing Strategy

- **Unit Tests**: A lightweight, custom C test harness (no external frameworks like CUnit) to test individual C functions (e.g., `test_stack_push_pop`, `test_lexer_int`).
- **Integration Tests**: A directory of `.joy` scripts with expected outputs. A shell script/Makefile target will run the interpreter on these scripts and `diff` the output against `.expected` files.
  - Example: `tests/arithmetic.joy`, `tests/combinators.joy`, `tests/gc_stress.joy`.
- **Compiler CI**: A simple script to verify builds on both target GCC versions.

---

## 9. Next Steps

1. **Review & Approve**: Confirm this design document meets your expectations for scope and constraints.
2. **Phase 1 Implementation**: Begin writing `joy.h` and `joy.c` with the core data structures, stack implementation, and a basic `main.c` REPL loop.
3. **Build Setup**: Create the initial `Makefile` with the strict GCC flags to establish the compatibility baseline immediately.

Would you like to proceed with generating the Phase 1 source code (`joy.h`, `joy.c`, `main.c`, and `Makefile`), or would you like to refine any specific part of this design (e.g., the GC strategy, specific combinators, or data structure choices)?
