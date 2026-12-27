function each(count: number, f: (i: number) => void): void {
  for (let i = 0; i < count; i++) {
    f(i);
  }
}
let total = 0;
each(4, i => { total += i; });
console.log(total);
each(2, i => each(2, j => { total += i * j; console.log(i, j, total); }));
function forward(f: (i: number) => void): void {
  each(2, f);
}
forward(i => console.log("forward", i, total));
class Box {
  sum = 0;
  addAll(values: number[]): void {
    values.forEach(value => { this.sum += value; });
  }
}
using box = new Box();
using values = [1, 2, 3];
box.addAll(values);
console.log(box.sum);
function local(): number {
  let inside = 1;
  const grow = (by: number): void => { inside *= by; };
  each(3, () => grow(2));
  free(grow);
  return inside;
}
console.log(local());
