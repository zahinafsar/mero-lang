function run(): void {
  let text = "a"
  let count: number32 = 0
  const list = [3, 1, 2]
  const show = (): void => { console.log(text, count, list.length) }
  const inc = (by: number32 = 5): void => { count += by }
  inc(); inc(2)
  text = "b"
  show()
  list.sort((x, y) => { count++; return x - y })
  console.log(list.join(), count > 7)
  const nested = (): (() => void) => { let own = count; return () => { own++; count = 0; console.log(own > 0, count) } }
  const inner = nested()
  inner()
  show()
  free(inner); free(nested); free(show); free(inc); free(list)
  let a = 1
  { let a = 2; const f = (): number => a; console.log(f()); a = 3; console.log(f()); free(f) }
  function rec(n: number): number { a += n; if (n > 0) { return rec(n - 1) } return a }
  console.log(rec(4))
  const pass: (n: number) => number = rec
  console.log(pass(1), [1, 2].map(rec).length)
  free(pass)
  let i = 0
  const fs: (() => number)[] = []
  while (i < 3) { let k = i; if (i === 1) { i++; continue } fs.push(() => k++); i++ }
  for (const f of fs) { f(); console.log(f()); free(f) }
  free(fs)
  try1: { let z = 1; const f = () => z++; if (z > 0) { free(f); break try1 } }
}
run()
