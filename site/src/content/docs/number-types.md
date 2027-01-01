---
title: Number types
description: Integers and floats with an exact size, and the rules for converting between them.
---

`number` is the default type for a number, a 64-bit float. The other types have an exact size too, and most of them are integers:

| Type | Holds | Smallest | Largest |
|---|---|---|---|
| `number` | 64-bit float | | |
| `float32` | 32-bit float | | |
| `number8` | signed integer | -128 | 127 |
| `number16` | signed integer | -32,768 | 32,767 |
| `number32` | signed integer | -2,147,483,648 | 2,147,483,647 |
| `number64` | signed integer | -9,223,372,036,854,775,808 | 9,223,372,036,854,775,807 |
| `unumber8` | unsigned integer | 0 | 255 |
| `unumber16` | unsigned integer | 0 | 65,535 |
| `unumber32` | unsigned integer | 0 | 4,294,967,295 |
| `unumber64` | unsigned integer | 0 | 18,446,744,073,709,551,615 |

Use `number32` for counters in hot loops. Plain `number` is always a float, and integer math is usually faster.

## Literals

A number literal takes the type it is used with. If it does not fit, the program does not compile:

```ts
let small: number8 = 100;
let next = small + 1;
let broken: number8 = 300;
```

```text
main.mero:3:23: error: this value does not fit in number8
  let broken: number8 = 300;
                        ^
```

You can write literals in decimal, hexadecimal (`0xff`), octal (`0o17`) or binary (`0b101`), with `_` between digits.

## Automatic conversions

A value converts by itself when nothing can be lost:

- to a wider integer, such as `number8` to `number32` or `unumber8` to `number16`
- from any integer of 32 bits or less to `number`
- from any integer of 16 bits or less to `float32`
- from `float32` to `number`

```ts
let small: number8 = 5;
let wide: number64 = small;
```

## Explicit conversions

Everything else must be written out. Call the type like a function, and use `Number` to convert to `number`:

```ts
let price = 19.99;
let whole = number32(price);

let id: number64 = 42;
let float = Number(id);
```

Converting a float to an integer drops the fraction. Booleans convert to 0 and 1. For a string, use `Number` first: `number32(Number("42"))`.

If the value does not fit, a debug build stops with a panic. A release build does not check:

- a float becomes the closest value the type can hold, and `NaN` becomes 0
- an integer keeps its lowest bits, so 300 becomes 44 as a `number8`

## Lengths and positions

`.length`, `indexOf`, `push` and `charCodeAt` give a `number`, but the compiler knows the range of the result. It converts by itself to any integer type that can hold that range:

```ts
using list = [1, 2, 3];
const count: number32 = list.length;
```

An array or string holds at most 1,073,741,823 values or bytes, so `number32` always fits a length.
