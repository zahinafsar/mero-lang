using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);
console.log("%s is %d years, 100%%", "Ann", 30, "extra");
console.log("%i %f %o", 4.7, 1.5, 3, [1]);
console.log("100%", 5, "50% off");
class Point { x = 1; y: number; private label = "p"; constructor(y: number) { this.y = y; } }
class Empty {}
class Named { name: string; constructor(name: string) { this.name = name; } toString(): string { return "<" + this.name + ">"; } }
const point = new Point(2);
console.log(point, new Empty(), [point], { point }, `${new Named("n")}`, String([1, [2, 3]]), String({ a: 1 }), "" + [1, 2]);
const deep = { a: { b: { c: { d: 1 } } } };
console.log(deep, [[[[1]]]], { f: () => 1, g: undefined, h: null });
console.log([1.5, -0, NaN], ["a", "b"], [undefined, null], [], {}, new Set<string>(["q"]), /a+/gi);
const mixed = [1, "two", true, null, { three: 3 }];
console.log(mixed, mixed.length, mixed.join("|"));
const maybe: number[] | undefined = [1];
const text: string | number[] = "plain";
console.log(maybe, text);
