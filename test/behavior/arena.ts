function join(count: number32): string {
  let text = "";
  for (let i: number32 = 0; i < count; i++) {
    text += i + ",";
  }
  return text;
}
{
  using arena = createArena();
  const previous = setAllocator(arena);
  defer setAllocator(previous);
  console.log(join(5));
  const words = join(300).split(",");
  console.log(words.length, words[299]);
  const list: number[] = [];
  for (let i = 0; i < 100000; i++) {
    list.push(i);
  }
  console.log(list.length, list[99999]);
  free(list);
  const rows: number32[][] = [];
  for (let i: number32 = 0; i < 10; i++) {
    rows.push([i, i * i]);
  }
  console.log(rows[9].join());
}
console.log(getAllocator() === getAllocator());
using arena = createArena();
const outside: number[] = [];
defer free(outside);
const general = setAllocator(arena);
for (let round = 0; round < 1000; round++) {
  const text = "round " + round;
  outside.push(text.length);
  if (round === 999) {
    console.log(text);
  }
  resetArena(arena);
}
setAllocator(general);
console.log(outside.length, outside[999]);
