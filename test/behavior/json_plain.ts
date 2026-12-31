const arena = createArena();
const outer = setAllocator(arena);
interface Item {
  id: number;
  label: string;
  price?: number;
  tags: string[];
  next: Item | null;
}
type Event = { kind: "open"; path: string } | { kind: "close"; code: number };
const text = `{"id":1,"label":"\\u00e9\\n\\"q\\"\\/","tags":["a","b"],"extra":{"deep":[1,{"x":null}]},"next":{"id":2.5e1,"label":"","price":-0.5,"tags":[],"next":null}}`;
const item: Item = JSON.parse(text);
console.log(item.id, item.label, item.price, item.tags.join(","), item.next?.id, item.next?.price, item.next?.next === null);
const events: Event[] = JSON.parse(`[{"path":"p","kind":"open"},{"kind":"close","code":3}]`);
for (const event of events) {
  if (event.kind === "open") {
    console.log(event.kind, event.path);
  } else {
    console.log(event.kind, event.code);
  }
}
const mixed: (string | number | boolean | null)[] = JSON.parse(` [ "a" , 1 , true , null ] `);
console.log(JSON.stringify(mixed), mixed.length);
const pair: [string, number] = JSON.parse(`["k",2]`);
console.log(pair[0], pair[1]);
console.log(JSON.stringify({ b: 1, a: [{ c: "x" }], n: null, u: "\u0001\t\\", big: 1e21, small: 1e-7, bad: NaN }));
const none: number[] = [];
console.log(JSON.stringify({ list: none, object: { a: [none] }, two: [1, 2] }, null, 2));
console.log(JSON.stringify([{ a: 1 }], null, "--"));
console.log(JSON.stringify("caf\u00e9 \u{1f600}"), JSON.stringify(1), JSON.stringify(false), JSON.stringify(null));
console.log(JSON.stringify({ when: new Date(0) }));
for (const bad of ["", "{", "[1,]", "{\"a\" 1}", "01", "1.", "nul", "\"\\x\"", "[1] 2", "'a'", "\"a\nb\"", "-"]) {
  try {
    const value: number = JSON.parse(bad);
    console.log("accepted", value);
  } catch (error) {
    console.log("refused");
  }
}
setAllocator(outer);
free(arena);
