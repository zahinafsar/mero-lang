---
title: Introduction
description: What trust is, who it is for, and what to expect from it today.
---

trust is a small programming language that compiles to machine code. `trust build main.tr` turns a source file into a native program. The program runs by itself: there is no virtual machine and no garbage collector.

```ts
function average(a: number, b: number) {
  return (a + b) / 2;
}

console.log("average =", average(1, 2));
```

## Why it exists

Languages that are pleasant to write often need a large runtime, and languages that compile to small, fast programs often ask a lot of you. trust aims for both: a light syntax with type inference, compiled with LLVM, the same optimizer behind Rust and Clang.

It is also strict about numbers. Integers have an exact size, debug builds check arithmetic, and a conversion that could lose information is an error unless you write it out.

## What to expect today

trust is early. Functions, strings, arrays, objects, classes, generics, modules, error handling, files, processes, JSON, async, threads and HTTP work on macOS, Linux and Windows. Packages do not exist yet.

The [status page](../status/) lists what works and what comes next.

## Where to go next

- [Install trust](../installation/)
- [Write your first program](../first-program/)
- [Learn the number types](../number-types/)
- [See how memory works](../memory/)
