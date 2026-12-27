class Self { x = 1; end(): void { free(this) } }
const s = new Self()
s.end()
function grid(): number {
  let cells: FixedArray<number, 3> = [1, 2, 3]
  const text = "cap"
  const add = (i: number, by: number = cells[0]): number => { cells[i] += by; return cells[i] }
  console.log(add(1), add(1, 10), text, cells[1])
  const read = (): string => text
  console.log(read())
  free(add); free(read)
  return cells[0] + cells[1]
}
console.log(grid())
function twice(f: () => number): number { return f() + f() }
class Base { constructor(readonly value: number) {} }
class Child extends Base { constructor(n: number) { super(twice(() => { n++; return n })); console.log(this.value, n) } }
using child = new Child(1)
let i = 0
loop: do { i++; if (i === 2) continue loop; if (i > 4) break loop } while (i < 10)
console.log(i)
function order(): number {
  let n = 0
  { defer n = n + 1; const inc = () => { n += 10 }; inc(); free(inc) }
  return n
}
console.log(order())
