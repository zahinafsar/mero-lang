---
title: JSON
description: Reading JSON into your own types and writing values as JSON.
---

## Reading

`JSON.parse` checks the text against a type and gives you a value of that type:

```ts
interface User {
  name: string;
  age: number32;
  tags: string[];
  email?: string;
}

const arena = createArena();
const outer = setAllocator(arena);
const user = JSON.parse<User>('{"name": "Ann", "age": 41, "tags": ["admin"]}');
console.log(user.name, user.age, user.tags[0], user.email);
setAllocator(outer);
free(arena);
```

```text
Ann 41 admin undefined
```

You can also leave the type to its surroundings, as in `const user: User = JSON.parse(text)`.

If the text is broken or does not fit, it throws a `JsonError` that names the place:

```ts
try {
  const ages: number[] = JSON.parse('[1, "two"]');
  free(ages);
} catch (error) {
  console.log(error.message);
}
```

```text
the JSON does not fit: [1] should be a number but is "two"
```

- Properties your type does not mention are skipped.
- Sized integers must be whole numbers in range. `number64` is read exactly.
- An object with unknown names becomes a `Map<string, T>`.
- Unions, literal types, enums, tuples and `FixedArray` work. Classes and functions do not.

Every string, array and object in the result is new memory that you own. An [arena](../memory/#arenas), as above, frees all of it at once.

## When the shape is not known

Without a type, the result is a `JsonValue`. Freeing it frees everything inside:

```ts
using value = JSON.parse('{"id": 7, "names": ["a", "b"]}');
console.log(value.kind, value.get("id")?.asNumber());
for (const name of value.get("names")!.items) {
  console.log(name.asString());
}
```

```text
object 7
a
b
```

`kind` says what it holds. `get(name)` and `at(index)` return `undefined` if there is nothing there. `asString()`, `asNumber()` and `asBoolean()` throw if the value is something else. You can use `JsonValue` for one property of a larger type.

## Writing

```ts
using text = JSON.stringify({ name: "Ann", scores: [1, 2.5], note: null });
console.log(text);
```

```text
{"name":"Ann","scores":[1,2.5],"note":null}
```

`JSON.stringify(value, null, 2)` spreads it over lines with two spaces.

Properties come in the order the type declares them. A property that is `undefined` is left out, and so are functions. A `Map` with string keys becomes an object, and a `Date` becomes text. For a variable typed as a base class or interface, only the properties of that type are written. A class with its own `toJSON` is written the way that method says.

`JSON.stringify(value, ["id", "name"])` writes only those properties. A function in that place is not supported.
