function outer(limit: number): number {
  let calls = 0;
  function isEven(n: number): boolean {
    calls++;
    if (n === 0) { return true; }
    return isOdd(n - 1);
  }
  function isOdd(n: number): boolean {
    calls++;
    if (n === 0) { return false; }
    return isEven(n - 1);
  }
  let even = 0;
  for (let i = 0; i < limit; i++) {
    if (isEven(i)) { even++; }
  }
  console.log(even, calls);
  return early();
  function early(): number { return limit * 2; }
}
console.log(outer(5));
{
  function inBlock(n: number): number {
    if (n > 3) { return n; }
    return inBlock(n + 1);
  }
  console.log(inBlock(0));
}
function deep(a: number): number {
  function middle(b: number): number {
    function inner(c: number): number {
      a++;
      return a * 100 + b * 10 + c;
    }
    return inner(3) + inner(4);
  }
  return middle(2) + a;
}
console.log(deep(1));
