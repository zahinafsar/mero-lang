let pairs = 0;
let outerRuns = 0;
for (let i = 0; i < 4; i++) {
  outerRuns++;
  for (let j = 0; j < 4; j++) {
    if (j === i) {
      break;
    }
    pairs++;
  }
}
console.log(outerRuns, pairs);
let visited = 0;
let i = 0;
while (i < 3) {
  i++;
  let j = 0;
  do {
    j++;
    if (j === 2) {
      continue;
    }
    visited += j;
  } while (j < 3);
}
console.log(visited);
function search(): number {
  for (let a = 1; a < 10; a++) {
    for (let b = 1; b < 10; b++) {
      if (a * b === 42) {
        return a * 10 + b;
      }
    }
  }
  return 0;
}
console.log(search());
