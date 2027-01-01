using words = ["tea", "milk", "tea", "sugar", "tea"];
using counts = new Map<string, number>();
for (const word of words) {
  counts.set(word, (counts.get(word) ?? 0) + 1);
}
for (const [word, count] of counts) {
  console.log(word, count);
}
counts.delete("milk");
console.log(counts.size, counts.has("milk"));

using seen = new Set([1, 2, 2, 3]);
seen.add(3);
console.log(seen.size, seen.has(2));
