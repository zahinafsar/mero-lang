type number8 = number;
type number16 = number;
type number32 = number;
type number64 = number;
type unumber8 = number;
type unumber16 = number;
type unumber32 = number;
type unumber64 = number;
type float32 = number;

declare function number8(value: number | boolean): number8;
declare function number16(value: number | boolean): number16;
declare function number32(value: number | boolean): number32;
declare function number64(value: number | boolean): number64;
declare function unumber8(value: number | boolean): unumber8;
declare function unumber16(value: number | boolean): unumber16;
declare function unumber32(value: number | boolean): unumber32;
declare function unumber64(value: number | boolean): unumber64;
declare function float32(value: number | boolean): float32;

interface Slice<T> {
  readonly length: number;
  [index: number]: T;
  view(start?: number, end?: number): Slice<T>;
  join(separator?: string): string;
  [Symbol.iterator](): IterableIterator<T>;
}

interface FixedArray<T, Length extends number> extends Slice<T> {
  readonly length: Length;
}

declare const FixedArray: new <T, Length extends number>() => FixedArray<T, Length>;

interface Array<T> {
  view(start?: number, end?: number): Slice<T>;
}

interface Allocator {
  readonly allocator: unique symbol;
}

declare function free(value: string | object): void;
declare function createArena(): Allocator;
declare function resetArena(arena: Allocator): void;
declare function getAllocator(): Allocator;
declare function setAllocator(allocator: Allocator): Allocator;

interface RegExpMatchArray {
  group(name: string): string | undefined;
}

interface RegExpExecArray {
  group(name: string): string | undefined;
}

type JsonKind = "null" | "boolean" | "number" | "string" | "array" | "object";

declare class JsonError extends Error {}

declare class JsonValue {
  private constructor();
  readonly kind: JsonKind;
  readonly items: JsonValue[];
  readonly names: string[];
  readonly length: number;
  readonly isNull: boolean;
  has(name: string): boolean;
  get(name: string): JsonValue | undefined;
  at(index: number): JsonValue | undefined;
  asString(): string;
  asNumber(): number;
  asBoolean(): boolean;
  toString(): string;
}

interface JSON {
  parse(text: string): JsonValue;
  parse<T>(text: string): T;
}

declare module "trust:io" {
  export class SystemError extends Error {
    constructor(message: string, code: string);
    readonly code: string;
  }

  export class LineIterator {
    private constructor();
    next(): IteratorResult<string>;
    [Symbol.iterator](): LineIterator;
  }

  export class Reader {
    private constructor();
    readonly isOpen: boolean;
    readonly isTerminal: boolean;
    readLine(): string | null;
    lines(): LineIterator;
    readAll(): string;
    read(buffer: Slice<unumber8>): number;
    seek(position: number): void;
    close(): void;
  }

  export class Writer {
    private constructor();
    readonly isOpen: boolean;
    readonly isTerminal: boolean;
    readonly columns: number;
    write(text: string): void;
    writeLine(text?: string): void;
    writeBytes(bytes: Slice<unumber8>): void;
    flush(): void;
    close(): void;
  }

  export const stdin: Reader;
  export const stdout: Writer;
  export const stderr: Writer;
}

declare module "trust:fs" {
  import { Reader, Writer } from "trust:io";

  export { LineIterator, Reader, SystemError, Writer } from "trust:io";

  export type FileKind = "file" | "directory" | "link" | "other";

  export class FileInfo {
    private constructor();
    readonly kind: FileKind;
    readonly size: number;
    readonly modified: number;
    readonly mode: number32;
    readonly isFile: boolean;
    readonly isDirectory: boolean;
    readonly isLink: boolean;
  }

  export class DirectoryEntry {
    private constructor();
    readonly name: string;
    readonly kind: FileKind;
    readonly isFile: boolean;
    readonly isDirectory: boolean;
    readonly isLink: boolean;
  }

  export class DirectoryListing {
    private constructor();
    readonly entries: DirectoryEntry[];
    readonly length: number;
  }

