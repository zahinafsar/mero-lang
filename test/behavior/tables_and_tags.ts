using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);
const a = [1, 2, 3, 4];
a.length = 2;
console.log(a, a.length);
a.length = 0;
console.log(a);
console.log(String.raw`a\n${1 + 1}\t\u0041`, `a\\n`);
function tag(parts: TemplateStringsArray, ...values: (string | number)[]): string {
  return parts.join("_") + "|" + values.join(",");
}
console.log(tag`x${1}y${"two"}z`);
console.log(performance.now() >= 0, performance.now() < 5000);
console.table([{ a: 1, b: "x" }, { a: 22, b: "yé" }]);
console.table([[1, 2], [3, 4]]);
console.table(["p", "q"]);
console.table([1, 2.5]);
console.table([{ n: [1, 2], o: { x: 1 } }]);
console.table(5);
const item = { b: 1, a: [{ a: 1, c: 2 }], c: "x" };
console.log(JSON.stringify(item, ["a", "b"]), JSON.stringify(item, ["c"], 2));
class Money { constructor(cents: number) { this.cents = cents; } cents: number; toJSON(): string { return "$" + this.cents / 100; } }
console.log(JSON.stringify({ m: new Money(250), at: new Date(0), u: new URL("http://x.y/é") }));
