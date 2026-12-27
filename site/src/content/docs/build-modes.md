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

Debug is the default. trust has no arrays yet, so `--release` and `--release-fast` behave the same today. Once arrays exist, only `--release-fast` will drop their bounds checks.

## The same program in two modes

```ts
let small: number8 = 127;
small += 1;
console.log(small);
```

A debug build stops at the overflow:

```text
panic: integer overflow
  at main.ts:2:7
```

A release build wraps around:

```text
-128
```

Test with debug builds and ship release builds. If your program depends on wrapping, only the release result is what you want.
