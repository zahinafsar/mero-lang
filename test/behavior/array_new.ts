using zeros = new Array<number>(3);
using words = new Array<string>(2);
using flags = new Array<boolean>(2);
console.log(zeros.join(), words.join("|"), flags.join());
zeros[1] = 4;
words[0] = "hi";
console.log(zeros.join(), words.join("|"));
const count: number32 = 1000;
using many = new Array<number64>(count * 2);
let sum: number64 = 0;
for (const value of many) {
  sum += value;
}
console.log(many.length, sum);
using none = new Array<number>(0);
none.push(1);
console.log(none.length, none[0]);
using rows = new Array<FixedArray<number, 2>>(2);
rows[1][0] = 3;
console.log(rows[0].join(), rows[1].join());
