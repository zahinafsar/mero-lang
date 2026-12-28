import { log, lines } from "../log.ts";
import { helper as inner } from "./helper.ts";

log("deep");

const helper = "own helper";

export * from "./helper.ts";
export * as tools from "../log.ts";
export { Square as Box, Color } from "../shapes.ts";
export type { Drawn } from "../types.ts";

export function describe(): string {
  return helper + inner(lines);
}

export function pick<T extends { size: number }>(left: T, right: T): T {
  if (weigh(left) > weigh(right)) {
    return left;
  }
  return right;
}

function weigh(value: { size: number }): number {
  return value.size;
}
