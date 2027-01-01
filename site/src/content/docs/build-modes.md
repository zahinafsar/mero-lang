---
title: Build modes
description: What debug, release and release-fast builds check, and how they differ in speed.
---

| | Debug | `--release` | `--release-fast` |
|---|---|---|---|
| Optimized | No | Yes | Yes |
| Integer overflow | Panic | Wraps | Wraps |
| Conversion that does not fit | Panic | [Not checked](../number-types/#explicit-conversions) | [Not checked](../number-types/#explicit-conversions) |
| Integer division by zero | Panic | Panic | Panic |
| Index out of bounds | Panic | Panic | Not checked |
| Double free, use after free | Panic | Not checked | Not checked |
| Leaks | Reported on exit | Not checked | Not checked |
| Calls in a panic trace | Shown | Not shown | Not shown |

Debug is the default. `--release-fast` only differs from `--release` in dropping bounds checks. Without them, a wrong index reads or changes unrelated memory, so use it only where you have measured a difference.

## The same program in two modes

```ts
let small: number8 = 127;
small += 1;
console.log(small);
```

A debug build stops at the overflow:

```text
panic: integer overflow
  at main.mero:2:7
```

A release build wraps around:

```text
-128
```

Test with debug builds and ship release builds. If your program depends on wrapping, only the release result is what you want.
