using numbers = [1, 2, 3];
numbers.forEach(n => { if (numbers.length < 6) { numbers.push(n * 10); } });
console.log(numbers.join());
using short = [1, 2, 3, 4];
let seen = 0;
short.forEach(() => { short.pop(); seen++; });
console.log(seen, short.join());
