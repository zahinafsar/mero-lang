const text = "the cat sat on the mat and the dog sat on the cat";

using words = text.split(" ");
using counts = new Map<string, number32>();
for (const word of words) {
  counts.set(word, (counts.get(word) ?? 0) + 1);
}

using names: string[] = [];
for (const name of counts.keys()) {
  names.push(name);
}
names.sort((a, b) => counts.get(b)! - counts.get(a)!);

for (const name of names) {
  console.log(counts.get(name)!, name);
}
