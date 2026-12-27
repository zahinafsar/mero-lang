interface Shape { area(): number; readonly name: string }
interface Handler { run: (value: number) => number; label: string }
const three = 3;
class Circle implements Shape {
  readonly name = "circle";
  constructor(private radius: number) {}
  area(): number { return 3 * this.radius * this.radius; }
}
using first: Shape = { name: "square", area: () => three * three };
using second = new Circle(2);
function total(shapes: Shape[]): number {
  let sum = 0;
  for (const shape of shapes) {
    sum += shape.area();
  }
  return sum;
}
using shapes: Shape[] = [first, second];
console.log(total(shapes), shapes[0].name, shapes[1].name);
const double = (value: number): number => value * 2;
using handler: Handler = { run: double, label: "double" };
console.log(handler.run(21), handler.label);
handler.run = value => value + 1;
console.log(handler.run(21));
