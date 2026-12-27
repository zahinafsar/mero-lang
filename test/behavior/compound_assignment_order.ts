let total = 1;
function changeTotal(): number {
  total = 100;
  return 5;
}
total += changeTotal();
console.log(total);
let x = 1;
x += x += 1;
console.log(x);
let y = 2;
console.log(y + (y = 5), y);
