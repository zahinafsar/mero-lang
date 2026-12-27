interface Tree { value: number; children: Tree[] }
class Node {
  next: Node[] = [];
  constructor(public value: number) {}
}
function leaf(value: number): Tree {
  return { value, children: [] };
}
function sum(tree: Tree): number {
  let total = tree.value;
  for (const child of tree.children) {
    total += sum(child);
  }
  return total;
}
function release(tree: Tree): void {
  for (const child of tree.children) {
    release(child);
  }
  free(tree.children);
  free(tree);
}
const root: Tree = { value: 1, children: [leaf(2), { value: 3, children: [leaf(4), leaf(5)] }] };
console.log(sum(root));
release(root);
const head = new Node(1);
head.next.push(new Node(2));
head.next[0].next.push(new Node(3));
let current = head;
let count = 1;
while (current.next.length > 0) {
  current = current.next[0];
  count++;
}
console.log(current.value, count);
let walk = head;
while (true) {
  const last = walk.next.length === 0;
  let following = walk;
  if (!last) {
    following = walk.next[0];
  }
  free(walk.next);
  free(walk);
  if (last) {
    break;
  }
  walk = following;
}
