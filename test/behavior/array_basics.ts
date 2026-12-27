using a = [3, 1, 2];
console.log(a.length, a[0], a[1], a[2]);
a[1] = 10;
a[2] += 5;
a[0]++;
--a[0];
console.log(a.join(), a.join(" "), a.join(""));
console.log(a.push(4), a.push(5, 6), a.length);
console.log(a.pop(), a.pop(), a.length, a.join("-"));
const same = a;
same.push(99);
console.log(a.length, a === same, a[a.length - 1]);
using b = [3];
console.log(a === b, a !== b);
let i = 0;
a[i++] = i;
console.log(a[0], i);
console.log(a[i] = 7, a[1]);
using flags = [true, false];
console.log(flags.join(), !flags[0]);
using empty: number[] = [];
console.log(empty.length, empty.join() === "");
if (empty) {
  console.log("an empty array is truthy");
}
