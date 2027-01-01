---
title: Command line
description: Every option of the trust command.
---

```sh
trust run <file.tr> [options] [-- <program arguments>]
trust build <file.tr> [options]
trust check [files or folders]
trust test [files or folders] [--filter <text>]
trust fmt [files or folders] [--check]
trust lsp
trust --version
```

`trust run` compiles a program, runs it, and leaves no file behind. Everything after `--` goes to the program as its [arguments](../processes/#arguments-and-exit-codes).

`trust build` compiles a `.tr` file, and every file it [imports](../modules/), into one program. Files that end in `.ts` work too.

| Option | Effect |
|---|---|
| `-o <path>` | Where to write the program. Only for `trust build` |
| `--release` | Optimize for speed |
| `--release-fast` | Optimize for speed and drop array bounds checks |
| `--profile` | Optimize for speed and keep line numbers for a [profiler](../profiling/) |
| `--native` | Tune for the CPU of this machine |
| `--target <name>` | Build for another [platform](../platforms/) |
| `--library <kind>` | Build a [C library](../c-libraries/#call-trust-from-c), `static` or `shared`. Only for `trust build` |
| `--library-path <folder>` | Also look for C libraries in this folder |
| `--link <file>` | Add a C object file or library |

Without `-o`, `trust build` writes to the current folder and names the program after the source file, so `src/main.tr` becomes `main`, or `main.exe` for Windows.

If you pass more than one of the release options, the last one counts.

## Check

`trust check` looks for mistakes without building anything. It shows every error, and these warnings:

- A variable, import, function, class or type that is never used. Start the name with `_` to keep it
- Code that can never run
- An array or object that is created and never freed

Without a path it checks every `.tr` file below the current folder. It skips hidden folders and `node_modules`.

`trust build` shows the same warnings. `trust run` does not.

## Format

`trust fmt` rewrites files with the standard indentation and spacing, and prints the names of those it changed. It keeps your line breaks and comments.

`trust fmt --check` changes nothing. It prints the names of files that are not formatted and exits with 1 if there are any.

## Test and edit

`trust test` runs the files that end in `.test.tr`. See [Testing](../testing/).

`trust lsp` starts the language server. Your [editor](../editor-setup/) runs it for you.

## Portable programs

Programs run on any computer of their [platform](../platforms/), on Intel and AMD processors from about 2009 on. With `--native`, they may only run on the same CPU or a newer one.

## Exit codes

`trust build` and `trust check` exit with 0 when they succeed and 1 when they find an error. Warnings do not count. A finished program exits with 0 or the code it passes to `exit`, and one that stops with a panic exits with 1. A [leak report](../memory/#finding-mistakes) does not change the exit code.

`trust run` exits with 1 if the program does not compile, and otherwise with the exit code of the program.
