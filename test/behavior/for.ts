let sum = 0;
for (let i = 0; i < 5; i++) {
  sum += i;
}
console.log(sum);
let j = 10;
for (; j > 7; ) {
  j--;
}
console.log(j);
let k = 0;
for (k = 3; k < 6; k += 2);
console.log(k);
let steps = 0;
for (;;) {
  steps++;
  if (steps === 3) break;
}
console.log(steps);
for (let a = 0, b = 3; a < b; a++) {
  console.log(a, b);
}
let skipped = 0;
for (let i: number32 = 0; i < 10; i++) {
  if (i % 3 !== 0) continue;
  skipped += i;
}
console.log(skipped);
for (let i = 0; i < 2; i++) {
  let i = 7;
  console.log(i);
}
