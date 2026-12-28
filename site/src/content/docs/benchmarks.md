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
| `sieve` | Array of booleans | 1493 | 1221 |
| `matrix` | Array of floats | 678 | 680 |
| `push` | Growing an array | 424 | 415 |
| `strings` | Building and searching text | 882 | 913 |
| `arena` | `strings` with an arena | 693 | |

Measured on 28 December 2026: 5 runs each, on battery in Low Power Mode. The math table cannot be compared with the others.

## Objects and functions

| Program | Tests | trust | Rust |
|---|---|---|---|
| `shapes` | Method calls on mixed classes | 553 | 544 |
| `trees` | Creating and freeing objects | 590 | 569 |
| `callbacks` | `map`, `filter` and `reduce` | 560 | 495 |
| `sort` | Sorting a million numbers | 568 | 262 |

Measured in the same way as the arrays and strings. Rust's sort is about twice as fast.

## Unions and generics

| Program | Tests | trust | Rust |
|---|---|---|---|
| `unions` | Checking the type of mixed values | 305 | 328 |
| `generics` | A generic heap of a million numbers | 287 | 200 |

Measured in the same way. `unions` is compared with a Rust `enum`. The generic heap takes about 40% longer than Rust's.

## Errors, maps and generators

| Program | Tests | trust | Rust |
|---|---|---|---|
| `errors` | Throwing and catching in about one of five calls | 842 | 593 |
| `maps` | Counting ten million numbers in a `Map` | 427 | 260 |
| `generators` | One generator reading from another | 1430 | 583 |

Measured on 28 December 2026 in Low Power Mode, 11 runs each. trust is slower in all three:

- `errors` takes about 40% longer than a Rust `Result` with a boxed error.
- `maps` takes about 60% longer than Rust's `HashMap`. A trust `Map` also keeps its keys in the order they were added, which `HashMap` does not.
- `generators` takes about 2.5 times as long. Stable Rust has no generators, so the Rust version is a hand-written iterator.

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
