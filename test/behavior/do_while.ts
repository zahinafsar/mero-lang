let runs = 0;
do {
  runs++;
} while (false);
console.log(runs);
let i = 0;
do i += 2; while (i < 5)
console.log(i);
let seen = 0;
let j = 0;
do {
  j++;
  if (j === 2) {
    continue;
  }
  if (j === 5) {
    break;
  }
  seen += j;
} while (j < 10);
console.log(j, seen);
