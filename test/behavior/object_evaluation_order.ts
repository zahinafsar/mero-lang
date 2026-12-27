function log(name: string, value: number): number {
  console.log(name);
  return value;
}
const o = { b: log("b", 1), a: log("a", 2), c: log("c", 3) };
console.log(o.a, o.b, o.c);
function pick(): { b: number, a: number, c: number } {
  console.log("pick");
  return o;
}
pick().a += log("right", 5);
pick().b++;
console.log(o.a, o.b);
free(o);
