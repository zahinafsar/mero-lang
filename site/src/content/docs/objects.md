---
title: Objects
description: Object literals, interfaces, enums, destructuring and spread.
---

An object groups named values. Read and change them with a dot:

```ts
using point = { x: 1, y: 2 };
point.x += 10;
console.log(point.x, point.y);
```

```text
11 2
```

An object needs memory, so it has to be [freed](../memory/). `using` does that when the block ends.

Objects are shared, not copied. After `const b = a`, a change through `b` is visible through `a`. `===` is true only for the same object.

## Interfaces and types

`interface` and `type` name the shape of an object:

```ts
interface User {
  readonly id: number32;
  name: string;
  scores: number[];
}

type Users = User[];

function rename(user: User, name: string): void {
  user.name = name;
}
```

An object literal must have exactly the properties its type asks for. A `readonly` property cannot be changed after the object is made.

A property with `?` can be left out. It is then `undefined`, so [check it](../unions/) before using it:

```ts
interface Contact {
  name: string;
  email?: string;
}

using contact: Contact = { name: "Ada" };
console.log(contact.email ?? "no email");
```

```text
no email
```

An interface can extend others, and can include methods:

```ts
interface Named {
  name: string;
}

interface Speaker extends Named {
  speak(times: number): string;
}
```

Interfaces and types have to be declared at the top level of a file.

## Using one shape as another

An object fits an interface if it has every property the interface lists, with exactly the same types. It can have more:

```ts
interface Named {
  name: string;
}

function greet(value: Named): void {
  console.log("Hello, " + value.name);
}

using dog = { name: "Rex", age: 3 };
greet(dog);
```

```text
Hello, Rex
```

An interface that only ever holds one shape costs nothing extra. If a program uses it for several shapes, each access through that interface does one more lookup.

## Copying and spread

`...` copies the properties of another object into a new one. Later properties win:

```ts
using base = { x: 1, y: 2 };
using moved = { ...base, y: 20 };
console.log(moved.x, moved.y, base.y);
```

```text
1 20 2
```

## Destructuring

Destructuring takes values out of objects and arrays:

```ts
using point = { x: 1, y: 2, label: "start" };
const { x, label: name } = point;

using list = [10, 20, 30];
const [first, , third] = list;

let a = 1;
let b = 2;
[a, b] = [b, a];
console.log(x, name, first, third, a, b);
```

```text
1 start 10 30 2 1
```

It also works in parameters and in `for...of`. A default, as in `const { size = 10 } = options`, is used when the value is `undefined`. `...rest` collects what is left into a new array or object, which you have to free.

## Enums

An enum is a type with a fixed set of values:

```ts
enum Color {
  Red,
  Green,
  Blue,
}

enum Mode {
  Dark = "dark",
  Light = "light",
}

const color = Color.Green;
console.log(color, Mode.Dark);
```

```text
1 dark
```

A number does not convert to an enum by itself, and looking up a name with `Color[1]` is not supported.

## Objects as dictionaries

A `Record<string, T>` holds any number of names:

```ts
using labels: Record<string, number> = { red: 1 };
labels["blue"] = 2;
delete labels.red;
for (const name in labels) {
  console.log(name, labels[name]);
}
console.log("red" in labels, labels);
```

```text
blue 2
false { blue: 2 }
```

Reading a name that is not there gives `undefined`, so check it or use `??`. A [`Map`](../collections/) also takes keys that are not text.

## Object functions

```ts
using point = { x: 1, y: 2 };
using names = Object.keys(point);
using copy = structuredClone(point);
console.log(names, copy);
for (const [name, value] of Object.entries(point)) {
  console.log(name, value);
}
```

```text
[ 'x', 'y' ] { x: 1, y: 2 }
x 1
y 2
```

`Object.keys`, `values`, `entries`, `assign`, `fromEntries`, `groupBy`, `hasOwn` and `is` work. So do the operators `in` and `for...in`.

## Not supported yet

Optional methods (`save?(): void`), getters in object literals, and `Object.freeze`. Use `readonly` for values that must not change.
