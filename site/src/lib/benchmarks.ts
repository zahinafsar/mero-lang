import macos from "../data/benchmarks/macos.json";

type Language = "trust" | "rust" | "node";
type Metric = "run" | "build" | "size";
type Program = Partial<Record<Language, Partial<Record<Metric, number>>>>;

const results: Record<string, Program> = macos.programs;
const compared = Object.values(results).filter((program) => program.rust !== undefined);

const languages: { key: Language; label: string }[] = [
  { key: "trust", label: "trust" },
  { key: "rust", label: "Rust" },
  { key: "node", label: "Node" },
];

const units: Record<Metric, (value: number) => string> = {
  run: (value) => `${(value / 1000).toFixed(2)} s`,
  build: (value) => `${Math.round(value)} ms`,
  size: (value) => `${Math.round(value / 1000)} KB`,
};

const median = (values: number[]) => {
  const sorted = [...values].sort((a, b) => a - b);
  const middle = Math.floor(sorted.length / 2);
  if (sorted.length % 2 === 0) {
    return (sorted[middle - 1] + sorted[middle]) / 2;
  }
  return sorted[middle];
};

const typical = (language: Language, metric: Metric) => {
  return median(compared.flatMap((program) => program[language]?.[metric] ?? []));
};

const rowsOf = (metric: Metric, values: Program) => {
  const found = languages.flatMap(({ key, label }) => {
    const value = values[key]?.[metric];
    if (value === undefined) {
      return [];
    }
    return [{ label, value }];
  });
  const largest = Math.max(...found.map((row) => row.value));
  return found.map((row) => {
    return { label: row.label, width: (row.value / largest) * 100, text: units[metric](row.value) };
  });
};

const summary = (metric: Metric, name: string, claim: string) => {
  const trust = typical("trust", metric);
  const rust = typical("rust", metric);
  return {
    name,
    claim,
    factor: `${(rust / trust).toFixed(1)}x`,
    rows: rowsOf(metric, { trust: { [metric]: trust }, rust: { [metric]: rust } }),
  };
};

export const programCount = compared.length;

export const summaries = [
  summary("build", "Compile time", "faster to compile than Rust"),
  summary("size", "Program size", "smaller than Rust"),
];

export const speeds = [
  { name: "fib", about: "recursive calls" },
  { name: "primes", about: "integer division" },
  { name: "collatz", about: "64-bit integers" },
  { name: "mandelbrot", about: "floating point" },
].map(({ name, about }) => {
  return { name, about, rows: rowsOf("run", results[name]) };
});
