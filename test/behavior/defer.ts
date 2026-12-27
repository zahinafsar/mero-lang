function work(stop: number32): number32 {
  defer console.log("function end");
  for (let i: number32 = 0; i < 4; i++) {
    defer console.log("end of round", i);
    if (i === 1) {
      continue;
    }
    if (i === stop) {
      break;
    }
    if (i === 3) {
      return i;
    }
    console.log("round", i);
  }
  console.log("after loop");
  return -1;
}
defer console.log("program end");
console.log(work(2));
console.log(work(9));
{
  defer console.log("one");
  defer {
    let text = "two";
    for (const letter of text) {
      if (letter === "o") {
        break;
      }
      console.log(letter);
    }
  }
  defer {
    defer console.log("inner end");
    console.log("inner");
  }
  console.log("body");
}
let value = 1;
function read(): number {
  defer value = 100;
  return value;
}
console.log(read(), value);
{
  let late = 1;
  defer console.log("late", late);
  late = 2;
}
