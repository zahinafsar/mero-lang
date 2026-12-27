using a = [1, 2, 3, 4];
let small: number32 = a.length;
let wide: number64 = a.length;
let unsigned: unumber32 = a.length;
for (let i: number32 = a.length - 1; i >= 0; i--) {
  small += i;
}
console.log(small, wide, unsigned, a.length / 8);
let index: number32 = 0;
let steps = 0;
while (index < a.length - 1) {
  index++;
  steps++;
}
console.log(steps, index === a.length - 1);
const half = a.length / 2;
console.log(a[half], a[number32(a.length / 3)]);
const tiny: number8 = 3;
console.log(tiny < a.length, a[tiny]);
const last: number32 = "hello".indexOf("l") + 1;
console.log(last, "hello".length + 1);
