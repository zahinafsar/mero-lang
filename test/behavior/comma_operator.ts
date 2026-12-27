let a = (1, 2, 3);
let b = 0;
for (let i = 0, j = 10; i < j; i++, j--) { b = i + j, a++; }
console.log(a, b);
console.log((b++, b), (a = 5, a * 2));
