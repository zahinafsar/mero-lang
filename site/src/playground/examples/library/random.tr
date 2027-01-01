import { Random, randomInteger } from "trust:random";

for (let roll: number32 = 1; roll <= 3; roll++) {
  console.log("roll", roll, "is", randomInteger(1, 6));
}

using repeatable = new Random(42);
console.log("same every time", repeatable.integer(1, 100), repeatable.integer(1, 100));
