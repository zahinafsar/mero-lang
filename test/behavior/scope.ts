let x = 1;
{
  let x = 2;
  console.log(x);
  {
    let x = "three";
    console.log(x);
  }
  console.log(x);
}
console.log(x);
{
  x = 10;
}
console.log(x);
function shadow(x: number): number {
  if (x > 0) {
    let x = 99;
    return x;
  }
  return x;
}
console.log(shadow(1), shadow(-1), x);
if (true) {
  const inner = 5;
  console.log(inner);
}
