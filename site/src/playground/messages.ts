import type { Stream } from "./program";

export type CompilerRequest =
  | { kind: "load"; base: string; version: string }
  | { kind: "compile"; files: Record<string, string>; input: string; mode: number };

export type CompilerResponse =
  | { kind: "ready" }
  | { kind: "compiled"; program: Uint8Array<ArrayBuffer>; milliseconds: number }
  | { kind: "failed"; message: string }
  | { kind: "crashed"; message: string };

export interface OutputChunk {
  stream: Stream;
  text: string;
}

export type ProgramResponse =
  | { kind: "output"; chunks: OutputChunk[] }
  | { kind: "done"; code: number; milliseconds: number }
  | { kind: "tooLong" };
