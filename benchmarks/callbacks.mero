const values: number[] = [];
for (let i = 0; i < 1000000; i++) {
  values.push(i % 1000);
}
let total = 0;
for (let round = 0; round < 200; round++) {
  using scaled = values.map(value => value * 1.5 + round);
  using kept = scaled.filter(value => value > 500);
  total += kept.reduce((sum, value) => sum + value, 0);
}
console.log(total);
free(values);
