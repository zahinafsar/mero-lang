import type { OutputChunk, ProgramResponse } from "./messages";
import { runProgram, type Stream } from "./program";

const largestOutput = 512 * 1024;
const flushInterval = 50;
const decoders = { stdout: new TextDecoder(), stderr: new TextDecoder() };
let chunks: OutputChunk[] = [];
let total = 0;
let flushedAt = 0;

const send = (response: ProgramResponse) => self.postMessage(response);

const flush = () => {
  if (chunks.length > 0) {
    send({ kind: "output", chunks });
    chunks = [];
  }
  flushedAt = performance.now();
};

const write = (stream: Stream, bytes: Uint8Array) => {
  total += bytes.length;
  if (total > largestOutput) {
    flush();
    send({ kind: "tooLong" });
    self.close();
    throw new Error("too much output");
  }
  const text = decoders[stream].decode(bytes, { stream: true });
  const last = chunks.at(-1);
  if (last?.stream === stream) {
    last.text += text;
  } else {
    chunks.push({ stream, text });
  }
  if (performance.now() - flushedAt > flushInterval) {
    flush();
  }
};

self.addEventListener("message", async ({ data }: MessageEvent<Uint8Array<ArrayBuffer>>) => {
  const start = performance.now();
  const code = await runProgram(data, write);
  flush();
  send({ kind: "done", code, milliseconds: performance.now() - start });
});
