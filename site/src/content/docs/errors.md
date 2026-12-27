---
title: Errors and panics
description: How to read compile errors and runtime panics.
---

## Compile errors

A compile error shows the file, line and column, then the line itself with a marker under the problem:

```text
cart.ts:3:9: error: type 'number' cannot be used as 'number64' without a conversion, write number64(...)
  total = price;
          ^
```

The compiler stops at the first error, so fix it and build again. Nothing is written when a build fails.

If trust does not support a feature yet, the message ends with "not supported yet".

## Panics

A panic stops a running program. It prints the reason and position to stderr, and the program exits with code 1. Everything printed before the panic still appears.

| Message | Cause | When |
|---|---|---|
| `integer overflow` | A result does not fit in its integer type | Debug builds |
| `value does not fit in number8` | A conversion was given a value outside the range of the type | Debug builds |
| `division by zero` | An integer was divided by zero with `/` or `%` | Every build |

There is no way to catch a panic. Error handling is still being designed.
