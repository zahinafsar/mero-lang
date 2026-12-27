function log(text: string): string {
  console.log(text);
  return text;
}
class A {
  first: string = log("A field");
  constructor(value: string) {
    console.log("A body", value);
  }
}
class B extends A {
  second: string = log("B field");
  third: string;
  constructor() {
    super(log("argument"));
    console.log("B body", this.first, this.second);
    this.third = "3";
  }
}
class C extends B {
  fourth: string = log("C field");
}
using c = new C();
console.log(c.first, c.second, c.third, c.fourth);
