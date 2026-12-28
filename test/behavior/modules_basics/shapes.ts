import { log } from "./log.ts";
import type { Drawn } from "./types.ts";

log("shapes");

export enum Color {
  Red,
  Green = 5,
}

export class Shape implements Drawn {
  static made = 0;

  constructor(public name: string) {
    Shape.made++;
  }

  area(): number {
    return 0;
  }

  draw(): string {
    return this.name + ":" + this.area();
  }
}

export class Square extends Shape {
  constructor(public side: number) {
    super("square");
  }

  area(): number {
    return this.side * this.side;
  }
}

export class Holder<T> {
  items: T[] = [];

  add(item: T): void {
    this.items.push(item);
    noteAdd();
  }
}

let added = 0;

function noteAdd(): void {
  added++;
}

export function countAdded(): number {
  return added;
}
