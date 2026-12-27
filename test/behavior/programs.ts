function fibonacci(n: number32): number32 {
  if (n < 2) {
    return n;
  }
  return fibonacci(n - 1) + fibonacci(n - 2);
}
console.log(fibonacci(20), fibonacci(30));
function gcd(a: number32, b: number32): number32 {
  while (b !== 0) {
    const next = a % b;
    a = b;
    b = next;
  }
  return a;
}
console.log(gcd(1071, 462), gcd(17, 5));
function countPrimes(limit: number32): number32 {
  let count: number32 = 0;
  for (let candidate: number32 = 2; candidate < limit; candidate++) {
    let isPrime = true;
    for (let divisor: number32 = 2; divisor * divisor <= candidate; divisor++) {
      if (candidate % divisor === 0) {
        isPrime = false;
        break;
      }
    }
    if (isPrime) {
      count++;
    }
  }
  return count;
}
console.log(countPrimes(100), countPrimes(1000));
function collatz(start: unumber64): number32 {
  let value = start;
  let steps: number32 = 0;
  while (value !== 1) {
    if (value % 2 === 0) {
      value /= 2;
    } else {
      value = value * 3 + 1;
    }
    steps++;
  }
  return steps;
}
console.log(collatz(27));
function squareRoot(value: number): number {
  let guess = value;
  for (let i = 0; i < 50; i++) {
    guess = (guess + value / guess) / 2;
  }
  return guess;
}
console.log(squareRoot(144));
