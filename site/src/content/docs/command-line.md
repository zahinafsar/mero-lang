---
title: Command line
description: Every option of the trust command.
---

```sh
trust run <file.ts> [options] [-- <program arguments>]
trust build <file.ts> [options]
trust --version
```

`trust run` compiles a program, runs it, and leaves no file behind. Everything after `--` goes to the program as its [arguments](../processes/#arguments-and-exit-codes).

`trust build` compiles a `.ts` file, and every file it [imports](../modules/), into one program.

| Option | Effect |
|---|---|
| `-o <path>` | Where to write the program. Only for `trust build` |
| `--release` | Optimize for speed |
| `--release-fast` | Optimize for speed and drop array bounds checks |
| `--native` | Tune for the CPU of this machine |

Without `-o`, `trust build` writes to the current folder and names the program after the source file, so `src/main.ts` becomes `main`.

If you pass more than one of the release options, the last one counts.

## Portable programs

Programs run on macOS 13.3 or later, on any Mac with Apple silicon. With `--native`, they may only run on a Mac with the same CPU or a newer one.

## Exit codes

`trust build` exits with 0 when it succeeds and 1 when it fails. A finished program exits with 0 or the code it passes to `exit`, and one that stops with a panic exits with 1. A [leak report](../memory/#finding-mistakes) does not change the exit code.

`trust run` exits with 1 if the program does not compile, and otherwise with the exit code of the program.
