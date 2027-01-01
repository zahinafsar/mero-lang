const width: number32 = 32;
const height: number32 = 12;

function countNeighbors(cells: boolean[], x: number32, y: number32): number32 {
  let count: number32 = 0;
  for (let dy: number32 = -1; dy <= 1; dy++) {
    for (let dx: number32 = -1; dx <= 1; dx++) {
      const column = (x + dx + width) % width;
      const row = (y + dy + height) % height;
      if ((dx !== 0 || dy !== 0) && cells[row * width + column]) {
        count++;
      }
    }
  }
  return count;
}

function print(cells: boolean[]): void {
  for (let y: number32 = 0; y < height; y++) {
    using line: string[] = [];
    for (let x: number32 = 0; x < width; x++) {
      if (cells[y * width + x]) {
        line.push("#");
      } else {
        line.push(".");
      }
    }
    using text = line.join("");
    console.log(text);
  }
}

let cells: boolean[] = [];
for (let index: number32 = 0; index < width * height; index++) {
  cells.push(false);
}
using glider: number32[] = [1, width + 2, 2 * width, 2 * width + 1, 2 * width + 2];
for (const index of glider) {
  cells[index] = true;
}

for (let step: number32 = 0; step < 24; step++) {
  const next: boolean[] = [];
  for (let y: number32 = 0; y < height; y++) {
    for (let x: number32 = 0; x < width; x++) {
      const neighbors = countNeighbors(cells, x, y);
      next.push(neighbors === 3 || (neighbors === 2 && cells[y * width + x]));
    }
  }
  free(cells);
  cells = next;
}

print(cells);
free(cells);
