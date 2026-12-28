# trust: project memory

Context for anyone (or any AI session) picking this project up. Update it when a decision, milestone or known gap changes.

Last updated: 2026-12-28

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
| Cleanup | Both `defer` and `using`. `errdefer` runs only when an error leaves the block (confirmed 2026-12-27) |
| Strings | UTF-8. `.length` and indexing count bytes, unlike TypeScript (chosen 2026-12-27 over UTF-16) |
| Objects | `const b = a` shares the object, for `{ ... }` and classes, as in TypeScript. Each one is allocated and freed with `using`, `free` or an arena (confirmed 2026-12-27) |
| Closures | A function written directly as an argument lives on the stack and needs no freeing. A stored or returned closure is allocated and must be freed. Debug builds panic if a stack closure is used too late (confirmed 2026-12-27) |
| Class cleanup | `free` and `using` call an optional `dispose()` method first. Freeing an arena does not (confirmed 2026-12-27) |
| Bounds checks | `--release` keeps them, `--release-fast` removes them |
| Compiler language | C++ with our own hand-written parser (Rust with oxc was considered and dropped) |
| Backend | LLVM (Cranelift and generating C were considered and dropped) |
| Errors | TypeScript `throw`, `try` and `catch`. Inside, a function that can throw returns an extra error value, as in Zig. No stack unwinding. `defer`, `using` and `errdefer` all run. Decided and built 2026-12-28 |
| What can be thrown | Only `Error` and classes that extend it (chosen 2026-12-28) |
| Who frees an error | The `catch` block, unless it throws the error again (chosen 2026-12-28) |
| A wrong `as` | Checked when the program runs, panics in every build (chosen 2026-12-28) |
| First platform | macOS arm64 only |
| Marketing | Present trust as its own new language. Never brand it as TypeScript on the site, in the docs or in the README intro |
| Site look | Yellow and black, own layout that must not look like a copy of deno.com |
| Logo | Same style as the TypeScript logo but with Tr (small r): yellow `#ebcf47` rounded square, black `#1c1a17` letters bottom right, colors swapped on yellow backgrounds and in the favicon, glossy 3D finish (`site/src/components/Mark.astro`, `site/public/favicon.svg`) |

An older "strict TypeScript subset only" rule was dropped on 2026-12-17. Do not bring it back.

## Proposed, not explicitly confirmed by the user

1. Files stay `.ts` for now. A custom extension comes with an editor plugin.
2. Generics make one compiled copy per set of type arguments (built this way on 2026-12-28).

## Status

- [x] **Milestone 1, core:** numbers, booleans, functions, `if`, loops, `console.log`, sized number types
- [x] **Milestone 2, memory:** allocators, `defer`, `using`, strings, arrays, reports for leaks, double frees and use-after-free. Left over: allocators written in trust
- [x] **Milestone 3, types:** objects, interfaces, enums, classes, closures, destructuring, `switch`
- [x] **Milestone 4, full typing:** unions, narrowing, generics, modules, errors, tuples, casts, type operators, overloads, iterators, generators, `Map` and `Set`
- [ ] **Milestone 5, CLI library:** files, args, env, process. First useful release
- [ ] **Milestone 6, developer tools:** debug info, language server, formatter, test runner
- [ ] **Milestone 7, platforms:** C interop, Linux, Windows, cross-compilation
- [ ] **Milestone 8, servers:** threads, async, networking, HTTP
- [ ] **Milestone 9, ecosystem:** packages, remaining TypeScript, dynamic features
- [ ] **Milestone 10, production ready:** 1.0

`ROADMAP.md` holds the full task list and the known gaps. `README.md` is a short public landing page: no task lists, measurement notes or release process. Tick items there as they land. The split of milestones 6 to 10 is proposed, not confirmed by the user.

Milestone 1 builds, both examples give the expected results in debug and release, and the four benchmarks match Rust and Node output. The test suite follows Zig's `test` directory. On 2026-12-27, after milestone 3, all 770 cases passed. The behavior programs were clean under address and undefined behavior sanitizers and under the macOS guard allocator. 480 random programs with classes, closures and sorting gave the same output as Node in all three build modes, apart from a few that trust refuses by design (a captured variable without an initial value).

