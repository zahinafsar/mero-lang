---
title: Testing
description: Write tests with trust:test and run them with trust test.
---

Tests sit in files that end in `.test.tr`. Import `test` and `expect` from `trust:test`:

```ts
import { expect, test } from "trust:test";
import { add, divide } from "./math";

test("adds", () => {
  expect(add(1, 2)).toBe(3);
});

test("divides", () => {
  expect(divide(6, 3)).toBe(3);
  expect(() => divide(1, 0)).toThrow("divide by zero");
});
```

Run every test below the current folder:

```sh
trust test
```

```text
math.test.tr
  ok    adds
  FAIL  divides
        expected 3 but got 2
        at math.test.tr:9:24
  1 passed, 1 failed

0 of 1 test files passed
```

The command exits with 1 if anything fails. You can name files or folders, and run only the tests whose name contains a text:

```sh
trust test src/math.test.tr --filter divides
```

## Checks

| Check | Passes when |
|---|---|
| `expect(value).toBe(other)` | `value === other` |
| `expect(value).toEqual(other)` | Both have the same content, compared as JSON |
| `expect(() => call()).toThrow()` | The function throws an error |
| `expect(() => call()).toThrow("text")` | It throws one whose message contains the text |

Put `.not` in front to turn a check around, as in `expect(1).not.toBe(2)`.

A failed check ends its test. The next test still runs.

## Waiting for promises

A test function can be `async`. Put `await` in front of `test`, so that the tests run one after another:

```ts
await test("loads", async () => {
  expect(await load()).toBe(5);
});
```

## How tests run

Every test file is its own program, built in debug mode. So the tests also catch integer overflow, use after free and [leaks](../memory/#finding-mistakes). A panic ends its file, and the other files still run.
