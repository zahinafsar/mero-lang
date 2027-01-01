const text = "hello";
console.log(text[0], text[4], text[text.length - 1], text.length);
let count = 0;
for (let i = 0; i < text.length; i++) {
  if (text[i] === "l") {
    count++;
  }
}
console.log(count, text[1] === text[1], text[0] < text[1]);
console.log(text.charCodeAt(0), text.charCodeAt(4) - 100);
const code: unumber16 = "A".charCodeAt(0);
console.log(code);
console.log(text.slice(1, 3), text.slice(2), text.slice(), text.slice(-3), text.slice(-3, -1));
console.log(text.slice(3, 1) === "", text.slice(0, 100), text.slice(-100, 2), text.slice(1.9), text.slice(NaN, Infinity));
