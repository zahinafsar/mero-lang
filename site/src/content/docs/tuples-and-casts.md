---
title: Tuples and casts
description: Fixed lists of mixed types, readonly, as, satisfies and intersections.
---

## Tuples

A tuple has a fixed length and a type for each position:

```ts
function range(values: number[]): [number, number] {
  let low = values[0];
  let high = values[0];
  for (const value of values) {
    if (value < low) {
      low = value;
    }
    if (value > high) {
      high = value;
    }
  }
  return [low, high];
}

using values = [4, 9, 2];
const [low, high] = range(values);
console.log(low, high);
```

```text
2 9
```

Tuples are copied like numbers, so there is nothing to free. They cannot be changed after they are made. Optional and rest elements are not supported yet.

## readonly

A `readonly` property can be set only in the constructor. A `readonly number[]` cannot be changed through that name:

```ts
function sum(values: readonly number[]): number {
  let total = 0;
  for (const value of values) {
    total += value;
  }
  return total;
}

using list = [1, 2, 3];
console.log(sum(list));
```

```text
6
```

## as const

`as const` keeps the exact values as types:

```ts
const LEVELS = ["low", "medium", "high"] as const;
type Level = (typeof LEVELS)[number];

const level: Level = "medium";
console.log(level, LEVELS.length);
```

```text
medium 3
```

## as

`as` tells the compiler that a value has a more exact type. The program checks this when it runs:

```ts
function text(value: string | number): string {
  return value as string;
}

console.log(text("fine"));
console.log(text(5));
```

```text
fine
panic: this value is not a 'string'
  at main.mero:2:16
```

The check stays in every build mode. To convert a number to another number type, write [`number32(x)`](../number-types/) instead.

## satisfies

`satisfies` checks a value against a type and keeps the value's own type:

```ts
type Size = { width: number };

using box = { width: 4, label: "box" } satisfies Size & { label: string };
console.log(box.label);
```

```text
box
```

## Intersections

`A & B` has the properties of both:

```ts
type Named = { name: string };
type Aged = { age: number };

using person: Named & Aged = { name: "Ada", age: 36 };
console.log(person.name, person.age);
```

```text
Ada 36
```

A class cannot be part of an intersection yet.
