interface A { a: number }
interface AB { a: number; b: number }
interface M { run(a: AB): A }
class Impl { a = 1; b = 2; c = 3; run(v: AB): A { v.b++; return v } }
using impl = new Impl()
const ab: AB = impl
const m: M = impl
console.log(m.run(ab).a, impl.b)
using many: AB[] = [impl, { a: 5, b: 6 }]
const only: A[] = many.map((v): A => v)
console.log(only[1].a, only[0].a)
free(only[1])
free(only)
function choose(ab: AB, isIt: boolean): A { if (isIt) { return ab } return { a: 9 } }
const nine = choose(ab, false)
console.log(choose(ab, true).a, nine.a, nine === ab)
free(nine)
using copy = { ...ab }
using wide = { ...many[0], c: 1 }
console.log(copy.b, wide.b, wide.c)
const { b } = many[0]
console.log(b)
type Op = (a: number) => (b: number) => number
const curry: Op = a => b => a + b
using add5 = curry(5)
console.log(add5(6))
let t = 0
for (const f of [(n: number) => n + 1, (n: number) => n * 2]) t += f(10)
console.log(t)
switch (ab.b) { case 3: { let z = 1; console.log("three", z); break } default: console.log("no") }
