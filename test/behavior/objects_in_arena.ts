class Node {
  constructor(public value: number, public next: Node[]) {}
  dispose(): void { console.log("dispose") }
}
let bump = 0
function build(): (() => number)[] {
  const list: (() => number)[] = []
  for (let i = 0; i < 3; i++) { let n = i; list.push(() => { n++; bump++; return n }) }
  return list
}
{
  using memory = createArena()
  const previous = setAllocator(memory)
  for (let round = 0; round < 3; round++) {
    const fs = build()
    const node = new Node(round, [])
    for (const f of fs) { f(); console.log(f(), node.value) }
    free(fs[1])
    resetArena(memory)
  }
  build()
  free(new Node(1, []))
  setAllocator(previous)
}
console.log(bump)
