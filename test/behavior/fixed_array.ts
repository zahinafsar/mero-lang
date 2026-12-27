let a: FixedArray<number32, 3> = [1, 2, 3];
const b = a;
a[0] = 10;
console.log(a.join(), b.join(), a.length);
function change(values: FixedArray<number32, 3>): FixedArray<number32, 3> {
  values[1] = 99;
  return values;
}
const c = change(a);
console.log(a.join(), c.join());
a = change(b);
console.log(a.join(), b.join());
a = [a[2], a[1], a[0]];
console.log(a.join());
const grid = new FixedArray<FixedArray<number, 2>, 2>();
grid[1][0] = 5;
grid[1][0] += 1;
grid[0][1]++;
for (const row of grid) {
  console.log(row.join());
}
function pick(flag: boolean): FixedArray<number32, 3> {
  return flag ? a : b;
}
console.log(pick(true)[0], pick(false)[0], pick(true).length);
function local(depth: number32): number32 {
  const buffer = new FixedArray<number32, 4>();
  buffer[depth] = depth;
  if (depth === 0) {
    return 0;
  }
  const below = local(depth - 1);
  return buffer[depth] + below;
}
console.log(local(3));
let copies = 0;
for (let i = 0; i < 3; i++) {
  const fresh = new FixedArray<number, 2>();
  fresh[0]++;
  copies += fresh[0];
}
console.log(copies);
using list: FixedArray<number32, 3>[] = [];
list.push(a);
a[0] = -1;
list.push(a);
console.log(list[0].join(), list[1].join());
const popped = list.pop();
list.push(b);
console.log(popped.join());
