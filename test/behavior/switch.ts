enum Color { Red, Green, Blue }
function name(color: Color): string {
  switch (color) {
    case Color.Red: return "red";
    case Color.Green: return "green";
    case Color.Blue: return "blue";
  }
}
console.log(name(Color.Red), name(Color.Blue));
function grade(score: number): string {
  switch (score) {
    case 10:
    case 9:
      return "great";
    case 5: {
      const text = "half";
      return text;
    }
    default:
      return "other";
  }
}
console.log(grade(10), grade(9), grade(5), grade(0.5));
function fall(text: string): void {
  switch (text) {
    case "a": console.log("a");
    case "b": console.log("b"); break;
    default: console.log("default");
    case "c": console.log("c");
  }
}
fall("a");
fall("b");
fall("c");
fall("z");
let count = 0;
for (let i = 0; i < 6; i++) {
  switch (i % 3) {
    case 0: continue;
    case 1: count += 1; break;
    case 2: count += 10;
  }
  count += 100;
}
console.log(count);
switch (true) {
  case count > 1000: console.log("large"); break;
  case count > 100: console.log("medium"); break;
}
switch (count) {}
switch (count) { default: console.log("only default"); }
function check(n: number): number { console.log("check", n); return n; }
switch (2) { case check(1): case check(2): console.log("found"); break; case check(3): }
let result: string;
switch (count % 2) { case 0: result = "even"; break; default: result = "odd"; }
console.log(result);
