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

A condition can be a boolean, a number, a string, an array or an object. `0`, `NaN` and `""` count as false. Arrays and objects count as true, even empty ones.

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

A label lets `break` and `continue` reach an outer loop:

```ts
rows: for (let i = 0; i < 3; i++) {
  for (let j = 0; j < 3; j++) {
    if (j > i) {
      continue rows;
    }
    console.log(i, j);
  }
}
```

## switch

`switch` compares numbers, booleans, strings and [enums](../objects/#enums). A case runs into the next one unless it ends with `break` or `return`:

```ts
enum Light {
  Red,
  Yellow,
  Green,
}

function action(light: Light): string {
  switch (light) {
    case Light.Red:
    case Light.Yellow:
      return "stop";
    case Light.Green:
      return "go";
  }
}

console.log(action(Light.Yellow));
```

```text
stop
```

The compiler knows that this `switch` covers every value of the enum, so no `default` is needed.

Unlike in JavaScript, each case has its own scope. A `let` in one case is not visible in the next.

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

`for...of` also works on a [`Map` or `Set`](../collections/), and on [your own types](../iterators/).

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

It is mostly used to [free memory](../memory/#defer). `errdefer` runs only when an [error](../error-handling/#cleaning-up) leaves the block.

## Not supported yet

`for...in`.
