console.log(hoisted());
function hoisted() {
  return "early";
}
function add(a: number, b: number): number {
  return a + b;
}
console.log(add(1, 2), add(add(1, 2), 3), add(1, 2,));
function greet(name: string, loud: boolean): void {
  if (loud) {
    console.log("HELLO", name);
    return;
  }
  console.log("hello", name);
}
greet("you", true);
greet("me", false);
function change(value: number): number {
  value = value * 2;
  return value;
}
let original = 4;
console.log(change(original), original);
function nothing() {}
nothing();
function forward() {
  return nothing();
}
forward();
function many(a: number8, b: unumber16, c: float32, d: boolean, e: string, f: number64): number {
  console.log(a, b, c, d, e, f);
  return 7;
}
console.log(many(-1, 2, 0.5, true, "five", 6));
