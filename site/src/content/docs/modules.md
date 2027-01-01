---
title: Modules
description: Split a program into files with import and export.
---

`export` makes a name available to other files. This is `shapes.mero`:

```ts
export interface Size {
  width: number;
  height: number;
}

export function area(size: Size): number {
  return size.width * size.height;
}
```

`main.mero` uses it with `import`:

```ts
import { area } from "./shapes";

using size = { width: 3, height: 4 };
console.log(area(size));
```

Build the main file. The compiler finds the rest:

```sh
mero build main.mero
```

## Paths

A path starts with `./` or `../`. `"./shapes"` finds `shapes.mero`, then `shapes.ts`, and then `index.mero` or `index.ts` in the folder `shapes`. You can also write the ending, as in `"./shapes.mero"`.

## Forms

| Code | Meaning |
|---|---|
| `import { a, b as c } from "./x"` | Named exports |
| `import x from "./x"` | The default export |
| `import * as x from "./x"` | Everything, used as `x.a` |
| `import type { A } from "./x"` | Types only. The other file does not run |
| `import "./x"` | Only runs the file |
| `export { a, b as c }` | Exports names declared elsewhere in the file |
| `export default a` | The default export |
| `export { a } from "./x"` | Passes on names from another file |
| `export * from "./x"` | Passes on everything except the default export |

An imported variable cannot be assigned. Only the file that declares it can change it, and every other file sees the new value.

## Order

Each file runs once, before the files that import it. All of its top-level code runs, and top-level `defer` and `using` clean up when the program ends.

Two files can import each other. Functions and types work both ways. If top-level code could read a variable before the other file has set it, the compiler reports it.

## The library

Names that start with `mero:` belong to the library:

```ts
import { join } from "mero:path";

using path = join("logs", "today.txt");
console.log(path);
```

| Module | Has |
|---|---|
| [`mero:fs`](../files/) | Files and folders |
| [`mero:path`](../files/#paths) | Paths |
| [`mero:io`](../files/#standard-input-and-output) | Standard input and output |
| [`mero:process`](../processes/) | Arguments, environment, other programs and signals |
| [`mero:time`](../math-and-time/#measuring-and-waiting) | Measuring and waiting |
| [`mero:random`](../math-and-time/#random-numbers) | Random numbers |

`Math`, `Date`, [`JSON`](../json/) and [`RegExp`](../regular-expressions/) need no import. Only what you use becomes part of the program.

## Not supported yet

- Packages: only your own files and the library can be imported
- `import(...)`, `import.meta` and `require`
