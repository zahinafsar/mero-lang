---
title: Status and roadmap
description: What works in trust today, what does not, and the order it will be built in.
---

trust is at milestone 1 of 10. It is ready to try, but not to build real software with.

## Works today

- Numbers, sized integers, `float32`, booleans and strings
- `let` and `const`, type inference and block scope
- Functions and recursion
- `if`, `while`, `do`, `for`, `break` and `continue`
- Arithmetic, comparison, bitwise and logical operators
- `console.log`
- Debug and release builds for macOS on Apple silicon

## Not supported yet

- Arrays, objects, interfaces, classes and enums
- Arrow functions, closures and functions as values
- Joining strings, `.length` and template strings
- Unions, generics, `null` and `undefined`
- `import` and `export`: a program is one file
- `throw`, `try` and `catch`
- Files, arguments, networking and `async`
- Linux and Windows

## Roadmap

| Milestone | Adds |
|---|---|
| 1. Core | Done |
| 2. Memory | Allocators, strings and arrays |
| 3. Types | Objects, classes and closures |
| 4. Full typing | Generics, unions, errors and modules |
| 5. Command line tools | Files, arguments and processes |
| 6. Developer tools | Debug info, language server, formatter and test runner |
| 7. Platforms | C interop, Linux and Windows |
| 8. Servers | Threads, async, networking and HTTP |
| 9. Ecosystem | Packages and the remaining language features |
| 10. Production ready | Version 1.0 |

Memory will be managed by hand, following Zig. There will be no garbage collector.

The [README](https://github.com/zahinafsar/trust-lang#readme) has the full task list.
