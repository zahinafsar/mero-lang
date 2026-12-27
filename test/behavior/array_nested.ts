const grid: number[][] = [[1, 2], [3], []];
grid[2].push(4, 5);
grid.push([6]);
let total = 0;
for (const row of grid) {
  for (const cell of row) {
    total += cell;
  }
  console.log(row.length, row.join());
}
console.log(total, grid[0][1], grid[3][0]);
grid[0][1] *= 10;
console.log(grid[0][1]);
for (const row of grid) {
  free(row);
}
free(grid);
const deep: Array<Array<Array<string>>> = [[["a", "b"]]];
console.log(deep[0][0][1]);
free(deep[0][0]);
free(deep[0]);
free(deep);
