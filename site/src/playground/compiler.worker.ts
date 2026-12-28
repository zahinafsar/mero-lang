import type { CompilerRequest, CompilerResponse } from "./messages";

interface FileSystem {
  mkdir: (path: string) => void;
  mkdirTree: (path: string) => void;
  rmdir: (path: string) => void;
  stat: (path: string) => { mode: number };
  isDir: (mode: number) => boolean;
  chdir: (path: string) => void;
  readdir: (path: string) => string[];
  unlink: (path: string) => void;
  readFile: (path: string) => Uint8Array<ArrayBuffer>;
  writeFile: (path: string, content: string) => void;
}

interface Compiler {
  FS: FileSystem;
  ccall: (name: string, result: string, types: string[], values: unknown[]) => number;
}

const folder = "/work";
const messages: string[] = [];
let compiler: Promise<Compiler> | undefined;

const send = (response: CompilerResponse, transfer: Transferable[] = []) => {
  self.postMessage(response, { transfer });
};

type Receive = (instance: WebAssembly.Instance, module: WebAssembly.Module) => void;

const load = async (base: string, version: string) => {
  const download = fetch(`${base}compiler.wasm?v=${version}`, { cache: "force-cache" });
  const [{ default: create }] = await Promise.all([
    import(/* @vite-ignore */ `${base}compiler.mjs?v=${version}`),
    download,
  ]);
  const created = await new Promise<Compiler>((resolve, reject) => {
    const options = {
      instantiateWasm: (imports: WebAssembly.Imports, receive: Receive) => {
        WebAssembly.instantiateStreaming(download, imports).then(
          ({ instance, module }) => receive(instance, module),
          reject,
        );
        return {};
      },
      print: (line: string) => messages.push(line),
      printErr: (line: string) => messages.push(line),
    };
    create(options).then(resolve, reject);
  });
  created.FS.mkdir(folder);
  created.FS.chdir(folder);
  return created;
};

const empty = (FS: FileSystem, path: string) => {
  for (const name of FS.readdir(path)) {
    const child = `${path}/${name}`;
    if (name === "." || name === "..") {
      continue;
    }
    if (FS.isDir(FS.stat(child).mode)) {
      empty(FS, child);
      FS.rmdir(child);
    } else {
      FS.unlink(child);
    }
  }
};

const compile = ({ FS, ccall }: Compiler, files: Record<string, string>, input: string, mode: number) => {
  messages.length = 0;
  empty(FS, folder);
  for (const [name, content] of Object.entries(files)) {
    FS.mkdirTree(`${folder}/${name}`.replace(/\/[^/]+$/, ""));
    FS.writeFile(`${folder}/${name}`, content);
  }
  const start = performance.now();
  if (ccall("trust_compile", "number", ["string", "number"], [input, mode]) !== 1) {
    send({ kind: "failed", message: messages.join("\n") });
    return;
  }
  const program = FS.readFile("/tmp/program.wasm");
  send({ kind: "compiled", program, milliseconds: performance.now() - start }, [program.buffer]);
};

self.addEventListener("message", async ({ data }: MessageEvent<CompilerRequest>) => {
  try {
    if (data.kind === "load") {
      compiler = load(data.base, data.version);
      await compiler;
      send({ kind: "ready" });
    } else if (compiler !== undefined) {
      compile(await compiler, data.files, data.input, data.mode);
    }
  } catch (error) {
    send({ kind: "crashed", message: String(error) });
  }
});
