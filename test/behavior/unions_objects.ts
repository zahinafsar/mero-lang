interface Circle {
  kind: "circle";
  radius: number;
}

interface Square {
  kind: "square";
  side: number;
}

type Shape = Circle | Square;

function area(shape: Shape): number {
  if (shape.kind === "circle") {
    return shape.radius * shape.radius * 3;
  }
  return shape.side * shape.side;
}

function label(shape: Shape): string {
  switch (shape.kind) {
    case "circle":
      return "circle of " + shape.radius;
    case "square":
      return "square of " + shape.side;
  }
}

class Node {
  value: number;
  next: Node | null = null;

  constructor(value: number) {
    this.value = value;
  }
}

function build(count: number): Node | null {
  let head: Node | null = null;
  for (let index = count; index > 0; index--) {
    const node = new Node(index);
    node.next = head;
    head = node;
  }
  return head;
}

function total(head: Node | null): number {
  let sum = 0;
  let current = head;
  while (current !== null) {
    sum += current.value;
    current = current.next;
  }
  return sum;
}

function release(head: Node | null): void {
  let current = head;
  while (current) {
    const next = current.next;
    free(current);
    current = next;
  }
}

using arena = createArena();
const previous = setAllocator(arena);
const shapes: Shape[] = [
  { kind: "circle", radius: 2 },
  { kind: "square", side: 5 },
];
for (const shape of shapes) {
  const text = label(shape);
  console.log(shape.kind, area(shape), text);
}
setAllocator(previous);

const list = build(100);
console.log(total(list), total(null));
if (list !== null && list.next !== null) {
  console.log(list.value, list.next.value);
  list.next.value = 50;
  console.log(list.next.value);
}
release(list);
