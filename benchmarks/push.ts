let total: number64 = 0;
for (let round: number32 = 0; round < 200; round++) {
  using values: number32[] = [];
  for (let i: number32 = 0; i < 2000000; i++) {
    values.push(i ^ round);
  }
  for (const value of values) {
    total += value;
  }
}
console.log(total);
