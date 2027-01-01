function* primes(limit: number32) {
  for (let candidate: number32 = 2; candidate < limit; candidate++) {
    let isPrime = true;
    for (let divisor: number32 = 2; divisor * divisor <= candidate; divisor++) {
      if (candidate % divisor === 0) {
        isPrime = false;
        break;
      }
    }
    if (isPrime) {
      yield candidate;
    }
  }
}

for (const prime of primes(50)) {
  console.log(prime);
}
