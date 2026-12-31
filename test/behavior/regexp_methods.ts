const arena = createArena();
const outer = setAllocator(arena);
const text = "The quick brown fox, the lazy dog. THE end";
console.log(/the/.test(text), /THE$/i.test(text), /cat/.test(text));
console.log(text.search(/fox/), text.search(/cat/));
console.log(text.replace(/the/i, "a"), "|", text.replace(/the/gi, "[$&]"));
console.log("2024-02-29".replace(/(\d+)-(\d+)-(\d+)/, "$3/$2/$1 $$ $` $'"));
console.log("John Smith".replace(/(?<first>\w+) (?<last>\w+)/, "$<last>, $<first>"));
console.log("a.b.c".replaceAll(".", "-"), "aaa".replaceAll("a", "$&b"), "ab".replaceAll("", "_"));
console.log("x1y22".replace(/\d+/g, (digits) => `<${digits.length}>`));
console.log("a-b_c".replace(/([a-z])([-_])/g, (whole, letter, mark) => `${mark}${letter}`));
console.log("a1b22c333".split(/\d+/).join("|"), "a, b ,c".split(/\s*,\s*/).join("|"), "abc".split(/(?:)/).join("|"));
console.log("a1b2".split(/(\d)/).join("|"));
const every = text.match(/\b\w{3}\b/g);
if (every) {
  console.log(every.length, every.join(" "));
}
console.log(text.match(/zzz/g) === null);
const date = /(\d{4})-(\d\d)(-(\d\d))?/.exec("on 2024-02 x");
if (date) {
  console.log(date[0], date[1], date[2], date.index, date.length, date.input);
}
for (const found of "k1=v1;k2=v2".matchAll(/(\w+)=(\w+)/g)) {
  console.log(found.index, found[1], found[2]);
}
const scanner = new RegExp("o", "g");
while (scanner.test(text)) {
  console.log(scanner.lastIndex);
}
console.log(scanner.source, scanner.flags, scanner.global, scanner.ignoreCase, scanner.toString());
const sticky = new RegExp("a", "y");
console.log(sticky.test("aab"), sticky.test("aab"), sticky.test("aab"), sticky.lastIndex);
console.log(/^b$/m.test("a\nb\nc"), /a.c/s.test("a\nc"), /a.c/.test("a\nc"));
console.log(/(?<=\$)\d+/.test("cost $42"), /(?<!\$)\b\d+/.test("$42"), /(\w)\1/.test("hello"));
console.log(/[\u00e0-\u00ff]/u.test("caf\u00e9"), /^.$/u.test("\u{1f600}"), /\//.test("a/b"), /[/]/.test("a/b"));
const half = 10 / 2 / 5;
console.log(half, [4][0] / 2);
setAllocator(outer);
free(arena);
