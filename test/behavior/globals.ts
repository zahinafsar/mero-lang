let counter = 0;
const step: number32 = 2;
function increment(): void {
  counter += step;
}
increment();
increment();
console.log(counter);
function read() {
  return counter;
}
counter = 50;
console.log(read());
let derived = read() + 1;
console.log(derived);
let label = "before";
function rename(): void {
  label = "after";
}
rename();
console.log(label);
