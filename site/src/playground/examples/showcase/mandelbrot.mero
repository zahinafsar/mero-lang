const width: number32 = 72;
const height: number32 = 28;

for (let row: number32 = 0; row < height; row++) {
  using line = new Array<string>(width);
  for (let column: number32 = 0; column < width; column++) {
    const x0 = (Number(column) / 72) * 3.2 - 2.3;
    const y0 = (Number(row) / 28) * 2.4 - 1.2;
    let x = 0;
    let y = 0;
    let steps: number32 = 0;
    while (x * x + y * y < 4 && steps < 1000) {
      const next = x * x - y * y + x0;
      y = 2 * x * y + y0;
      x = next;
      steps++;
    }
    if (steps === 1000) {
      line[column] = "#";
    } else if (steps > 12) {
      line[column] = "+";
    } else if (steps > 5) {
      line[column] = ".";
    } else {
      line[column] = " ";
    }
  }
  using text = line.join("");
  console.log(text);
}
