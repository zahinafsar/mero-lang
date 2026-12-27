function count(text: string): number {
  using parts = text.split(" ");
  for (const part of parts) {
    using loud = part + "!";
    if (loud === "stop!") {
      return -1;
    }
  }
  return parts.length;
}
console.log(count("a b c"), count("a stop c"));
for (let i = 0; i < 3; i++) {
  using line = "line " + i;
  if (i === 1) {
    continue;
  }
  console.log(line);
}
using first = "a" + 1, second = "b" + 2;
console.log(first, second);
let using = 5;
let defer = 6;
using = using + defer;
console.log(using, defer);
