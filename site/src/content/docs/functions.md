---
title: Functions
description: Declare functions, pass them around and understand what closures cost.
---

Parameters need a type. The return type can be inferred:

```ts
function area(width: number, height: number) {
  return width * height;
}

console.log(area(3, 4));
```

You can call a function before the line that declares it.

## Return types

A recursive function needs a written return type:

```ts
function factorial(n: number): number {
  if (n <= 1) {
    return 1;
  }
  return n * factorial(n - 1);
}
```

Use `void` for functions that return nothing. If a function returns a value, every path through it must return one. The compiler reports the ones that do not.

## Default and rest parameters

```ts
function power(base: number, exponent = 2): number {
  return base ** exponent;
}

function sum(...values: number[]): number {
  let total = 0;
  for (const value of values) {
    total += value;
  }
  return total;
}

console.log(power(3), power(2, 10), sum(1, 2, 3));
```

```text
9 1024 6
```

A parameter with `?` can be left out. It is then `undefined`, so [check it](../unions/) before using it:

```ts
function greet(name: string, title?: string): void {
  console.log(title ?? "Dear", name);
}

greet("Ada");
greet("Ada", "Countess");
```

```text
Dear Ada
Countess Ada
```

The array behind a rest parameter is freed when the call ends, so do not keep it. Default values do not carry over when a function is stored in a variable with a function type.

## Functions as values

Functions can be stored, passed and returned. An arrow function is a short way to write one:

```ts
const double = (n: number): number => n * 2;

function twice(change: (n: number) => number, value: number): number {
  return change(change(value));
}

console.log(twice(double, 3), twice(n => n + 1, 3));
```

```text
12 5
```

## Closures

A function can use variables from the code around it. What that costs depends on where you write it.

A function written directly as an argument lives on the stack. There is nothing to free:

```ts
using list = [1, 2, 3];
let total = 0;
list.forEach(value => {
  total += value;
});
console.log(total);
```

```text
6
```

A function that is stored or returned needs memory if it uses variables from outside, so you have to free it:

```ts
function counter(): () => number {
  let count = 0;
  return () => {
    count++;
    return count;
  };
}

using next = counter();
next();
console.log(next());
```

```text
2
```

A function that uses no outside variables never allocates. Freeing one does nothing.

If you call a function that keeps its argument for later, store the closure in a variable first. The compiler reports this when it can see that the function keeps it. Otherwise a debug build panics when the closure is used too late.

## Arrays and strings

An array is shared, not copied, so a function can change the array it was given:

```ts
function addZero(list: number[]) {
  list.push(0);
}

using values = [1, 2];
addZero(values);
console.log(values.length);
```

```text
3
```

A [`FixedArray`](../arrays/#fixed-size-arrays) is copied instead.

If a function returns a new string or array, the caller has to free it. `using` does that:

```ts
function greeting(name: string): string {
  return "Hello, " + name;
}

using text = greeting("Ada");
console.log(text);
```

## Overloads

List several signatures to give each kind of argument its own result type. The last one holds the body:

```ts
function double(value: string): string;
function double(value: number): number;
function double(value: string | number): string | number {
  if (typeof value === "string") {
    return value + value;
  }
  return value * 2;
}

console.log(double(4) + 1);
using text = double("ab");
console.log(text);
```

```text
9
abab
```

The program checks the result when it runs, and panics if the body returns a type the signature does not promise.

## Not supported yet

Overloads with type parameters or in interfaces, optional parameters in function types, and comparing two functions.
