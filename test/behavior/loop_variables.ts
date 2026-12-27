for (let i = 0; i < 3; i++) {
  let fresh = 0;
  fresh += i;
  console.log(fresh);
}
let last = 0;
for (let i = 0; i < 100000; i++) {
  const square = i * i;
  last = square;
}
console.log(last);
