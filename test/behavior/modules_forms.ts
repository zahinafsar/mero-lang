import triple, { bump, counter } from "./modules_forms/default_arrow.ts";
import Item, * as nodes from "./modules_forms/default_class.ts";
import { chain, Collector, type Visitor } from "./modules_forms/visitor.ts";
import twice, { amount, Level, type Pair } from "./modules_forms/names.ts";
import { default as again } from "./modules_forms/names.ts";

class Printer implements Visitor<string> {
  visit(value: string): void {
    console.log("visit", value);
  }
}

class Named extends nodes.Base {
  label(): string {
    return "named";
  }
}

function describe(level: Level): string {
  switch (level) {
    case Level.Low:
      return "is low";
    case Level.High:
      return "is high";
  }
}

export const exported = 4;

using arena = createArena();
const previous = setAllocator(arena);
console.log(triple(5), counter, bump(), bump(), counter);
const words = chain(["a", "b", "c"]);
words?.accept(new Printer());
const collector = new Collector<number>();
chain([1, 2, 3])?.accept(collector);
console.log(collector.shown(), collector.seen.join("+"), new Named().shown());
const single = new Item(true);
const flags = new Collector<boolean>();
single.accept(flags);
console.log(flags.seen[0], flags.shown());
const pair: Pair<number, string> = { first: amount, second: "ten" };
const same: Pair<number> = { first: 1, second: 2 };
console.log(twice(pair.first), again(same.second), pair.second, describe(Level.High), exported);
setAllocator(previous);
