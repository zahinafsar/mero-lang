# mero: project memory

Context for anyone (or any AI session) picking this project up. Update it when a decision, milestone or known gap changes.

Last updated: 2026-12-31

## Goal

A compiled language that looks like TypeScript. `mero build main.mero` produces a native binary. Fastest possible output is the priority. It should eventually suit CLI tools, servers and systems code. CLI tools come first.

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
| Strings | `.length` and positions count UTF-16 units as in JavaScript, the text stays UTF-8 (chosen 2027-01-01, replaces counting bytes) |
| JavaScript match or speed | Speed wins: do not slow Mero down only to match JavaScript (user, 2027-01-01). A compile error is better than copying a JavaScript trap |
| Left out on purpose | `WeakMap`, `WeakSet`, `Uint8Array` (ours did not behave like the real ones), `sort()` on numbers without a function, `.then`, `.catch` and `.finally` (built, then removed on 2027-01-01: `await` does the same and one way is better, code on the local branch `promise-chains-draft`), `normalize` with NFKC and NFKD. Never: `any`, `eval`, `Proxy`, loose conversions, a garbage collector by default, new globals that JavaScript does not have (agreed 2027-01-01) |
| Built-in chains | The compiler frees unnamed values in the middle of a chain of built-in methods. Named values are the user's (chosen 2027-01-01) |
| Languages and time zones | Not in the core: `Intl`, `toLocaleString` and the time zone tables were built and removed again on 2027-01-01. They may become a separate library. The finished code is on the local branch `locale-library-draft` |
| JavaScript built-ins | All of them should work and match Node. Not included: `bigint`, symbols, `Proxy`, `any`, `unknown` (chosen 2027-01-01) |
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
| Library | Own modules, `import { readFile } from "mero:fs"`, with calls that block. Not Node's names and not globals (chosen 2026-12-31) |
| Async | `await` frees the promise, and the caller owns the result. Awaiting twice panics in debug. A promise nobody awaits is a leak, unless `detach(promise)` is called (chosen 2026-12-31) |
| Threads | Shared memory with `Mutex`, `Atomic` and `Channel`. Debug builds detect data races (chosen 2026-12-31) |
| TLS and cryptography | OpenSSL, linked statically, only into programs that use it (chosen 2026-12-31) |
| C functions | `declare module "c:sqlite3" { function ...; }`, then `import { ... } from "c:sqlite3"`. The module name is the library to link (chosen 2026-12-31) |
| Milestone 7 scope | Everything: C interop, Linux, Intel Mac, Windows, cross-compilation, WebAssembly (chosen 2026-12-31) |
| Cross-compilation | Built in: LLD and prebuilt musl-based runtime files ship with Mero, Linux programs are fully static (chosen 2026-12-31) |
| First platform | macOS arm64 only, until milestone 7 added the others |
| Marketing | Present Mero as its own new language. Never brand it as TypeScript on the site, in the docs or in the README intro |
| Name | Mero, chosen 2027-01-01. It was called Trust until v0.1.0-alpha.3, but `p11-kit` already installs a `trust` command (Homebrew and most Linux systems). Write Mero in text and `mero` for the command, the `mero:` modules and the `.mero` files. Torch, Tanto, Tavo, Meco, Meo, Reo, Meca and Meko were considered |
| Site look | Sky blue `#5cb3ff` and neutral black since 2026-12-31 (yellow before; the user tried eight colors and chose it). Everything follows `--brand` in `site/src/styles/global.css`, except `favicon.svg`, own layout that must not look like a copy of deno.com. A redesign with a black opening, a periodic table of features and the Archivo font was rejected on 2026-12-31: keep the layout with the colored opening. The home page shows benchmarks for macOS only and does not say where they ran |
| Logo | Same style as the TypeScript logo but with Me (small e): sky blue `#5cb3ff` rounded square, black `#141414` letters bottom right, colors swapped on blue backgrounds and in the favicon, glossy 3D finish (`site/src/components/Mark.astro`, `site/public/favicon.svg`) |

An older "strict TypeScript subset only" rule was dropped on 2026-12-17. Do not bring it back.

## Proposed, not explicitly confirmed by the user

1. Files end in `.mero` (chosen 2027-01-01). `.ts` files keep working, in `mero run` and in imports.
2. Generics make one compiled copy per set of type arguments (built this way on 2026-12-28).
3. `Math`, `JSON`, `Date` and `RegExp` are globals as in TypeScript, everything else is imported (built this way on 2026-12-31).
4. Signals are polled, and a line from `lines()` is a view that is valid until the next one (2026-12-31).

