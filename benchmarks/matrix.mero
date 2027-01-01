const size: number32 = 700;

function create(seed: number): number[] {
  const values = new Array<number>(size * size);
  for (let i: number32 = 0; i < values.length; i++) {
    values[i] = (i % 97) * seed;
  }
  return values;
}

function multiply(a: number[], b: number[], result: number[]) {
  for (let row: number32 = 0; row < size; row++) {
    for (let k: number32 = 0; k < size; k++) {
      const factor = a[row * size + k];
      for (let column: number32 = 0; column < size; column++) {
        result[row * size + column] += factor * b[k * size + column];
      }
    }
  }
}

using a = create(1.5);
using b = create(0.5);
using result = new Array<number>(size * size);
for (let round = 0; round < 10; round++) {
  multiply(a, b, result);
}
console.log(result[0], result[size * size - 1]);
