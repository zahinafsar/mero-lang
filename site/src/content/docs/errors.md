---
title: Errors and panics
description: How to read compile errors and runtime panics.
---

## Compile errors

A compile error shows the file, line and column, then the line itself with a marker under the problem:

```text
cart.mero:3:9: error: type 'number' cannot be used as 'number64' without a conversion, write number64(...)
  total = price;
          ^
```

The compiler shows every error it finds, and leaves out those that only follow from another one. Nothing is written when a build fails.

If Mero does not support a feature yet, the message ends with "not supported yet".

## Panics

A panic stops a running program. It prints the reason and position to stderr, and the program exits with code 1. Debug builds also show the [calls that led there](../debugging/#panic-traces). Everything printed before the panic still appears.

| Message | Cause | When |
|---|---|---|
| `integer overflow` | A result does not fit in its integer type | Debug builds |
| `value does not fit in number8` | A conversion was given a value outside the range of the type | Debug builds |
| `division by zero` | An integer was divided by zero with `/` or `%` | Every build |
| `index 3 is out of bounds for length 3` | An array or string was read or changed outside its length | Debug and `--release` |
| `pop from an empty array` | `pop()` was called with nothing left | Every build |
| `this value is null or undefined` | `!` was used on a value that was missing | Every build |
| `this value changed after it was checked` | A value got another type between the [check](../unions/#when-a-value-changes-after-the-check) and its use | Every build |
| `this value is not a 'string'` | A value cast with [`as`](../tuples-and-casts/#as) had another type | Every build |
| `this yield needs a value, so call next with one` | A [generator](../iterators/#calling-next-yourself) expected a value from `next` | Every build |
| `this generator is already running` | A generator called its own `next` | Every build |
| `use after free` | Memory was used after it was freed | Debug builds |
| `double free` | The same memory was freed twice | Debug builds |
| `this function was only valid during the call it was passed to` | A closure passed directly as an argument was kept and used later | Debug builds |
| `this group took no part in the match, ...` | `match[n]` was used for a [group](../regular-expressions/#matches) that matched nothing | Every build |
| `matchAll needs a regular expression with the 'g' flag` | The same goes for `replaceAll` | Every build |
| `this value is nested too deeply for JSON, or it contains itself` | `JSON.stringify` went 1000 levels deep | Every build |
| `out of memory` | The system had no memory left to give | Every build |
| `stack overflow` | Functions called each other too deeply | Every build |

`use after free` and `double free` also show where the memory was freed.

A panic cannot be caught. For problems a program can recover from, use [`throw` and `catch`](../error-handling/).
