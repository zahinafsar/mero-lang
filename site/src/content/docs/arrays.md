---
title: Arrays
description: Growable arrays, fixed-size arrays and views.
---

An array holds values of one type and grows as needed:

```ts
using scores: number32[] = [90, 72];
scores.push(85);
scores[1] += 5;
console.log(scores.length, scores.join());
```

```text
3 90,77,85
```

Two variables can share one array. A change through one is visible through the other.

| Operation | What it does |
|---|---|
| `list[index]` | Reads or changes one value |
| `list.length` | The number of values |
| `list.push(value)` | Adds to the end and gives the new length |
| `list.pop()` | Removes the last value and gives it back, or `undefined` if the array is empty |
| `list.length = 0` | Shortens the array |
| `list.join(separator)` | Joins the values into a string |
| `list.view(start, end)` | Looks at part of the array without copying |
| `new Array<number>(100)` | An array of 100 zeros |

An empty array needs a type: `const names: string[] = [];`.

## Bounds

Reading or changing a position outside the array stops the program:

```text
panic: index 3 is out of bounds for length 3
  at main.mero:2:19
```

Only `--release-fast` skips this check.

## Loops

```ts
using list = [1, 2, 3];
let total = 0;
for (const value of list) {
  total += value;
}
```

If you need the position, use a `number32` counter. `.length` adapts to it, so no conversion is needed:

```ts
for (let i: number32 = 0; i < list.length; i++) {
  console.log(i, list[i]);
}
```

## Methods

```ts
using prices = [5, 20, 12];
using doubled = prices.map(price => price * 2);
using large = prices.filter(price => price > 10);
const total = prices.reduce((sum, price) => sum + price, 0);
prices.sort((a, b) => a - b);
console.log(doubled.join(), large.join(), total, prices.join());
```

```text
10,40,24 20,12 37 5,12,20
```

| Method | What it does |
|---|---|
| `map`, `filter`, `slice`, `concat`, `flat`, `flatMap` | Make a new array, which you have to free |
| `toSorted`, `toReversed`, `toSpliced`, `with` | The same, as changed copies |
| `sort`, `reverse`, `fill`, `copyWithin` | Change the array itself. `sort` keeps equal values in order |
| `push`, `pop`, `shift`, `unshift` | Add or remove at the ends |
| `splice` | Removes and adds in the middle. The removed values are a new array |
| `find`, `findLast`, `at` | One value, or `undefined` |
| `findIndex`, `findLastIndex`, `indexOf`, `lastIndexOf` | A position, or `-1` |
| `includes`, `some`, `every` | `true` or `false` |
| `forEach` | Runs a function for every value |
| `reduce`, `reduceRight` | Combine all values |
| `keys`, `values`, `entries` | For `for...of` |

`Array.from` and `Array.of` make new arrays.

The function lives on the stack, so it costs no memory. In a chain such as `list.map(f).filter(g)`, the arrays in the middle are freed for you.

`sort()` and `toSorted()` without a function work only on strings. For numbers, JavaScript would put 10 before 9, so Mero asks for a function such as `(a, b) => a - b`.

## Spread

`[...a, ...b, 5]` makes a new array from the values of others.

## Fixed-size arrays

A `FixedArray` has its length in its type and needs no allocation. Nothing has to be freed:

```ts
const corner: FixedArray<number, 3> = [1, 2, 3];
const buffer = new FixedArray<number32, 256>();
```

Assigning one, or passing it to a function, copies it. It can take up at most 1 MB.

## Views

A `Slice` is a view of an array that belongs to someone else. Use it for functions that only look at values:

```ts
function sum(values: Slice<number>): number {
  let total = 0;
  for (const value of values) {
    total += value;
  }
  return total;
}

using list = [1, 2, 3, 4];
console.log(sum(list), sum(list.view(1, 3)));
```

```text
10 5
```

A view stops being valid when its array grows or is freed. Debug builds panic if you use it after that.
