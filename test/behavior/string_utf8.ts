const word = "বাংলা";
console.log(word.length, word.slice(0, 3), word.indexOf("ল"));
for (const letter of "aé€😀") {
  console.log(letter, letter.length);
}
using letters = "é😀x".split("");
console.log(letters.length, letters.join("|"));
console.log("é" + "😀" === "é😀", "z" < "é");
console.log(`${"é"}-${1}`);
