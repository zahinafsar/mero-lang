function fill(target: number32[], count: number32) {
  for (let i: number32 = 0; i < count; i++) {
    target.push(i);
  }
}
function range(count: number32): number32[] {
  const result: number32[] = [];
  fill(result, count);
  return result;
}
function choose(flag: boolean) {
  if (flag) {
    return [];
  }
  return [1.5];
}
function sort(values: number32[]) {
  for (let i: number32 = 1; i < values.length; i++) {
    const value = values[i];
    let j = i - 1;
    while (j >= 0 && values[j] > value) {
      values[j + 1] = values[j];
      j--;
    }
    values[j + 1] = value;
  }
}
using r = range(5);
console.log(r.join());
using none = choose(true);
using one = choose(false);
console.log(none.length, one.join());
using numbers: number32[] = [5, 2, 9, -1, 0, 5];
sort(numbers);
console.log(numbers.join());
const picked = r.length > 3 ? r : numbers;
console.log(picked === r);
