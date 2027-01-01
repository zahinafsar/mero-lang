class Heap<T extends number | number64> {
  private items: T[] = [];

  size(): number32 {
    return this.items.length;
  }

  push(item: T): void {
    const items = this.items;
    items.push(item);
    let index: number32 = items.length - 1;
    while (index > 0) {
      const parent = (index - 1) / 2;
      if (items[parent] <= items[index]) {
        return;
      }
      const moved = items[parent];
      items[parent] = items[index];
      items[index] = moved;
      index = parent;
    }
  }

  pop(): T {
    const items = this.items;
    const top = items[0];
    const last = items.pop();
    const count = items.length;
    if (count === 0) {
      return top;
    }
    items[0] = last;
    let index: number32 = 0;
    while (true) {
      let child = index * 2 + 1;
      if (child >= count) {
        return top;
      }
      if (child + 1 < count && items[child + 1] < items[child]) {
        child++;
      }
      if (items[index] <= items[child]) {
        return top;
      }
      const moved = items[child];
      items[child] = items[index];
      items[index] = moved;
      index = child;
    }
  }

  dispose(): void {
    free(this.items);
  }
}

using whole = new Heap<number64>();
using floats = new Heap<number>();
let seed: number64 = 42;
for (let index: number32 = 0; index < 1000000; index++) {
  seed = (seed * 1103515245 + 12345) % 2147483648;
  whole.push(seed);
  floats.push(Number(seed) / 2);
}
let checksum: number64 = 0;
let total = 0;
let position: number64 = 0;
while (whole.size() > 0) {
  position++;
  checksum = (checksum * 31 + whole.pop()) % 1000000007;
  total += floats.pop() * Number(position % 3);
}
console.log(checksum, total);
