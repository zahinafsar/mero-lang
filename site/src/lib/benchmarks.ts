import linux from "../data/benchmarks/linux.json";
import macos from "../data/benchmarks/macos.json";
import windows from "../data/benchmarks/windows.json";

type Language = "trust" | "rust" | "node";
type Metric = "run" | "build" | "size";
type Result = Partial<Record<Metric, number>>;
type Program = Partial<Record<Language, Result>>;

interface Report {
  machine: string;
  date: string;
  runs: number;
  programs: Record<string, Program>;
}

const languages: { key: Language; label: string }[] = [
  { key: "trust", label: "trust" },
  { key: "rust", label: "Rust" },
  { key: "node", label: "Node" },
];

const speedPrograms = [
  { name: "fib", about: "recursive calls" },
  { name: "primes", about: "integer division" },
  { name: "collatz", about: "64-bit integers" },
  { name: "mandelbrot", about: "floating point" },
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

const rowsOf = (metric: Metric, valueOf: (language: Language) => number | undefined) => {
  const found = languages.flatMap(({ key, label }) => {
    const value = valueOf(key);
    if (value === undefined) {
      return [];
    }
    return [{ label, value }];
  });
  const largest = Math.max(0, ...found.map((row) => row.value));
  return found.map((row) => {
    return { label: row.label, width: (row.value / largest) * 100, text: units[metric](row.value) };
  });
};

const typical = (report: Report, metric: Metric) => {
  const programs = Object.values(report.programs);
  const used = programs.filter((program) => program.rust !== undefined);
  return rowsOf(metric, (language) => {
    const values = used.flatMap((program) => {
      const value = program[language]?.[metric];
      if (value === undefined) {
        return [];
      }
      return [value];
    });
    if (values.length === 0) {
      return undefined;
    }
    return median(values);
  });
};

const platform = (tab: string, report: Report) => {
  const count = Object.values(report.programs).filter((program) => program.rust !== undefined).length;
  const about = `median of ${count} programs`;
  const trustSizes = Object.values(report.programs).flatMap((program) => {
    const size = program.trust?.size;
    if (size === undefined) {
      return [];
    }
    return [size];
  });
  const speed = speedPrograms
    .filter(({ name }) => report.programs[name]?.trust?.run !== undefined)
    .map(({ name, about }) => {
      return { name, about, rows: rowsOf("run", (language) => report.programs[name][language]?.run) };
    });
  return {
    tab,
    machine: report.machine,
    size: units.size(median(trustSizes)),
    speed,
    totals: [
      { name: "Compile time", about, rows: typical(report, "build") },
      { name: "Program size", about, rows: typical(report, "size") },
    ].filter((total) => total.rows.length > 0),
  };
};

export const platforms = [platform("macOS", macos), platform("Linux", linux), platform("Windows", windows)];
