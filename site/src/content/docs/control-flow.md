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

A condition can be a boolean, a number or a string. `0`, `NaN` and `""` count as false.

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

## Not supported yet

`switch`, labels, `for...of` and `for...in`.
