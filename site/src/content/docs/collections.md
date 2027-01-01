---
title: Map and Set
description: Look up values by key, and keep a list without duplicates.
---

## Map

A `Map` stores values under keys, in the order they were added:

```ts
using ages = new Map<string, number>([["Ada", 36]]);
ages.set("Bob", 41);
console.log(ages.size, ages.get("Ada"), ages.has("Eve"));
for (const [name, age] of ages) {
  console.log(name, age);
}
ages.delete("Ada");
console.log(ages.size);
```

```text
2 36 false
Ada 36
Bob 41
1
```

`get` returns `undefined` for a missing key, so its type is `number | undefined` here. Use `??` for a default:

```ts
using words = ["a", "b", "a"];
using counts = new Map<string, number>();
for (const word of words) {
  counts.set(word, (counts.get(word) ?? 0) + 1);
}
console.log(counts.get("a"));
```

```text
2
```

`keys()`, `values()`, `entries()`, `forEach` and `clear` also work.

## Map or dictionary

Use a [`Record<string, T>`](../objects/#objects-as-dictionaries) for data whose names vary, such as JSON, headers or settings. Use a `Map` inside your program, for keys that are not text, or when you add and remove a lot.

## Set

```ts
using seen = new Set([1, 2, 2, 3]);
seen.add(3);
console.log(seen.size, seen.has(2));
```

```text
3 true
```

## Keys

Numbers, strings, booleans, enums, objects and unions of these can be keys. Objects are compared by identity, not by content. Tuples, slices, fixed-size arrays and functions cannot be keys.

## Memory

A `Map` or `Set` must be freed, with `using` or `free`. That frees the collection, not the keys and values in it. If the values are objects you own, free them first:

```ts
interface User {
  name: string;
}

using users = new Map<number, User>();
users.set(1, { name: "Ada" });
defer {
  for (const user of users.values()) {
    free(user);
  }
}
console.log(users.size);
```

```text
1
```
