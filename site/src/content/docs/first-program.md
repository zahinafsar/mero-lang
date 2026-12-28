---
title: Your first program
description: Write, build and run a small program.
---

Create a file called `hello.ts`:

```ts
function fibonacci(n: number32): number32 {
  if (n < 2) {
    return n;
  }
  return fibonacci(n - 1) + fibonacci(n - 2);
}

console.log("fibonacci(30) =", fibonacci(30));
```

`number32` is a 32-bit integer. `fibonacci` takes one and returns one. The last line runs when the program starts, because trust has no `main` function: a file runs from top to bottom.

## Run it

```sh
trust run hello.ts
```

```text
fibonacci(30) = 832040
```

## Build a program

`trust build` writes a program you can keep and run without trust:

```sh
trust build hello.ts
./hello
```

The program is named after the source file. Use `-o` to choose another name.

## Make it fast

The default is a debug build, which checks every integer operation. Add `--release` for an optimized program:

```sh
trust build hello.ts --release
```

[Build modes](../build-modes/) explains the difference.

## Break it on purpose

Change both `number32` types to `number16` and run a debug build. The result does not fit in 16 bits, so the program stops instead of printing a wrong number:

```text
panic: integer overflow
  at hello.ts:5:27
```

[Number types](../number-types/) lists what each type can hold.
