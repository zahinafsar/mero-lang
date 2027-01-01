---
title: Memory
description: What allocates, how to free it, and how arenas make it fast.
---

Mero has no garbage collector. Code that needs memory gets it from the current allocator, and you decide when it is freed.

## What needs freeing

- Strings made by `+`, a template, `String(...)`, `replace` or `join`
- Strings, arrays and objects returned by the [library](../files/), such as `readFile`
- Arrays made by `[...]`, `new Array`, `split`, `map` or `filter`
- Objects made by `{ ... }` or `new`
- [Closures](../functions/#closures) that are stored or returned and use outside variables
- Arenas

String literals, `slice`, `trim`, views and `FixedArray` do not need it. Text that you only print, join or compare is freed for you, so `console.log(a + b)` is fine.

## using

`using` frees a value when its block ends:

```ts
function greet(name: string) {
  using message = "Hello, " + name;
  console.log(message);
}
```

It works however the block ends, including `return`, `break` and `continue`.

## defer

`defer` runs any statement when the block ends. Several run in reverse order:

```ts
const list = [1, 2, 3];
defer free(list);
```

## free

`free` releases a value right away. Use it when a value outlives the block it was made in:

```ts
function build(): string {
  return "a" + 1;
}
const text = build();
console.log(text);
free(text);
```

Freeing an array or object does not free the values stored inside it. A class can do that in its [`dispose`](../classes/#cleanup-with-dispose) method.

Free an object while the allocator that made it is the current one. Debug builds report it if you do not.

`text += "x"` makes a new string and leaves the old one behind. To build long text, push the pieces to an array and `join` them.

## Arenas

An arena hands out memory from one large block and frees everything at once. It is faster, and you do not have to free each value:

```ts
using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);

let line = "";
for (let i: number32 = 0; i < 5; i++) {
  line += i + " ";
}
console.log(line);
```

`resetArena(arena)` empties an arena so you can reuse it, for example once per round of a loop.

## Finding mistakes

Debug builds check every use of memory:

```text
panic: use after free
  at main.mero:3:13
  freed at main.mero:2:1
```

They also list what was never freed when the program ends:

```text
leak: 2 allocations were never freed
  at main.mero:3:8
```

Release builds do not check this. Always test with a debug build first.
