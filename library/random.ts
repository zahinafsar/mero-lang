declare function randomUnit(): number;
declare function randomBelow(limit: number): number;
declare function randomBlock(count: number32): unumber8[];
declare function floor(value: number): number;

export { randomUnit as random };

export function randomInteger(minimum: number, maximum: number): number {
  if (!(minimum <= maximum) || floor(minimum) !== minimum || floor(maximum) !== maximum) {
    throw new Error("randomInteger needs two whole numbers, the smaller one first");
  }
  if (maximum - minimum >= 9007199254740992) {
    throw new Error("the range for randomInteger is too large");
  }
  return minimum + randomBelow(maximum - minimum + 1);
}

export function randomBytes(count: number32): unumber8[] {
  if (count < 0) {
    throw new Error("randomBytes needs a count of 0 or more");
  }
  return randomBlock(count);
}

export class Random {
  private state: unumber32;

  constructor(seed: number32) {
    this.state = unumber32(number64(seed) & 4294967295);
  }

  next(): number {
    const high = this.step() >>> 5;
    const low = this.step() >>> 6;
    return (Number(high) * 67108864 + Number(low)) / 9007199254740992;
  }

  integer(minimum: number, maximum: number): number {
    if (!(minimum <= maximum) || floor(minimum) !== minimum || floor(maximum) !== maximum) {
      throw new Error("integer needs two whole numbers, the smaller one first");
    }
    return minimum + floor(this.next() * (maximum - minimum + 1));
  }

  private step(): unumber32 {
    this.state = wrap(unumber64(this.state) + 1831565813);
    const state = unumber64(this.state);
    let mixed = multiply(state ^ (state >>> 15), state | 1);
    mixed = unumber64(wrap(mixed ^ (mixed + multiply(mixed ^ (mixed >>> 7), mixed | 61))));
    return wrap(mixed ^ (mixed >>> 14));
  }
}

function wrap(value: unumber64): unumber32 {
  return unumber32(value & 4294967295);
}

function multiply(left: unumber64, right: unumber64): unumber64 {
  const low = (left & 65535) * right;
  const high = (((left >>> 16) & 65535) * right) & 65535;
  return ((low & 281474976710655) + high * 65536) & 4294967295;
}
