using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);
function wait<T>(ms: number, value: T): Promise<T> {
  return new Promise<T>((resolve) => { setTimeout(() => resolve(value), ms); });
}
async function fail(text: string): Promise<number> {
  await wait(1, 0);
  throw new TypeError(text);
}
async function report(text: string): Promise<void> {
  await wait(1, 0);
  console.log(text);
}
const settled = await Promise.allSettled([wait(2, 1), fail("no"), wait(1, 3)]);
for (const result of settled) {
  if (result.status === "fulfilled") {
    console.log(result.status, result.value);
  } else {
    console.log(result.status, result.reason.message);
    free(result.reason);
  }
}
console.log(await Promise.any([fail("x"), wait(3, 9), wait(20, 8)]));
try {
  await Promise.any([fail("x"), fail("y")]);
} catch (error) {
  console.log(error.name, error.message);
}
const { promise, resolve } = Promise.withResolvers<string>();
setTimeout(() => resolve("resolved"), 1);
console.log(await promise);
queueMicrotask(() => console.log("micro"));
console.log("sync");
await wait(1, 0);
void report("on its own");
console.log("started");
