---
title: Status and roadmap
description: What works in Mero today, what does not, and the order it will be built in.
---

Mero has finished 7 of 10 milestones: all up to the eighth, except that the macOS download of the fifth is not signed yet. It is ready to try, but not to build real software with.

## Works today

- Numbers, sized integers, `float32`, and booleans
- All string, array, number and `Object` methods of JavaScript, with a few gaps listed below
- Fixed-size arrays and views
- `Record<string, T>` with `in`, `delete` and `for...in`
- Objects, interfaces, type aliases and enums
- Classes with inheritance, abstract methods, getters and setters
- Arrow functions, closures, and default and rest parameters
- Destructuring with defaults, spread, and tagged templates
- `#private` fields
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
- `console.log` of whole objects and arrays, `console.table` and the other printing methods
- Files, folders, paths, and streams
- Arguments, environment variables, other programs and signals
- JSON, regular expressions, `Math` and random numbers
- Dates in UTC and the local time zone
- `URL`, `URLSearchParams`, `btoa`, `TextEncoder` and `structuredClone`
- `async`, `await`, promises and timers
- `fetch`, `Headers` and `AbortController`
- Threads, locks, atomics and channels, with data race detection in debug builds
- TCP, UDP, TLS, HTTP servers and requests, and cryptography
- C libraries: calling them, and building static and shared libraries from Mero
- Debug and release builds for macOS, Linux and Windows, from any of them to any other
- WebAssembly for hosts with WASI
- Every compile error at once, and warnings for unused names, dead code and missing frees
- Panic traces, and source lines and variables in `lldb` and `gdb`
- A formatter, a test runner, a language server and a VS Code extension

## Not supported yet

- `any` and `unknown`
- `.then`, `.catch` and `.finally` on promises. Use `await` and `try`
- `bigint`, symbols and `Proxy`
- `Uint8Array`, `WeakMap` and `WeakSet`. Use `unumber8[]` and `Map`
- `Intl`, `toLocaleString` and named time zones
- `Object.freeze` and `Object.seal`. Use `readonly`
- `console.group`, `time`, `count`, `dir` and `assert`
- Getters in object literals, static blocks and the `cause` of an error
- A function as the second argument of `JSON.stringify`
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

The [roadmap](https://github.com/zahinafsar/mero-lang/blob/main/ROADMAP.md) has the full task list.
