class Rejected extends Error {
  constructor(public code: number32) {
    super("rejected");
  }
}

function check(value: number32): number32 {
  if (value % 10 === 0) {
    throw new Rejected(value % 7);
  }
  return value % 13;
}

function measure(value: number32): number32 {
  return check(value) + check(value + 3);
}

let total: number64 = 0;
let state: number32 = 1;
for (let index: number32 = 0; index < 50000000; index++) {
  state = (state * 75 + 74) % 65537;
  try {
    total += measure(state);
  } catch (error) {
    if (error instanceof Rejected) {
      total += error.code;
    }
  }
}
console.log(total);
