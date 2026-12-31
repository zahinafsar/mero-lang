using prices = [5, 20, 12];
prices.push(8);

using doubled = prices.map((price) => price * 2);
using large = prices.filter((price) => price > 10);
const total = prices.reduce((sum, price) => sum + price, 0);
console.log(doubled.join(), large.join(), total);

prices.sort((a, b) => a - b);
console.log(prices.join());
console.log(prices.some((price) => price > 15), prices.every((price) => price > 15));

using more = [...prices, 100];
console.log(more.length, more.pop());