  export function readFile(path: string): string;
  export function readBytes(path: string): unumber8[];
  export function writeFile(path: string, text: string): void;
  export function appendFile(path: string, text: string): void;
  export function writeBytes(path: string, bytes: Slice<unumber8>): void;
  export function openRead(path: string): Reader;
  export function openWrite(path: string): Writer;
  export function openAppend(path: string): Writer;
  export function exists(path: string): boolean;
  export function isFile(path: string): boolean;
  export function isDirectory(path: string): boolean;
  export function stat(path: string): FileInfo;
  export function statLink(path: string): FileInfo;
  export function makeDirectory(path: string): void;
  export function makeDirectories(path: string): void;
  export function readDirectory(path: string): DirectoryListing;
  export function removeFile(path: string): void;
  export function removeDirectory(path: string): void;
  export function removeAll(path: string): void;
  export function rename(from: string, to: string): void;
  export function copyFile(from: string, to: string): void;
  export function makeLink(target: string, path: string): void;
  export function readLink(path: string): string;
  export function realPath(path: string): string;
  export function setMode(path: string, mode: number32): void;
  export function temporaryDirectory(): string;
  export function makeTemporaryDirectory(prefix?: string): string;
}

declare module "trust:path" {
  export const separator: string;
  export function isAbsolute(path: string): boolean;
  export function basename(path: string, suffix?: string): string;
  export function dirname(path: string): string;
  export function extname(path: string): string;
  export function normalize(path: string): string;
  export function join(...parts: string[]): string;
  export function resolve(...parts: string[]): string;
  export function relative(from: string, to: string): string;
}

declare module "trust:process" {
  import { Reader, Writer } from "trust:io";

  export { LineIterator, Reader, SystemError, Writer } from "trust:io";

  export type Signal =
    | "SIGHUP"
    | "SIGINT"
    | "SIGQUIT"
    | "SIGKILL"
    | "SIGUSR1"
    | "SIGUSR2"
    | "SIGPIPE"
    | "SIGALRM"
    | "SIGTERM"
    | "SIGSTOP"
    | "SIGTSTP"
    | "SIGCONT"
    | "SIGCHLD"
    | "SIGWINCH";

  export type StreamMode = "inherit" | "pipe" | "ignore";

  export interface RunOptions {
    directory?: string;
    input?: string;
    env?: Map<string, string>;
    stdout?: StreamMode;
    stderr?: StreamMode;
  }

  export interface SpawnOptions {
    directory?: string;
    env?: Map<string, string>;
    stdin?: StreamMode;
    stdout?: StreamMode;
    stderr?: StreamMode;
  }

  export class RunResult {
    private constructor();
    readonly code: number;
    readonly signal: Signal | null;
    readonly stdout: string;
    readonly stderr: string;
    readonly isSuccess: boolean;
  }

  export class ChildProcess {
    private constructor();
    readonly id: number;
    readonly stdin: Writer | null;
    readonly stdout: Reader | null;
    readonly stderr: Reader | null;
    readonly signal: Signal | null;
    wait(): number;
    kill(signal?: Signal): void;
  }

  export const args: readonly string[];
  export function executablePath(): string;
  export function getEnv(name: string): string | undefined;
  export function setEnv(name: string, value: string): void;
  export function removeEnv(name: string): void;
  export function envNames(): string[];
  export function exit(code?: number32): never;
  export function processId(): number;
  export function currentDirectory(): string;
  export function changeDirectory(path: string): void;
  export function watchSignal(signal: Signal): void;
  export function ignoreSignal(signal: Signal): void;
  export function resetSignal(signal: Signal): void;
  export function receivedSignal(): Signal | null;
  export function waitForSignal(): Signal;
  export function kill(process: number, signal?: Signal): void;
  export function run(program: string, values?: string[], options?: RunOptions): RunResult;
  export function spawn(program: string, values?: string[], options?: SpawnOptions): ChildProcess;
}

declare module "trust:time" {
  export function now(): number;
  export function sleep(milliseconds: number): boolean;
}

declare module "trust:random" {
  export function random(): number;
  export function randomInteger(minimum: number, maximum: number): number;
  export function randomBytes(count: number32): unumber8[];

  export class Random {
    constructor(seed: number32);
    next(): number;
    integer(minimum: number, maximum: number): number;
  }
}
