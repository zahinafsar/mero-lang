function show(value: number): number {
  console.log("argument", value);
  return value;
}
function three(a: number, b: number, c: number): number {
  return a * 100 + b * 10 + c;
}
console.log(three(show(1), show(2), show(3)));
console.log(show(4) - show(5));
