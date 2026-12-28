class ParseError extends Error {
  line: number;

  constructor(message: string, line: number) {
    super(`line ${line}: ${message}`);
    this.name = "ParseError";
    this.line = line;
  }
}

class RangeProblem extends Error {
  constructor(message: string) {
    super(message);
    this.name = "RangeProblem";
  }
}

function parse(value: number): number {
  if (value < 0) {
    throw new ParseError("negative", value * -1);
  }
  if (value > 100) {
    throw new RangeProblem(`too big: ${value}`);
  }
  return value * 2;
}

function describe(value: number): string {
  try {
    const result = parse(value);
    console.log("parsed", result);
    return "ok";
  } catch (error) {
    if (error instanceof ParseError) {
      console.log(error.name, error.message, error.line);
      return "parse";
    }
    if (error instanceof RangeProblem) {
      console.log(error.name, error.message);
      return "range";
    }
    return "other";
  } finally {
    console.log("finally", value);
  }
}

console.log(describe(5));
console.log(describe(-3));
console.log(describe(500));

function outer(value: number): void {
  try {
    parse(value);
    console.log("no error");
  } catch (error) {
    console.log("outer saw", error instanceof Error ? error.message : "nothing");
    throw error;
  } finally {
    console.log("outer done");
  }
}

for (const value of [1, -1, 101]) {
  try {
    outer(value);
  } catch (error) {
    console.log("again", (error instanceof RangeProblem) ? "range" : "parse");
  }
}

function loop(): number {
  let total = 0;
  for (let i = 0; i < 6; i++) {
    try {
      if (i === 1) {
        continue;
      }
      if (i === 4) {
        break;
      }
      if (i % 2 === 0) {
        throw new Error("even");
      }
      total += i;
    } catch {
      total += 100;
    } finally {
      total += 1000;
    }
  }
  return total;
}
console.log(loop());

const check = (value: number): number => {
  if (value === 3) {
    throw new Error("three");
  }
  return value + 1;
};

try {
  console.log(check(1));
  using mapped = [1, 2, 3, 4].map(check);
  console.log(mapped.length);
} catch (error) {
  console.log("map failed");
}
try {
  [5, 3, 1].forEach((value) => {
    console.log("visit", value);
    check(value);
  });
} catch {
  console.log("forEach failed");
}
try {
  using list = [3, 1, 2].sort((a, b) => {
    if (a === 2 || b === 2) {
      throw new Error("two");
    }
    return a - b;
  });
  console.log(list.length);
} catch (error) {
  console.log("sort failed");
}

function apply(action: (value: number) => number, value: number): number {
  return action(value) * 10;
}
try {
  console.log(apply(check, 2));
  console.log(apply(check, 3));
} catch {
  console.log("apply failed");
}

interface Task {
  run(input: number): number;
}
class Safe implements Task {
  run(input: number): number {
    return input;
  }
}
class Risky implements Task {
  run(input: number): number {
    if (input > 1) {
      throw new RangeProblem("risky");
    }
    return -input;
  }
}
function start(task: Task, input: number): number {
  try {
    return task.run(input);
  } catch {
    return 999;
  }
}
using safe = new Safe();
using risky = new Risky();
console.log(start(safe, 2), start(risky, 1), start(risky, 2));

class Base {
  go(value: number): string {
    return "base";
  }
}
class Child extends Base {
  go(value: number): string {
    if (value === 0) {
      throw new Error("zero");
    }
    return "child";
  }
}
using base = new Base();
using child = new Child();
using items: Base[] = [base, child];
for (const item of items) {
  for (const value of [0, 1]) {
    try {
      console.log(item.go(value));
    } catch {
      console.log("go failed");
    }
  }
}

class Account {
  private amount: number;

  constructor(amount: number) {
    if (amount < 0) {
      throw new Error("negative account");
    }
    this.amount = amount;
  }

  get balance(): number {
    if (this.amount === 0) {
      throw new Error("empty");
    }
    return this.amount;
  }

  set balance(value: number) {
    if (value < 0) {
      throw new Error("negative balance");
    }
    this.amount = value;
  }
}
function tryAccount(start: number, next: number): string {
  try {
    using account = new Account(start);
    account.balance = next;
    if (account.balance > 5) {
      return "large";
    }
    return "small";
  } catch (error) {
    if (error instanceof Error) {
      console.log("failed", error.message);
      return "failed";
    }
    return "";
  }
}
console.log(tryAccount(-1, 1));
console.log(tryAccount(1, -1));
console.log(tryAccount(1, 0));
console.log(tryAccount(1, 7));

function nested(): string {
  let text = "";
  try {
    try {
      throw new Error("inner");
    } finally {
      text = "a";
    }
  } catch {
    try {
      throw new Error("second");
    } catch {
      text = text === "a" ? "right order" : "wrong order";
    }
  }
  return text;
}
console.log(nested());
using plain = new Error("plain");
using blank = new Error();
using parsed: Error = new ParseError("x", 1);
console.log(plain.message, blank.message.length, parsed instanceof ParseError, blank instanceof ParseError);

function join(values: string[]): void {
  console.log(`${values[0]}${values[1]}-${check(values[1].length)}`, "end");
}
try {
  using short = ["a", "bb"];
  using long = ["a", "bbb"];
  join(short);
  join(long);
} catch {
  console.log("join failed");
}
