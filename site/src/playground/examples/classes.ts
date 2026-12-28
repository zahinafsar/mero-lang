abstract class Shape {
  constructor(readonly name: string) {}

  abstract area(): number;
}

class Circle extends Shape {
  constructor(private radius: number) {
    super("circle");
  }

  area() {
    return 3.14159 * this.radius ** 2;
  }
}

class Square extends Shape {
  constructor(private side: number) {
    super("square");
  }

  area() {
    return this.side * this.side;
  }
}

function describe(shape: Shape) {
  console.log(shape.name, "has area", shape.area());
}

using circle = new Circle(2);
using square = new Square(3);
describe(circle);
describe(square);
