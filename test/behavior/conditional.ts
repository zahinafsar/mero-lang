let flag = true;
console.log(flag ? 1 : 2, !flag ? 1 : 2);
console.log(flag ? "yes" : "no", flag ? false : true);
let n = 5;
console.log(n < 0 ? "negative" : n === 0 ? "zero" : "positive");
let small: number8 = 3;
let wide: number32 = 70000;
console.log(flag ? small : wide, flag ? wide : small);
function noisy(value: number): number {
  console.log("picked", value);
  return value;
}
let picked = flag ? noisy(1) : noisy(2);
console.log(picked);
console.log("" ? 1 : 2, 0 ? 1 : 2, "a" ? 1 : 2);
flag ? console.log("true side") : console.log("false side");
