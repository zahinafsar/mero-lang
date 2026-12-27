abstract class Shape {
  constructor(protected name: string) {}
  abstract area(): number;
  title(): string { return this.name; }
  bigger(other: Shape): boolean { return this.area() > other.area(); }
}
class Rectangle extends Shape {
  constructor(protected width: number, protected height: number) {
    super("rectangle");
  }
  area(): number { return this.width * this.height; }
}
class Square extends Rectangle {
  sides = 4;
  constructor(size: number) {
    super(size, size);
    this.name = "square";
  }
  area(): number { return super.area() + 0; }
}
class Circle extends Shape {
  constructor(private radius: number) { super("circle"); }
  area(): number { return 3 * this.radius ** 2; }
  title(): string { return super.title(); }
}

using rectangle = new Rectangle(2, 3);
using square = new Square(4);
using circle = new Circle(1);
const shapes: Shape[] = [rectangle, square, circle];
for (const shape of shapes) {
  console.log(shape.title(), shape.area());
}
console.log(square.bigger(rectangle), circle.bigger(rectangle), square.sides);
free(shapes);
const base: Shape = square;
console.log(base === square, base.area());
