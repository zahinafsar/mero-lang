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

A `cli` case can pass text to the program with `#stdin {`. If a behavior case imports other files, they sit in a folder with the same name as the case.

GitHub runs the suite for every pull request and every push to `main`.

## Change the library

The library is written in trust and sits in `library`. Its system calls are in `runtime`. A function declared there with `declare function readText(...)` calls `trust_read_text` in C++.

When you add or change a function, update `lib/trust.d.ts` as well, so editors know it.

## Publish a release

Change the number in the `VERSION` file and push it to `main`. GitHub builds the compiler with LLVM included, runs the tests, creates the tag and publishes the download. Pushes that do not change the version release nothing.

Before 1.0, raise the last number for fixes (`0.1.1`) and the middle one for new features or breaking changes (`0.2.0`). A version with a suffix, such as `0.2.0-beta.1`, is published as a prerelease. The install script skips prereleases unless you name one.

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

Six cases fail there, because a browser has no files, processes or signals: `child_processes`, `files`, `signals_and_time`, `library_error_uncaught`, `library_result_leak` and `line_view_kept`.

The website works without it, except for the playground.

## Work on this website

The site is in the `site` folder and needs Node 24:

```sh
cd site
npm install
npm run dev
```
