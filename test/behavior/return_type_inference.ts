function whole(flag: boolean, value: number32) {
  if (flag) {
    return 1;
  }
  return value;
}
let a: number32 = whole(true, 5) + whole(false, 5);
console.log(a);
function widened(flag: boolean, small: number8, large: number32) {
  if (flag) {
    return small;
  }
  return large;
}
let b: number32 = widened(true, 1, 2);
console.log(b, widened(false, 1, 70000));
function text() {
  return "text";
}
function truth() {
  return 1 < 2;
}
console.log(text(), truth());
function chained() {
  return whole(true, 1);
}
let c: number32 = chained();
console.log(c);
