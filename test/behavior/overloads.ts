function describe(value: number): number;
function describe(value: string): string;
function describe(value: boolean, extra: string): string;
function describe(value: number | string | boolean, extra: string = "none"): number | string {
  if (typeof value === "number") {
    return value * 2;
  }
  if (typeof value === "string") {
    return value;
  }
  return extra;
}
console.log(describe(4) + 1, describe("text").length, describe(true, "extra"));

class Box {
  width: number;
  height: number;

  constructor(size: number);
  constructor(width: number, height: number);
  constructor(width: number, height: number = -1) {
    this.width = width;
    this.height = height;
    if (height < 0) {
      this.height = width;
    }
  }

  scale(by: number): number;
  scale(by: string): string;
  scale(by: number | string): number | string {
    if (typeof by === "string") {
      return by;
    }
    return this.width * by;
  }

  static from(text: string): Box;
  static from(size: number): Box;
  static from(source: string | number): Box {
    if (typeof source === "string") {
      return new Box(source.length);
    }
    return new Box(source);
  }
}
using square = new Box(3);
using tall = new Box(3, 5);
console.log(square.height, tall.height, tall.scale(2) - 1, tall.scale("big"));
using parsed = Box.from("four");
using sized = Box.from(9);
console.log(parsed.width, sized.width);

interface Options {
  depth: number;
}
function open(options: Options): number;
function open(action: (value: number) => number): number;
function open(input: Options | ((value: number) => number)): number {
  if (typeof input === "function") {
    return input(10);
  }
  return input.depth;
}
using options: Options = { depth: 4 };
console.log(open(options), open((value) => value + 1));

function find(names: string[], name: string): number;
function find(names: string[], name: null): null;
function find(names: string[], name: string | null): number | null {
  if (name === null) {
    return null;
  }
  return names.findIndex((candidate) => candidate === name);
}
using names = ["a", "b"];
console.log(find(names, "b") + 1, find(names, null) === null);
