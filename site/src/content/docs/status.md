---
title: Status and roadmap
description: What works in trust today, what does not, and the order it will be built in.
---

trust has finished 2 of 10 milestones. It is ready to try, but not to build real software with.

## Works today

- Numbers, sized integers, `float32`, and booleans
- Strings: joining, templates, searching, splitting and converting
- Arrays, fixed-size arrays and views
- `defer`, `using`, `free` and arenas
- `let` and `const`, type inference and block scope
- Functions and recursion
- `if`, `while`, `do`, `for`, `for...of`, `break` and `continue`
- Arithmetic, comparison, bitwise and logical operators
- `console.log`
- Debug and release builds for macOS on Apple silicon

## Not supported yet

- Objects, interfaces, classes and enums
- Arrow functions, closures and functions as values
- `map`, `filter`, `sort` and other array methods that take a function
- Unions, generics, `null` and `undefined`
- `import` and `export`: a program is one file
- `throw`, `try` and `catch`
- Files, arguments, networking and `async`
- Linux and Windows

## Roadmap

| Milestone | Adds |
|---|---|
| 1. Core | Done |
| 2. Memory | Done |
| 3. Types | Objects, classes and closures |
| 4. Full typing | Generics, unions, errors and modules |
| 5. Command line tools | Files, arguments and processes |
| 6. Developer tools | Debug info, language server, formatter and test runner |
| 7. Platforms | C interop, Linux and Windows |
| 8. Servers | Threads, async, networking and HTTP |
| 9. Ecosystem | Packages and the remaining language features |
| 10. Production ready | Version 1.0 |

[Memory](../memory/) is managed by hand, following Zig. There is no garbage collector.

The [README](https://github.com/zahinafsar/trust-lang#readme) has the full task list.
