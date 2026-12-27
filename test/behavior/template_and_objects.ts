class Vector {
  constructor(public x: number, public y: number) {}
  plus(other: Vector): Vector { return new Vector(this.x + other.x, this.y + other.y); }
  dot({ x, y }: Vector): number { return this.x * x + this.y * y; }
}
using a = new Vector(1, 2);
using b = new Vector(3, 4);
using c = a.plus(b);
console.log(`(${c.x}, ${c.y})`, a.dot(b));
using vectors = [a, b, c];
console.log(vectors.map(v => v.x).join(), vectors.reduce((sum, v) => sum + v.dot(v), 0));
vectors.sort((l, r) => r.x - l.x);
console.log(vectors[0] === c, vectors.findIndex(v => v === a));
