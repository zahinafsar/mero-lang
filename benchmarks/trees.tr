class Tree {
  children: Tree[] = [];
  constructor(public value: number) {}
  dispose(): void {
    for (const child of this.children) {
      free(child);
    }
    free(this.children);
  }
}

function build(depth: number): Tree {
  const tree = new Tree(depth);
  if (depth > 0) {
    tree.children.push(build(depth - 1));
    tree.children.push(build(depth - 1));
  }
  return tree;
}

function sum(tree: Tree): number {
  let total = tree.value;
  for (const child of tree.children) {
    total += sum(child);
  }
  return total;
}

let total = 0;
for (let round = 0; round < 60; round++) {
  const tree = build(16);
  total += sum(tree);
  free(tree);
}
console.log(total);
