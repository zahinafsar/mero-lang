---
title: Benchmarks
description: How trust compares with Rust and Node on small programs.
---

Median run time in milliseconds. Lower is better. All programs were measured together on 31 December 2026.

## Math

| Program | Tests | trust | Rust | Node |
|---|---|---|---|---|
| `fib` | Recursive calls | 3998 | 4252 | 10768 |
| `primes` | Integer division | 1378 | 1307 | 2106 |
| `collatz` | 64-bit integers | 1847 | 1848 | 28084 |
| `mandelbrot` | Floating point | 1983 | 1973 | 2032 |

## Arrays and strings

| Program | Tests | trust | Rust |
|---|---|---|---|
| `sieve` | Array of booleans | 1452 | 1192 |
| `matrix` | Array of floats | 680 | 681 |
| `push` | Growing an array | 421 | 415 |
| `strings` | Building and searching text | 738 | 830 |
| `arena` | `strings` with an arena | 699 | |

`sieve` takes about 20% longer than in Rust. `strings` is about 10% faster.

## Objects and functions

| Program | Tests | trust | Rust |
|---|---|---|---|
| `shapes` | Method calls on mixed classes | 553 | 543 |
| `trees` | Creating and freeing objects | 506 | 472 |
| `callbacks` | `map`, `filter` and `reduce` | 556 | 505 |
| `sort` | Sorting a million numbers | 564 | 262 |

Rust's sort is about twice as fast.

## Unions and generics

| Program | Tests | trust | Rust |
|---|---|---|---|
| `unions` | Checking the type of mixed values | 305 | 330 |
| `generics` | A generic heap of a million numbers | 261 | 185 |

`unions` is compared with a Rust `enum`. The generic heap takes about 40% longer than Rust's.

## Files

| Program | Tests | trust | Rust |
|---|---|---|---|
| `read` | Reading 30 million lines | 501 | 873 |
| `write` | Writing 20 million lines | 1062 | 623 |

Reading takes about 40% less time than in Rust. Writing takes about 70% longer, because trust builds each line as a string first.

## Errors, maps and generators

| Program | Tests | trust | Rust |
|---|---|---|---|
| `errors` | Throwing and catching in about one of five calls | 645 | 409 |
| `maps` | Counting ten million numbers in a `Map` | 373 | 241 |
| `generators` | One generator reading from another | 1426 | 628 |

trust is slower in all three:

- `errors` takes about 60% longer than a Rust `Result` with a boxed error.
- `maps` takes about 55% longer than Rust's `HashMap`. A trust `Map` also keeps its keys in the order they were added, which `HashMap` does not.
- `generators` takes about 2.3 times as long. Stable Rust has no generators, so the Rust version is a hand-written iterator.

## How they were measured

- Apple M3 Pro, on battery in Low Power Mode, so times are longer than at full speed
- 5 runs each for trust and Rust, 3 for Node 24, one program at a time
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
