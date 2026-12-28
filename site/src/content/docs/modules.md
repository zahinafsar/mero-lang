---
title: Modules
description: Split a program into files with import and export.
---

`export` makes a name available to other files. This is `shapes.ts`:

```ts
export interface Size {
  width: number;
  height: number;
}

export function area(size: Size): number {
  return size.width * size.height;
}
```

`main.ts` uses it with `import`:

```ts
import { area } from "./shapes";

using size = { width: 3, height: 4 };
console.log(area(size));
```

Build the main file. The compiler finds the rest:

```sh
trust build main.ts
```

## Paths

A path starts with `./` or `../`. `"./shapes"` finds `shapes.ts`, and then `shapes/index.ts`. You can also write the ending, as in `"./shapes.ts"`.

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

## Not supported yet

- Packages: only your own files can be imported
- `import(...)`, `import.meta` and `require`
