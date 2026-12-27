# trust: project memory

Context for anyone (or any AI session) picking this project up. Update it when a decision, milestone or known gap changes.

Last updated: 2026-12-27

## Goal

A compiled language that looks like TypeScript. `trust build main.ts` produces a native binary. Fastest possible output is the priority. It should eventually suit CLI tools, servers and systems code. CLI tools come first.

## Decisions made by the user

| Topic | Decision |
|---|---|
| Syntax | All existing TypeScript syntax must be supported eventually, plus extra features |
| Dynamic features | Typed code first. `any`, `eval` and similar give "not supported yet" and come later |
| Memory | Manual, following Zig. No garbage collector, no inferred ownership |
| Freeing and temporaries | Follow Zig |
| Mixed number types | Follow Zig: lossless widening is automatic, narrowing is explicit |
| Overflow | Crash in debug, wrap in release |
| Allocation | Plain code (`a + b`, `[1, 2]`) uses a current default allocator that can be swapped for an arena (confirmed 2026-12-27) |
| Cleanup | Both `defer` and `using`. `errdefer` waits for error handling (confirmed 2026-12-27) |
| Strings | UTF-8. `.length` and indexing count bytes, unlike TypeScript (chosen 2026-12-27 over UTF-16) |
| Objects | `const b = a` shares the object, for `{ ... }` and classes, as in TypeScript. Each one is allocated and freed with `using`, `free` or an arena (confirmed 2026-12-27) |
| Closures | A function written directly as an argument lives on the stack and needs no freeing. A stored or returned closure is allocated and must be freed. Debug builds panic if a stack closure is used too late (confirmed 2026-12-27) |
| Class cleanup | `free` and `using` call an optional `dispose()` method first. Freeing an arena does not (confirmed 2026-12-27) |
| Bounds checks | `--release` keeps them, `--release-fast` removes them |
| Compiler language | C++ with our own hand-written parser (Rust with oxc was considered and dropped) |
| Backend | LLVM (Cranelift and generating C were considered and dropped) |
| First platform | macOS arm64 only |
| Marketing | Present trust as its own new language. Never brand it as TypeScript on the site, in the docs or in the README intro |
| Site look | Yellow and black, own layout that must not look like a copy of deno.com |
| Logo | Same style as the TypeScript logo but with Tr (small r): yellow `#ebcf47` rounded square, black `#1c1a17` letters bottom right, colors swapped on yellow backgrounds and in the favicon, glossy 3D finish (`site/src/components/Mark.astro`, `site/public/favicon.svg`) |

An older "strict TypeScript subset only" rule was dropped on 2026-12-17. Do not bring it back.

## Proposed, not explicitly confirmed by the user

1. Files stay `.ts` for now. A custom extension comes with an editor plugin.

## Status

- [x] **Milestone 1, core:** numbers, booleans, functions, `if`, loops, `console.log`, sized number types
- [x] **Milestone 2, memory:** allocators, `defer`, `using`, strings, arrays, reports for leaks, double frees and use-after-free. Left over: `errdefer` and allocators written in trust
- [x] **Milestone 3, types:** objects, interfaces, enums, classes, closures, destructuring, `switch`. Left over: optional parameters and properties, which need `undefined`
- [ ] **Milestone 4, full typing:** generics, unions, narrowing, errors, modules
- [ ] **Milestone 5, CLI library:** files, args, env, process. First useful release
- [ ] **Milestone 6, developer tools:** debug info, language server, formatter, test runner
- [ ] **Milestone 7, platforms:** C interop, Linux, Windows, cross-compilation
- [ ] **Milestone 8, servers:** threads, async, networking, HTTP
- [ ] **Milestone 9, ecosystem:** packages, remaining TypeScript, dynamic features
- [ ] **Milestone 10, production ready:** 1.0

`README.md` holds the full task list. Tick items there as they land. The split of milestones 6 to 10 is proposed, not confirmed by the user.

Milestone 1 builds, both examples give the expected results in debug and release, and the four benchmarks match Rust and Node output. The test suite follows Zig's `test` directory. On 2026-12-27, after milestone 3, all 770 cases passed. The behavior programs were clean under address and undefined behavior sanitizers and under the macOS guard allocator. 480 random programs with classes, closures and sorting gave the same output as Node in all three build modes, apart from a few that trust refuses by design (a captured variable without an initial value).

