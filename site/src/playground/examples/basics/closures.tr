function counter(step: number): () => number {
  let count = 0;
  return () => {
    count += step;
    return count;
  };
}

using byOne = counter(1);
using byTen = counter(10);
byOne();
byTen();
console.log(byOne(), byTen());

let total = 0;
using prices = [5, 20, 12];
prices.forEach((price) => {
  total += price;
});
console.log("total", total);
