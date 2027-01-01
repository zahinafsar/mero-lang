using arena = createArena();
const previous = setAllocator(arena);
defer setAllocator(previous);
interface Item { id: number; name: string }
const items: Item[] = [{ id: 1, name: "a" }];
items.unshift({ id: 0, name: "z" + String(items.length) });
items.splice(1, 0, { id: 5, name: "five" }, { id: 6, name: "six" });
console.log(items.map((item) => `${item.id}${item.name}`).join(), items.length);
const grid = new Array<number[]>(2).fill([]).map(() => [0, 0]);
grid[0]![1] = 5;
console.log(grid.map((row) => row.join()).join(";"));
const names: string[] = [];
for (let i = 0; i < 3; i++) {
  names.unshift("n" + i);
  names.push(...[`p${i}`, "q"]);
}
console.log(names.join(), names.concat(names.map((n) => n + "!")).length, names.concat(["a" + 1]).at(-1));
const texts = names.with(0, "x" + 1).toSpliced(1, 2, "y" + 2).fill("w" + 3, 3);
console.log(texts.join(), texts.includes("x" + 1), texts.indexOf("w" + 3));
