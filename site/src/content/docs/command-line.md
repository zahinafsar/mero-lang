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
| `--target <name>` | Build for another [platform](../platforms/) |
| `--library <kind>` | Build a [C library](../c-libraries/#call-trust-from-c), `static` or `shared`. Only for `trust build` |
| `--library-path <folder>` | Also look for C libraries in this folder |
| `--link <file>` | Add a C object file or library |

Without `-o`, `trust build` writes to the current folder and names the program after the source file, so `src/main.ts` becomes `main`, or `main.exe` for Windows.

If you pass more than one of the release options, the last one counts.

## Portable programs

Programs run on any computer of their [platform](../platforms/), on Intel and AMD processors from about 2009 on. With `--native`, they may only run on the same CPU or a newer one.

## Exit codes

`trust build` exits with 0 when it succeeds and 1 when it fails. A finished program exits with 0 or the code it passes to `exit`, and one that stops with a panic exits with 1. A [leak report](../memory/#finding-mistakes) does not change the exit code.

`trust run` exits with 1 if the program does not compile, and otherwise with the exit code of the program.
