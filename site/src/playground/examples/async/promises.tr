import { delay } from "trust:time";

async function load(name: string, milliseconds: number): Promise<string> {
  console.log("loading", name);
  await delay(milliseconds);
  return `loaded ${name}`;
}

const [first, second] = await Promise.all([load("a", 200), load("b", 100)]);
console.log(first);
console.log(second);
free(first);
free(second);

async function fail(): Promise<void> {
  await delay(50);
  throw new Error("it broke");
}

try {
  await fail();
} catch (error) {
  console.log(error.message);
}
