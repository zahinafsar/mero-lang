# trust

A small programming language that compiles to machine code. `trust build main.ts` produces a native binary, with no virtual machine and no garbage collector.

**Status:** early. Milestones 1 to 4 of 10 are done. Functions, classes, closures, unions, generics, modules, error handling, `Map`, `Set`, generators and manual memory work on macOS arm64. Files, networking and packages do not exist yet.

## Try it

Needs Homebrew `llvm@22` and Apple clang.

```
make
./build/trust run examples/hello.ts
./build/trust build examples/hello.ts -o hello --release
./hello
```

## Tests

```
make test
make test FILTER=errors/const
```

The layout follows Zig's `test` directory:

| Path | Checks |
|---|---|
| `test/behavior` | Programs with expected output, in debug, release and release-fast |
| `test/errors` | The exact position and message of each compile error |
| `test/safety` | Panics, leak reports, and what each build mode does |
| `test/cli` | Options, output files, exit codes and error formatting |

A behavior case is a `.ts` file with a matching `.out` file. If it imports other files, they sit in a folder with the same name. Every other case is one file made of `#write`, `#check`, `#trust` and `#run` directives. A safety case checks all three build modes unless `#modes` lists fewer, for programs whose release behavior is undefined.

When a feature lands, its "not supported yet" case in `test/errors` becomes a behavior case.

GitHub Actions runs the suite on every push to `main` and every pull request (`.github/workflows/ci.yml`).

## Benchmarks

Median run time in milliseconds on an M3 Pro, trust with `--release` and Rust with `opt-level=3`:

| Program | trust | Rust |
|---|---|---|
| `fib` (calls) | 2636 | 2751 |
| `mandelbrot` (floats) | 1282 | 1277 |
| `strings` | 882 | 913 |
| `shapes` (virtual calls) | 553 | 544 |
| `unions` | 305 | 328 |
| `generics` (a generic heap) | 287 | 200 |
| `errors` (throw and catch) | 842 | 593 |
| `maps` | 427 | 260 |
| `sort` | 568 | 262 |
| `generators` | 1430 | 583 |

`fib` and `mandelbrot` were measured on 2026-12-17, the others on 2026-12-28 in Low Power Mode, so compare across a row, not down a column. All the programs are in `benchmarks/`, and the full tables are on the [benchmarks page](site/src/content/docs/benchmarks.md).

## Release

Change the number in `VERSION` and push it to `main`. `.github/workflows/release.yml` sees that the version has no tag yet, builds the compiler with LLVM linked in, runs the tests, creates the tag, and publishes `trust-macos-arm64.tar.gz` with a checksum. A push that leaves `VERSION` alone releases nothing.

There is no public release yet. Until then, versions are `0.1.0-alpha.1`, `0.1.0-alpha.2` and so on. GitHub marks them as prereleases, and the install script skips them unless you name one. The first public release will be `0.1.0`.

