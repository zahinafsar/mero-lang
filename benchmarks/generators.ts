function* randoms(count: number32): Generator<number32> {
  let state: number32 = 1;
  for (let index: number32 = 0; index < count; index++) {
    state = (state * 75 + 74) % 65537;
    yield state;
  }
}

function* evens(count: number32): Generator<number32> {
  for (const value of randoms(count)) {
    if (value % 2 === 0) {
      yield value;
    }
  }
}

let total: number64 = 0;
for (const value of evens(100000000)) {
  total += value;
}
console.log(total);