On 2026-12-28, after unions, generics and modules, all 795 cases passed, also with a compiler built with the address and undefined behavior sanitizers. The behavior programs were clean with a sanitized runtime and under the macOS guard allocator. In the last run of 520 random multi-file programs, all 398 that trust accepted matched Node in the three build modes. The other 122 were refused. In an earlier batch, TypeScript accepted 51 of 79 refused programs, mostly in branches that contradict an earlier check. The random programs, and the tests written while chasing them, exposed several wrong results and one crash in union handling, all fixed. The benchmarks were built with the compiler before and after this work: every difference was within 3 percent, except `primes`, which was 6 percent faster, probably noise.

Later on 2026-12-28, after the rest of milestone 4, all 867 cases passed. The compile error cases and every behavior program were clean with a sanitized compiler. With a sanitized runtime only `safety/out_of_memory` failed, because the sanitizer itself refuses the huge allocation. The behavior programs and 30 random programs were clean under the guard allocator. 420 random programs with errors, generators, tuples, `Map` and `Set` ran against Node in all three modes: one differed (`-0` as a `Set` value, fixed). The benchmarks built before and after gave the same times within noise (`push` was 10 percent slower in one run and equal when repeated).

## Build and use

```
make
./build/trust run examples/hello.ts
./build/trust build examples/hello.ts -o hello --release
```

