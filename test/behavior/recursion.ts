function factorial(n: number): number {
  if (n <= 1) {
    return 1;
  }
  return n * factorial(n - 1);
}
console.log(factorial(5), factorial(10));
function isEven(n: number32): boolean {
  if (n === 0) {
    return true;
  }
  return isOdd(n - 1);
}
function isOdd(n: number32): boolean {
  if (n === 0) {
    return false;
  }
  return isEven(n - 1);
}
console.log(isEven(10), isEven(7), isOdd(7));
function ackermann(m: number32, n: number32): number32 {
  if (m === 0) {
    return n + 1;
  }
  if (n === 0) {
    return ackermann(m - 1, 1);
  }
  return ackermann(m - 1, ackermann(m, n - 1));
}
console.log(ackermann(2, 3));
