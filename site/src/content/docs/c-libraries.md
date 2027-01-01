---
title: C libraries
description: Calling C from trust, and calling trust from C.
---

## Call a C function

Describe the functions in a `declare module` block, then import them. The name after `c:` is the library to link, so `c:sqlite3` links `libsqlite3`. `c:c` is the standard C library:

```ts
import { abs, strlen } from "c:c";

declare module "c:c" {
  function abs(value: number32): number32;
  function strlen(text: CString): CSize;
}

console.log(abs(-7), strlen("hello"));
```

```text
7 5
```

The block can also sit in its own file, named after the library and ending in `.d.ts`. trust looks for `sqlite3.d.ts` next to the file that imports `c:sqlite3`, then in the folders above it.

trust cannot check a declaration against the real C function. If they differ, the program may crash or give wrong results.

## Types

| C | trust |
|---|---|
| `int8_t` to `int64_t` | `number8` to `number64` |
| `uint8_t` to `uint64_t` | `unumber8` to `unumber64` |
| `int`, `unsigned int` | `number32`, `unumber32` |
| `long`, `unsigned long` | `CLong`, `CUnsignedLong` |
| `size_t` | `CSize` |
| `float`, `double` | `float32`, `number` |
| `bool` | `boolean` |
| `char *` | `CString` |
| `T *` | `Pointer<T>` |
| `void *` | `Pointer<void>` |
| a pointer that may be null | `Pointer<T> \| null` |

`CLong`, `CUnsignedLong` and `CSize` have the size that C uses on the platform you build for.

A block can also hold constants, such as `const SQLITE_OK = 0;`, and enums. For a function like `printf`, end the parameters with `...values: CValue[]`.

## Strings

A `string` passed as a `CString` is copied for the call and freed after it. If C keeps the pointer, make a copy that lives longer with `CString(text)` and free it yourself.

A `CString` that comes back is only a pointer. `String(pointer)` copies it into a trust string:

```ts
import { getenv } from "c:c";

declare module "c:c" {
  function getenv(name: CString): CString | null;
}

const value = getenv("HOME");
if (value !== null) {
  using home = String(value);
  console.log(home.length > 0);
}
```

```text
true
```

## Pointers

`new Pointer<T>(count)` allocates room for `count` values, filled with zeros. Free it like any other object:

```ts
using numbers = new Pointer<number32>(3);
numbers.value = 10;
numbers[1] = 20;
console.log(numbers.value, numbers.offset(1).value, numbers[2]);
```

```text
10 20 0
```

| Member | Meaning |
|---|---|
| `pointer.value` | What it points to. `pointer[0]` is the same |
| `pointer.offset(n)` | A pointer `n` values further |
| `pointer.cast<T>()` | The same address as another type |
| `pointer.view(n)` | The next `n` values as a `Slice` |
| `pointer.text(n)` | The next `n` bytes, copied into a string |
| `pointer.address` | The address as an `unumber64` |

Pointers have no bounds checks. Debug builds catch the use of a freed pointer if trust allocated it, but know nothing about memory from C.

## Structs

An `interface` inside the block is a C struct, with the same layout as in C. Fields must be in the same order:

```ts
import { div_t } from "c:c";

declare module "c:c" {
  interface div_t {
    quot: number32;
    rem: number32;
  }
}

using result = new Pointer<div_t>();
result.value.quot = 3;
result.value.rem = 1;
console.log(result.value.quot, result.value.rem);
```

```text
3 1
```

An interface without fields is a type that C keeps to itself, such as `interface sqlite3 {}`. You can only hold a pointer to it.

## Callbacks

Pass a function where C expects a function pointer. It may use globals, but not local variables from outside, because C has no place to keep them:

```ts
import { qsort } from "c:c";

declare module "c:c" {
  function qsort(
    base: Pointer<void>,
    count: CSize,
    size: CSize,
    compare: (left: Pointer<void>, right: Pointer<void>) => number32,
  ): void;
}

using list: number32[] = [5, -3, 9];
qsort(list, 3, 4, (left, right) => left.cast<number32>().value - right.cast<number32>().value);
console.log(list.join(","));
```

```text
-3,5,9
```

An error that leaves a callback ends the program. C must call it on the thread that made the call.

## Linking

A library in an unusual folder needs `--library-path <folder>`. `--link <file>` adds an object file or a library by its path:

```sh
trust build main.tr --library-path ./libs --link extra.o
```

On macOS, C libraries need Apple's command line tools. For Linux, see [static and glibc programs](../platforms/#linux).

## Call trust from C

`--library` builds a library instead of a program, with a header file next to it. Every exported function of the main file becomes a C function:

```ts
export function area(width: number, height: number): number {
  return width * height;
}

export function greet(name: CString): CString {
  using text = String(name);
  using full = `hello ${text}`;
  return CString(full);
}

export function release(text: CString): void {
  free(text);
}
```

```sh
trust build shapes.tr --library static
cc main.c libshapes.a -lc++ -lm -o main
```

Use `--library shared` for a `.dylib`, `.so` or `.dll`. On Linux, leave out `-lc++`.

Parameters and results must be types that C knows, so use `CString` instead of `string`. The code at the top level of the file runs once, before the first call.

A panic ends the whole process, including the C part. Timers and promises only run until the call returns.

## Not supported yet

- Structs passed or returned by value. Use a pointer
- Unions, bit fields and packed structs
- Global variables of a C library
- Two static trust libraries in one program
