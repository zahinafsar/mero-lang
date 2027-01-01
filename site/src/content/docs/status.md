---
title: Status and roadmap
description: What works in trust today, what does not, and the order it will be built in.
---

trust has finished 7 of 10 milestones: all up to the eighth, except that the macOS download of the fifth is not signed yet. It is ready to try, but not to build real software with.

## Works today

- Numbers, sized integers, `float32`, and booleans
- Strings: joining, templates, searching, splitting and converting
- Arrays, fixed-size arrays and views
- Objects, interfaces, type aliases and enums
- Classes with inheritance, abstract methods, getters and setters
- Arrow functions, closures, and default and rest parameters
- `map`, `filter`, `reduce`, `sort` and other array methods that take a function
- Destructuring and spread
- Unions, literal types, `null` and `undefined`, with narrowing
- `?.`, `??`, `!`, and optional parameters and properties
- Generic functions, classes, interfaces and types
- Tuples, `readonly`, `as`, `satisfies` and intersections
- `keyof`, mapped, conditional and template literal types, and utility types such as `Partial`
- Function overloads
- `throw`, `try`, `catch`, `finally` and `errdefer`
- `Map`, `Set`, iterators and generators
- `import` and `export` between files
- `defer`, `using`, `free` and arenas
- `let`, `const` and `var`, type inference and block scope
- Functions and recursion
- `if`, `while`, `do`, `for`, `for...of`, `switch` and labels
- Arithmetic, comparison, bitwise and logical operators
- `console.log`, `console.error` and the other printing methods
- Files, folders, paths, and streams
- Arguments, environment variables, other programs and signals
- JSON, regular expressions, `Math`, dates and random numbers
- `async`, `await`, promises and timers
- Threads, locks, atomics and channels, with data race detection in debug builds
- TCP, UDP, TLS, HTTP servers and requests, and cryptography
- C libraries: calling them, and building static and shared libraries from trust
- Debug and release builds for macOS, Linux and Windows, from any of them to any other
- WebAssembly for hosts with WASI
- Every compile error at once, and warnings for unused names, dead code and missing frees
- Panic traces, and source lines and variables in `lldb` and `gdb`
- A formatter, a test runner, a language server and a VS Code extension

## Not supported yet

- Printing a whole object or array
- `any` and `unknown`
- Packages
- HTTP/2, WebSockets and streamed bodies
- C structs passed by value, unions and bit fields
- Windows on ARM

## Roadmap

| Milestone | Adds |
|---|---|
| 1. Core | Done |
| 2. Memory | Done |
| 3. Types | Done |
| 4. Full typing | Done |
| 5. Command line tools | Done, except for a signed macOS download |
| 6. Developer tools | Done |
| 7. Platforms | Done |
| 8. Servers | Done |
| 9. Ecosystem | Packages and the remaining language features |
| 10. Production ready | Version 1.0 |

[Memory](../memory/) is managed by hand, following Zig. There is no garbage collector.

The [roadmap](https://github.com/zahinafsar/trust-lang/blob/main/ROADMAP.md) has the full task list.
