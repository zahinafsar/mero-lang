function sum(values: Slice<number>): number {
  let total = 0;
  for (const value of values) {
    total += value;
  }
  return total;
}

const corner: FixedArray<number, 3> = [1, 2, 3];
console.log(corner[0] + corner[1] + corner[2]);

const squares = new FixedArray<number32, 8>();
for (let index: number32 = 0; index < squares.length; index++) {
  squares[index] = index * index;
}
console.log(squares[7]);

using list = [1, 2, 3, 4];
console.log(sum(list), sum(list.view(1, 3)));
