---
title: Generics
description: Functions, classes and types that work with more than one type.
---

A type parameter stands for a type that is chosen later:

```ts
function last<T>(list: T[], fallback: T): T {
  if (list.length === 0) {
    return fallback;
  }
  return list[list.length - 1];
}

using numbers = [1, 2, 3];
using words = ["a", "b"];
console.log(last(numbers, 0), last(words, "none"));
```

```text
3 b
```

The compiler works out `T` from the arguments. If it cannot, write it yourself, as in `last<number>([], 0)`.

## Classes, interfaces and types

```ts
interface Pair<A, B> {
  first: A;
  second: B;
}

type Maybe<T> = T | null;

class Stack<T> {
  private items: T[] = [];

  push(item: T): void {
    this.items.push(item);
  }

  pop(): Maybe<T> {
    if (this.items.length === 0) {
      return null;
    }
    return this.items.pop()!;
  }

  dispose(): void {
    free(this.items);
  }
}

using stack = new Stack<string>();
stack.push("one");
console.log(stack.pop(), stack.pop());

using pair: Pair<string, number> = { first: "age", second: 36 };
console.log(pair.first, pair.second);
```

```text
one null
age 36
```

A type parameter can have a default, as in `interface Pair<A, B = A>`.

## Limits on a type

`extends` says what a type must have:

```ts
interface Named {
  name: string;
}

function longest<T extends Named>(left: T, right: T): T {
  if (left.name.length > right.name.length) {
    return left;
  }
  return right;
}

using cat = { name: "Tom", lives: 9 };
using lion = { name: "Leo the lion", lives: 1 };
console.log(longest(cat, lion).lives);
```

```text
1
```

## What it costs

The compiler makes a separate copy of the code for each set of types you use. Generic code runs as fast as code written by hand for that type, but many different types make the program larger.

It also checks each copy on its own, so a mistake can show up only for some types. The message names the copy:

```text
main.mero:2:16: error: 'number' has no properties (in size<number>)
```

A generic function that is never called is not checked.

## Not supported yet

- Generic arrow functions, and generic functions inside other functions
- Generic methods in interfaces, and overriding a generic method
- Static fields in generic classes, and `instanceof` with a generic class
- Using a generic function as a value. Wrap it: `(value: number) => last(list, value)`
