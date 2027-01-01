---
title: Unions and null
description: Values that can have more than one type, and how to tell them apart.
---

A union lists the types a value can have:

```ts
function describe(value: string | number): string {
  if (typeof value === "string") {
    return value;
  }
  return "a number";
}

console.log(describe("text"), describe(5));
```

```text
text a number
```

Inside the `if`, the compiler knows that `value` is a string. After it, only `number` is left. This is called narrowing.

## null and undefined

A type does not include `null` or `undefined` unless you add them. The compiler makes you check before you use the value:

```ts
function find(list: string[], wanted: string): number | null {
  for (let index = 0; index < list.length; index++) {
    if (list[index] === wanted) {
      return index;
    }
  }
  return null;
}

using names = ["Ada", "Bob"];
const found = find(names, "Bob");
if (found !== null) {
  console.log(found + 1);
}
```

```text
2
```

| Operator | Result |
|---|---|
| `a ?? b` | `b` if `a` is `null` or `undefined`, otherwise `a` |
| `a?.b` | `undefined` if `a` is `null` or `undefined`, otherwise `a.b`. Also `a?.[i]` and `a?.()` |
| `a!` | `a`, and a panic in every build if it is `null` or `undefined` |
| `a ??= b` | Assigns `b` only if `a` is `null` or `undefined` |

`||=` and `&&=` assign when the left side is false or true.

## Ways to narrow

| Check | Works on |
|---|---|
| `typeof value === "string"` | Strings, numbers, booleans, functions and `undefined` |
| `value === null`, `value == null` | `null` and `undefined`. `==` covers both |
| `value === "left"` | Literal types |
| `value instanceof Dog` | Classes |
| `"name" in value` | Objects |
| `Array.isArray(value)` | Arrays |
| `if (value)` | Anything. It also rules out `0`, `""` and `false` |

Narrowing works through `&&`, `||`, `!`, `switch`, early returns and loops, for variables and for properties such as `user.email`.

## Literal types

A type can be one exact value:

```ts
type Side = "left" | "right";

function flip(side: Side): Side {
  switch (side) {
    case "left":
      return "right";
    case "right":
      return "left";
  }
}

console.log(flip("left"));
```

```text
right
```

The compiler knows this `switch` covers every case. If you add a third side, it reports that `flip` does not always return.

## Telling objects apart

Give each object type a property with its own literal value:

```ts
interface Circle {
  kind: "circle";
  radius: number;
}

interface Box {
  kind: "box";
  width: number;
  height: number;
}

function area(shape: Circle | Box): number {
  if (shape.kind === "circle") {
    return 3 * shape.radius ** 2;
  }
  return shape.width * shape.height;
}

using box: Box = { kind: "box", width: 2, height: 5 };
console.log(area(box));
```

```text
10
```

## When a value changes after the check

A function call can change a value you already checked. The compiler does not follow that, so the program checks again when you read the value and panics if the type is no longer right:

```ts
interface Field {
  value: string | number;
}

function reset(field: Field): void {
  field.value = 0;
}

using field: Field = { value: "text" };
if (typeof field.value === "string") {
  reset(field);
  console.log(field.value.length);
}
```

```text
panic: this value changed after it was checked
  at main.mero:12:21
```

To avoid it, copy the value into a `const` first.

## What it costs

A union takes 24 bytes. An array or class combined with only `null` or `undefined` is still a plain pointer, and a union of strings such as `"left" | "right"` is a plain string.

## Not supported yet

- `any` and `unknown`
- `instanceof` on a value typed as an interface
- Assigning to a property of a union before narrowing it
