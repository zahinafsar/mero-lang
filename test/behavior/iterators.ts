class Range {
  constructor(private from: number, private to: number) {}

  [Symbol.iterator](): RangeIterator {
    return new RangeIterator(this.from, this.to);
  }
}

class RangeIterator {
  constructor(private current: number, private end: number) {}

  next(): IteratorResult<number> {
    if (this.current >= this.end) {
      return { done: true, value: undefined };
    }
    const value = this.current;
    this.current++;
    return { value, done: false };
  }
}

using range = new Range(1, 5);
let total = 0;
for (const value of range) {
  total += value;
}
console.log(total);
outer: for (const left of range) {
  for (const right of range) {
    if (right === 3) {
      continue outer;
    }
    if (left === 3) {
      break outer;
    }
    console.log(left, right);
  }
}
for (const value of new Range(7, 9)) {
  console.log(value);
}
using list = [0, ...range, 9];
console.log(list.length, list[4]);

using manual = range[Symbol.iterator]();
let step = manual.next();
while (!step.done) {
  console.log("step", step.value * 2);
  step = manual.next();
}
console.log(step.done, step.value === undefined);

function sum(values: Iterable<number>): number {
  let result = 0;
  for (const value of values) {
    result += value;
  }
  return result;
}
using set = new Set([10, 20, 30]);
console.log(sum(range), sum(set));

function first<T>(values: Iterable<T>): T | undefined {
  for (const value of values) {
    return value;
  }
  return undefined;
}
console.log(first(set), first(range));

class Countdown {
  constructor(private left: number) {}

  next(): IteratorResult<string, number> {
    if (this.left === 0) {
      return { done: true, value: 99 };
    }
    this.left--;
    return { done: false, value: "tick" };
  }

  [Symbol.iterator](): Countdown {
    return this;
  }
}
using countdown = new Countdown(2);
const tick = countdown.next();
if (tick.done) {
  console.log(tick.value + 1);
} else {
  console.log(tick.value.length);
}
for (const value of countdown) {
  console.log(value);
}
const last = countdown.next();
if (last.done === true) {
  console.log(last.value + 1);
}

class Failing {
  [Symbol.iterator](): Failing {
    return this;
  }

  next(): IteratorResult<number> {
    throw new Error("cannot continue");
  }
}
using failing = new Failing();
try {
  for (const value of failing) {
    console.log(value);
  }
} catch (error) {
  console.log(error.message);
}
try {
  using collected = [...failing];
  console.log(collected.length);
} catch (error) {
  console.log(error.message);
}
