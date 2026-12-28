---
title: Iterators and generators
description: Make your own types work with for...of, and produce values one at a time.
---

## Generators

A `function*` hands out values with `yield`, and pauses until the next one is needed:

```ts
function* countTo(limit: number): Generator<number> {
  for (let value = 1; value <= limit; value++) {
    yield value;
  }
}

for (const value of countTo(3)) {
  console.log(value);
}
```

```text
1
2
3
```

`yield*` hands out every value of another generator. `[...countTo(3)]` and `Array.from(countTo(3))` collect the values in an array.

## Iterators

An object works in `for...of` if it has a `[Symbol.iterator]()` method. A generator method is the shortest way to write one:

```ts
class Team {
  constructor(private names: string[]) {}

  *[Symbol.iterator](): Generator<string> {
    for (const name of this.names) {
      yield name;
    }
  }
}

using names = ["Ada", "Bob"];
using team = new Team(names);
for (const name of team) {
  console.log(name);
}
```

```text
Ada
Bob
```

You can also write a class with a `next()` method that returns `{ done, value }`.

## Calling next yourself

`next()` returns `done` and `value`. The value passed to `next` becomes the result of `yield`:

```ts
function* total(): Generator<number, void, number> {
  let sum = 0;
  while (true) {
    sum += yield sum;
  }
}

using running = total();
running.next();
running.next(5);
console.log(running.next(10).value);
```

```text
15
```

If a `yield` needs a value and `next()` is called without one, the program panics.

## Memory

A generator is allocated, so free it with `using` or `free`. Freeing one that has not finished runs its `defer`, `using` and `finally` blocks.

`for...of` frees the generator itself when the call is written in the loop, as in the first example.

Values passed to a generator must stay alive until it finishes.

## Not supported yet

- The `throw()` method of a generator
- Generators inside functions that use outer variables
- Rest parameters in a generator, and `yield` inside `defer` or `finally`
- Passing an array where an `Iterable<T>` is expected
- Async generators
