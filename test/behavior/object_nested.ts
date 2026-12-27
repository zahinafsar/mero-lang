interface Point { x: number; y: number }
interface Line { from: Point; to: Point; tags: string[] }
const line: Line = { from: { x: 0, y: 0 }, to: { x: 3, y: 4 }, tags: ["a", "b"] };
function lengthOf(line: Line): number {
  const dx = line.to.x - line.from.x;
  const dy = line.to.y - line.from.y;
  return (dx * dx + dy * dy) ** 0.5;
}
console.log(lengthOf(line));
line.to.x = 6;
line.to.y *= 2;
console.log(lengthOf(line), line.tags.join(), line.tags.length);
line.tags[0] = "z";
line.tags.push("c");
console.log(line.tags.join());
const old = line.from;
line.from = line.to;
console.log(line.from === line.to, lengthOf(line));
free(old);
free(line.to);
free(line.tags);
free(line);
using points: Point[] = [{ x: 1, y: 2 }, { x: 3, y: 4 }];
points[1].x += 10;
let sum = 0;
for (const point of points) {
  sum += point.x * point.y;
}
console.log(sum, points[1].x);
points.forEach(point => free(point));