`trust run main.ts` builds into a temporary folder, runs the program, passes its exit code on (128 plus the signal number if a signal stopped it) and deletes the folder. There is no short `trust main.ts` form (user's choice). Added 2026-12-28, not built or tested yet.

Options: `-o <path>`, `--release`, `--release-fast`, `--native`. Debug is the default.

Needs Homebrew `llvm@22` at `/opt/homebrew/opt/llvm@22` and Apple clang. CMake is not used. Compiled programs target macOS 13.3 and the M1 unless `--native` is passed.

## Code layout

| Path | Role |
|---|---|
| `src/lexer.cpp` | Text to tokens |
| `src/modules.cpp` | Finds and loads imported files, and decides the order they run in |
| `src/parser.cpp`, `src/ast.hpp` | Tokens to syntax tree, with "not supported yet" errors |
| `src/checker.cpp` | Type checking, inference, number conversions, initialization order |
| `src/prelude.hpp` | Built-in classes and types written in trust: `Error`, `Map`, `Set`, `Generator`, `Partial` and others |
| `src/types.cpp` | Type names, widths, widening rules |
| `src/codegen.cpp` | Syntax tree to LLVM IR, optimization, object file |
| `src/main.cpp` | Command line and linking |
| `runtime/memory.cpp` | Allocators, the debug memory tracker, panics, stack overflow detection |
| `runtime/runtime.cpp` | Printing, string and array operations, number parsing, power. Both are linked into every program as `build/runtime.o` |
| `lib/trust.d.ts`, `tsconfig.json` | Editor support for the new number types |
| `test/` | Test cases and `run.py`, the runner behind `make test` |
| `.github/workflows/` | `ci.yml` tests, `release.yml` publishes when `VERSION` on `main` has no tag yet, `site.yml` deploys the website |
| `wasm/` | The playground compiler: `build.sh`, its entry point, the backend that replaces LLVM, the extra runtime parts for wasm, and Node wrappers used by the tests |
| `site/src/playground/` | The playground page: editor, workers and example programs |
| `site/` | Marketing page, docs and `install.sh`. Astro, hosted on GitHub Pages |
| `book/` | A simple book about the design and implementation, as of milestone 3 |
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
- Classes, interfaces, types, enums and generic functions exist only at the top level.
- Recursive functions need a return type. Other return types can be inferred.
- A top-level call that could use a global before it is declared is a compile error.

## Playground

- `site/playground` runs the real compiler in the browser, about 430 KB compressed. The user wants it to load fast, support every feature, and stay under 1 MB (2026-12-28). The first version contained LLVM and wasm-ld and was 7.5 MB.
- There is no LLVM in it. `src/codegen.cpp` is compiled against `wasm/backend.hpp`, a small stand-in for the LLVM classes it uses. `wasm/builder.cpp` creates the instructions and `wasm/backend.cpp` writes wasm. A new LLVM call in `src/codegen.cpp` must be added there.
- The backend rebuilds structured control flow from the dominator tree and uses a dispatch loop when a loop has two entries, which happens in generators. A generator becomes a function that creates a frame and a body function that switches on a saved state.
- It has no optimizer. Release programs ran at 0.4 to 3.1 times the time of the LLVM version on 2026-12-28, mostly 1 to 2.
- `__EMSCRIPTEN__` selects the wasm code in `src/codegen.cpp`. The CLI has no wasm option.
- Pointers are 4 bytes on wasm. Method and interface tables pad every slot to 8 bytes (`tableType`, `padSlots`), because `loadTableSlot` steps by 8.
- The page is laid out like VS Code (user, 2026-12-28): file tree, editor tabs, terminal. The terminal accepts `trust run`, `ls`, `cat` and `clear`.
- `wasm/build.sh` links the runtime once into `runtime.wasm`, embedded in the compiler. The backend appends the program's types, functions, table entries and data to it, so no linker is needed. Program data sits at the runtime's `__heap_base`, and `trust_run` reserves it with `sbrk`. Programs import only WASI calls, implemented in `site/src/playground/program.ts`.
- The compiler and the running program use separate workers, so Stop can end a program without loading the compiler again.
- The editor is CodeMirror 6. Monaco was tried on 2026-12-28 and dropped because it was too heavy. The page HTML already contains the first file and the tree, so code shows before any script loads, and `loader.ts` starts the compiler download before the editor loads.
- `wasm/build.sh` writes to `site/public/playground`, which is not committed. `site.yml` builds it.
- `python3 test/run.py --compiler wasm/trust.mjs behavior errors safety` tests it. The `cli` cases are only for the native compiler.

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

## Union, generic and module design

- A union is `{i64 tag, i64, i64}`. Tags are given out once per type for the whole program (`tagOf`), 0 is `undefined` and 1 is `null`, so zeroed memory means `undefined` and a wider union needs no new tag. A literal always uses the tag of its base type.
- `T[]`, `Allocator` or a class combined with only `null` or `undefined` is a plain nullable pointer. A union of literals with one base type is lowered as that base type.
- Narrowing lives in `Flow.narrowed`, keyed by variable and property path. A narrowed read is a `CastExpression` that is checked when the program runs, because a call or closure can change the value after the check.
- The parser records which names a loop assigns, so the checker can forget those narrowings when the loop starts.
- A class value can sit in a union under the tag of a base class. `convertDowncast` looks at the real class through its method table.
- A generic declaration keeps its tokens (`Blueprint`). Each new set of type arguments parses them again into its own syntax tree, with `Bindings` from parameter names to types.
- Instances that never stop growing are a compile error: 100 levels deep, 200 levels of nesting in the name, or a name over 5000 characters.
- Every `Span` holds a file index. Type names are looked up in the file their span points to, so generic code works when used from another file.
- An imported name is a `Symbol` with an `alias`. `ns.name` turns into an identifier called `ns.name`.
- Files run in JavaScript order. Files reached only through `import type` are checked but never run.
- For panics, all files share one line numbering, and `printSite` in the runtime turns it back into a file and line.
- `import` finds `./x.ts`, then `./x/index.ts`.

## Error, tuple, iterator and generator design

- The prelude is a hidden file called `<built-in>`. Names fall back to it. Errors inside it are shown at the user's code (`placeErrors`), and debug leak reports hide its lines when the user's own lines explain the leak.
- A function that can throw returns `{T, ptr}`. `finishThrows` finds these functions by repeating until nothing changes. There is no unwinding.
- A tuple is an LLVM struct passed by value and cannot be changed. Indexing one by a variable, looping over it or calling an array method turns it into a `FixedArray` first (`openTuple`).
- `as` on a union, class or interface emits a check (`emitAssertion`).
- `for...of` frees the iterator, and the iterable too if it was created in the loop header (`CallExpression::isFresh`).
- `Map` and `Set` keep insertion-ordered arrays plus an open-addressing table. They do not compact while an iterator is open. They do not own keys or values. `-0` is stored as `0`.
- Generators are LLVM coroutines. Their state is in the prelude `Generator` object. Freeing one resumes it with `isClosing`, so `finally`, `defer` and `using` run. The object comes from `trust_create_generator`, which must not have noalias attributes, or release builds lose the value passed to `next`.
- An overload's result is cast from the body's type and checked when the program runs.
- A tight generator loop took 0.27 s of CPU time for 100 million values, against 1.65 s in Node. `%` on `number` is much slower than in Node (2.7 s against 0.2 s for 100 million): not looked into.

## Known gaps

- Errors have no `cause` or `stack`, and `catch` cannot destructure. An error freed through an interface type leaks its message.
- Tuples have no optional or rest elements. A class cannot be combined with `&`. `Record<string, T>` is refused in favour of `Map`.
- `Map` and `Set` keys cannot be tuples, slices, `FixedArray`, functions or allocators.
- Generators: no `throw()`, no outer variables in nested ones, no rest parameters, no `yield` in `defer` or `finally`, and `yield*` does not pass sent values on. One with a return type cannot be passed as `Iterable<T>`.
- Arrays cannot be passed as `Iterable<T>`. `Array.from` takes one argument.
- Overloads cannot have type parameters or sit in interfaces.
- `any`, `unknown` and `Number.isNaN` are not supported.

- `const x = "a"` has type `string`, not `"a"`.
- Optional methods, optional parameters in function types, `void` or `FixedArray` in a union, and assigning to a property of a union are not supported.
- Passing `undefined` for a parameter with a default value is a compile error.
- `flag ? 1 : "a"` and `count || "a"` need a union type written around them. `return flag ? 1 : "a"` works, `const x = flag ? 1 : "a"` does not.
- An object without an optional property does not convert to an interface that has one. Object literals do.
- `instanceof` does not work on a value typed as an interface or with a generic class.
- `.length` on a union such as `string | number[]` needs narrowing first, and so do methods, unless a shared base class has them.
- In a branch that contradicts an earlier check, TypeScript treats the value as `never` and accepts anything. trust reports an error.
- Generic arrow functions, nested generic functions, generic methods in interfaces, overriding generic methods, and static fields in generic classes are not supported.
- A top-level `var` cannot be used inside a function.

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

All other benchmarks, 2026-12-28, same machine on battery in Low Power Mode, median of 5, runs interleaved with Rust. Do not compare them with the table above.

| Program | trust | Rust |
|---|---|---|
| sieve | 1493 ms | 1221 ms |
| matrix | 678 ms | 680 ms |
| push | 424 ms | 415 ms |
| strings | 882 ms | 913 ms |
| arena (strings with an arena) | 693 ms | |
| shapes (virtual calls) | 553 ms | 544 ms |
| trees (objects) | 590 ms | 569 ms |
| callbacks (map, filter, reduce) | 560 ms | 495 ms |
| sort | 568 ms | 262 ms |
| unions (against a Rust enum) | 305 ms | 328 ms |
| generics (binary heap) | 287 ms | 200 ms |
| errors (against `Result` with a boxed error) | 842 ms | 593 ms |
| maps (against `HashMap`, which keeps no order) | 427 ms | 260 ms |
| generators (against a hand-written Rust iterator) | 1430 ms | 583 ms |

The last three are the median of 11 runs. Why these three and the generic heap are slower than Rust has not been looked into.

## Releases

- `make STATIC=1` links LLVM and zstd into the compiler, so users do not need Homebrew. They still need Apple's command line tools for linking.
- Release binaries need macOS 15, because Homebrew's static LLVM is built for the runner's macOS version.
- Binaries are signed ad hoc, not notarized.
- `VERSION` holds the version. Pushing a new one to `main` releases it and creates the tag. Not public yet (user, 2026-12-28): use `0.1.0-alpha.N` until the user decides to publish 0.1.0. `trust --version` prints it.
- CI and the website workflow pass. The release workflow and static build have never run (as of 2026-12-28).
- When a feature lands, update `site/src/content/docs/status.md` and the language pages.

## Working rules

- No comments in code and no em dashes anywhere.
- `if`/`else` instead of ternaries. Always use braces.
- No AI credit in commits.
- Do not run, build or test unless the user asks.
