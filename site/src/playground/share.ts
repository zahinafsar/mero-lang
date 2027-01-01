import { examples, type Files } from "./examples";

export interface Shared {
  files: Files;
  current: string;
  mode: string;
}

const importsOf = (name: string, files: Files) => {
  const folder = name.split("/").slice(0, -1);
  return Array.from(files[name].matchAll(/["'](\.{1,2}\/[^"'\n]+)["']/g)).flatMap(([, path]) => {
    const parts = [...folder];
    for (const part of path.split("/")) {
      if (part === "..") {
        parts.pop();
      } else if (part !== ".") {
        parts.push(part);
      }
    }
    const base = parts.join("/").replace(/\.(mero|ts)$/, "");
    return [`${base}.mero`, `${base}.ts`];
  });
};

export const selectShared = (files: Files, current: string): Files => {
  const names = Object.keys(files).filter((name) => name === current || files[name] !== examples[name]);
  const selected = new Set(names);
  for (const name of selected) {
    for (const imported of importsOf(name, files)) {
      if (Object.hasOwn(files, imported)) {
        selected.add(imported);
      }
    }
  }
  return Object.fromEntries([...selected].map((name) => [name, files[name]]));
};

const transform = async (bytes: Uint8Array<ArrayBuffer>, stream: GenericTransformStream) => {
  const response = new Response(new Blob([bytes]).stream().pipeThrough(stream));
  return new Uint8Array(await response.arrayBuffer());
};

export const encode = async (shared: Shared) => {
  const bytes = new TextEncoder().encode(JSON.stringify(shared));
  const packed = await transform(bytes, new CompressionStream("deflate-raw"));
  const text = Array.from(packed, (byte) => String.fromCharCode(byte)).join("");
  return btoa(text).replaceAll("+", "-").replaceAll("/", "_").replaceAll("=", "");
};

export const isFileName = (name: unknown): name is string => {
  return typeof name === "string" && /^([A-Za-z0-9_-]+\/)*[A-Za-z0-9_-]+\.(mero|ts)$/.test(name);
};

export const decode = async (code: string): Promise<Shared | undefined> => {
  try {
    const text = atob(code.replaceAll("-", "+").replaceAll("_", "/"));
    const packed = Uint8Array.from(text, (character) => character.charCodeAt(0));
    const bytes = await transform(packed, new DecompressionStream("deflate-raw"));
    const { files, current, mode } = JSON.parse(new TextDecoder().decode(bytes));
    const entries = Object.entries(files);
    if (!Object.hasOwn(files, current) || !entries.every(([name, content]) => isFileName(name) && typeof content === "string")) {
      return undefined;
    }
    return { files, current, mode: String(mode) };
  } catch {
    return undefined;
  }
};
