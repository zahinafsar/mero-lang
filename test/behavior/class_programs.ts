interface Visitor { visit(n: Expr): number }
abstract class Expr { abstract accept(v: Visitor): number; kind(): string { return "expr" } }
class Num extends Expr { constructor(public value: number) { super() } accept(v: Visitor): number { return v.visit(this) } }
class Add extends Expr {
  constructor(public left: Expr, public right: Expr) { super() }
  accept(v: Visitor): number { return this.left.accept(v) + this.right.accept(v) }
  kind(): string { return "add" }
  dispose(): void { free(this.left); free(this.right); console.log("add gone") }
}
class Count implements Visitor { n = 0; visit(e: Expr): number { this.n++; return this.n } }
using tree = new Add(new Num(1), new Add(new Num(2), new Num(3)))
using v = new Count()
console.log(tree.accept(v), tree.kind(), v.n)
interface HasKind { kind(): string }
const ks: HasKind[] = [tree, tree.left, v.n > 2 ? tree : tree.right]
for (const k of ks) console.log(k.kind())
free(ks)
interface F { grid: FixedArray<number, 3>; f: (a: FixedArray<number, 3>) => FixedArray<number, 3> }
const rev = (a: FixedArray<number, 3>): FixedArray<number, 3> => { const r: FixedArray<number, 3> = [a[2], a[1], a[0]]; return r }
using o: F = { grid: [1, 2, 3], f: rev }
o.grid[1] = 9
const g = o.f(o.grid)
console.log(g[0], g[1], g[2], o.grid[0])
using grids = [o.grid, g].map(o.f)
console.log(grids[0][0], grids[1][0])
grids.sort((a, b) => a[0] - b[0])
console.log(grids[0][0], grids[1][0])
class M { cells: FixedArray<number8, 4> = [1, 2, 3, 4]; get c(): FixedArray<number8, 4> { return this.cells } }
using m = new M()
m.cells[2] = 7
console.log(m.c[2], m.cells.length)
