using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);
{ const { a = 5, b } = { b: 2 } as { a?: number; b: number }; console.log(a, b); }
{ const [x = 1, y = 2] = [5]; console.log(x, y); }
function f({ a = 1, b = 2 }: { a?: number; b?: number } = {}): number { return a + b; } console.log(f(), f({ a: 5 }));
{ const { a: { b: c } } = { a: { b: 3 } }; console.log(c); }
{ const { a, ...rest } = { a: 1, b: 2, c: 3 }; console.log(a, rest); }
{ const [h, ...t] = [1, 2, 3]; console.log(h, t); }
{ let a = 1, b = 2; [a, b] = [b, a]; console.log(a, b); }
{ let p = 0; ({ p } = { p: 4 }); console.log(p); }
{ console.log(2 ** 3, 0b11, 0o17, 1_000); }
{ for (const [i, v] of ["a", "b"].entries()) { console.log(i, v); } }
{ label: for (let i = 0; i < 3; i++) { for (;;) { continue label; } } console.log("ok"); }
{ console.log([1, 2, 3].map((v) => ({ v })).length, Math.max(...[1, 5, 3])); }
function* g(): Generator<number> { yield 1; yield* [2, 3]; } console.log([...g()]);
{ const q: { a?: { b: number } } = {}; console.log(q.a?.b ?? "none"); }
{ let z: number | null = null; z ??= 4; console.log(z); }
{ console.log(typeof 1, typeof "a", typeof undefined, void 0); }
{ const f2 = function (n: number): number { return n <= 1 ? 1 : n * f2(n - 1); }; console.log(f2(5)); }
{ switch ("b" as string) { case "a": console.log(1); break; case "b": console.log(2); default: console.log(3); } }
{ do { var w = 1; } while (false); console.log(w); }
{ console.log("a" < "b", [1, 2] + "", +"5", -"3", !!""); }
{ const s = new Set([1, 2]); const m = new Map([["a", 1]]); console.log([...s], [...m], Object.fromEntries(m)); }
{ console.log(["b", "a10", "a2"].sort((a, b) => a.localeCompare(b, "en", { numeric: true }))); }
{ const n: number = JSON.parse("5"); console.log(n); console.log(structuredClone({ a: [1] })); }
{ if (true) console.log("bare"); else console.log("no"); }
{ console.log(new Date(2024, 0, 31, 10).getMonth(), Date.UTC(2024, 1, 1)); }
{ var i = 0; while (true) { if (++i > 3) break; } console.log(i); }
{ const fn = (...xs: number[]) => xs.length; console.log(fn(...[1, 2], 3)); }
{ console.log([3, 1, 2].toSorted((a, b) => a - b), "abc"[1], "abc".at(-1)); }
{ console.log([..."héy"], Array.from("ab"), Array.from({ length: 3 }, (_, i) => i * 2)); }
{ console.log("a-b-c".replace(/-(\w)/g, (m, l) => l.toUpperCase()), "x1y2".match(/\d/g)); }
