---
title: Platforms
description: Building programs for macOS, Linux, Windows and WebAssembly from any computer.
---

`--target` builds for another platform. Nothing else has to be installed:

```sh
trust build main.ts --target linux-x64
```

| Target | Runs on |
|---|---|
| `macos-arm64` | macOS 13.3 or later, Apple silicon |
| `macos-x64` | macOS 13.3 or later, Intel |
| `linux-x64`, `linux-arm64` | Any Linux |
| `linux-x64-gnu`, `linux-arm64-gnu` | Linux with glibc 2.31 or later |
| `windows-x64` | Windows 10 or later |
| `wasm` | WebAssembly hosts with WASI preview 1 |

Without `--target`, trust builds for the computer it runs on.

`trust run` works with every target that this computer can run. On a Mac with Apple silicon, that includes `macos-x64` if Rosetta is installed.

## Linux

Programs for `linux-x64` and `linux-arm64` are fully static. They need no libraries, not even the C library, so one file runs on every distribution and in an empty container.

The `-gnu` targets use the C library of the system. They are for programs that use C libraries installed on Linux, and for shared libraries. On Linux, trust picks them by itself if a program imports a C library or is built with `--library` or `--link`, unless you pass `--target`.

TLS uses the certificates of the system. In an empty container there are none, so add them or pass a file as `authorities`.

## Windows

- Paths from the [library](../files/) use `/`, which Windows accepts. `trust:path` also understands `\` and drives such as `C:`.
- The only [signal](../processes/) a program can receive is `SIGINT`, from Ctrl-C. Stopping another program ends it at once.
- `setMode` can only make a file read-only or writable.
- A server with thousands of open connections is slower than on macOS and Linux.

## WebAssembly

`--target wasm` writes a `.wasm` file for hosts such as Node, Deno or Wasmtime:

```sh
trust build main.ts --target wasm
wasmtime main.wasm
```

Threads, sockets and other programs do not exist there. Importing `trust:net`, `trust:tls`, `trust:http` or `trust:crypto` is a compile error, starting a thread panics, and starting a program throws a `SystemError`. Files work in the folders that the host opens.

With `--library shared`, the exported functions can be called from JavaScript. Call `_initialize` first. A `number64` is a `bigint` there.

The [playground](../../playground/) uses its own, smaller compiler.