## Status

- [x] **Milestone 1, core:** numbers, booleans, functions, `if`, loops, `console.log`, sized number types
- [x] **Milestone 2, memory:** allocators, `defer`, `using`, strings, arrays, reports for leaks, double frees and use-after-free. Left over: allocators written in Mero
- [x] **Milestone 3, types:** objects, interfaces, enums, classes, closures, destructuring, `switch`
- [x] **Milestone 4, full typing:** unions, narrowing, generics, modules, errors, tuples, casts, type operators, overloads, iterators, generators, `Map` and `Set`
- [x] **Milestone 5, CLI library:** finished 2027-01-01, except for a signed macOS download, which needs a paid Apple account
- [x] **Milestone 6, developer tools:** finished 2027-01-01, see below
- [x] **Milestone 7, platforms:** C interop, Linux, Intel Mac, Windows, cross-compilation, WebAssembly (built 2026-12-31)
- [x] **Milestone 8, servers:** threads, async, networking, TLS, HTTP (built 2026-12-31, before milestones 6 and 7)
- [ ] **Milestone 9, ecosystem:** packages, remaining TypeScript, dynamic features
- [ ] **Milestone 10, production ready:** 1.0

The JavaScript built-ins (part of milestone 9) were built on 2027-01-01 on the local branch `es-builtins`. All 1024 cases passed, and the behavior and error cases also on the playground compiler, apart from those that need files, threads, sockets or C. Checked against Node: 60,000 random URLs, and every string, array, number and object method. The new C++ code was clean under sanitizers on 40,000 random inputs. Compared with the old source built by the same compiler, text-heavy benchmarks (`read`, `strings`, `arena`, `write`) and `generics` are 2 to 5% slower and the other eight measured are the same. Measure with `wait4`, not with Python's `subprocess` and a timeout, which rounds to 50 ms.

`ROADMAP.md` holds the full task list and the known gaps. `README.md` is a short public landing page: no task lists, measurement notes or release process. Tick items there as they land. The split of milestones 6 to 10 is proposed, not confirmed by the user.

Milestone 1 builds, both examples give the expected results in debug and release, and the four benchmarks match Rust and Node output. The test suite follows Zig's `test` directory. On 2026-12-27, after milestone 3, all 770 cases passed. The behavior programs were clean under address and undefined behavior sanitizers and under the macOS guard allocator. 480 random programs with classes, closures and sorting gave the same output as Node in all three build modes, apart from a few that Mero refuses by design (a captured variable without an initial value).

On 2026-12-28, after unions, generics and modules, all 795 cases passed, also with a compiler built with the address and undefined behavior sanitizers. The behavior programs were clean with a sanitized runtime and under the macOS guard allocator. In the last run of 520 random multi-file programs, all 398 that Mero accepted matched Node in the three build modes. The other 122 were refused. In an earlier batch, TypeScript accepted 51 of 79 refused programs, mostly in branches that contradict an earlier check. The random programs, and the tests written while chasing them, exposed several wrong results and one crash in union handling, all fixed. The benchmarks were built with the compiler before and after this work: every difference was within 3 percent, except `primes`, which was 6 percent faster, probably noise.

Later on 2026-12-28, after the rest of milestone 4, all 867 cases passed. The compile error cases and every behavior program were clean with a sanitized compiler. With a sanitized runtime only `safety/out_of_memory` failed, because the sanitizer itself refuses the huge allocation. The behavior programs and 30 random programs were clean under the guard allocator. 420 random programs with errors, generators, tuples, `Map` and `Set` ran against Node in all three modes: one differed (`-0` as a `Set` value, fixed). The benchmarks built before and after gave the same times within noise (`push` was 10 percent slower in one run and equal when repeated).

On 2026-12-31, after the library of milestone 5, all 902 cases passed. With a sanitized compiler and runtime only `safety/out_of_memory` failed, for the known reason. The behavior programs were clean under the guard allocator. Random checks against Node: 100,000 regular expressions, dates in 6 time zones including every clock change, and 20,000 JSON texts, all matching in the end. Real bugs found this way and fixed: static text returned from a library function, the repeated hour when clocks go back, and leaked default options in `run`. Not bugs: Morocco differs from 2027 on because macOS and Node ship different time zone data, and Node printed wrong JSON keys in rare cases where Python agreed with Mero. The older benchmarks did not change. `primes` measured 4.5 percent slower with identical machine code, so it is code placement.

