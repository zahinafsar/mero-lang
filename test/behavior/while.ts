let i = 0;
let sum = 0;
while (i < 4) {
  sum += i;
  i++;
}
console.log(i, sum);
while (false) {
  console.log("never");
}
let odd = 0;
let n = 0;
while (true) {
  n++;
  if (n > 9) {
    break;
  }
  if (n % 2 === 0) {
    continue;
  }
  odd += n;
}
console.log(n, odd);
let countdown: number32 = 3;
while (countdown) countdown--;
console.log(countdown);
function forever(): number {
  while (true) {
    return 1;
  }
}
console.log(forever());
