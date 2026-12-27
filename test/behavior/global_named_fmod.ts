let fmod = 1;
function remainder(a: number, b: number): number {
  fmod += 1;
  return a % b;
}
console.log(remainder(5.5, 2), fmod);
