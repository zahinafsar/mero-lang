using point = { x: 1, y: 2, name: "p" };
const { x, y: vertical } = point;
console.log(x, vertical);
using list = [10, 20, 30, 40];
const [first, , third] = list;
let [a, b] = list;
console.log(first, third, a, b);
[a, b] = [b, a];
console.log(a, b);
[list[0], list[3]] = [list[3], list[0]];
console.log(list.join());
({ x: a, y: b } = point);
console.log(a, b);
using nested = { size: { width: 3, height: 4 }, items: [5, 6] };
const { size: { width, height }, items: [, second] } = nested;
console.log(width, height, second);
free(nested.size);
free(nested.items);
const [head, ...tail] = list;
console.log(head, tail.join());
free(tail);
const { name, ...others } = point;
console.log(name, others.x + others.y);
free(others);
function area({ width, height }: { width: number, height: number }): number { return width * height; }
function sum([p, q]: number[]): number { return p + q; }
using size = { width: 5, height: 6 };
console.log(area(size), sum(list));
using pairs = [[1, 2], [3, 4]];
for (const [left, right] of pairs) {
  console.log(left * right);
}
for (const pair of pairs) {
  free(pair);
}
using rows = [{ id: 1, tag: "one" }, { id: 2, tag: "two" }];
for (const { id, tag } of rows) {
  console.log(id, tag);
}
console.log(rows.map(({ id }) => id * 2).join());
rows.forEach(row => free(row));
let fib = 0, next = 1;
for (let i = 0; i < 20; i++) {
  [fib, next] = [next, fib + next];
}
console.log(fib);
