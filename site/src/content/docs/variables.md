---
title: Variables
description: Declare values with let and const, and let the compiler infer their types.
---

Use `const` for values that never change and `let` for the rest:

```ts
const name = "trust";
let count = 0;
count += 1;
```

Every variable needs an initial value. `var` is not supported yet.

## Types

The compiler infers a type from the initial value. A number literal becomes `number`, a 64-bit float. Write the type when you want something else:

```ts
let price = 19.99;
let total: number64 = 0;
let isReady: boolean = false;
```

The types available today are the [number types](../number-types/), `boolean`, [`string`](../strings/) and [arrays](../arrays/) such as `number[]`.

## using

`using` declares a constant that is freed when its block ends. It is for strings and arrays that need memory:

```ts
using label = "count: " + 3;
console.log(label);
```

[Memory](../memory/) explains when you need it.

## Scope

Variables belong to the block they are declared in. An inner block can reuse a name:

```ts
let x = 1;
{
  let x = 2;
  console.log(x);
}
console.log(x);
```

```text
2
1
```

Using a variable before its declaration is a compile error. The compiler also follows function calls. It rejects a top-level call that could read a global variable too early:

```ts
function read(): number {
  return total;
}
read();
let total = 1;
```

```text
main.ts:4:1: error: this call can use 'total' before it is declared
  read();
  ^
```
