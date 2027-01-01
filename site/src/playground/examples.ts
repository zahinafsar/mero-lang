export type Files = Record<string, string>;

const folder = "./examples/";
const sources = import.meta.glob<string>("./examples/**/*.tr", { query: "?raw", import: "default", eager: true });

export const examples: Files = Object.fromEntries(
  Object.entries(sources).map(([path, content]) => [path.slice(folder.length), content]),
);

export const firstFile = "hello.tr";
