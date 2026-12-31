const arena = createArena();
const outer = setAllocator(arena);
function show(...results: number[]): void {
  console.log(results.map((result) => Math.round(result * 1e12) / 1e12).join(" "));
}
const values = [-2.5, -1.5, -0.5, 0, 0.5, 1.5, 2.5, 1e21, NaN, Infinity];
for (const value of values) {
  console.log(Math.floor(value), Math.ceil(value), Math.round(value), Math.trunc(value), Math.sign(value), Math.abs(value));
}
console.log(Math.min(3, 1, 2), Math.max(3, 1, 2), Math.min(1, NaN), Math.max());
console.log(Math.sqrt(2), Math.cbrt(27), Math.hypot(3, 4), Math.pow(2, 0.5));
show(Math.exp(1), Math.log(10), Math.log2(8), Math.log10(1000), Math.log1p(1), Math.expm1(1));
show(Math.sin(1), Math.cos(1), Math.tan(1), Math.asin(1), Math.acos(0.5), Math.atan(1), Math.atan2(1, -1));
show(Math.sinh(1), Math.cosh(1), Math.tanh(1), Math.asinh(1), Math.acosh(2), Math.atanh(0.5));
console.log(Math.PI, Math.E, Math.LN2, Math.LN10, Math.SQRT2, Math.SQRT1_2, Math.LOG2E, Math.LOG10E);
console.log(Math.imul(0x7fffffff, 3), Math.clz32(1), Math.fround(5.5));
const random = Math.random();
console.log(random >= 0 && random < 1);
setAllocator(outer);
free(arena);
