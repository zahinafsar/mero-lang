import shout, { lines, log, write } from "./modules_basics/log.ts";
import { Color, Holder, Shape, Square as Tile, countAdded } from "./modules_basics/shapes.ts";
import * as deep from "./modules_basics/deep/index.ts";
import three, { helper } from "./modules_basics/deep/helper.ts";
import { type Drawn } from "./modules_basics/shapes_view.ts";
import type { Maybe } from "./modules_basics/types.ts";
import { isEven } from "./modules_basics/even.ts";
import { otherName } from "./modules_basics/odd.ts";
import "./modules_basics/effect.ts";

interface Sized {
  size: number;
  label: string;
}

const secret = "main secret";

function show(value: Drawn): string {
  return value.draw();
}

function find(wanted: boolean): Maybe<string> {
  if (wanted) {
    return "found";
  }
  return null;
}

using arena = createArena();
const previous = setAllocator(arena);
log("main");
write("again");
console.log(lines, deep.tools.lines, shout("hey"), secret);

const tile = new Tile(3);
console.log(show(tile), tile instanceof Shape, Shape.made);
const box: deep.Box = new deep.Box(4);
console.log(box.area(), Shape.made, box instanceof deep.Box);
console.log(Color.Green, deep.Color.Green === Color.Green);

const holder = new Holder<deep.Drawn>();
holder.add(tile);
holder.add(box);
console.log(holder.items.length, countAdded(), holder.items[1].draw());

console.log(deep.describe(), deep.helper(2), helper(3), three);
const small: Sized = { size: 1, label: "small" };
const large: Sized = { size: 2, label: "large" };
console.log(deep.pick(small, large).label, deep.pick<Sized>(large, small).label);
console.log(find(true), find(false), isEven(10), isEven(7), otherName());
deep.tools.log("last");
setAllocator(previous);