Later on 2026-12-31, after milestone 8, all 951 cases passed. With a sanitized runtime, the behavior and safety cases were clean apart from `safety/out_of_memory`. The async, thread and network cases were also clean under the thread sanitizer, and so was the benchmark server with 4 threads under load. 10,000 malformed or split requests against a sanitized server gave no report and no hang. `async_order` and `async_errors` print the same as Node. Real bugs found this way and fixed: a panic ended the process through `exit` while other threads still used global locks, and library task functions took 32-bit pointers in the browser. The older benchmarks stayed within about 5 percent of the previous commit, after the first version had made allocation 6 to 14 percent slower through `thread_local`.

On 2027-01-01, after milestone 6, all 1014 cases passed on macOS, and the behavior and safety cases on Linux and WebAssembly. The safety cases also passed on Windows under Wine. The behavior programs were clean under address and undefined behavior sanitizers. The formatter changed no meaning in any source or test case and gives the same text when run twice. The extension was tested inside VS Code, with a breakpoint in CodeLLDB.

## Build and use

```
make
./build/mero run examples/hello.mero
./build/mero build examples/hello.mero -o hello --release
```

`mero run main.mero` builds into a temporary folder, runs the program, passes its exit code on (128 plus the signal number if a signal stopped it) and deletes the folder. There is no short `mero main.mero` form (user's choice). `mero run main.mero -- a b` passes arguments on.

Commands: `run`, `build`, `check`, `test`, `fmt`, `lsp`. Options: `-o <path>`, `--release`, `--release-fast`, `--profile`, `--native`, `--target`, `--library static|shared`, `--library-path`, `--link`. Debug is the default.

Needs Homebrew `llvm@22`, `lld@22` and `openssl@3`, and Apple clang. On Linux it needs LLVM 22 from apt.llvm.org, on Windows MSYS2 CLANG64 with `llvm22` and `lld22`. Programs for other platforms need `build/platforms`, made by `platforms/build.py` on a Mac with Zig 0.17.1. CMake is not used. Compiled programs target macOS 13.3 and the M1 unless `--native` is passed.

## Code layout

| Path | Role |
|---|---|
| `src/lexer.cpp` | Text to tokens |
| `src/modules.cpp` | Finds and loads imported files, and decides the order they run in |
| `src/parser.cpp`, `src/ast.hpp` | Tokens to syntax tree, with "not supported yet" errors |
| `src/checker.cpp` | Type checking, inference, number conversions, initialization order |
| `library/` | The library, written in Mero. `embed.sh` puts it into the compiler as `build/library.inc`, and `src/library.cpp` serves it. `math`, `json`, `date`, `regexp`, `system` and `promise` cannot be imported by users |
| `src/prelude.hpp` | Built-in classes and types written in mero: `Error`, `Map`, `Set`, `Generator`, `Partial` and others |
| `src/types.cpp` | Type names, widths, widening rules |
| `src/codegen.cpp` | Syntax tree to LLVM IR, optimization, object file |
| `src/main.cpp` | Command line |
| `src/debug.cpp` | DWARF: functions, lines, variables and types for debug builds and `--profile`. Not in the playground |
| `src/format.cpp` | `mero fmt`. Works on tokens, keeps line breaks, and refuses to write if the tokens changed |
| `src/server.cpp` | `mero lsp`. Runs the normal compiler stages on unsaved text for each request, after `resetTypes()` |
| `editor/` | The VS Code extension: grammar, language client, run and debug buttons |
| `lib/mero_lldb.py` | Shows strings, arrays and unions in `lldb`. The extension packs a copy |
| `src/target.cpp`, `src/linker.cpp`, `src/process.cpp` | The list of targets, linking with LLD or Apple's linker, starting programs |
| `src/header.cpp` | Writes the C header of a Mero library |
| `platforms/` | `build.py` makes the files each target links, `lld.sh` builds static LLD for Mac releases, `package.sh` makes the downloads, `xml.c` replaces libxml2, which LLD never calls here |
| `runtime/platform.cpp`, `runtime/windows.cpp`, `runtime/process_windows.cpp`, `runtime/lock.hpp` | What differs between systems |
| `runtime/memory.cpp` | Allocators, the debug memory tracker, panics, stack overflow detection |
| `runtime/runtime.cpp` | Printing, string and array operations, number parsing, power. Both are linked into every program as `build/runtime.o` |
| `runtime/system.cpp`, `runtime/process.cpp`, `runtime/number.cpp` | Files and streams, processes and signals, maths, random numbers and time zones |
| `runtime/pattern.cpp`, `runtime/regexp.cpp`, `runtime/json.cpp` | The regular expression engine (also linked into the compiler to check literals), its entry points, and JSON |
| `runtime/text.cpp`, `runtime/letters.cpp`, `runtime/digits.cpp`, `runtime/inspect.cpp` | String methods and positions, upper and lower case and normalization, number formatting, `console.log` layout. `node runtime/letters.mjs` generates `letters.inc` |
| `runtime/url.cpp` | The URL parser, following the WHATWG standard |
| `src/ownership.cpp` | Decides which values in a chain the compiler frees |
| `runtime/tasks.cpp` | The event loop: tasks, timers, kqueue, results from other threads |
| `runtime/threads.cpp` | Threads, locks, atomics and the data race detector |
| `runtime/net.cpp`, `runtime/http.cpp`, `runtime/encoding.cpp` | Sockets and host names, the HTTP parser and server workers, hex and base64. Empty in the browser |
| `runtime/secure/` | TLS and cryptography on OpenSSL. Built as `build/secure.o` and linked, with `libssl.a` and `libcrypto.a`, only if a program loads `mero:tls` or `mero:crypto` (`Program::usesSecurity`). `mero:http` loads `mero:tls`, and the linker drops OpenSSL again if nothing uses it |
| `lib/mero.d.ts`, `tsconfig.json` | Types of the library for people who keep `.ts` files. Written by hand: update it with `library/` |
| `test/` | Test cases and `run.py`, the runner behind `make test`. `server.py` tests the language server |
| `.github/workflows/` | `ci.yml` tests, `release.yml` publishes when `VERSION` on `main` has no tag yet, `site.yml` deploys the website |
| `wasm/` | The playground compiler: `build.sh`, its entry point, the backend that replaces LLVM, the extra runtime parts for wasm, and Node wrappers used by the tests |
| `site/src/playground/` | The playground page: editor, workers and example programs |
| `site/` | Marketing page, docs and `install.sh`. Astro, hosted on GitHub Pages |
| `book/` | A simple book about the design and implementation, as of milestone 3 |
| `examples/`, `benchmarks/` | Sample programs, and matching Mero and Rust benchmarks. `benchmarks/server/` has the web server in Mero, Rust, Go and Node |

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
- `__EMSCRIPTEN__` selects the wasm code in `src/codegen.cpp`. The CLI's `--target wasm` is separate: it uses LLVM, WASI and `build/platforms/wasm`.
- Pointers are 4 bytes on wasm. Method and interface tables pad every slot to 8 bytes (`tableType`, `padSlots`), because `loadTableSlot` steps by 8.
- The page is laid out like VS Code (user, 2026-12-28): file tree, editor tabs, terminal. The terminal accepts `mero run`, `ls`, `cat` and `clear`.
- `wasm/build.sh` links the runtime once into `runtime.wasm`, embedded in the compiler. The backend appends the program's types, functions, table entries and data to it, so no linker is needed. Program data sits at the runtime's `__heap_base`, and `mero_run` reserves it with `sbrk`. Programs import only WASI calls, implemented in `site/src/playground/program.ts`.
- The compiler and the running program use separate workers, so Stop can end a program without loading the compiler again.
- The editor is CodeMirror 6. Monaco was tried on 2026-12-28 and dropped because it was too heavy. The page HTML already contains the first file and the tree, so code shows before any script loads, and `loader.ts` starts the compiler download before the editor loads.
- Examples in `site/src/playground/examples` cover every feature that runs in the browser, one folder per topic (2026-12-31). The user does not want examples there that cannot run, such as files, threads, networking or C libraries. Add one when a feature lands. `mistakes/` holds the ones that fail on purpose.
- Folders start closed. A shared link contains only the open file, its imports, and files that differ from the examples.
- `wasm/build.sh` writes to `site/public/playground`, which is not committed. `site.yml` builds it.
- There are no files, processes or signals in the browser: those calls throw a `SystemError`, through stubs in `wasm/runtime.cpp`. The page provides the clock and random numbers (`program.ts`). About 699 KB compressed on 2027-01-01. `mero:net`, `mero:tls`, `mero:http` and `mero:crypto` are compile errors there, and starting a thread panics. Async and timers work. Library functions in C++ must take handles as `uint64_t`, because pointers are 32 bits on wasm.
- No backward compatibility while Mero is an alpha (user, 2027-01-01). Remove old ways instead of keeping both. A name that is built in cannot also be imported: `fetch` from `mero:http` is an error.
- `fetch` in the playground through the browser's own `fetch` was written and removed again on 2026-12-31. The user does not want it for now.
- `python3 test/run.py --compiler wasm/mero.mjs behavior errors safety` tests it. Cases that need files, processes, signals, threads, networking or C libraries fail there. The `cli` cases are only for the native compiler.

## Memory design

- `T[]` is a pointer to a 32-byte header (data, length, capacity, allocator), so arrays are shared by reference as in TypeScript. A `string` is a pointer and a length. `Slice<T>` has the same layout. `FixedArray` is stored inline and copied on assignment.
- A string's length field is packed: the low 32 bits are bytes, the high 32 bits are bytes minus UTF-16 units, so plain ASCII costs nothing extra to index. Pieces of a plain string and lines from a plain block of a file are never counted again (`packPart`, `Input::isPlain`). Library files count bytes, and only natives declared in `<mero:text>` get the packed form.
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
- `import` finds `./x.mero`, `./x.ts`, `./x/index.mero`, then `./x/index.ts`.

## Error, tuple, iterator and generator design

- The prelude is a hidden file called `<built-in>`. Names fall back to it. Errors inside it are shown at the user's code (`placeErrors`), and debug leak reports hide its lines when the user's own lines explain the leak.
- A function that can throw returns `{T, ptr}`. `finishThrows` finds these functions by repeating until nothing changes. There is no unwinding.
- A tuple is an LLVM struct passed by value and cannot be changed. Indexing one by a variable, looping over it or calling an array method turns it into a `FixedArray` first (`openTuple`).
- `as` on a union, class or interface emits a check (`emitAssertion`).
- `for...of` frees the iterator, and the iterable too if it was created in the loop header (`CallExpression::isFresh`).
- `Map` and `Set` keep insertion-ordered arrays plus an open-addressing table. They do not compact while an iterator is open. They do not own keys or values. `-0` is stored as `0`.
- Generators are LLVM coroutines. Their state is in the prelude `Generator` object. Freeing one resumes it with `isClosing`, so `finally`, `defer` and `using` run. The object comes from `mero_create_generator`, which must not have noalias attributes, or release builds lose the value passed to `next`.
- An overload's result is cast from the body's type and checked when the program runs.
- A tight generator loop took 0.27 s of CPU time for 100 million values, against 1.65 s in Node. `%` on `number` is much slower than in Node (2.7 s against 0.2 s for 100 million): not looked into.

## Library design

- `mero:name` is a file in `library/` with the path `<mero:name>`. The globals are loaded only if a file mentions their name or contains a pattern.
- `declare function` works only in library files and calls the C symbol `mero_<snake_case>`. A string becomes a pointer and a length, a boolean an `int32_t`, a handle an `unumber64`.
- A library call from user code records its position (`mero_enter_library`), so leaks, panics and uncaught errors point at the user's line. What a library file creates at its top level is permanent and never reported.
- Library functions borrow every argument. Temporaries, including object literals, are freed after the call (`freeBorrowedArguments`). Results are new memory, except for the names in `isLibraryView`. A library function must therefore never return a literal or a stored object as a new string: use `String("...")`.
- Methods of strings, arrays, numbers, objects and promises are routed to library functions by the `resolve*Method` functions in the checker (`callLibrary`). Code for `Object.*`, records and printing is generated per type.
- A failed system call stores its code, and `checkFailure` throws the `SystemError`.
- A pattern literal is one static object per place in the code, made on first use. `match[1]` turns into `groupAt(1)`. String methods with a pattern turn into functions of `library/regexp.mero`. The engine backtracks and works on code points.
- `JSON.parse<T>` and `JSON.stringify` generate Mero source for each type in the checker (`resolveJson`). Parsing builds a document in C++, checks it against one schema for the whole program (`Program::jsonSchema`), and only then creates values, so a failure leaks nothing.
- File writers have their own 64 KB buffer and are flushed at exit. `stdout` goes through stdio, so it keeps its order with `console.log`.

## Async, thread and server design

- An `async` function is an LLVM coroutine that starts at once. `Promise` is a class in `library/promise.mero` whose first field holds the C++ `Task`. The resume order matches JavaScript.
- Each task has its own `Context` (current allocator, caller position), swapped when it pauses and resumes. Before the first `spawn` the context is a plain global (`mainContext`), because `thread_local` costs a call on macOS. Keep it that way.
- Coroutine promises are zero-filled and never run the constructor, so their optional fields use `undefined`, not `null`.
- Library natives that wait: register `currentTask()`, then `parkTask()`, then read `taskSignal()` (0 ready, 1 timeout, 2 closed, 3 cancelled). A library `async` function must copy borrowed text before it first pauses, unless its only callers await it directly.
- A library parameter called `ownsCallback` right after a callback is filled in by the checker. If it is true, the library frees the function.
- `spawn` picks `spawnPlain` or `spawnAsync` by the type of the function (`siblingFunction`).
- The race detector uses vector clocks. Codegen calls `mero_check_race` for fields, elements, array lengths, globals and boxes, only in debug builds and only if `mero:thread` is loaded (`Program::usesThreads`). Code in `mero:thread` and `mero:promise` is exempt.
- A panic or `exit` with threads running ends through `endProcess`, which skips static destructors.
- A `Stream` has buffered input and output and an optional `Cipher`, so TCP and TLS share all code. A socket joins an event loop at its first wait, so a fresh one can be handed to another thread.
- A server accepts on one thread and gives each connection to the worker with the fewest. macOS does not balance shared listeners.
- Each connection has an arena that is current while the handler runs and is reset after the response. The request's text points into the input buffer.
- The HTTP parser is strict on purpose: no bare newlines, folded headers, repeated lengths, or length together with chunked.
- Library calls also free arrays and text nested in literal arguments (`freeWritten`).

## Platform and C design

- Zig is only a build tool: `platforms/build.py` compiles the runtime and OpenSSL with it and copies the C library files that Zig would link. `mero` itself links with the embedded LLD. `order.txt` lists the files for each target.
- `linux-x64` and `linux-arm64` are musl and fully static. The `-gnu` targets are glibc 2.31. A Linux compiler picks `-gnu` by itself for libraries and programs with C libraries (`needsGlibc` in `src/main.cpp`), because distribution libraries need glibc.
- Zig's musl has its own allocator, so allocation is as fast as with glibc, also from 4 threads.
- On a Mac, Apple's linker is used if it is installed, because it knows the SDK. Otherwise LLD links against small `.tbd` files in `build/platforms/macos-*`. `make` puts `runtime.o` next to `mero` for the own Mac, releases use `platforms/` instead.
- The Linux release compiler links glibc dynamically. A fully static one crashes on ARM: glibc's static files use a 32 KB address table that LLVM overflows, and LLD does not report it.
- Functions that return `Text` use a hidden pointer on Windows and wasm (`returnsIndirectly`).
- Windows: returned paths use `/`, sockets use `WSAPoll` with a UDP socket as the wake-up bell, and faults are printed by a waiting thread, because a stack overflow leaves no room.
- On wasm, `size_t` is 32 bits, so C declarations must use `CSize`. A mismatch is a link error there (`--fatal-warnings`).
- `declare module "c:x"` is parsed twice: `parse` skips it and `parseForeign` reads it when it is imported. C structs are stored inline like `FixedArray` (`Shape::isForeign`). Callbacks go through generated functions and cannot capture locals.
- An exported function of a library calls `mero_open_library` first, which runs the top level once.

## Known gaps

- C: no structs by value, unions, bit fields, packed structs or C globals. A panic ends the host process. Two static Mero libraries cannot be in one program. Timers and promises only run during an exported call.
- Platforms: Windows was only tested under Wine on an M3 Mac, wasm only in Node. The CI and release workflows for the new platforms have not run yet. No Windows on ARM.

- Async: no async generators, `for await` or rest parameters. An error from `catch` cannot be given to `reject`. `const timer = setInterval(() => clearInterval(timer))` is refused, use `let timer = 0` first. `return promise` takes 1 turn, not 3 as in Node.
- HTTP: no HTTP/2, WebSockets, compression, streamed bodies, or handlers that are not `async`. `readLine` and `readAll` on a socket have no size limit.
- Race detection only covers code that ran in a debug build.
- Library: no `\p{...}`, JSON replacer function or reviver, file watching or locks. `structuredClone` refuses class instances. A pattern such as `(a+)+b` can take exponential time.
- A function that takes a new iterator or object as an argument does not free it, only library functions do.

- Errors have no `cause` or `stack`, and `catch` cannot destructure. An error freed through an interface type leaks its message.
- Tuples have no optional or rest elements. A class cannot be combined with `&`. A type cannot mix `[key: string]` with other properties.
- `Map` and `Set` keys cannot be tuples, slices, `FixedArray`, functions or allocators.
- Generators: no `throw()`, no outer variables in nested ones, no rest parameters, no `yield` in `defer` or `finally`, and `yield*` does not pass sent values on. One with a return type cannot be passed as `Iterable<T>`.
- Arrays cannot be passed as `Iterable<T>`.
- Overloads cannot have type parameters or sit in interfaces.
- `any` and `unknown` are not supported.
- No static blocks, getters in object literals, `Object.freeze`, `Object.seal`, or `for...in` over arrays. A parameter default computed from another parameter needs a type.
- Printing: `URL`, `URLSearchParams` and `Headers` do not show their contents, an object that contains itself is not detected, a class instance prints by its static type, and optional fields that are `undefined` are left out.
- The two accepted differences from Node: a position inside an emoji gives the whole emoji, and host names in a `URL` are cleaned with NFC plus full-width letters, not full NFKC.

- `const x = "a"` has type `string`, not `"a"`.
- Optional methods, optional parameters in function types, `void` or `FixedArray` in a union, and assigning to a property of a union are not supported.
- Passing `undefined` for a parameter with a default value is a compile error.
- `flag ? 1 : "a"` and `count || "a"` need a union type written around them. `return flag ? 1 : "a"` works, `const x = flag ? 1 : "a"` does not.
- An object without an optional property does not convert to an interface that has one. Object literals do.
- `instanceof` does not work on a value typed as an interface or with a generic class.
- `.length` on a union such as `string | number[]` needs narrowing first, and so do methods, unless a shared base class has them.
- In a branch that contradicts an earlier check, TypeScript treats the value as `never` and accepts anything. Mero reports an error.
- Generic arrow functions, nested generic functions, generic methods in interfaces, overriding generic methods, and static fields in generic classes are not supported.
- A top-level `var` cannot be used inside a function.

- Objects are freed with the current allocator, not the one that made them. Debug builds catch a mismatch.
- A base constructor that calls an overridden method sees unset derived fields.
- A getter cannot satisfy an interface property, and `Dog[]` is not accepted as `Animal[]`.
- Default values are lost when a function is stored under a function type.
- Methods as values, rest parameters in function types and enum reverse lookup are not supported yet.
- `sort` takes about twice as long as Rust's.

- Release builds detect neither use after free, double free nor leaks.
- A view of a local `FixedArray` that escapes in any way other than a direct `return` is not caught.
- No dedicated pass turns plain `number` counters into integers. Use `number32` in hot loops.

## Developer tools (milestone 6, 2027-01-01)

- The checker reports every error: it works in stages (names, types, bodies) and recovers per statement. A broken declaration is flagged `isBroken`, and uses of it fail silently. Recovery is off for library files and generic instances.
- Warnings only run when there are no errors. `mero check` and `mero build` show them, `mero run` does not. A missing free is only reported if the value never leaves the function, and never when arenas or `mero:http` are used. The behavior suite fails on any false one.
- Debug builds keep a linked list of call frames (`Frame` in `runtime/memory.hpp`) for panic traces. It costs up to 1.7 times on code that is nothing but calls (`fib`), and under 5% elsewhere.
- On macOS DWARF stays in the object file, so the linker step runs `dsymutil` before the object is deleted. `mero run` skips it.
- `mero:test` has `test` and `expect`. The checker picks `testAsync` and `expectCall` for async bodies and functions (`testSibling`). `mero test` builds and runs each `.test.mero` file as its own program.
- Completion inserts the name `mero$complete` at the cursor and collects what the checker knows there.
- Rename checks the changed program again and refuses if it has more errors, or if the name also appears in code nobody checked.
- The extension is published as `mero-lang.mero-lang` (version 0.1.1, 2027-01-01). The old `trust-lang.trust-lang` from before the rename is still listed, because Marketplace ids cannot change. Both were uploaded by hand, because the page asks for a CAPTCHA that the user solves. To update it, raise `version` in `editor/package.json` and upload the new file. Marketplace versions must be plain `0.1.0`, without `-alpha`. The release workflow attaches `mero-lang.vsix`.
- Homebrew and paid signing were left out (2027-01-01): the install script already brings everything.

## Benchmarks (2026-12-31, M3 Pro)

`benchmarks/measure.py` measures speed, compile time and stripped size. The results are in `site/src/data/benchmarks/{macos,linux,windows}.json`. The home page reads only `macos.json`, through `site/src/lib/benchmarks.ts`; the tables in `site/src/content/docs/benchmarks.md` must be updated by hand.

- macOS: full speed on power. Linux: Debian 12 ARM64 in Docker on the same Mac.
- Windows has only sizes. Wine on an ARM Mac would measure the emulator. Run `measure.py` on a real Windows computer for speed and compile time, and use Rust with Microsoft's linker.
- Median compile time, Mero against Rust: 46 and 107 ms on macOS, 60 and 181 ms on Linux. Median size: 70 and 343 KB on macOS, 522 and 333 KB on Linux (Mero is static there), 484 KB on Windows.
- `push` on Linux takes 3.2 times as long as Rust with glibc, but only 1.1 times as long as Rust with musl. The static C library returns large freed blocks to the system, so every round has 1500 page faults. With `linux-arm64-gnu` it takes 261 ms instead of 448. Not changed: keeping freed memory would make programs hold more of it.
- `sort` on Linux took 4.2 times as long as Rust until LLVM's `enable-select-opt` was turned off for ARM (`createMachine` in `src/codegen.cpp`). It is on for the generic ARM CPU, not for `apple-m1`, and turned the branch-free merge into unpredictable jumps, although the selects are marked `!unpredictable`. Now it is 2.1 times, like on macOS, and `generics` became 15% faster. The other 18 benchmarks did not change.
- `generators` and `maps` take about twice as long as Rust on both systems. Cause not looked into.

In Low Power Mode on battery:

Web servers, one thread, 128 connections, `oha` for 4 seconds, median of 3, requests per second (`benchmarks/server/`):

| Test | Mero | Rust (hyper) | Go | Node |
|---|---|---|---|---|
| Plain text | 133272 | 131830 | 86131 | 69365 |
| JSON in and out | 101713 | 116389 | 45091 | 49299 |

With 4 threads everything lands between 95,000 and 120,000, which is the limit of the load generator and loopback.

Times from before 2026-12-31 are not comparable: the first four were measured at full speed then. Writing is slower than Rust because each line is built as a string first. Why sorting, the generic heap, errors, maps and generators are slower has not been looked into.

`strtod` in musl is very slow on ARM64, which made the server need 25 µs of CPU per JSON request on Linux, against 20 for Rust (2026-12-31). `readDecimal` in `runtime/number.cpp` now reads ordinary numbers itself and leaves the rest to `strtod`. Bigger number code and a JSON rewrite were built and taken out again on 2027-01-01: the user found them overengineered.

## Releases

- `make STATIC=1` links LLVM, LLD and zstd into the compiler, so users do not need Homebrew. Homebrew has no static LLD, so `platforms/lld.sh` builds it and `LLD=<folder>` selects it.
- Release binaries need macOS 15, because Homebrew's static LLVM is built for the runner's macOS version.
- Binaries are signed ad hoc, not notarized.
- The package holds `bin/mero` and `bin/platforms/` for every target, about 40 MB plus LLVM. It must not contain `runtime.o`, which the linker would prefer on a Mac. `install.sh` removes an old one. OpenSSL in `platforms/` is built for macOS 13.3.
- `site/public/install.sh` and `install.ps1` take the release that GitHub marks as latest. Every release is a full one, also with an `-alpha` version (user, 2027-01-01): GitHub's sidebar hides prereleases. `install.ps1` has never been run.
- Clang miscompiles recursive functions that take a `Type` by value and read it after the call, on x64 with `-O2` (found 2026-12-31 in `storageSize`, which returned 0). Take `const Type &` in such functions.
- `.gitattributes` turns off line ending conversion, because the expected test outputs must keep `\n` on Windows.
- `VERSION` holds the version. Pushing a new one to `main` releases it and creates the tag. Not public yet (user, 2026-12-28): use `0.1.0-alpha.N` until the user decides to publish 0.1.0. `mero --version` prints it.
- CI and the website workflow pass. `v0.1.0-alpha.2` (2026-12-31) is the first release with files for all five platforms, `v0.1.0-alpha.3` (2027-01-01) the first with the developer tools. GitHub often has no free Mac and cancels the job after 15 minutes: `gh run rerun <id> --failed` fixes it.
- When a feature lands, update `site/src/content/docs/status.md` and the language pages. Push the code first and change `VERSION` only after CI passes, because the release workflow does not wait for the tests.
- Measured 2027-01-01, before `v0.1.0-alpha.5`: the JavaScript built-ins cost about 5% of the requests per second in the JSON load test (4,497 to 4,252) and about 4 ms of compile time. The user accepted this. Part of it is `mero_pack_text`. Compare instruction counts with `/usr/bin/time -l`, times vary by a few percent.

## Working rules

- No comments in code and no em dashes anywhere.
- `if`/`else` instead of ternaries. Always use braces.
- No AI credit in commits.
- Do not run, build or test unless the user asks.
