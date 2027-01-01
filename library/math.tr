declare function floor(value: number): number;
declare function ceil(value: number): number;
declare function trunc(value: number): number;
declare function abs(value: number): number;
declare function sqrt(value: number): number;
declare function cbrt(value: number): number;
declare function sin(value: number): number;
declare function cos(value: number): number;
declare function tan(value: number): number;
declare function asin(value: number): number;
declare function acos(value: number): number;
declare function atan(value: number): number;
declare function sinh(value: number): number;
declare function cosh(value: number): number;
declare function tanh(value: number): number;
declare function asinh(value: number): number;
declare function acosh(value: number): number;
declare function atanh(value: number): number;
declare function exp(value: number): number;
declare function expm1(value: number): number;
declare function log(value: number): number;
declare function log2(value: number): number;
declare function log10(value: number): number;
declare function log1p(value: number): number;
declare function fround(value: number): number;
declare function clz32(value: number): number;
declare function atan2(y: number, x: number): number;
declare function imul(left: number, right: number): number;
declare function minimum(left: number, right: number): number;
declare function maximum(left: number, right: number): number;
declare function randomUnit(): number;

export {
  floor,
  ceil,
  trunc,
  abs,
  sqrt,
  cbrt,
  sin,
  cos,
  tan,
  asin,
  acos,
  atan,
  sinh,
  cosh,
  tanh,
  asinh,
  acosh,
  atanh,
  exp,
  expm1,
  log,
  log2,
  log10,
  log1p,
  fround,
  clz32,
  atan2,
  imul,
  randomUnit as random,
};

export const E = 2.718281828459045;
export const LN10 = 2.302585092994046;
export const LN2 = 0.6931471805599453;
export const LOG10E = 0.4342944819032518;
export const LOG2E = 1.4426950408889634;
export const PI = 3.141592653589793;
export const SQRT1_2 = 0.7071067811865476;
export const SQRT2 = 1.4142135623730951;

export function round(value: number): number {
  const whole = floor(value);
  if (value - whole >= 0.5) {
    return ceil(value);
  }
  return whole;
}

export function sign(value: number): number {
  if (value > 0) {
    return 1;
  }
  if (value < 0) {
    return -1;
  }
  return value;
}

export function pow(base: number, exponent: number): number {
  return base ** exponent;
}

export function min(...values: number[]): number {
  let result = Infinity;
  for (const value of values) {
    result = minimum(result, value);
  }
  return result;
}

export function max(...values: number[]): number {
  let result = -Infinity;
  for (const value of values) {
    result = maximum(result, value);
  }
  return result;
}

export function hypot(...values: number[]): number {
  let largest = 0;
  let hasNaN = false;
  for (const value of values) {
    const size = abs(value);
    if (size === Infinity) {
      return Infinity;
    }
    hasNaN = hasNaN || size !== size;
    largest = maximum(largest, size);
  }
  if (hasNaN) {
    return NaN;
  }
  if (largest === 0) {
    return 0;
  }
  let sum = 0;
  let compensation = 0;
  for (const value of values) {
    const part = value / largest;
    const summand = part * part - compensation;
    const next = sum + summand;
    compensation = next - sum - summand;
    sum = next;
  }
  return sqrt(sum) * largest;
}
