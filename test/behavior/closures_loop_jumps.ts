const out: (() => number)[] = []
outer: for (let i = 0; i < 4; i++) {
  for (let j = 0; j < 4; j++) {
    if (j === 2) continue outer
    if (i === 3) break outer
    out.push(() => { i += 1; j += 1; return i * 10 + j })
  }
}
console.log(out.map(f => f()).length, out.map(f => f()).reduce((a, b) => a + b, 0))
for (const f of out) free(f)
free(out)
function early(n: number): () => number {
  for (let i = 0; ; i++) { if (i === n) { return () => { i++; return i } } }
}
using e = early(5)
console.log(e(), e())
var fns: (() => number)[] = []
for (var q = 0; q < 2; q++) fns.push(() => q)
for (const f of fns) { console.log(f()); free(f) }
free(fns)
