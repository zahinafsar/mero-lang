abstract class Shape {
  abstract area(): number;
}

class Circle extends Shape {
  constructor(private radius: number) {
    super();
  }
  area(): number {
    return 3.14159 * this.radius * this.radius;
  }
}

class Rectangle extends Shape {
  constructor(private width: number, private height: number) {
    super();
  }
  area(): number {
    return this.width * this.height;
  }
}

const shapes: Shape[] = [];
for (let i = 0; i < 100000; i++) {
  if (i * 7 % 3 === 0) {
    shapes.push(new Circle(i % 10));
  } else {
    shapes.push(new Rectangle(i % 7, i % 11));
  }
}
let total = 0;
for (let round = 0; round < 3000; round++) {
  for (const shape of shapes) {
    total += shape.area();
  }
}
console.log(total);
for (const shape of shapes) {
  free(shape);
}
free(shapes);
