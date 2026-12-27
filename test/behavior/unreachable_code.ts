function f(): number {
  return 1;
  console.log("never");
}
console.log(f());
function g(flag: boolean): number {
  if (flag) {
    return 1;
  } else {
    return 2;
  }
  return 3;
}
console.log(g(true), g(false));
while (true) {
  break;
  console.log("never");
}
for (let i = 0; i < 2; i++) {
  continue;
  console.log("never");
}
