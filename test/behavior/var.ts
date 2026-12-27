var a = 1;
var a = 2;
console.log(a);
if (a > 1) { var inside = "visible"; }
else { var inside = "not"; }
console.log(inside);
for (var i = 0; i < 3; i++) { var last = i * 2; }
console.log(i);
function f(limit: number): number {
  for (var k = 0; k < limit; k++) {}
  for (var k = 10; k < 12; k++) {}
  return k;
}
console.log(f(3));
var x = 1, y = x + 1;
console.log(x, y);
function shared(): number {
  var n = 0;
  const add = (): void => { n += 2; };
  add();
  add();
  free(add);
  return n;
}
console.log(shared());
