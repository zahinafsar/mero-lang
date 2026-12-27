function find(limit: number): () => number {
  for (let i = 0; i < 10; i++) {
    for (const v of [1, 2, 3].map(n => n * i)) {
      if (v > limit) { return () => { i++; return v * 100 + i } }
    }
  }
  return () => 0
}
using f = find(7)
console.log(f(), f())
class Handler {
  private count = 0
  bump: () => number = () => { this.count++; return this.count }
  static shared: (n: number) => number = n => n * 2
  dispose(): void { free(this.bump) }
}
using h = new Handler()
h.bump()
console.log(h.bump(), Handler.shared(4))
class Shape { constructor() { console.log(this.name()) } name(): string { return "shape" } }
class Round extends Shape { name(): string { return "round" } }
using r = new Round()
console.log(r.name())
