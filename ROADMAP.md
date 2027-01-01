# Roadmap

The order may change as the language grows.

## Up next

1. [ ] Sign the macOS download, which needs a paid Apple account
2. [ ] Milestone 9: packages

## Open decisions

- [ ] Add a typed IR between the checker and LLVM, or keep generating directly from the syntax tree
- [ ] License

## Milestones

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
- [x] Basic editor types in `lib/mero.d.ts`

### 2. Memory, strings and arrays (done)

Groundwork:

- [x] Test suite: programs with expected output, programs with expected compile errors, debug and release
- [x] Replace the flat list of built-in types with structured types
- [x] Resolve type names in the checker instead of the parser, so programs can define types

Memory:

- [x] General allocator and arena allocator
- [ ] Allocators written in Mero (classes now exist, not started)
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

- [x] Files, directories and paths
- [x] Arguments, environment variables, exit codes
- [x] stdin, stdout and stderr, buffered and streaming
- [x] Child processes and signals
- [x] `Math`, dates, timers, random numbers
- [x] JSON parse and stringify
- [x] Regular expressions

Release:

- [x] `mero run`
- [x] `mero --version`
- [x] `mero check`
- [x] Bundle LLVM, so users do not need Homebrew
- [ ] Signed macOS download
- [x] CI that builds and tests every change
- [x] Getting started guide and language reference
- [x] At least one real CLI tool written in Mero: `examples/search`

### 6. Developer tools (done)

- [x] Report several errors at once instead of stopping at the first
- [x] Warnings: unused variables, unreachable code, missing frees
- [x] Debug info, so `lldb` shows Mero source lines and variables
- [x] Stack traces on panic
- [x] Language server: errors, completion, hover, go to definition, rename
- [x] VS Code extension and the file extension `.mero`
- [x] `mero fmt`
- [x] `mero test`
- [x] Profiling guide and `--profile`

### 7. Platforms and C interop (done)

- [x] Call C functions and link C libraries
- [x] Export Mero functions to C, build static and shared libraries
- [x] C-compatible struct layout and raw pointers
- [x] Linux x86-64 and arm64, including fully static binaries
- [x] macOS x86-64
- [x] Windows x86-64
- [x] Cross-compilation
- [x] WebAssembly

### 8. Concurrency and servers (done)

- [x] Threads, atomics, mutexes, channels
- [x] Data race detection in debug
- [x] `async`, `await`, `Promise` and an event loop
- [x] TCP, UDP and DNS
- [x] TLS and cryptography through a proven library, not our own
- [x] HTTP client and server
- [x] Server benchmarks against Rust, Go and Node

### 9. Packages and remaining TypeScript

- [ ] Project file, dependencies, lockfile with checksums
- [ ] Package registry or Git-based packages
- [ ] Incremental and parallel builds
- [x] JavaScript built-ins: every string, array, number and object method, `Promise.allSettled` and `any`, `fetch`, `URL`
- [ ] `Intl`, `toLocaleString` and time zones, as a separate library
- [x] Tagged templates, destructuring defaults, `#private` fields
- [ ] Decorators, namespaces, `bigint`, symbols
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
- A position inside an emoji gives the whole emoji, where JavaScript gives half of one
- No `Intl`, `toLocaleString` or named time zones
- No `Uint8Array`, `WeakMap` or `WeakSet`
- `sort()` without a function works only on strings, and promises have no `.then`, `.catch` or `.finally`. Both differ from JavaScript on purpose
- `free` releases an array or object but not the values stored in it. Classes can do that in `dispose`
- A base constructor that calls an overridden method sees the derived fields before they are set
- Generic code is checked only for the types it is used with, also in the editor
- `instanceof` does not work on a value typed as an interface
- Generators inside functions cannot use outer variables, and a generator has no `throw()`
- Tuples cannot have optional or rest elements
- Arrays cannot be passed as `Iterable<T>`
- An error freed through an interface type leaks its message
- The debugger shows values but cannot run Mero expressions, and was not tried on Windows
- The warning for missing frees only sees values that never leave their function
- Panic traces stop at the last `await`
- Plain `number` is always a 64-bit float. Use `number32` in hot loops
- `JSON.stringify` takes a list of names but no replacer function
- `console.log` does not detect an object that contains itself
- Regular expressions have no `\p{...}`, and some patterns can take extremely long on certain text
- There are no async generators
- An error that `catch` received cannot be kept or passed to `reject`, because `catch` frees it
- HTTP has no HTTP/2, WebSockets, compression or streamed bodies
- Data races are only found in debug builds, and only in code that ran
- C structs cannot be passed by value, and there are no C unions, bit fields or packed structs
- Windows programs and the Windows compiler are tested under Wine and in CI, not yet on many real computers
- WebAssembly programs have no threads, sockets or cryptography
- `%` on plain `number` is about 14 times slower than in Node
