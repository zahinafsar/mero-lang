using numbers = [5, 3, 9, 1, 7, 3];
numbers.sort((a, b) => a - b);
console.log(numbers.join());
numbers.sort((a, b) => b - a);
console.log(numbers.join(), numbers.sort((a, b) => a - b) === numbers);
using words = ["pear", "apple", "fig", "banana", "apple", ""];
words.sort();
console.log(words.join());
words.sort((a, b) => a.length - b.length);
console.log(words.join());
interface Row { key: number; order: number }
const rows: Row[] = [];
let seed = 17;
for (let i = 0; i < 500; i++) {
  seed = seed * 1103 % 65521;
  rows.push({ key: seed % 20, order: i });
}
rows.sort((a, b) => a.key - b.key);
let isStable = true;
for (let i = 1; i < rows.length; i++) {
  if (rows[i - 1].key > rows[i].key || (rows[i - 1].key === rows[i].key && rows[i - 1].order > rows[i].order)) {
    isStable = false;
  }
}
console.log(isStable, rows[0].key, rows[499].key);
rows.forEach(row => free(row));
free(rows);
using one = [1];
one.sort((a, b) => a - b);
using none: number[] = [];
none.sort((a, b) => a - b);
console.log(one.join(), none.length);
for (const size of [2, 7, 8, 9, 15, 16, 17, 31, 33, 64, 100]) {
  const list: number[] = [];
  for (let i = 0; i < size; i++) {
    seed = seed * 1103 % 65521;
    list.push(seed);
  }
  const sum = list.reduce((a, b) => a + b, 0);
  list.sort((a, b) => a - b);
  let sorted = true;
  for (let i = 1; i < size; i++) {
    sorted = sorted && list[i - 1] <= list[i];
  }
  console.log(size, sorted, list.reduce((a, b) => a + b, 0) === sum, list[0], list[size - 1]);
  free(list);
}
