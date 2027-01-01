---
title: Profiling
description: Find out where a program spends its time.
---

Measure an optimized program, because a debug build is slow in different places. `--profile` builds at release speed and keeps the line numbers that a profiler needs:

```sh
trust build words.tr --profile
```

## macOS

Open the program in Instruments with the Time Profiler. It comes with Xcode:

```sh
xcrun xctrace record --template "Time Profiler" --launch -- ./words
```

Then open the `.trace` file. Instruments shows the time per function and per source line, also for functions that were built into their caller.

For a quick look without Xcode, `sample` watches a running program:

```sh
./words & sample words 5
```

## Linux

```sh
perf record -g ./words
perf report
perf annotate
```

`perf annotate` shows the time next to each source line.

## What to look for

- **Plain `number` counters.** Use `number32` in hot loops. An integer loop is easier for the processor.
- **Many small allocations.** Time in `trust_join`, `malloc` and `free` comes from building strings, arrays and objects. An [arena](../memory/#arenas) makes them cheap.
- **Bounds checks.** They rarely matter. If a loop over arrays is the slow part, compare it with [`--release-fast`](../build-modes/).

To time one part of a program, use [`now`](../math-and-time/) from `trust:time`.
