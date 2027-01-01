export class Stack<T> {
  private items: T[] = [];

  get isEmpty() {
    return this.items.length === 0;
  }

  push(item: T) {
    this.items.push(item);
  }

  pop(): T {
    return this.items.pop()!;
  }

  dispose() {
    free(this.items);
  }
}
