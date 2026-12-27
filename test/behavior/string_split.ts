function show(text: string, separator: string) {
  using parts = text.split(separator);
  console.log(parts.length, parts.join("|"));
}
show("a,b,c", ",");
show(",a,,b,", ",");
show("", ",");
show("", "");
show("abc", "");
show("abc", "abc");
show("abc", "x");
show("a--b--c", "--");
show("aaaa", "aa");
show("a---b", "--");
let total = 0;
using numbers = "10 20 12".split(" ");
for (const part of numbers) {
  total += Number(part);
}
console.log(total);
