export const benchmarks = [
  { name: "fib", about: "recursive calls", trust: 2636, rust: 2751, node: 7538 },
  { name: "primes", about: "integer division", trust: 901, rust: 846, node: 1409 },
  { name: "collatz", about: "64-bit integers", trust: 1194, rust: 1194, node: 18763 },
  { name: "mandelbrot", about: "floating point", trust: 1282, rust: 1277, node: 1315 },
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
