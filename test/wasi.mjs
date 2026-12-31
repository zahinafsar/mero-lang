import { readFileSync } from "node:fs";
import { WASI } from "node:wasi";

const [path, ...values] = process.argv.slice(2);
const wasi = new WASI({
  version: "preview1",
  args: [path, ...values],
  env: process.env,
  preopens: { "/": "/", ".": process.cwd() },
});
const { instance } = await WebAssembly.instantiate(readFileSync(path), wasi.getImportObject());
process.exitCode = wasi.start(instance);
