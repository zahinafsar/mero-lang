#!/usr/bin/env node
import { chmodSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import createCompiler from "../build/wasm/compiler.mjs";

const modes = { "--release": 1, "--release-fast": 2 };
const [command, input, ...options] = process.argv.slice(2);
if (command !== "build" || input === undefined) {
  console.error("Usage: wasm/mero.mjs build <file.mero> -o <path> [--release | --release-fast]");
  process.exit(1);
}
let mode = 0;
let output;
for (let index = 0; index < options.length; index++) {
  if (options[index] === "-o") {
    index++;
    output = options[index];
  } else if (options[index] in modes) {
    mode = modes[options[index]];
  } else {
    console.error(`unknown option ${options[index]}`);
    process.exit(1);
  }
}
if (output === undefined) {
  console.error("-o is required");
  process.exit(1);
}

const compiler = await createCompiler({
  print: (line) => process.stdout.write(`${line}\n`),
  printErr: (line) => process.stderr.write(`${line}\n`),
});
compiler.FS.mkdir("/work");
compiler.FS.chdir("/work");
for (const entry of readdirSync(".", { recursive: true, withFileTypes: true })) {
  if (entry.isFile() && /\.(mero|ts)$/.test(entry.name)) {
    const path = join(entry.parentPath, entry.name);
    compiler.FS.mkdirTree(join("/work", dirname(path)));
    compiler.FS.writeFile(join("/work", path), readFileSync(path));
  }
}
if (compiler.ccall("mero_compile", "number", ["string", "number"], [input, mode]) !== 1) {
  process.exit(1);
}
writeFileSync(`${output}.wasm`, compiler.FS.readFile("/tmp/program.wasm"));
writeFileSync(output, `#!/bin/sh\nexec node "${resolve(import.meta.dirname, "run.mjs")}" "$0.wasm"\n`);
chmodSync(output, 0o755);
