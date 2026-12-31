import { random, randomBytes, randomInteger, Random } from "trust:random";

let isInside = true;
for (let index = 0; index < 1000; index++) {
  const unit = random();
  const die = randomInteger(1, 6);
  isInside = isInside && unit >= 0 && unit < 1 && die >= 1 && die <= 6 && Math.floor(die) === die;
}
console.log(isInside);
const bytes = randomBytes(16);
console.log(bytes.length);
free(bytes);
const generator = new Random(42);
console.log(generator.next(), generator.next(), generator.integer(1, 100));
free(generator);
