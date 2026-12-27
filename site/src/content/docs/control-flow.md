---
title: Control flow
description: Branches and loops.
---

## if and else

```ts
let score = 82;
if (score >= 90) {
  console.log("great");
} else if (score >= 60) {
  console.log("passed");
} else {
  console.log("try again");
}
```

A condition can be a boolean, a number, a string or an array. `0`, `NaN` and `""` count as false. An empty array counts as true.

## Loops

trust has `for`, `while` and `do` loops. `break` leaves a loop and `continue` skips to the next round:

```ts
let total: number64 = 0;
for (let i: number32 = 0; i < 10; i++) {
  if (i % 2 === 0) {
    continue;
  }
  total += i;
}
console.log(total);
```

```text
25
```

## for...of

`for...of` goes through the values of an array or the characters of a string:

```ts
using scores = [90, 72, 85];
let sum = 0;
for (const score of scores) {
  sum += score;
}
console.log(sum);
```

```text
247
```

## defer

`defer` runs a statement when the block ends, even if it ends early with `return`, `break` or `continue`:

```ts
{
  defer console.log("last");
  console.log("first");
}
```

```text
first
last
```

It is mostly used to [free memory](../memory/#defer).

## Not supported yet

`switch`, labels and `for...in`.
