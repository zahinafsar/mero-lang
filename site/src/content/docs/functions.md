---
title: Functions
description: Declare functions, infer return types and use recursion.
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

## Not supported yet

Arrow functions, nested functions, functions as values, and optional, default or rest parameters. Functions can only be declared at the top level of a file.
