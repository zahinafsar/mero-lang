function describe(value: boolean): string {
  if (value) {
    return "truthy";
  }
  return "falsy";
}
let nan = NaN;
let negativeZero = -0;
console.log(describe(!!0), describe(!!negativeZero), describe(!!nan));
console.log(describe(!!1), describe(!!-1), describe(!!0.1), describe(!!Infinity));
console.log(describe(!!""), describe(!!"0"), describe(!!" "));
let whole: number32 = 0;
let single: float32 = 0;
console.log(!whole, !single, !(whole + 1), !(single + 1));
