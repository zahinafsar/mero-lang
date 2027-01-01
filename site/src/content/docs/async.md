---
title: Async
description: Promises, await, timers, and who frees what.
---

An `async` function can wait without stopping the rest of the program:

```ts
import { delay } from "mero:time";

async function load(name: string, milliseconds: number): Promise<string> {
  await delay(milliseconds);
  return `loaded ${name}`;
}

const [first, second] = await Promise.all([load("a", 20), load("b", 10)]);
console.log(first);
console.log(second);
free(first);
free(second);
```

```text
loaded a
loaded b
```

`await` works in `async` functions and at the top level of a file. An `async` function starts running at once and pauses at its first `await`.

## Who frees a promise

`await` does. It frees the promise and hands you the result, which you free like any other value. So each promise is awaited exactly once:

- Awaiting one twice panics in debug builds.
- Calling an `async` function as a statement, without `await`, is a compile error.
- A promise that is stored but never awaited is reported as a leak.

To let something run on its own, pass it to `detach`, or write `void` in front of it:

```ts
import { delay } from "mero:time";

async function report(): Promise<void> {
  await delay(5);
  console.log("in the background");
}

detach(report());
console.log("started");
```

```text
started
in the background
```

The program ends once nothing is left to wait for. An `await` that could never finish is a panic instead of a program that hangs.

## Values must outlive the wait

Between two `await`s, other code runs. Do not free something that a waiting function still uses:

```ts
async function total(list: number[]): Promise<number> {
  await Promise.resolve(0);
  return list.length;
}

using list = [1, 2, 3];
console.log(await total(list));
```

```text
3
```

`using` and `defer` in an `async` function run when the function ends, also when it ends with an error.

## Errors

An error thrown in an `async` function comes out of the `await`:

```ts
async function fail(): Promise<void> {
  throw new Error("it broke");
}

try {
  await fail();
} catch (error) {
  console.log(error.message);
}
```

```text
it broke
```

If a detached promise fails, the program ends with that error.

Promises have no `.then`, `.catch` or `.finally`. `await` and `try` do the same, and keep the code in the order it runs.

## Several at once

- `Promise.all([...])` waits for every promise, then returns all results or throws the first error. It waits for the others even if one fails, because they may still use your data.
- `Promise.allSettled([...])` waits for every promise and tells you how each one ended.
- `Promise.any([...])` returns the first result, and throws an `AggregateError` if all fail.
- `Promise.race([...])` returns the first one that finishes. The others keep running, and their results are dropped.
- `Promise.resolve(value)` and `Promise.reject(error)` make finished promises.

## Making a promise

```ts
const answer = await new Promise<number>((resolve) => {
  setTimeout(() => resolve(42), 5);
});
console.log(answer);
```

```text
42
```

## Timers

`setTimeout`, `setInterval`, `clearTimeout` and `clearInterval` are built in. `delay` from `mero:time` is usually simpler. A running interval keeps the program alive.

An interval that stops itself needs its variable first:

```ts
let count = 0;
let timer = 0;
timer = setInterval(() => {
  count++;
  if (count === 3) {
    clearInterval(timer);
    console.log("done");
  }
}, 1);
```

```text
done
```

## Slow work

`async` code runs on one thread. A long calculation, `sleep`, or reading a large file stops everything else on it. Move such work to [another thread](../threads/#waiting-without-blocking).

## Not supported yet

- Async generators and `for await`
- Rest parameters in `async` functions
