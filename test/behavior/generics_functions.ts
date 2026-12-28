interface Named {
  name: string;
}

interface Pair<A, B> {
  first: A;
  second: B;
}

type Maybe<T> = T | null;
type Mapper<T, U> = (value: T) => U;

function identity<T>(value: T): T {
  return value;
}

function firstOf<T>(list: T[], fallback: T): T {
  if (list.length === 0) {
    return fallback;
  }
  return list[0];
}

function convert<T, U>(list: T[], change: (value: T) => U): U[] {
  const result: U[] = [];
  for (const value of list) {
    result.push(change(value));
  }
  return result;
}

function apply<T, U>(value: T, change: Mapper<T, U>): U {
  return change(value);
}

function longest<T extends Named>(left: T, right: T): T {
  if (left.name.length >= right.name.length) {
    return left;
  }
  return right;
}

function pair<A, B = string>(first: A, second: B): Pair<A, B> {
  return { first, second };
}

function search<T>(list: T[], matches: (value: T) => boolean): Maybe<T> {
  for (const value of list) {
    if (matches(value)) {
      return value;
    }
  }
  return null;
}

function orElse<T>(value: T | null | undefined, fallback: T): T {
  return value ?? fallback;
}

function count<T>(...values: T[]): number {
  return values.length;
}

function sumOf<T>(list: T[], weigh: (value: T) => number): number {
  let total = 0;
  for (const value of list) {
    total += weigh(value);
  }
  return total;
}

function depth<T>(value: T, levels: number): number {
  if (levels === 0) {
    return 0;
  }
  return 1 + depth<T>(value, levels - 1);
}

function largest<T extends number | string>(left: T, right: T): T {
  return left > right ? left : right;
}

using arena = createArena();
const previous = setAllocator(arena);

console.log(identity(5), identity("five"), identity(true), identity<number>(6));
const numbers = [3, 1, 2];
const words = ["pear", "fig", "banana"];
console.log(firstOf(numbers, 0), firstOf([], 9), firstOf(words, "none"));
const lengths = convert(words, (word) => word.length);
console.log(lengths.join(" "));
const labels = convert(numbers, (value) => "n" + value);
console.log(labels.join(" "));
const nested = convert(numbers, (value) => [value, value * 2]);
console.log(nested[0][1], nested.length);
console.log(apply(4, (value) => value > 3), apply("abc", (text) => text.length));

const cat = { name: "Tom", lives: 9 };
const lion = { name: "Leonard", lives: 1 };
console.log(longest(cat, lion).lives);

const both = pair(1, "one");
console.log(both.first + 1, both.second.length);
const swapped: Pair<string, boolean> = pair("yes", true);
console.log(swapped.first, swapped.second);

console.log(search(numbers, (value) => value < 3), search(words, (word) => word === "kiwi"));
console.log(orElse(null, "backup"), orElse(3, 4), orElse<number>(undefined, 8));
console.log(count(1, 2, 3), count("a"), count<number>());
console.log(sumOf(words, (word) => word.length), sumOf(nested, (list) => list.length));
console.log(depth("x", 5), largest(3, 7), largest("a", "b"));
const small = 2, large = 8;
console.log(small < large, large > small, (small < large) === true);
setAllocator(previous);
