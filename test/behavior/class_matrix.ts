class P { private static next = 1; readonly id: number; constructor() { this.id = P.next++ } static reset(): void { P.next = 1 } }
using a = new P(); using b = new P()
P.reset()
using c = new P()
console.log(a.id, b.id, c.id)
class Matrix { data: number[]; constructor(readonly rows: number, readonly cols: number) { this.data = new Array<number>(rows * cols) }
  at(r: number, c: number): number { return this.data[r * this.cols + c] }
  set(r: number, c: number, v: number): Matrix { this.data[r * this.cols + c] = v; return this }
  times(o: Matrix): Matrix { const m = new Matrix(this.rows, o.cols)
    for (let i = 0; i < this.rows; i++) for (let j = 0; j < o.cols; j++) { let s = 0; for (let k = 0; k < this.cols; k++) s += this.at(i, k) * o.at(k, j); m.set(i, j, s) }
    return m }
  dispose(): void { free(this.data) } }
using m = new Matrix(2, 2).set(0, 0, 1).set(0, 1, 2).set(1, 0, 3).set(1, 1, 4)
using n = m.times(m)
console.log(n.data.join())
const memo: number[] = [0, 1]
const fib = (k: number): number => { if (k < memo.length) return memo[k]; const v = fib(k - 1) + fib(k - 2); memo.push(v); return v }
console.log(fib(50))
free(memo)
function compose(...fs: ((n: number) => number)[]): (n: number) => number { const own = [...fs]; return n => { let v = n; for (const f of own) v = f(v); free(own); return v } }
using all = compose(n => n + 1, n => n * 2)
console.log(all(3))
