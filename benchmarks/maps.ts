using counts = new Map<number32, number32>();
let state: number64 = 1;
for (let index: number32 = 0; index < 10000000; index++) {
  state = (state * 48271) % 2147483647;
  const key = number32(state % 1000000);
  counts.set(key, (counts.get(key) ?? 0) + 1);
}
let found: number64 = 0;
for (let key: number32 = 0; key < 2000000; key++) {
  if (counts.has(key)) {
    found++;
  }
}
let total: number64 = 0;
for (const [key, count] of counts) {
  total += number64(key) * count;
}
console.log(counts.size, found, total);
