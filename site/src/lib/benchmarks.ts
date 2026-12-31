export const benchmarks = [
  { name: "fib", about: "recursive calls", trust: 3998, rust: 4252, node: 10768 },
  { name: "primes", about: "integer division", trust: 1378, rust: 1307, node: 2106 },
  { name: "collatz", about: "64-bit integers", trust: 1847, rust: 1848, node: 28084 },
  { name: "mandelbrot", about: "floating point", trust: 1983, rust: 1973, node: 2032 },
].map((benchmark) => {
  const rows = [
    { label: "trust", time: benchmark.trust },
    { label: "Rust", time: benchmark.rust },
    { label: "Node", time: benchmark.node },
  ];
  const slowest = Math.max(...rows.map((row) => row.time));
  return {
    name: benchmark.name,
    about: benchmark.about,
    rows: rows.map((row) => {
      return { ...row, width: (row.time / slowest) * 100, seconds: (row.time / 1000).toFixed(2) };
    }),
  };
});
