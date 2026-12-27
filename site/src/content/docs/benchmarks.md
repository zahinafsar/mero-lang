---
title: Benchmarks
description: How trust compares with Rust and Node on small programs.
---

Median run time in milliseconds. Lower is better.

## Math

| Program | Tests | trust | Rust | Node |
|---|---|---|---|---|
| `fib` | Recursive calls | 2636 | 2751 | 7538 |
| `primes` | Integer division | 901 | 846 | 1409 |
| `collatz` | 64-bit integers | 1194 | 1194 | 18763 |
| `mandelbrot` | Floating point | 1282 | 1277 | 1315 |

Measured on 17 December 2026: 7 runs each for trust and Rust, 3 for Node.

## Arrays and strings

| Program | Tests | trust | Rust |
|---|---|---|---|
| `sieve` | Array of booleans | 1551 | 1322 |
| `matrix` | Array of floats | 683 | 689 |
| `push` | Growing an array | 463 | 455 |
| `strings` | Building and searching text | 858 | 930 |
| `arena` | `strings` with an arena | 701 | |

Measured on 27 December 2026: 5 runs each, on battery in Low Power Mode. The math table cannot be compared with the others.

## Objects and functions

| Program | Tests | trust | Rust |
|---|---|---|---|
| `shapes` | Method calls on mixed classes | 555 | 547 |
| `trees` | Creating and freeing objects | 608 | 599 |
| `callbacks` | `map`, `filter` and `reduce` | 613 | 563 |
| `sort` | Sorting a million numbers | 571 | 275 |

Measured in the same way as the arrays and strings. Rust's sort is about twice as fast.

## How they were measured

- Apple M3 Pro
- trust with `--release` on LLVM 22, Rust with `opt-level=3` on LLVM 23
- Bounds checks were on in both languages

## What they do not show

These are small programs that each test one thing. The results say nothing about larger programs.

## Run them yourself

The sources are in the [benchmarks folder](https://github.com/zahinafsar/trust-lang/tree/main/benchmarks), with a trust and a Rust version of each:

```sh
trust build benchmarks/fib.ts -o fib-trust --release
rustc -C opt-level=3 benchmarks/fib.rs -o fib-rust
time ./fib-trust
time ./fib-rust
```
