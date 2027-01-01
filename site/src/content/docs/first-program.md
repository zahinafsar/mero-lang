---
title: Your first program
description: Write, build and run a small program.
---

Create a file called `hello.mero`:

```ts
function fibonacci(n: number32): number32 {
  if (n < 2) {
    return n;
  }
  return fibonacci(n - 1) + fibonacci(n - 2);
}

console.log("fibonacci(30) =", fibonacci(30));
```

`number32` is a 32-bit integer. `fibonacci` takes one and returns one. The last line runs when the program starts, because Mero has no `main` function: a file runs from top to bottom.

## Run it

```sh
mero run hello.mero
```

```text
fibonacci(30) = 832040
```

## Build a program

`mero build` writes a program you can keep and run without mero:

```sh
mero build hello.mero
./hello
```

The program is named after the source file. Use `-o` to choose another name.

## Make it fast

The default is a debug build, which checks every integer operation. Add `--release` for an optimized program:

```sh
mero build hello.mero --release
```

[Build modes](../build-modes/) explains the difference.

## Break it on purpose

Change both `number32` types to `number16` and run a debug build. The result does not fit in 16 bits, so the program stops instead of printing a wrong number:

```text
panic: integer overflow
  at hello.mero:5:27 in fibonacci
  at hello.mero:5:10 in fibonacci
  at hello.mero:5:10 in fibonacci
  at hello.mero:5:10 in fibonacci
  at hello.mero:5:10 in fibonacci
  at hello.mero:5:10 in fibonacci
  at hello.mero:5:10 in fibonacci
  at hello.mero:8:32
```

The first line is where it happened. The others are the calls that led there.

[Number types](../number-types/) lists what each type can hold.
