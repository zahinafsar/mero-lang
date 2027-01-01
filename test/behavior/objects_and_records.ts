using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);
interface Person {
  name: string;
  age: number;
  email?: string;
}
const ann: Person = { name: "Ann", age: 30 };
const bob: Person = { name: "Bob", age: 41, email: "b@x" };
console.log(Object.keys(ann).join(), Object.keys(bob).join(), Object.values({ a: 1, b: 2 }).join());
for (const [key, value] of Object.entries(bob)) {
  console.log(key, value);
}
for (const key in bob) {
  console.log("in", key);
}
const counts: Record<string, number> = {};
for (const word of "the cat and the dog and the bird 10 2 x 1".split(" ")) {
  counts[word] = (counts[word] ?? 0) + 1;
}
counts.the++;
counts["cat"] += 5;
counts.missing ??= 7;
counts.missing ??= 9;
counts.zero ||= 3;
counts["cat"]--;
console.log(counts.the, counts["cat"], counts.missing, counts.zero, counts.nothing, "the" in counts, "no" in counts, counts[10]);
console.log(Object.keys(counts).join(), Object.values(counts).join());
delete counts.the;
delete counts["10"];
for (const key in counts) {
  console.log(key, counts[key]);
}
console.log(Object.entries(counts).map(([k, v]) => `${k}=${v}`).join("&"));
const labels: { [key: string]: string } = { b: "B", a: "A", "3": "three", 1: "one", ...{ z: "Z" } as Record<string, string> };
console.log(Object.keys(labels).join(), labels.a, labels["3"], labels[1]);
const field = "dynamic";
const made = { [field + "1"]: 1, [`${field}2`]: 2, plain: 3 };
console.log(Object.entries(made).map((e) => e.join(":")).join());
const from = Object.fromEntries([["x", 1], ["y", 2]] as [string, number][]);
console.log(from.x, from.y, Object.keys(from).length);
const fromMap = Object.fromEntries(new Map<string, number>([["m", 1], ["n", 2]]));
console.log(fromMap.m, fromMap.n);
const doubled = Object.fromEntries(Object.entries(counts).map(([k, v]): [string, number] => [k, v * 2]));
console.log(Object.values(doubled).join());
console.log(Object.assign(ann, { age: 31 }).age, ann.age, Object.assign({}, { a: 1 } as Record<string, number>, { b: 2 } as Record<string, number>) !== undefined);
console.log(Object.is(NaN, NaN), Object.is(0, -0), Object.is("a", "a"), Object.is(ann, ann), Object.is(ann, bob));
console.log(Object.hasOwn(ann, "email"), Object.hasOwn(bob, "email"), Object.hasOwn(counts, "cat"), ann.hasOwnProperty("name"), counts.hasOwnProperty("nope"));
const groups = Object.groupBy([1, 2, 3, 4, 5], (n) => (n % 2 === 0 ? "even" : "odd"));
console.log(groups.odd?.join(), groups.even?.join(), Object.keys(groups).join());
const byKey = Map.groupBy([1, 2, 3, 4, 5], (n) => n % 3);
console.log(byKey.get(0)?.join(), byKey.get(1)?.join(), byKey.size);
const copy = structuredClone({ list: [1, 2, { deep: "x" }], when: new Date(5), tag: "t", m: new Map<string, number[]>([["a", [1]]]) });
console.log(copy.list.length, copy.when.getTime(), copy.tag, copy.m.get("a")?.join());
const frozen: { readonly a: number; readonly b: string } = ({ a: 1, b: "x" });
console.log(frozen.a, frozen.b, Object.getOwnPropertyNames(frozen).join());
const nested: Record<string, Record<string, number>> = {};
for (const pair of ["a.b", "a.c", "d.e"]) {
  const [first, second] = pair.split(".");
  nested[first!] ??= {};
  nested[first!]![second!] = pair.length;
}
console.log(JSON.stringify(nested), JSON.stringify(counts), JSON.stringify(labels));
const lists: Record<string, number[]> = {};
(lists.a ??= []).push(1);
(lists.a ??= []).push(2);
console.log(lists.a?.join());
const back = JSON.parse<Record<string, number>>('{"q":1,"5":2,"w":3}');
console.log(Object.keys(back).join(), back.q);
