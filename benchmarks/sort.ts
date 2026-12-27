let seed: unumber32 = 12345;
let check = 0;
for (let round = 0; round < 10; round++) {
  using values: number[] = [];
  for (let i = 0; i < 1000000; i++) {
    seed = seed * 1664525 + 1013904223;
    values.push(seed);
  }
  values.sort((a, b) => a - b);
  check += values[500000];
}
console.log(check);
