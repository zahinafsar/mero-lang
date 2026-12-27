function counter(start: number): () => number {
  let count = start;
  return () => {
    count++;
    return count;
  };
}
using a = counter(0);
using b = counter(10);
a();
a();
b();
console.log(a(), b());
interface Pair { get: () => number; set: (value: number) => void }
function cell(value: number): Pair {
  return { get: () => value, set: next => { value = next; } };
}
using pair = cell(5);
pair.set(8);
console.log(pair.get());
pair.set(pair.get() * 2);
console.log(pair.get());
free(pair.get);
free(pair.set);
function adder(a: number): (b: number) => (c: number) => number {
  return b => c => a * 100 + b * 10 + c;
}
using one = adder(1);
using two = one(2);
console.log(two(3));
