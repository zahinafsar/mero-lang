---
title: Command line
description: Every option of the mero command.
---

```sh
mero run <file.mero> [options] [-- <program arguments>]
mero build <file.mero> [options]
mero check [files or folders]
mero test [files or folders] [--filter <text>]
mero fmt [files or folders] [--check]
mero lsp
mero --version
```

`mero run` compiles a program, runs it, and leaves no file behind. Everything after `--` goes to the program as its [arguments](../processes/#arguments-and-exit-codes).

`mero build` compiles a `.mero` file, and every file it [imports](../modules/), into one program. Files that end in `.ts` work too.

| Option | Effect |
|---|---|
| `-o <path>` | Where to write the program. Only for `mero build` |
| `--release` | Optimize for speed |
| `--release-fast` | Optimize for speed and drop array bounds checks |
| `--profile` | Optimize for speed and keep line numbers for a [profiler](../profiling/) |
| `--native` | Tune for the CPU of this machine |
| `--target <name>` | Build for another [platform](../platforms/) |
| `--library <kind>` | Build a [C library](../c-libraries/#call-mero-from-c), `static` or `shared`. Only for `mero build` |
| `--library-path <folder>` | Also look for C libraries in this folder |
| `--link <file>` | Add a C object file or library |

Without `-o`, `mero build` writes to the current folder and names the program after the source file, so `src/main.mero` becomes `main`, or `main.exe` for Windows.

If you pass more than one of the release options, the last one counts.

## Check

`mero check` looks for mistakes without building anything. It shows every error, and these warnings:

- A variable, import, function, class or type that is never used. Start the name with `_` to keep it
- Code that can never run
- An array or object that is created and never freed

Without a path it checks every `.mero` file below the current folder. It skips hidden folders and `node_modules`.

`mero build` shows the same warnings. `mero run` does not.

## Format

`mero fmt` rewrites files with the standard indentation and spacing, and prints the names of those it changed. It keeps your line breaks and comments.

`mero fmt --check` changes nothing. It prints the names of files that are not formatted and exits with 1 if there are any.

## Test and edit

`mero test` runs the files that end in `.test.mero`. See [Testing](../testing/).

`mero lsp` starts the language server. Your [editor](../editor-setup/) runs it for you.

## Portable programs

Programs run on any computer of their [platform](../platforms/), on Intel and AMD processors from about 2009 on. With `--native`, they may only run on the same CPU or a newer one.

## Exit codes

`mero build` and `mero check` exit with 0 when they succeed and 1 when they find an error. Warnings do not count. A finished program exits with 0 or the code it passes to `exit`, and one that stops with a panic exits with 1. A [leak report](../memory/#finding-mistakes) does not change the exit code.

`mero run` exits with 1 if the program does not compile, and otherwise with the exit code of the program.
