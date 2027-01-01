let total: number64 = 0;
using arena = createArena();
const general = setAllocator(arena);
for (let i: number32 = 0; i < 10000000; i++) {
  const line = "user-" + i + "," + (i % 100) + ",active";
  const comma: number32 = line.indexOf(",");
  if (line.slice(comma + 1).startsWith("4")) {
    total += line.length;
  }
  if (i % 1000 === 0) {
    resetArena(arena);
  }
}
setAllocator(general);
console.log(total);
