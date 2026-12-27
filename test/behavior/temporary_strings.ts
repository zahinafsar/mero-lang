using a = [1, 2];
using b = "x-y".replace("-", "+") + a.join("");
console.log(b, "x".replace("x", "y"), a.join() === "1,2", "a" + 1 === "a" + 1, "a" + 1 < a.join());
let text = "" + a.join();
const before = text;
text += a.join("/") + "x".replace("x", "z");
free(before);
console.log(`${a.join()}!`, text);
free(text);
