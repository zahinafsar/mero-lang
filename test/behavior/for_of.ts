using a = [1, 2, 3, 4, 5, 6];
let total = 0;
for (const x of a) {
  if (x === 2) {
    continue;
  }
  if (x === 5) {
    break;
  }
  total += x;
}
console.log(total);
for (let x of a) {
  x *= 2;
  total += x;
}
console.log(total, a.join());
for (const letter of "abc") {
  console.log(letter);
}
for (const x of a) {
  for (const y of a) {
    if (y > 1) {
      break;
    }
    total += x * y;
  }
}
console.log(total);
using growing = [1];
for (const x of growing) {
  if (x < 4) {
    growing.push(x + 1);
  }
}
console.log(growing.join());
function find(values: number[], wanted: number): boolean {
  for (const value of values) {
    if (value === wanted) {
      return true;
    }
  }
  return false;
}
console.log(find(a, 3), find(a, 30));
for (const x of "") {
  console.log("never");
}
