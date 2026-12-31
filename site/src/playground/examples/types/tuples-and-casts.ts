function range(values: readonly number[]): [number, number] {
  let low = values[0];
  let high = values[0];
  for (const value of values) {
    low = Math.min(low, value);
    high = Math.max(high, value);
  }
  return [low, high];
}

using values = [4, 9, 2];
const [low, high] = range(values);
console.log(low, high);

const levels = ["low", "medium", "high"] as const;
type Level = (typeof levels)[number];
const level: Level = "medium";
console.log(level, levels.length);

function text(value: string | number): string {
  return value as string;
}

console.log(text("a string"));

type Size = { width: number };
using box = { width: 4, label: "box" } satisfies Size & { label: string };
console.log(box.label);
