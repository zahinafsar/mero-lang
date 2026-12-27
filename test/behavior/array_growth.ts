using values: number32[] = [];
for (let i: number32 = 0; i < 100000; i++) {
  values.push(i * 2);
}
let sum: number64 = 0;
for (let i: number32 = 0; i < values.length; i++) {
  sum += values[i];
}
console.log(values.length, sum, values[99999]);
while (values.length > 3) {
  values.pop();
}
console.log(values.join());
using names: string[] = [];
for (let i = 0; i < 10; i++) {
  names.push("n");
}
console.log(names.join(""));
