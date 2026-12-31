const answer = await new Promise<number>((resolve) => {
  setTimeout(() => resolve(42), 100);
});
console.log("answer", answer);

let count = 0;
let timer = 0;
timer = setInterval(() => {
  count++;
  console.log("tick", count);
  if (count === 3) {
    clearInterval(timer);
  }
}, 100);
