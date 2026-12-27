const functions: (() => number)[] = [];
for (let i = 0; i < 3; i++) {
  functions.push(() => i * 10);
}
for (let i = 0; i < 3; i++) {
  functions.push(() => { i += 100; return i; });
}
for (const value of [7, 8]) {
  functions.push(() => value);
}
let shared = 0;
for (let i = 0; i < 2; i++) {
  functions.push(() => { shared += 1; return shared; });
}
let n = 0;
while (n < 2) {
  const square = n * n;
  let own = n;
  functions.push(() => { own++; return own + square; });
  n++;
}
for (const f of functions) {
  console.log(f(), f());
}
console.log(shared);
for (const f of functions) {
  free(f);
}
free(functions);
