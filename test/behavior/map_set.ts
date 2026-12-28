using ages = new Map<string, number>();
ages.set("ada", 36).set("bob", 40);
ages.set("ada", 37);
console.log(ages.size, ages.get("ada"), ages.get("zed") === undefined, ages.has("bob"));
for (const [name, age] of ages) {
  console.log(name, age);
}
console.log(ages.delete("ada"), ages.delete("ada"), ages.size);

using squares = new Map<number, number>();
for (let i = 0; i < 1000; i++) {
  squares.set(i, i * i);
}
for (let i = 0; i < 1000; i += 2) {
  squares.delete(i);
}
let total = 0;
for (const value of squares.values()) {
  total += value;
}
console.log(squares.size, total);
for (let i = 0; i < 5000; i++) {
  squares.set(i % 700, i);
  squares.delete((i * 7) % 700);
}
let keySum = 0;
squares.forEach((value, key) => {
  keySum += key * 3 + value;
});
console.log(squares.size, keySum);

using literal = new Map([["one", 1], ["two", 2]]);
console.log(literal.get("two"));
using copy = new Map(literal);
copy.set("three", 3);
console.log(copy.size, literal.size);
using typed: Map<number, string[]> = new Map();
using words = ["x", "y"];
typed.set(1, words);
const found = typed.get(1);
if (found !== undefined) {
  console.log(found.length, found[1]);
}
console.log(typed.get(2)?.length ?? "none");

using odd = new Map<number, string>([[NaN, "nan"], [0, "zero"]]);
console.log(odd.get(NaN), odd.get(-0), odd.size);

using letters = new Set<string>();
for (const letter of "mississippi") {
  letters.add(letter);
}
console.log(letters.size, letters.has("m"), letters.has("z"));
using spread = [...letters];
console.log(spread.length, spread[0], spread[3]);
using numbers = new Set([3, 1, 3, 2]);
using sorted = [...numbers].sort((a, b) => a - b);
console.log(sorted[0], sorted[1], sorted[2], sorted.length);
using others = new Set([2, 3, 4]);
using both = numbers.union(others);
using shared = numbers.intersection(others);
using only = numbers.difference(others);
console.log(both.size, shared.size, only.size, shared.isSubsetOf(numbers), numbers.isSupersetOf(shared));
using again = new Set(numbers);
again.clear();
console.log(again.size, numbers.size);
again.add(9);
for (const value of again) {
  console.log(value);
}
for (const [left, right] of numbers.entries()) {
  console.log(left, right);
}
using fromKeys = Array.from(ages.keys());
console.log(fromKeys.length, fromKeys[0]);

using growing = new Set([1]);
for (const value of growing) {
  if (value < 40) {
    growing.add(value + 1);
    growing.delete(value);
  }
}
console.log(growing.size);
using cleared = new Map([[1, 1], [2, 2]]);
for (const [key] of cleared) {
  console.log("key", key);
  if (key === 1) {
    cleared.clear();
    cleared.set(5, 5);
  }
}

class Point {
  constructor(public x: number, public y: number) {}
}
using first = new Point(1, 2);
using second = new Point(1, 2);
using labels = new Map<Point, string>();
labels.set(first, "first");
console.log(labels.get(first), labels.has(second));

enum Color {
  Red,
  Green,
}
using byColor = new Map<Color, string>([[Color.Red, "r"], [Color.Green, "g"]]);
console.log(byColor.get(Color.Green));
type Key = string | number | boolean | null;
using mixed = new Map<Key, number>();
mixed.set("1", 1).set(1, 2).set(true, 3).set(null, 4);
console.log(mixed.get("1"), mixed.get(1), mixed.get(true), mixed.get(null), mixed.get(false) === undefined);
type Level = "low" | "high";
using levels = new Map<Level, number>([["low", 1], ["high", 2]]);
console.log(levels.get("high"));
for (const key of levels.keys()) {
  if (key === "high") {
    break;
  }
  console.log(key);
}

function countWords(text: string): Map<string, number> {
  const counts = new Map<string, number>();
  using parts = text.split(" ");
  for (const part of parts) {
    counts.set(part, (counts.get(part) ?? 0) + 1);
  }
  return counts;
}
using counts = countWords("a b a c a b");
console.log(counts.get("a"), counts.get("b"), counts.get("c"));
const zero = 0;
using signs = new Set([-zero]);
using signKeys = [...signs];
console.log(1 / signKeys[0]);
using signMap = new Map<number | string, number>([[-zero, 1]]);
for (const key of signMap.keys()) {
  if (typeof key === "number") {
    console.log(1 / key);
  }
}
