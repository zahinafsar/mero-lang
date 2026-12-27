let seed = 5
function next(): number { seed = seed * 1103 % 65521; return seed }
let lost = 0
for (let size = 0; size < 300; size += 7) {
  using list: number[] = []
  for (let i = 0; i < size; i++) { list.push(i) }
  list.sort(() => next() % 3 - 1)
  using seen = list.map(() => 0)
  for (const v of list) { seen[v]++ }
  if (!seen.every(n => n === 1)) { lost++ }
  list.sort((a, b) => b - a)
  for (let i = 0; i < size; i++) { if (list[i] !== size - 1 - i) { lost++ } }
}
console.log(lost)
using odd = [3, NaN, 1, 2, NaN, 0, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, NaN, 5]
odd.sort((a, b) => a - b)
console.log(odd.filter(n => n === n).reduce((a, b) => a + b, 0), odd.length)
using shrink = [5, 4, 3, 2, 1]
using kept = shrink.map(n => { shrink.pop(); return n })
console.log(kept.join(), kept.length)
shrink.sort((a, b) => { if (shrink.length > 0) { shrink.pop() } return a - b })
console.log(shrink.length)
