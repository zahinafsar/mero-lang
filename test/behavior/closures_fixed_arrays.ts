function run(): void {
  let cells: FixedArray<number, 3> = [3, 1, 2]
  let grid: FixedArray<FixedArray<number, 2>, 2> = [[1, 2], [3, 4]]
  using sum = (): number => cells[0] * 100 + cells[1] * 10 + cells[2] + grid[1][0]
  console.log(sum())
  cells[0] = 5
  grid[1][0] = 50
  console.log(sum())
  cells.view().sort((a, b) => a - b)
  console.log(sum())
}
run()
interface G { cells: FixedArray<number, 3> }
using g: G = { cells: [3, 2, 1] }
g.cells.view().sort((a, b) => a - b)
console.log(g.cells[0], g.cells[2])
