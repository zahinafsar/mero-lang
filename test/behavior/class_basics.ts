class Counter {
  count = 0;
  step: number;
  label = "counter";
  constructor(step: number) {
    this.step = step;
  }
  increase(): number {
    this.count += this.step;
    return this.count;
  }
  chain(): Counter {
    this.increase();
    return this;
  }
  compare(other: Counter): boolean {
    return this.count > other.count;
  }
}
using a = new Counter(2);
using b = new Counter(5);
a.increase();
b.chain().chain().chain();
console.log(a.count, b.count, a.compare(b), b.compare(a), a === a.chain());
a.step = 10;
console.log(a.increase(), a.label);
class Empty {}
using empty = new Empty();
using another = new Empty();
console.log(empty === another, empty === empty);
class Defaults {
  text = "x";
  flag = true;
  negative = -4;
  items: number[] = [1, 2];
}
using d = new Defaults;
console.log(d.text, d.flag, d.negative, d.items.length);
free(d.items);
