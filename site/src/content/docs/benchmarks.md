---
title: Benchmarks
description: Speed, compile time and program size of trust, compared with Rust, Go and Node.
---

Lower is better, unless a table says otherwise. Everything was measured on 31 December 2026, on macOS and Linux. On Windows, only the program size is measured so far.

| Median of 19 programs | trust | Rust |
|---|---|---|
| Compile time, macOS | 46 ms | 107 ms |
| Compile time, Linux | 60 ms | 181 ms |
| Program size, macOS | 70 KB | 343 KB |
| Program size, Linux | 522 KB | 333 KB |
| Program size, Windows | 484 KB | |

## Speed

Median run time in milliseconds.

### Math

| Program | Tests | trust, macOS | Rust, macOS | Node, macOS | trust, Linux | Rust, Linux | Node, Linux |
|---|---|---|---|---|---|---|---|
| `fib` | Recursive calls | 2588 | 2762 | 7482 | 2733 | 2696 | 7445 |
| `primes` | Integer division | 890 | 848 | 1448 | 887 | 844 | 1452 |
| `collatz` | 64-bit integers | 1198 | 1200 | 18918 | 1227 | 1229 | 25449 |
| `mandelbrot` | Floating point | 1281 | 1278 | 1316 | 1280 | 1278 | 1327 |

### Arrays and strings

| Program | Tests | trust, macOS | Rust, macOS | trust, Linux | Rust, Linux |
|---|---|---|---|---|---|
| `sieve` | Array of booleans | 908 | 725 | 998 | 880 |
| `matrix` | Array of floats | 471 | 474 | 476 | 474 |
| `push` | Growing an array | 273 | 262 | 464 | 144 |
| `strings` | Building and searching text | 516 | 575 | 392 | 492 |
| `arena` | `strings` with an arena | 451 | | 348 | |

`strings` is faster than in Rust on both systems. `push` takes about three times as long as Rust on Linux, mostly because of the C library. The static one in trust programs returns freed memory to the system, so each new large array needs fresh memory. With `--target linux-arm64-gnu`, `push` takes 261 ms.

### Objects and functions

| Program | Tests | trust, macOS | Rust, macOS | trust, Linux | Rust, Linux |
|---|---|---|---|---|---|
| `shapes` | Method calls on mixed classes | 381 | 366 | 381 | 374 |
| `trees` | Creating and freeing objects | 348 | 329 | 269 | 309 |
| `callbacks` | `map`, `filter` and `reduce` | 346 | 304 | 428 | 414 |
| `sort` | Sorting a million numbers | 367 | 179 | 380 | 180 |

Rust's sort is about twice as fast.

### Unions and generics

| Program | Tests | trust, macOS | Rust, macOS | trust, Linux | Rust, Linux |
|---|---|---|---|---|---|
| `unions` | Checking the type of mixed values | 210 | 224 | 209 | 330 |
| `generics` | A generic heap of a million numbers | 167 | 119 | 178 | 196 |

`unions` is compared with a Rust `enum`.

### Files

| Program | Tests | trust, macOS | Rust, macOS | trust, Linux | Rust, Linux |
|---|---|---|---|---|---|
| `read` | Reading 30 million lines | 347 | 580 | 360 | 539 |
| `write` | Writing 20 million lines | 776 | 424 | 512 | 364 |

Reading takes 30 to 40% less time than in Rust. Writing takes longer, because trust builds each line as a string first.

### Errors, maps and generators

| Program | Tests | trust, macOS | Rust, macOS | trust, Linux | Rust, Linux |
|---|---|---|---|---|---|
| `errors` | Throwing and catching in about one of five calls | 439 | 273 | 314 | 394 |
| `maps` | Counting ten million numbers in a `Map` | 258 | 148 | 334 | 162 |
| `generators` | One generator reading from another | 989 | 388 | 1030 | 455 |

- `errors` is compared with a Rust `Result` with a boxed error.
- `maps` is compared with Rust's `HashMap`. A trust `Map` also keeps its keys in the order they were added, which `HashMap` does not.
- `generators` is compared with a hand-written iterator, because stable Rust has no generators.

## Compile time

Milliseconds for a release build of one file, from starting the compiler to the finished program.

