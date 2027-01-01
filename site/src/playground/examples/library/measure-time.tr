import { now, sleep } from "trust:time";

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

const start = now();
console.log("primes", countPrimes(300000));
console.log("milliseconds", Math.round(now() - start));

sleep(200);
console.log("after a short sleep");
