---
title: Error handling
description: Throwing, catching and cleaning up after errors.
---

Use errors for problems a program can recover from. A [panic](../errors/#panics) is different: it stops the program and cannot be caught.

## throw and catch

```ts
function parseAge(text: string): number {
  const age = Number(text);
  if (age < 18) {
    throw new Error("too young");
  }
  return age;
}

try {
  console.log(parseAge("42"));
  console.log(parseAge("7"));
} catch (error) {
  console.log(error.message);
} finally {
  console.log("done");
}
```

```text
42
too young
done
```

`finally` runs in every case. Only `Error` and classes that extend it can be thrown.

## Your own errors

Extend `Error`, and use `instanceof` to tell errors apart:

```ts
class NotFound extends Error {
  constructor(public id: number) {
    super("not found");
    this.name = "NotFound";
  }
}

function load(id: number): string {
  if (id > 10) {
    throw new NotFound(id);
  }
  return "item";
}

try {
  console.log(load(50));
} catch (error) {
  if (error instanceof NotFound) {
    console.log(error.name, error.id);
  } else {
    throw error;
  }
}
```

```text
NotFound 50
```

## Who frees an error

The `catch` block does. The error is freed when the block ends, unless you throw it again. To keep something from it, copy the value out before the block ends.

## Cleaning up

`defer` and `using` run when an error leaves the block. `errdefer` runs only in that case, which suits a function that hands its result to the caller:

```ts
function build(fails: boolean): number[] {
  const list = [1, 2, 3];
  errdefer free(list);
  if (fails) {
    throw new Error("failed");
  }
  return list;
}

using list = build(false);
console.log(list.length);
```

```text
3
```

Without `errdefer`, the list would leak when `build` throws.

## Errors nobody catches

The program prints the error and where it was thrown, then exits with code 1:

```text
uncaught Error: broken
  at main.mero:4:9
```

## Errors from the library

A failed file or process call throws a [`SystemError`](../files/#errors) with a `code`. Text that is not valid [JSON](../json/#reading) throws a `JsonError`. Both extend `Error`.

## What it costs

A function that can throw returns the error next to its result, and the caller checks for it. Functions that cannot throw are unchanged.

## Not supported yet

- `cause` and `stack`
- Destructuring in `catch`
