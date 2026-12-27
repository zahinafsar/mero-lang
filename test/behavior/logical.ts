function noisy(label: string, result: boolean): boolean {
  console.log(label);
  return result;
}
console.log(false && noisy("skipped", true));
console.log(true || noisy("skipped", true));
let first = true && noisy("right of and", false);
let second = false || noisy("right of or", true);
console.log(first, second);
console.log(0 || 5, 3 && 4, 0 && 4, 3 || 4);
console.log("" || "fallback", "value" || "fallback", "a" && "b");
let count: number32 = 0;
console.log(count || 7, count && 7);
console.log(true || false && false, (true || false) && false);
let a = true;
let b = false;
let c = true;
console.log(a && b || c, a && (b || c), a && b && c);
