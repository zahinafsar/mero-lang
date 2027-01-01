---
title: Contributing
description: Build the compiler, run the tests and publish a release.
---

The compiler is written in C++ with a hand-written parser, and uses LLVM to generate code. [Build it from source](../installation/#build-from-source) first.

## Run the tests

```sh
make test
```

Run only some of them by name:

```sh
make test FILTER=errors/const
```

| Folder | Checks |
|---|---|
| `test/behavior` | Programs with expected output, in every build mode |
| `test/errors` | The position and message of each compile error |
| `test/safety` | Panics, leak reports, and what each build mode does |
| `test/cli` | Options, output files and exit codes |

Pass `--target` to test programs for another platform, and `--launcher` with the command that starts them:

```sh
python3 test/run.py --target wasm --launcher "node --no-warnings --stack-size=8000 $PWD/test/wasi.mjs"
```

A `cli` case can pass text to the program with `#stdin {`. If a behavior case imports other files, they sit in a folder with the same name as the case.

A case with other output on Windows has a second file, such as `paths.windows.out`.

GitHub runs the suite on macOS, Linux and Windows for every pull request and every push to `main`.

The language server and the trust tests have their own commands. `make test` runs them too:

```sh
python3 test/server.py
./build/trust test examples
```

## Work on the editor extension

The VS Code extension is in the `editor` folder and needs Node 24. It only starts `trust lsp`; the language server itself is `src/server.cpp`.

```sh
cd editor
npm install
npm run package
```

This writes `trust-lang.vsix`. `editor/test/index.js` tests it inside VS Code, started with `--extensionDevelopmentPath` and `--extensionTestsPath`.

## Change the library

The library is written in trust and sits in `library`. Its system calls are in `runtime`. A function declared there with `declare function readText(...)` calls `trust_read_text` in C++.

When you add or change a function, update `lib/trust.d.ts` as well, so editors know it.

## Build the platform files

A program for another platform needs the trust runtime, OpenSSL and the C library of that platform. They sit in `build/platforms`. `platforms/build.py` builds them on a Mac with [Zig](https://ziglang.org/download/) 0.17.1, which brings the headers and C libraries of all platforms:

```sh
python3 platforms/build.py --zig zig --strip /opt/homebrew/opt/llvm@22/bin/llvm-strip \
  --work build/platform-work --output build/platforms
```

Add names such as `linux-x64` to build only those. Run it again after a change in `runtime`. On a Mac, `make` alone is enough for programs that run on the same Mac.

## Publish a release

Change the number in the `VERSION` file and push it to `main`. GitHub builds the compiler for every platform with LLVM included, runs the tests, creates the tag and publishes the downloads. Pushes that do not change the version release nothing.

Before 1.0, raise the last number for fixes (`0.1.1`) and the middle one for new features or breaking changes (`0.2.0`). A version with a suffix, such as `0.2.0-beta.1`, is published as a prerelease. The install scripts use the newest full release. As long as there is none, they use the newest prerelease.

## Build the playground

The [playground](../../playground/) runs the compiler in the browser. `wasm/build.sh` builds it and only needs [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) 7:

```sh
./wasm/build.sh
```

LLVM is too large to download with a web page, so this version does not contain it. `src/codegen.cpp` is the same, but it is compiled against `wasm/backend.hpp`, which offers the part of the LLVM interface that trust uses and writes WebAssembly directly. If you use a new LLVM function in `src/codegen.cpp`, add it there too. All checks work in the playground, but programs are not optimized, so measure speed with the normal compiler.

The same tests run against this version of the compiler:

```sh
python3 test/run.py --compiler wasm/trust.mjs behavior errors safety
```

Cases that need files, processes, signals, threads, servers, cryptography or C libraries fail there, because a browser does not have them.

The website works without it, except for the playground.

## Work on this website

The site is in the `site` folder and needs Node 24:

```sh
cd site
npm install
npm run dev
```
