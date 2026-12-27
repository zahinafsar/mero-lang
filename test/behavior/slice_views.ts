function sum(values: Slice<number>): number {
  let total = 0;
  for (const value of values) {
    total += value;
  }
  return total;
}
using a = [1, 2, 3, 4, 5];
const middle = a.view(1, 4);
console.log(middle.length, middle.join(), sum(middle), sum(a));
middle[0] = 20;
middle[1]++;
console.log(a.join());
console.log(a.view().length, a.view(3).join(), a.view(-2).join(), a.view(4, 1).length, a.view(0, 100).length);
console.log(middle.view(1).join());
const fixed: FixedArray<number, 3> = [7, 8, 9];
const part = fixed.view(1);
part[0] = 0;
console.log(fixed.join(), sum(fixed.view()));
