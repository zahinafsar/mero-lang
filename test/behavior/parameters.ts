function power(base: number, exponent = 2): number { return base ** exponent; }
console.log(power(3), power(3, 3));
function scale(value: number, factor: number = value * 2, offset: number = factor + 1): number {
  return value * factor + offset;
}
console.log(scale(1), scale(1, 5), scale(1, 5, 0));
function total(...values: number[]): number {
  let sum = 0;
  for (const value of values) { sum += value; }
  return sum;
}
console.log(total(), total(1), total(1, 2, 3, 4));
using list = [5, 6];
console.log(total(...list), total(1, ...list, 2));
function mix(first: string, count = 1, ...rest: string[]): string {
  if (rest.length > 0) { return rest[rest.length - 1]; }
  if (count > 1) { return "many"; }
  return first;
}
console.log(mix("a"), mix("a", 2), mix("a", 2, "b", "c"));
const f: (base: number, exponent: number) => number = power;
console.log(f(2, 5));
const arrow = (a: number, b = 10): number => a + b;
console.log(arrow(1), arrow(1, 2));
let calls = 0;
function next(): number { calls++; return calls; }
function lazy(value: number = next()): number { return value; }
console.log(lazy(), lazy(50), lazy(), calls);
class Range {
  constructor(public from = 0, public to = 10) {}
  has(value: number, inclusive = true): boolean {
    if (inclusive) { return value >= this.from && value <= this.to; }
    return value > this.from && value < this.to;
  }
}
using range = new Range();
using other = new Range(5);
console.log(range.has(10), range.has(10, false), other.has(4), other.to);
