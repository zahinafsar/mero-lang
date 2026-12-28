---
title: Type operators
description: Build new types from existing ones.
---

These exist only while compiling. They add nothing to the program.

## keyof and indexed access

```ts
interface User {
  id: number;
  name: string;
}

type Key = keyof User;
type Name = User["name"];

const key: Key = "id";
const name: Name = "Ada";
console.log(key, name);
```

```text
id Ada
```

`typeof value` in a type gives the type of a variable or function.

## Utility types

| Type | Result |
|---|---|
| `Partial<T>`, `Required<T>` | All properties optional, or all required |
| `Readonly<T>` | All properties `readonly` |
| `Pick<T, K>`, `Omit<T, K>` | Only the properties in `K`, or all others |
| `Record<K, T>` | One property of type `T` for each name in `K` |
| `Exclude<T, U>`, `Extract<T, U>` | The members of a union without `U`, or only those in `U` |
| `NonNullable<T>` | `T` without `null` and `undefined` |
| `ReturnType<F>`, `Parameters<F>` | The result of a function type, or its parameters as a tuple |

```ts
interface User {
  id: number;
  name: string;
}

using change: Partial<User> = { name: "Ada" };
using prices: Record<"tea" | "coffee", number> = { tea: 2, coffee: 3 };
console.log(change.name, prices.tea);
```

```text
Ada 2
```

`Record<string, T>` is an error, because objects have a fixed set of properties. Use a [`Map`](../collections/) for names that are only known when the program runs.

## Mapped types

```ts
type Flags<T> = { [K in keyof T]: boolean };

using changed: Flags<{ id: number; name: string }> = { id: false, name: true };
console.log(changed.name);
```

```text
true
```

`?`, `-?`, `readonly`, `-readonly` and `as` work inside the brackets.

## Conditional types

```ts
type Element<T> = T extends (infer E)[] ? E : T;

const first: Element<string[]> = "text";
const second: Element<number> = 5;
console.log(first, second);
```

```text
text 5
```

## Template literal types

```ts
type Side = "left" | "right";
type Margin = `margin-${Side}`;

const margin: Margin = "margin-left";
console.log(margin);
```

```text
margin-left
```
