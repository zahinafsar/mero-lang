---
title: Benchmarks
description: How trust compares with Rust, Go and Node on small programs and web servers.
---

Median run time in milliseconds, unless a table says otherwise. Lower is better. Everything was measured on 31 December 2026.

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

## Web servers

Requests per second on one thread, with 128 connections. Higher is better here.

| Test | trust | Rust | Go | Node |
|---|---|---|---|---|
| Plain text | 133272 | 131830 | 86131 | 69365 |
| Read, add up and answer JSON | 101713 | 116389 | 45091 | 49299 |
| Memory while busy | 6 MB | 5 MB | 17 MB | 90 MB |

- On plain text, trust and Rust are equal. Most of that time goes to the operating system.
- With JSON, trust answers about 13% fewer requests than Rust.
- Rust uses hyper, tokio and serde. Go and Node use their own libraries.
- With four threads, all of them reached 95,000 to 120,000 requests. The load generator and the connection to it were probably the limit there, so that says nothing about the servers.

The servers and the load generator ran on the same computer.

## How they were measured

- Apple M3 Pro, on battery in Low Power Mode, so times are longer than at full speed
- 5 runs each for trust and Rust, 3 for Node 24, one program at a time
- trust with `--release` on LLVM 22, Rust with `opt-level=3` on LLVM 23
- Bounds checks were on in both languages
- Web servers: `oha` for 4 seconds, 3 runs, the middle result. The JSON test sent an order with 10 items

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

The web servers are in `benchmarks/server`. Each takes a port and a number of threads. Start one of them:

```sh
trust build benchmarks/server/server.ts -o server-trust --release
./server-trust 8080 1

cargo run --release --manifest-path benchmarks/server/rust/Cargo.toml -- 8080 1
go run benchmarks/server/server.go 8080 1
node benchmarks/server/server.mjs 8080 1
```

Then measure it from another terminal with [oha](https://github.com/hatoo/oha):

```sh
oha -z 4s -c 128 http://127.0.0.1:8080/
oha -z 4s -c 128 -m POST -d '{"id":1,"items":[{"name":"tea","price":2.5,"count":2}]}' http://127.0.0.1:8080/order
```

This order is shorter than the one in the measurements, so the JSON numbers will differ.
