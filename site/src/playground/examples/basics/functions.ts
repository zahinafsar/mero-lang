function power(base: number, exponent = 2): number {
  return base ** exponent;
}

function sum(...values: number[]): number {
  let total = 0;
  for (const value of values) {
    total += value;
  }
  return total;
}

function greet(name: string, title?: string): void {
  console.log(title ?? "Dear", name);
}

console.log(power(3), power(2, 10), sum(1, 2, 3));
greet("Ada");
greet("Ada", "Countess");

const double = (n: number): number => n * 2;

function twice(change: (n: number) => number, value: number): number {
  return change(change(value));
}

console.log(twice(double, 3), twice((n) => n + 1, 3));
