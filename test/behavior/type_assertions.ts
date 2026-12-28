class Animal {
  name: string;

  constructor(name: string) {
    this.name = name;
  }
}
class Dog extends Animal {
  bark(): string {
    return "woof";
  }
}
interface Named {
  name: string;
}
interface Speaker {
  bark(): string;
}
using dog: Animal = new Dog("rex");
console.log((dog as Dog).bark());
const named: Named = dog as Dog;
console.log((named as Animal).name, (named as Dog).bark());

function text(value: string | number | null): string {
  return value as string;
}
console.log(text("plain"));

type Color = "red" | "green";
function pick(value: string): Color {
  return value as Color;
}
console.log(pick("red"));

const count = 5 as number32;
console.log(count);
const list = [1, 2, 3] as number[];
console.log(list.length);
const empty = [] as string[];
console.log(empty.length);
free(empty);

function sum(values: readonly number[]): number {
  let total = 0;
  for (const value of values) {
    total += value;
  }
  return total + values.length;
}
console.log(sum(list), sum(list.view(1).length > 1 ? list : list));
const locked: ReadonlyArray<number> = list;
console.log(locked[1], locked.length);
using doubled = locked.map((value) => value * 2);
console.log(doubled.join("-") === "2-4-6");
free(list);

const settings = {
  theme: "dark",
  size: 12,
} satisfies { theme: "dark" | "light"; size: number };
console.log(settings.theme, settings.size + 1);
free(settings);

const route = { path: "/home", method: "GET" } as const;
function call(method: "GET" | "POST"): string {
  return method;
}
console.log(call(route.method), route.path);
free(route);

type Position = { x: number; y: number };
type Labelled = Position & { label: string };
const spot: Labelled = { x: 1, y: 2, label: "spot" };
function norm(position: Position): number {
  return position.x + position.y;
}
console.log(norm(spot), spot.label);
free(spot);

type Handler = (value: number) => string;
const handler = ((value) => "h" + value) satisfies Handler;
const handled = handler(3);
console.log(handled);
free(handled);
const some = "abc" as string | number;
console.log(typeof some);
console.log((1 + 2) as number * 3, 1 < (2 as number));
