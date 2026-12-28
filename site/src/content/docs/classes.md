---
title: Classes
description: Fields, methods, inheritance and cleanup.
---

```ts
class Counter {
  private count = 0;

  constructor(private step: number) {}

  increase(): number {
    this.count += this.step;
    return this.count;
  }

  get value(): number {
    return this.count;
  }
}

using counter = new Counter(5);
counter.increase();
counter.increase();
console.log(counter.value);
```

```text
10
```

Fields can be `public`, `private`, `protected` and `readonly`. The compiler checks all of them. A parameter marked with one of these words becomes a field.

Every field needs an initial value or a value in the constructor. Until all of them have one, the constructor can only use `this` to reach a field.

Getters, setters and `static` fields and methods work too.

## Inheritance

```ts
abstract class Shape {
  abstract area(): number;

  describe(): void {
    console.log("area", this.area());
  }
}

class Square extends Shape {
  constructor(private size: number) {
    super();
  }

  area(): number {
    return this.size * this.size;
  }
}

using square = new Square(3);
square.describe();
```

```text
area 9
```

- `super(...)` must be the first statement of the constructor.
- `super.method()` calls the version from the base class.
- A method that replaces another one must have the same parameter and return types.
- `Square[]` cannot be used as `Shape[]`. Declare the array as `Shape[]` from the start.

`value instanceof Square` tells you whether a `Shape` is really a `Square`, and [narrows](../unions/#ways-to-narrow) it.

`implements` checks that a class fits an [interface](../objects/#interfaces-and-types).

## Cleanup with dispose

If a class owns other memory, give it a `dispose` method. `free` and `using` call it before the object is freed:

```ts
class Stack {
  private items: number[] = [];

  push(value: number): void {
    this.items.push(value);
  }

  dispose(): void {
    free(this.items);
  }
}

using stack = new Stack();
stack.push(1);
```

A derived class that has its own `dispose` should call `super.dispose()`. Freeing an [arena](../memory/#arenas) does not call `dispose`.

## Watch out for

If a base constructor calls a method that a derived class replaces, the derived fields are not set yet and read as zero or empty.

## Not supported yet

Class expressions, classes inside functions, and using a method as a value. Write `() => counter.increase()` instead.