| Program | trust, macOS | Rust, macOS | trust, Linux | Rust, Linux |
|---|---|---|---|---|
| `fib` | 41 | 88 | 55 | 151 |
| `primes` | 42 | 89 | 56 | 156 |
| `collatz` | 42 | 89 | 54 | 150 |
| `mandelbrot` | 42 | 89 | 55 | 155 |
| `sieve` | 48 | 101 | 61 | 174 |
| `matrix` | 56 | 122 | 68 | 186 |
| `push` | 45 | 99 | 57 | 174 |
| `strings` | 43 | 128 | 57 | 199 |
| `shapes` | 44 | 108 | 58 | 181 |
| `trees` | 45 | 107 | 58 | 181 |
| `callbacks` | 50 | 120 | 62 | 185 |
| `sort` | 54 | 166 | 66 | 229 |
| `unions` | 46 | 104 | 60 | 178 |
| `generics` | 54 | 112 | 66 | 185 |
| `read` | 60 | 157 | 72 | 223 |
| `write` | 53 | 122 | 66 | 195 |
| `errors` | 45 | 98 | 59 | 170 |
| `maps` | 72 | 175 | 83 | 232 |
| `generators` | 52 | 90 | 67 | 162 |

Both compilers had run before, so their files were already in memory.

## Program size

Kilobytes without symbols (1 KB is 1000 bytes).

| Program | trust, macOS | Rust, macOS | trust, Linux | Rust, Linux | trust, Windows |
|---|---|---|---|---|---|
| `fib` | 52 | 343 | 521 | 333 | 483 |
| `primes` | 52 | 343 | 521 | 333 | 483 |
| `collatz` | 52 | 343 | 521 | 333 | 483 |
| `mandelbrot` | 52 | 360 | 521 | 333 | 484 |
| `sieve` | 70 | 343 | 522 | 333 | 484 |
| `matrix` | 70 | 360 | 522 | 398 | 486 |
| `push` | 70 | 343 | 521 | 333 | 484 |
| `strings` | 70 | 343 | 521 | 333 | 484 |
| `shapes` | 70 | 360 | 522 | 398 | 484 |
| `trees` | 70 | 360 | 522 | 398 | 484 |
| `callbacks` | 70 | 360 | 522 | 398 | 485 |
| `sort` | 70 | 376 | 522 | 398 | 484 |
| `unions` | 70 | 360 | 522 | 398 | 484 |
| `generics` | 70 | 360 | 522 | 398 | 485 |
| `read` | 88 | 360 | 524 | 333 | 487 |
| `write` | 71 | 343 | 523 | 333 | 486 |
| `errors` | 70 | 343 | 522 | 333 | 484 |
| `maps` | 70 | 343 | 524 | 333 | 487 |
| `generators` | 70 | 343 | 522 | 333 | 484 |

On Linux, a trust program contains the C library and runs on any distribution. The Rust programs there use the C library of the system, so they are smaller. On macOS, both use the system's.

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

The servers and the load generator ran on the same computer. This was an Apple M3 Pro in Low Power Mode, so compare these numbers only with each other.

## How they were measured

- Apple M3 Pro at full speed, on power, one program at a time
- Linux: Debian 12 on ARM64, in Docker on the same Mac
- Windows sizes: 64-bit programs built on the Mac
- Median of 5 runs, or 3 for Node 24
- trust with `--release` on LLVM 22, Rust 1.99 with `opt-level=3` on LLVM 23
- Bounds checks were on in both languages
- Web servers: `oha` for 4 seconds, 3 runs, the middle result. The JSON test sent an order with 10 items

## What they do not show

These are small programs that each test one thing. The results say nothing about larger programs.

## Run them yourself

The sources are in the [benchmarks folder](https://github.com/zahinafsar/trust-lang/tree/main/benchmarks). `measure.py` builds and runs them all, checks that every language prints the same, and writes the results to a file:

```sh
python3 benchmarks/measure.py --trust build/trust --rustc rustc --node node \
  --strip strip --machine "My computer" --output results.json
```

It also runs on Windows, with `llvm-strip` for `--strip`. Add names such as `fib sort` to measure only those.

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
