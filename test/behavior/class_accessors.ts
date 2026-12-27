class Temperature {
  private celsius = 0;
  private reads = 0;
  get fahrenheit(): number {
    this.reads++;
    return this.celsius * 9 / 5 + 32;
  }
  set fahrenheit(value: number) {
    this.celsius = (value - 32) * 5 / 9;
  }
  get count(): number { return this.reads; }
  set raw(value: number) { this.celsius = value; }
}
using t = new Temperature();
console.log(t.fahrenheit);
t.fahrenheit = 212;
console.log(t.fahrenheit);
t.fahrenheit += 18;
console.log(t.fahrenheit);
t.fahrenheit++;
t.raw = 10;
console.log(t.fahrenheit, t.count);
class Base {
  get kind(): string { return "base"; }
  show(): string { return this.kind; }
}
class Child extends Base {
  get kind(): string { return "child"; }
}
using base = new Base();
using child = new Child();
console.log(base.show(), child.show(), child.kind);
