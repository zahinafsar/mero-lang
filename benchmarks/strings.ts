let total: number64 = 0;
for (let i: number32 = 0; i < 10000000; i++) {
  using line = "user-" + i + "," + (i % 100) + ",active";
  const comma: number32 = line.indexOf(",");
  if (line.slice(comma + 1).startsWith("4")) {
    total += line.length;
  }
}
console.log(total);
