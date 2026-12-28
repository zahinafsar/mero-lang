type Entry = [string, number];
type Point = readonly [x: number, y: number];

function divide(left: number, right: number): [number, number] {
  return [Math_floor(left / right), left % right];
}
function Math_floor(value: number): number {
  return Number(number64(value));
}
const [quotient, remainder] = divide(17, 5);
console.log(quotient, remainder);

using entries: Entry[] = [["a", 1], ["b", 2]];
entries.push(["c", 3]);
for (const [key, value] of entries) {
  console.log(key, value);
}
for (const entry of entries) {
  console.log(entry[0], entry[1] * 2, entry.length);
}
const point: Point = [3, 4];
console.log(point[0] * point[0] + point[1] * point[1]);

function find(name: string): Entry | null {
  for (const entry of entries) {
    if (entry[0] === name) {
      return entry;
    }
  }
  return null;
}
const found = find("b");
if (found !== null) {
  console.log("found", found[1]);
}
console.log(find("z") === null);

type Shape = ["circle", number] | ["box", number, number] | string;
function area(shape: Shape): number {
  if (typeof shape === "string") {
    return shape.length;
  }
  return shape.length;
}
console.log(area("abc"), area(["circle", 2]), area(["box", 2, 3]));

const nested: [number, [string, boolean]] = [1, ["deep", true]];
const [first, [second, third]] = nested;
console.log(first, second, third, nested[1][0]);

class Holder {
  range: [number, number] = [0, 1];

  widen(): void {
    this.range = [this.range[0] - 1, this.range[1] + 1];
  }
}
using holder = new Holder();
holder.widen();
console.log(holder.range[0], holder.range[1]);

function pair<A, B>(left: A, right: B): [A, B] {
  return [left, right];
}
const mixed = pair("x", 5);
console.log(mixed[0], mixed[1]);
function swap<A, B>(value: [A, B]): [B, A] {
  return [value[1], value[0]];
}
const swapped = swap(mixed);
console.log(swapped[0], swapped[1]);
const direct = swap([true, "t"]);
console.log(direct[0], direct[1]);

const corner = [1, "one", false] as const;
console.log(corner[0], corner[1], corner[2], corner.length);

using mappedPairs = [1, 2, 3].map((value): [number, string] => [value, "n" + value]);
let total = 0;
for (const [value, text] of mappedPairs) {
  total += value + text.length;
  free(text);
}
console.log(total);

const wide: [number, string | null, number[]] = [1, null, [1, 2]];
console.log(wide[0], wide[1] === null, wide[2].length);
free(wide[2]);

let current: [number, string] = [0, "zero"];
const before = current;
current = [1, "one"];
console.log(before[1], current[1]);
