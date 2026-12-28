---
title: Operators
description: Arithmetic, comparison, bitwise and logical operators.
---

Multiplication binds tighter than addition, and `**` tighter than both. Use parentheses when in doubt. Both sides must have the same type, or one side must [convert automatically](../number-types/#automatic-conversions).

## Arithmetic

`+`, `-`, `*`, `/` and `%` work on every number type. `**` works on `number` and `float32`.

Integer division drops the fraction:

```ts
let a: number32 = 17;
console.log(a / 5, a % 5);
console.log(17 / 5);
```

```text
3 2
3.4
```

Dividing an integer by zero stops the program in every build mode. Dividing a float by zero gives `Infinity` or `NaN`.

Negating an unsigned integer is a compile error.

`+` also [joins strings](../strings/#joining). If one side is a string, a number or boolean on the other side becomes text.

## Comparison

`<`, `<=`, `>` and `>=` compare numbers or strings. `===` and `!==` also work on booleans, enums, arrays and objects. Two arrays or objects are equal only if they are the same one, not if they hold the same values. `==` and `!=` mean the same as `===` and `!==`, except that `value == null` is also true for `undefined`.

## Bitwise

`&`, `|`, `^`, `~`, `<<` and `>>` work on integers and on `number`. On `number` they first convert each side to a 32-bit integer. They do not work on `float32`.

`>>>` works on `number` and on unsigned integers. On an unsigned integer it is the same as `>>`.

Shift amounts wrap at the width of the type, so shifting a `number32` by 33 shifts it by 1.

## Logical

`&&`, `||` and `!` treat `0`, `NaN` and `""` as false. Arrays and objects are always true, even empty ones. `&&` and `||` return one of their two values, so both sides need the same type:

```ts
let count: number32 = 0;
console.log(count || 10);
```

```text
10
```

`? :` also needs the same type on both sides, unless the result goes straight into a [union](../unions/).

`??` and `?.` work with missing values. See [unions and null](../unions/#null-and-undefined).

## Assignment

Every arithmetic and bitwise operator has an assignment form, such as `+=` and `<<=`. `++` and `--` work before and after a variable.

## Comma

`a, b` runs both and gives the value of `b`. It is mostly useful in the update part of a `for` loop.
