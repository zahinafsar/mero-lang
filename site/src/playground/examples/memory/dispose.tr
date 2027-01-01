class Stack {
  private items: number[] = [];

  push(value: number): void {
    this.items.push(value);
  }

  get size(): number32 {
    return this.items.length;
  }

  dispose(): void {
    console.log("cleaning up");
    free(this.items);
  }
}

{
  using stack = new Stack();
  stack.push(1);
  stack.push(2);
  console.log("size", stack.size);
}
console.log("after the block");