Versions follow [semantic versioning](https://semver.org). After that, and before 1.0:

| Change | Example |
|---|---|
| Fixes only | `0.1.0` to `0.1.1` |
| New features, or anything that breaks existing programs | `0.1.1` to `0.2.0` |
| A test release that the install script skips | `0.2.0-beta.1` |

`make STATIC=1` does the same build locally. Run `make clean` first when switching between the two.

## Website

`site/` holds the marketing page and the docs, built with Astro. `.github/workflows/site.yml` publishes it to GitHub Pages when `site/` changes on `main`.

```
cd site
npm install
npm run dev
```

## Up next

In order:

1. [ ] Files, directories and paths
2. [ ] Arguments, environment variables and exit codes
3. [ ] stdin, stdout and stderr

### Open decisions

- [ ] Add a typed IR between the checker and LLVM, or keep generating directly from the syntax tree
- [ ] How async works without a garbage collector
- [ ] License

## Roadmap

### 1. Core language (done)

- [x] Hand-written lexer and parser
- [x] Type checker with inference for variables and return types
- [x] LLVM backend that produces native macOS arm64 binaries
- [x] `number`, `boolean`, `float32`, and sized integers from `number8` to `unumber64`
- [x] String literals: printing and comparing with `===`
- [x] Automatic lossless widening, explicit narrowing with `number32(x)`
- [x] `let`, `const`, block scopes, top-level functions, recursion
- [x] `if`, `while`, `do...while`, `for`, `break`, `continue`, `return`
- [x] Arithmetic, bitwise, comparison, logical, conditional and assignment operators
- [x] `console.log` with JavaScript number formatting
- [x] Integer overflow panics in debug and wraps in release
- [x] Integer division by zero panics in every mode
- [x] Compile error when a top-level call could use a global too early
- [x] Error messages with file, line, column and a source marker
- [x] `--release`, `--release-fast` and `--native`
- [x] Math benchmarks against Rust and Node
- [x] Basic editor types in `lib/trust.d.ts`

### 2. Memory, strings and arrays (done)

Groundwork:

- [x] Test suite: programs with expected output, programs with expected compile errors, debug and release
- [x] Replace the flat list of built-in types with structured types
- [x] Resolve type names in the checker instead of the parser, so programs can define types

Memory:

- [x] General allocator and arena allocator
- [ ] Allocators written in trust (classes now exist, not started)
- [x] Explicit allocate and free
- [x] `defer` and `using`
- [x] `errdefer`
- [x] Debug reports for leaks, double frees and use-after-free
- [x] Clear panic when memory runs out
- [x] Stack overflow detection

Strings:

- [x] Joining, `.length`, indexing, template strings
- [x] Common methods: `slice`, `indexOf`, `split`, `trim`, `replace`, `includes`
- [x] Conversions between strings and numbers
- [x] `string` ordering with `<` and `>`

Arrays:

- [x] `T[]`, literals, indexing, `.length`, `push`, `pop`
- [x] Fixed-size arrays and slices
- [x] Bounds checks, removed only by `--release-fast`
- [x] `for...of`
- [x] Array and string benchmarks

### 3. Objects, classes and closures (done)

- [x] Object literals, property access and assignment
- [x] `interface` and `type`
- [x] Classes: fields, methods, constructors, `static`, access modifiers, getters and setters
- [x] Inheritance, `super`, `abstract`, `implements`
- [x] Arrow functions, nested functions, functions as values
- [x] Closures with clear rules for who frees captured memory
- [x] Callback array methods: `map`, `filter`, `reduce`, `forEach`, `sort`
- [x] `enum`
- [x] Destructuring and spread
- [x] Default and rest parameters
- [x] Optional parameters and properties
- [x] `switch`, labels, `var`, comma operator, variables without an initial value

### 4. Full type system and modules (done)

- [x] Generics for functions, classes and interfaces, with constraints
- [x] Unions, literal types, `null` and `undefined`
- [x] Narrowing with `typeof`, `instanceof`, `in` and discriminated unions
- [x] `?.`, `??`, `??=`, `&&=`, `||=` and non-null `!`
- [x] Intersections, tuples, `readonly`, `as`, `satisfies`
- [x] `keyof`, indexed access, mapped, conditional and template literal types
- [x] Built-in utility types such as `Partial`, `Pick` and `Record`
- [x] Function overloads
- [x] `import` and `export`, multi-file builds, circular import handling
- [x] Union and generic benchmarks
- [x] Error handling: `throw` and `catch`, compiled as error values without stack unwinding
- [x] Iterators and generators
- [x] `Map` and `Set`
- [x] Error, map and generator benchmarks

### 5. CLI library

Library:

- [ ] Files, directories and paths
- [ ] Arguments, environment variables, exit codes
- [ ] stdin, stdout and stderr, buffered and streaming
- [ ] Child processes and signals
- [ ] `Math`, dates, timers, random numbers
- [ ] JSON parse and stringify
- [ ] Regular expressions

Release:

- [x] `trust run`
- [x] `trust --version`
- [ ] `trust check`
- [ ] Bundle LLVM, so users do not need Homebrew
- [ ] Signed macOS download and Homebrew formula
- [ ] CI that builds and tests every change
- [ ] Getting started guide and language reference
- [ ] At least one real CLI tool written in trust

### 6. Developer tools

- [ ] Report several errors at once instead of stopping at the first
- [ ] Warnings: unused variables, unreachable code, missing frees
- [ ] Debug info, so `lldb` shows trust source lines and variables
- [ ] Stack traces on panic
- [ ] Language server: errors, completion, hover, go to definition, rename
- [ ] VS Code extension and a custom file extension
- [ ] `trust fmt`
- [ ] `trust test`
- [ ] Profiling guide or built-in profiler support

### 7. Platforms and C interop

- [ ] Call C functions and link C libraries
- [ ] Export trust functions to C, build static and shared libraries
- [ ] C-compatible struct layout and raw pointers
- [ ] Linux x86-64 and arm64, including fully static binaries
- [ ] macOS x86-64
- [ ] Windows x86-64
- [ ] Cross-compilation
- [ ] WebAssembly

### 8. Concurrency and servers

- [ ] Threads, atomics, mutexes, channels
- [ ] Data race detection in debug
- [ ] `async`, `await`, `Promise` and an event loop
- [ ] TCP, UDP and DNS
- [ ] TLS and cryptography through a proven library, not our own
- [ ] HTTP client and server
- [ ] Server benchmarks against Rust, Go and Node

### 9. Packages and remaining TypeScript

- [ ] Project file, dependencies, lockfile with checksums
- [ ] Package registry or Git-based packages
- [ ] Incremental and parallel builds
- [ ] Decorators, namespaces, `bigint`, symbols, tagged templates
- [ ] `any`, `unknown`, dynamic objects and runtime type information
- [ ] Decide what to do about `eval` and npm packages
- [ ] Run the TypeScript conformance tests and publish the pass rate

### 10. Production ready (1.0)

Speed:

- [ ] Turn plain `number` counters into integers automatically
- [ ] Link-time and profile-guided optimization
- [ ] SIMD types
- [ ] Track run time, compile time and binary size on every change

Reliability:

- [ ] Fuzz the lexer, parser and checker
- [ ] Fuzz generated programs by comparing debug, release and Node results
- [ ] Run the runtime and compiler under address and undefined behavior sanitizers
- [ ] No known wrong-code bugs
- [ ] Several real programs running in production for months

Stability:

- [ ] Written language specification
- [ ] Versioning and compatibility promise
- [ ] Complete standard library documentation
- [ ] Security policy and a way to report vulnerabilities
- [ ] Reproducible, signed releases for every supported platform
- [ ] Contributor guide, issue templates and changelog

## What production ready means

All of these must be true before 1.0:

- Typed TypeScript works, and anything unsupported gives a clear error, never a wrong result
- Speed stays close to Rust on math, memory, string and server benchmarks
- macOS and Linux are fully supported and tested on every change
- Debugger, editor, formatter, tests and packages all work
- Code written for 1.0 keeps compiling on every 1.x release

## Known gaps today

- Release builds do not detect use after free, double free or leaks. Test with debug builds
- `text[0]` and `.length` count UTF-8 bytes, so indexing can split a character outside ASCII
- `free` releases an array or object but not the values stored in it. Classes can do that in `dispose`
- A base constructor that calls an overridden method sees the derived fields before they are set
- Editors do not know `defer`, and report errors on it
- Generic code is checked only for the types it is used with
- `instanceof` does not work on a value typed as an interface
- Generators inside functions cannot use outer variables, and a generator has no `throw()`
- Tuples cannot have optional or rest elements
- Arrays cannot be passed as `Iterable<T>`
- An error freed through an interface type leaks its message
- Editors treat sized types as plain `number`, so only the compiler reports missing conversions
- Plain `number` is always a 64-bit float. Use `number32` in hot loops
- `%` on plain `number` is about 14 times slower than in Node

Design decisions, code layout and benchmark numbers are in [memory.md](memory.md).
