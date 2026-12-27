function say(text: string, value: number32): number32 {
  console.log(text);
  return value;
}
using a: number32[] = [say("first", 1), say("second", 2)];
a[say("index", 0)] = say("value", 5);
a[say("index", 1)] += say("value", 5);
console.log(a.join());
function grow(): number32 {
  for (let i = 0; i < 100; i++) {
    a.push(0);
  }
  return 42;
}
a[0] = grow();
a[1] += grow();
console.log(a[0], a[1], a.length);
