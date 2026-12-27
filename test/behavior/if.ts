function classify(n: number): string {
  if (n < 0) {
    return "negative";
  } else if (n === 0) {
    return "zero";
  } else {
    return "positive";
  }
}
console.log(classify(-1), classify(0), classify(1));
if (true) console.log("no braces");
if (false) console.log("never");
else console.log("else without braces");
if (true) if (false) console.log("inner"); else console.log("dangling else");
if (false) {
  console.log("never");
}
if (1) {} else console.log("never");
if (true);
if ("text") {
  console.log("string condition");
}
