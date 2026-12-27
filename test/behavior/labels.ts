outer: for (let i = 0; i < 4; i++) {
  for (let j = 0; j < 4; j++) {
    if (j === 2) { continue outer; }
    if (i === 2) { break outer; }
    console.log(i, j);
  }
}
let n = 0;
again: while (true) {
  do {
    n++;
    if (n > 5) { break again; }
    if (n % 2 === 0) { continue again; }
  } while (true);
}
console.log(n);
block: {
  if (n > 3) { break block; }
  console.log("skipped");
}
using list = [1, 2, 3];
rows: for (const a of list) {
  for (const b of list) {
    if (a * b === 4) { break rows; }
    if (b > a) { continue rows; }
    console.log(a, b);
  }
}
loop: for (;;) {
  switch (n) {
    case 6: n++; continue loop;
    case 7: break loop;
  }
}
console.log(n);
a: b: for (let i = 0; i < 2; i++) { console.log(i); continue a; }
