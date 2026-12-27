---
title: Benchmarks
description: How trust compares with Rust and Node on four small programs.
---

Median run time in milliseconds. Lower is better.

| Program | Tests | trust | Rust | Node |
|---|---|---|---|---|
| `fib` | Recursive calls | 2636 | 2751 | 7538 |
| `primes` | Integer division | 901 | 846 | 1409 |
| `collatz` | 64-bit integers | 1194 | 1194 | 18763 |
| `mandelbrot` | Floating point | 1282 | 1277 | 1315 |

## How they were measured

- Apple M3 Pro, 17 December 2026
- trust with `--release` on LLVM 22, Rust with `opt-level=3` on LLVM 23
- 7 runs each for trust and Rust, 3 for Node

## What they do not show

These programs cover math, loops and function calls. None of them allocate memory, because trust has no arrays or objects yet. The results say nothing about larger programs.

## Run them yourself

The sources are in the [benchmarks folder](https://github.com/zahinafsar/trust-lang/tree/main/benchmarks), with a trust and a Rust version of each:

```sh
trust build benchmarks/fib.ts -o fib-trust --release
rustc -C opt-level=3 benchmarks/fib.rs -o fib-rust
time ./fib-trust
time ./fib-rust
```
