---
title: Math, dates and random numbers
description: The Math functions, dates, waiting and random values.
---

## Math

`Math` has the usual constants and functions, and needs no import:

```ts
console.log(Math.max(1, 5, 3), Math.round(2.5), Math.hypot(3, 4), Math.PI);
```

```text
5 3 5 3.141592653589793
```

They work on `number` and return `number`. Convert the result when you need a sized integer: `number32(Math.floor(x))`.

## Dates

```ts
using day = new Date("2024-02-29T12:30:00Z");
using text = day.toISOString();
console.log(text, day.getUTCDay());
day.setUTCDate(day.getUTCDate() + 1);
console.log(day.getUTCMonth(), day.getTime());
```

```text
2024-02-29T12:30:00.000Z 4
2 1709296200000
```

`new Date()` is the current moment. `new Date(2024, 1, 29)` uses the local time zone, and months start at 0. `Date.now()`, `Date.parse(text)` and `Date.UTC(...)` give milliseconds since 1970.

Only the ISO format can be parsed. A date that makes no sense has the time `NaN`.

There is no `toLocaleString` or `Intl`, and no other time zones than UTC and the computer's own. They may come later as a separate library.

## Measuring and waiting

```ts
import { now, sleep } from "mero:time";

const start = now();
sleep(5);
console.log(now() - start >= 5);
```

`now()` counts milliseconds, never goes backwards, and suits measuring. `sleep` returns `false` if a [watched signal](../processes/#signals) ended it early.

`sleep` stops the whole thread. In [async](../async/) code, use `await delay(5)` from the same module.

## Random numbers

```ts
import { Random, randomInteger } from "mero:random";

const dice = randomInteger(1, 6);
console.log(dice >= 1 && dice <= 6);

using repeatable = new Random(42);
console.log(repeatable.integer(1, 100));
```

`random()`, `randomInteger(from, to)` and `randomBytes(count)` draw from the operating system. `Random` gives the same sequence for the same seed, which helps in tests. Do not use it for passwords or keys.