## Build and use

```
make
./build/trust build examples/hello.ts -o hello --release
```

Options: `-o <path>`, `--release`, `--release-fast`, `--native`. Debug is the default.

Needs Homebrew `llvm@22` at `/opt/homebrew/opt/llvm@22` and Apple clang. CMake is not used. Compiled programs target macOS 13.3 and the M1 unless `--native` is passed.

## Code layout

| Path | Role |
|---|---|
| `src/lexer.cpp` | Text to tokens |
| `src/parser.cpp`, `src/ast.hpp` | Tokens to syntax tree, with "not supported yet" errors |
| `src/checker.cpp` | Type checking, inference, number conversions, initialization order |
| `src/types.cpp` | Type names, widths, widening rules |
| `src/codegen.cpp` | Syntax tree to LLVM IR, optimization, object file |
| `src/main.cpp` | Command line and linking |
| `runtime/memory.cpp` | Allocators, the debug memory tracker, panics, stack overflow detection |
| `runtime/runtime.cpp` | Printing, string and array operations, number parsing, power. Both are linked into every program as `build/runtime.o` |
| `lib/trust.d.ts`, `tsconfig.json` | Editor support for the new number types |
| `test/` | Test cases and `run.py`, the runner behind `make test` |
| `.github/workflows/` | `ci.yml` tests, `release.yml` publishes on `v*` tags, `site.yml` deploys the website |
| `site/` | Marketing page, docs and `install.sh`. Astro, hosted on GitHub Pages |
| `examples/`, `benchmarks/` | Sample programs, and matching trust and Rust benchmarks |

There is no separate typed IR yet: codegen works directly from the checked syntax tree.

## Language details already implemented

- Types: `number` (64-bit float), `number8` to `number64`, `unumber8` to `unumber64`, `float32`, `boolean`, `string`, `T[]`, `Slice<T>`, `FixedArray<T, N>`, `Allocator`.
- Convert with `number32(x)` and similar, or `Number(x)`.
- Number literals adapt to the type around them, and it is a compile error if they do not fit.
- Integer division truncates. Integer division by zero panics in every build mode.
- `**` works only on `number` and `float32`. `>>>` is rejected on signed sized types.
- Shift amounts wrap at the type's width. `number` bitwise operators follow JavaScript's 32-bit rules.
- Conditions, `switch`, labels, `var`, the comma operator and destructuring follow JavaScript, except that each `switch` case has its own scope.
- A captured variable must have an initial value. The checker tracks unassigned variables and fields with `Flow`.
- Classes, interfaces, types and enums exist only at the top level.
- Recursive functions need a return type. Other return types can be inferred.
- A top-level call that could use a global before it is declared is a compile error.

## Memory design

- `T[]` is a pointer to a 32-byte header (data, length, capacity, allocator), so arrays are shared by reference as in TypeScript. A `string` is a pointer and a length. `Slice<T>` has the same layout. `FixedArray` is stored inline and copied on assignment.
- `slice`, `trim`, `text[i]`, `view` and the parts from `split` point into the original and allocate nothing. Freeing one is an error.
- Joining, templates, `String(x)`, `replace`, `join` and `split` allocate. `a + b + c` and templates allocate once.
- Text made only to be printed, joined or compared is freed by the compiler. Printing a joined string does not allocate at all. Text returned by the user's own functions is not freed automatically.
- Empty strings never allocate, and freeing one does nothing.
- `free(text)` uses the current allocator. Arrays remember theirs.
- Debug builds track every block, keep freed memory aside (up to 64 MB) and check each access. Leaks are reported on exit without changing the exit code.
- `.length`, `indexOf`, `push` and `charCodeAt` are `number`, but adapt to an integer type when the range always fits. That is why `i < a.length` is an integer comparison. Lengths stop at 2^30 - 1 so that `a.length + 1` still fits `number32`.
- Array pointers must be marked dereferenceable, aligned and nonnull in LLVM. Without the alignment, length reads stay inside loops and matrix code runs 4 times slower.

