type Id = string | number;

function describe(value: Id): string {
  if (typeof value === "string") {
    return "text " + value.length;
  }
  return "number " + (value + 1);
}

function find(list: string[], wanted: string): number | undefined {
  for (let index = 0; index < list.length; index++) {
    if (list[index] === wanted) {
      return index;
    }
  }
  return undefined;
}

function firstWord(text: string | null): string {
  if (text === null) {
    return "nothing";
  }
  if (!text) {
    return "empty";
  }
  return text;
}

type Level = "low" | "high";
type Size = 1 | 2 | 4;

function weight(level: Level): number {
  switch (level) {
    case "low":
      return 1;
    case "high":
      return 10;
  }
}

function double(size: Size): number {
  return size * 2;
}

using first: string = describe("hello");
using second: string = describe(41);
console.log(first);
console.log(second);

using names: string[] = ["a", "b", "c"];
console.log(find(names, "c"), find(names, "z"));
console.log(firstWord(null), firstWord(""), firstWord("word"));
console.log(weight("low"), weight("high"), double(4));

let current: string | number | null = null;
console.log(current);
current = "now text";
console.log(current, typeof current);
current = 12.5;
console.log(current, typeof current);

let missing: number | undefined;
console.log(missing, missing === undefined);
missing = 0;
console.log(missing, missing === undefined);

function same(left: Id, right: Id): boolean {
  return left === right;
}
console.log(same("1", "1"), same("1", 1), same(1, 1), same(1, 2));

function both(value: string | null | undefined): string {
  if (value == null) {
    return "missing";
  }
  return value;
}
console.log(both(null), both(undefined), both("here"));

function flag(value: boolean | string): string {
  if (value === true) {
    return "yes";
  }
  if (value === false) {
    return "no";
  }
  return value;
}
console.log(flag(true), flag(false), flag("maybe"));

const picked = names.length > 2 ? "many" : null;
console.log(picked, picked !== null && picked.length > 3, picked === null || picked === "few");
