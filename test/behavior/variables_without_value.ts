let a: number;
a = 5;
console.log(a);
let b: string;
if (a > 3) { b = "big"; } else { b = "small"; }
console.log(b);
let c: number;
for (let i = 0; ; i++) {
  if (i * i > 50) { c = i; break; }
}
console.log(c);
function find(limit: number): number {
  let result: number;
  let other: number, last = 2;
  if (limit < 0) { return -1; }
  result = limit * last;
  other = result + 1;
  return other;
}
console.log(find(4), find(-1));
let list: number[];
list = [1, 2];
console.log(list.length);
free(list);
let d: number;
do { d = 3; } while (d < 2);
console.log(d);
