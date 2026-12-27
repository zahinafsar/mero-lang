---
title: Strings and printing
description: Text values and console.log.
---

Strings use single or double quotes:

```ts
const name = "trust";
let mood = 'good';
console.log(name === "trust");
```

You can store strings, pass them to functions, print them, and compare them with `===` and `!==`. Joining strings, `.length`, indexing and template strings are not supported yet.

The usual escapes work: `\n`, `\t`, `\\`, `\x41`, `\u0041` and `\u{1F600}`.

## console.log

`console.log` prints any number of values with a space between them:

```ts
let count: number32 = 3;
console.log("count:", count, true, 0.1 + 0.2);
```

```text
count: 3 true 0.30000000000000004
```

Floats print with the fewest digits that identify them exactly. Very large and very small ones use an exponent, such as `1e+21`. Format codes such as `%d` are not supported: the compiler reports an error if the first of several values contains one.
