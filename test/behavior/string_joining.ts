const name = "Ada";
using hello = "Hello, " + name + "!";
console.log(hello, hello.length);
console.log("a" + 1 + 2, 1 + 2 + "a", "x" + 1.5 + true + -0 + NaN);
const small: number8 = -5;
const big: unumber64 = 18446744073709551615;
const single: float32 = 0.1;
console.log("n" + small + "," + big + "," + single);
let text = "";
{
  using next = text + "abc";
  console.log(next === "abc", next !== "abd", next == "ab");
}
using empty = "" + "";
console.log(empty.length, empty === "");
function build(count: number32): string {
  let result = "";
  for (let i: number32 = 0; i < count; i++) {
    const next = result + i;
    free(result);
    result = next;
  }
  return result;
}
using digits = build(12);
console.log(digits);
let grown = "" + "a";
const old = grown;
grown += "b";
free(old);
const older = grown;
grown += 3 + 4;
free(older);
console.log(grown);
free(grown);
console.log("nested " + ("a" + ("b" + "c")) + "d");
