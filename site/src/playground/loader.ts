import CompilerWorker from "./compiler.worker?worker";
import type { CompilerRequest, CompilerResponse } from "./messages";

const { base, version } = (document.querySelector("[data-playground]") as HTMLElement).dataset;

export const hasCompiler = Boolean(base && version);

export const loadCompiler = () => {
  const worker = new CompilerWorker();
  const isReady = new Promise<void>((resolve) => {
    const listen = ({ data }: MessageEvent<CompilerResponse>) => {
      if (data.kind === "ready") {
        worker.removeEventListener("message", listen);
        resolve();
      }
    };
    worker.addEventListener("message", listen);
  });
  const crash = new Promise<string>((resolve) => {
    worker.addEventListener("message", ({ data }: MessageEvent<CompilerResponse>) => {
      if (data.kind === "crashed") {
        resolve(data.message);
      }
    });
  });
  const request: CompilerRequest = {
    kind: "load",
    base: new URL(base ?? "", location.href).href,
    version: version ?? "",
  };
  worker.postMessage(request);
  return { worker, isReady, crash };
};

let early: ReturnType<typeof loadCompiler> | undefined;
if (hasCompiler) {
  early = loadCompiler();
}

export const takeCompiler = () => {
  const taken = early ?? loadCompiler();
  early = undefined;
  return taken;
};
