function* count(from: number, to: number): Generator<number> {
  for (let value = from; value < to; value++) {
    yield value;
  }
}
let total = 0;
for (const value of count(0, 10)) {
  total += value;
}
console.log(total);
using listed = [...count(3, 6)];
console.log(listed.length, listed[2]);

function* naturals() {
  let value = 0;
  while (true) {
    yield value;
    value++;
  }
}
for (const value of naturals()) {
  if (value > 3) {
    break;
  }
  console.log(value);
}

function* talk(): Generator<string, number, number> {
  const first = yield "first";
  const second = yield "second";
  return first * second;
}
using talking = talk();
console.log(talking.next().value);
console.log(talking.next(6).value);
const answer = talking.next(7);
console.log(answer.done, answer.value);
const after = talking.next();
console.log(after.done, after.value === undefined);

function* cleaning(name: string): Generator<number> {
  try {
    console.log("open", name);
    yield 1;
    yield 2;
    console.log("finished", name);
  } finally {
    console.log("close", name);
  }
}
for (const value of cleaning("a")) {
  console.log(value);
}
for (const value of cleaning("b")) {
  console.log(value);
  break;
}
using unstarted = cleaning("c");
const closed = unstarted.return();
console.log(closed.done, unstarted.next().done);

function* inner(): Generator<number, string> {
  yield 1;
  yield 2;
  return "inner result";
}
function* outer(): Generator<number> {
  const result = yield* inner();
  console.log(result);
  using extra = [10, 20];
  yield* extra;
  yield* count(5, 7);
}
for (const value of outer()) {
  console.log(value);
}

function* failing(): Generator<number> {
  yield 1;
  throw new Error("broken");
}
try {
  for (const value of failing()) {
    console.log("got", value);
  }
} catch (error) {
  console.log(error.message);
}
function* recovering(): Generator<string> {
  for (let attempt = 0; attempt < 3; attempt++) {
    try {
      yield "try";
      if (attempt < 2) {
        throw new Error("again");
      }
      yield "good";
    } catch (error) {
      yield error.message;
    } finally {
      console.log("attempt", attempt);
    }
  }
}
for (const text of recovering()) {
  console.log(text);
}

class Tree {
  left: Tree | null = null;
  right: Tree | null = null;

  constructor(public value: number) {}

  *[Symbol.iterator](): Generator<number> {
    if (this.left !== null) {
      yield* this.left;
    }
    yield this.value;
    if (this.right !== null) {
      yield* this.right;
    }
  }

  *pairs(times: number): Generator<[number, string]> {
    for (let index = 0; index < times; index++) {
      yield [this.value + index, "pair"];
    }
  }
}
using root = new Tree(5);
using left = new Tree(2);
using right = new Tree(8);
using deep = new Tree(3);
root.left = left;
root.right = right;
left.right = deep;
using values = [...root];
console.log(values.length, values[0], values[1], values[2], values[3]);
for (const [value, name] of root.pairs(2)) {
  console.log(value, name);
}

function* take<T>(source: Iterable<T>, amount: number): Generator<T> {
  if (amount <= 0) {
    return;
  }
  let taken = 0;
  for (const value of source) {
    yield value;
    taken++;
    if (taken >= amount) {
      return;
    }
  }
}
using endless = naturals();
for (const value of take(endless, 3)) {
  console.log("take", value);
}
function sum(source: Iterable<number>): number {
  let result = 0;
  for (const value of source) {
    result += value;
  }
  return result;
}
using limited = count(1, 5);
console.log(sum(limited), sum(root));

function* captured(): Generator<() => number> {
  let calls = 0;
  yield () => {
    calls++;
    return calls;
  };
  console.log("calls", calls);
}
using capturing = captured();
const step = capturing.next();
if (!step.done) {
  console.log(step.value(), step.value());
  free(step.value);
}
capturing.next();
function* fibonacci(): IterableIterator<number> {
  let [current, next] = [0, 1];
  while (true) {
    yield current;
    [current, next] = [next, current + next];
  }
}
using numbers = fibonacci();
let position = 0;
for (const value of numbers) {
  if (position === 30) {
    console.log(value);
    break;
  }
  position++;
}
using asSet = new Set(count(0, 4));
console.log(asSet.size);
