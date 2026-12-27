const add = (a: number, b: number): number => a + b;
const twice = (f: (n: number) => number, n: number): number => f(f(n));
const constant = () => 42;
const block = (n: number): string => {
  if (n > 0) {
    return "positive";
  }
  return "other";
};
const named = function (n: number): number { return n - 1; };
console.log(add(1, 2), twice(n => n * 3, 2), constant(), block(1), block(-1), named(5));
let change = add;
console.log(change(4, 5));
change = (a, b) => a * b;
console.log(change(4, 5));
function plain(a: number, b: number): number { return a - b; }
change = plain;
console.log(change(4, 5));
using list = [add, plain, change];
for (const f of list) {
  console.log(f(10, 3));
}
console.log(list[0](1, 1), (true ? add : plain)(7, 2), ((n: number) => n + 1)(1));
function choose(isAdd: boolean): (a: number, b: number) => number {
  if (isAdd) {
    return add;
  }
  return plain;
}
console.log(choose(true)(1, 2), choose(false)(1, 2));
const fact = (n: number): number => {
  if (n < 2) {
    return 1;
  }
  return n * fact(n - 1);
};
console.log(fact(10));
