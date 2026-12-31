const text = "Ann: 41, Bob: 7";
console.log(/\d+/.test(text), text.search(/Bob/));

for (const match of text.matchAll(/(?<name>\w+): (\d+)/g)) {
  console.log(match.group("name"), "is", match[2]);
}

using swapped = "Smith, Ann".replace(/(\w+), (\w+)/, "$2 $1");
using louder = "one two".replace(/\w+/g, (word) => `<${word}>`);
using parts = "a1b22c".split(/\d+/);
using joined = parts.join("|");
console.log(swapped, louder, joined);
