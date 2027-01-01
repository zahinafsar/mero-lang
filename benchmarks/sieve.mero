function sieve(limit: number32): number32 {
  using composite = new Array<boolean>(limit + 1);
  let count: number32 = 0;
  for (let i: number32 = 2; i <= limit; i++) {
    if (composite[i]) {
      continue;
    }
    count++;
    for (let j: number64 = number64(i) * i; j <= limit; j += i) {
      composite[j] = true;
    }
  }
  return count;
}

let total: number64 = 0;
for (let round = 0; round < 20; round++) {
  total += sieve(20000000);
}
console.log(total);