## Object, class and closure design

- An object is a plain pointer without a header. Fields are ordered by alignment, then name. Derived classes put base fields first.
- Classes get a method table pointer only if they are part of an inheritance chain. Slot 0 is `dispose`. Methods nobody overrides are called directly.
- An interface value is a plain pointer until something with a different shape is converted to that interface anywhere in the program (`Shape::isDynamic`). Then it is an object pointer plus a table of field offsets and methods.
- `finishShapes` in the checker decides which shapes are equal and which are dynamic, after everything is checked.
- A function value is a code pointer plus an environment pointer. Functions that capture nothing have a null environment.
- Captured variables that never change are copied. Changed ones are passed by address, or moved to a counted box if any kept closure uses them (`Variable::isBoxed`). Writing to an element of a `FixedArray` counts as a change.
- Closures passed directly as arguments use the stack in release builds. Debug builds allocate and track them to catch late use.
- A closure kept by a known function is a compile error (`keptSites`). Through a function value or interface it is only caught in debug.
- Functions with default values take a hidden argument count.
- `map` and `sort` are generated inline, so the callback can be inlined. `sort` is a stable merge sort that merges from both ends. If the two ends do not meet because the comparison is inconsistent, it merges again one step at a time, so no value is lost.
- Arrays made in the middle of a call chain are freed by the compiler (`ownsArray`).

## Known gaps

- Objects are freed with the current allocator, not the one that made them. Debug builds catch a mismatch.
- A base constructor that calls an overridden method sees unset derived fields.
- A getter cannot satisfy an interface property, and `Dog[]` is not accepted as `Animal[]`.
- Default values are lost when a function is stored under a function type.
- Methods as values, default values in destructuring, `push(...list)`, rest parameters in function types and enum reverse lookup are not supported yet.
- `sort` takes about twice as long as Rust's.

- Release builds detect neither use after free, double free nor leaks.
- A view of a local `FixedArray` that escapes in any way other than a direct `return` is not caught.
- A stack overflow panic has no source position.
- Printing arrays, `array.slice`, `parseInt`, `parseFloat` and `toFixed` are not supported yet.
- Editors report errors on `defer`.
- No dedicated pass turns plain `number` counters into integers. Use `number32` in hot loops.
- Editors treat every sized type as `number`, so only the compiler reports missing conversions.

## Benchmarks (2026-12-17, M3 Pro)

Median times. 7 runs for trust and Rust, 3 for Node. trust `--release` on LLVM 22, Rust `opt-level=3` on LLVM 23.

| Program | trust | Rust | Node |
|---|---|---|---|
| fib | 2636 ms | 2751 ms | 7538 ms |
| primes | 901 ms | 846 ms | 1409 ms |
| collatz | 1194 ms | 1194 ms | 18763 ms |
| mandelbrot | 1282 ms | 1277 ms | 1315 ms |

These cover only math, loops and calls.

Memory benchmarks, 2026-12-27, same machine on battery in Low Power Mode, median of 5. Do not compare them with the table above.

| Program | trust | Rust |
|---|---|---|
| sieve | 1551 ms | 1322 ms |
| matrix | 683 ms | 689 ms |
| push | 463 ms | 455 ms |
| strings | 858 ms | 930 ms |
| arena (strings with an arena) | 701 ms | |
| shapes (virtual calls) | 555 ms | 547 ms |
| trees (objects) | 608 ms | 599 ms |
| callbacks (map, filter, reduce) | 613 ms | 563 ms |
| sort | 571 ms | 275 ms |

## Releases

- `make STATIC=1` links LLVM and zstd into the compiler, so users do not need Homebrew. They still need Apple's command line tools for linking.
- Release binaries need macOS 15, because Homebrew's static LLVM is built for the runner's macOS version.
- Binaries are signed ad hoc, not notarized.
- The workflows and static build were written on 2026-12-27 and have not been run yet.
- When a feature lands, update `site/src/content/docs/status.md` and the language pages.

## Working rules

- No comments in code and no em dashes anywhere.
- `if`/`else` instead of ternaries. Always use braces.
- No AI credit in commits.
- Do not run, build or test unless the user asks.
