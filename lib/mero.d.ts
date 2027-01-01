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

type CLong = number;
type CUnsignedLong = number;
type CSize = number;
type CValue = string | number | boolean | Pointer<any> | null;
type CString = Pointer<unumber8>;

declare function CString(text: string): CString;

interface Pointer<T> {
  readonly address: number;
  value: T;
  [index: number]: T;
  offset(count: number): Pointer<T>;
  cast<U>(): Pointer<U>;
  text(length: number): string;
  view(length: number): Slice<T>;
  [Symbol.dispose](): void;
}

declare const Pointer: new <T>(count?: number) => Pointer<T>;

interface StringConstructor {
  (pointer: CString): string;
}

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
declare function detach<T>(promise: Promise<T>): void;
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

interface Body {
  json<T>(): Promise<T>;
}

interface JSON {
  parse(text: string): JsonValue;
  parse<T>(text: string): T;
}

interface FetchOptions {
  method?: string;
  headers?: readonly (readonly [string, string])[] | Record<string, string> | Headers;
  body?: string;
  signal?: AbortSignal;
  timeout?: number;
  redirects?: number32;
  bodyLimit?: number;
  authorities?: string;
}

declare class FetchResponse {
  private constructor();
  readonly status: number32;
  readonly statusText: string;
  readonly ok: boolean;
  readonly url: string;
  readonly redirected: boolean;
  readonly headers: Headers;
  readonly body: string;
  readonly headerCount: number32;
  json<T>(): Promise<T>;
  text(): Promise<string>;
  header(name: string): string | undefined;
  headerName(index: number32): string;
  headerValue(index: number32): string;
  dispose(): void;
}

declare module "mero:io" {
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

declare module "mero:fs" {
  import { Reader, Writer } from "mero:io";

  export { LineIterator, Reader, SystemError, Writer } from "mero:io";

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

declare module "mero:path" {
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

declare module "mero:process" {
  import { Reader, Writer } from "mero:io";

  export { LineIterator, Reader, SystemError, Writer } from "mero:io";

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

declare module "mero:time" {
  export function now(): number;
  export function sleep(milliseconds: number): boolean;
  export function delay(milliseconds: number): Promise<void>;
}

declare module "mero:random" {
  export function random(): number;
  export function randomInteger(minimum: number, maximum: number): number;
  export function randomBytes(count: number32): unumber8[];

  export class Random {
    constructor(seed: number32);
    next(): number;
    integer(minimum: number, maximum: number): number;
  }
}

declare module "mero:thread" {
  export class Thread<T> {
    private constructor();
    join(): T;
    finished(): Promise<T>;
  }

  export function spawn<T>(work: () => Promise<T>): Thread<T>;
  export function spawn<T>(work: () => T): Thread<T>;
  export function cpuCount(): number;

  export class Mutex {
    lock(): void;
    tryLock(): boolean;
    unlock(): void;
    dispose(): void;
  }

  export class Atomic {
    constructor(value?: number64);
    load(): number64;
    store(value: number64): void;
    add(amount: number64): number64;
    subtract(amount: number64): number64;
    exchange(value: number64): number64;
    compareExchange(expected: number64, value: number64): boolean;
  }

  export class Channel<T> {
    constructor(capacity?: number32);
    readonly length: number32;
    send(value: T): void;
    receive(): T | undefined;
    tryReceive(): T | undefined;
    close(): void;
    [Symbol.iterator](): Iterator<T>;
    dispose(): void;
  }
}

declare module "mero:net" {
  export { SystemError } from "mero:fs";

  export interface ConnectOptions {
    timeout?: number;
  }

  export interface ListenOptions {
    port: number;
    host?: string;
    backlog?: number;
  }

  export interface UdpOptions {
    port?: number;
    host?: string;
  }

  export class Socket {
    private constructor();
    timeout: number;
    readonly isOpen: boolean;
    remoteAddress(): string;
    remotePort(): number;
    read(buffer: Slice<unumber8> | unumber8[]): Promise<number>;
    readText(): Promise<string>;
    readLine(): Promise<string | null>;
    readAll(): Promise<string>;
    write(text: string): Promise<void>;
    writeBytes(bytes: Slice<unumber8> | unumber8[]): Promise<void>;
    end(): void;
    close(): void;
    dispose(): void;
  }

  export class Listener {
    private constructor();
    readonly port: number;
    readonly isOpen: boolean;
    accept(): Promise<Socket>;
    close(): void;
    dispose(): void;
  }

  export class Datagram {
    private constructor();
    readonly text: string;
    readonly address: string;
    readonly port: number;
    bytes(): unumber8[];
    dispose(): void;
  }

  export class UdpSocket {
    private constructor();
    readonly port: number;
    timeout: number;
    send(text: string, host: string, port: number): Promise<void>;
    receive(): Promise<Datagram>;
    close(): void;
    dispose(): void;
  }

  export function connect(host: string, port: number, options?: ConnectOptions): Promise<Socket>;
  export function listen(options: ListenOptions): Listener;
  export function lookup(host: string): Promise<string[]>;
  export function openUdp(options?: UdpOptions): UdpSocket;
}

declare module "mero:tls" {
  import { Socket } from "mero:net";
  export { Socket, SystemError } from "mero:net";

  export interface SecureConnectOptions {
    timeout?: number;
    authorities?: string;
    name?: string;
  }

  export interface SecureListenOptions {
    port: number;
    host?: string;
    backlog?: number;
    certificate: string;
    key: string;
  }

  export class SecureListener {
    private constructor();
    readonly port: number;
    accept(): Promise<Socket>;
    close(): void;
    dispose(): void;
  }

  export function connectSecure(host: string, port: number, options?: SecureConnectOptions): Promise<Socket>;
  export function listenSecure(options: SecureListenOptions): SecureListener;
}

declare module "mero:http" {
  export { SystemError } from "mero:fs";

  export type HeaderList = readonly (readonly [string, string])[];

  export interface ResponseOptions {
    status?: number32;
    headers?: HeaderList;
  }

  export interface ServeOptions {
    port: number;
    host?: string;
    backlog?: number;
    threads?: number;
    timeout?: number;
    bodyLimit?: number;
  }

  export interface SecureServeOptions extends ServeOptions {
    certificate: string;
    key: string;
  }

  export class Request {
    private constructor();
    readonly method: string;
    readonly url: string;
    readonly path: string;
    readonly query: string;
    readonly body: string;
    readonly headerCount: number32;
    header(name: string): string | undefined;
    headerName(index: number32): string;
    headerValue(index: number32): string;
    parameter(name: string): string | undefined;
    remoteAddress(): string;
  }

  export class Response {
    constructor(body?: string, options?: ResponseOptions);
    status: number32;
    readonly body: string;
    contentType: string;
    setHeader(name: string, value: string): void;
    dispose(): void;
  }

  export class Server {
    private constructor();
    readonly port: number;
    close(): Promise<void>;
    dispose(): void;
  }

  export function json(body: string, status?: number32): Response;
  export function html(body: string, status?: number32): Response;
  export function serve(options: ServeOptions, handler: (request: Request) => Promise<Response>): Server;
  export function serveSecure(options: SecureServeOptions, handler: (request: Request) => Promise<Response>): Server;
}

declare module "mero:crypto" {
  export { randomBytes } from "mero:random";

  export type HashName = "sha256" | "sha384" | "sha512" | "sha1" | "md5";
  type Bytes = Slice<unumber8> | unumber8[];

  export class Hasher {
    constructor(name: HashName);
    update(text: string): void;
    updateBytes(bytes: Bytes): void;
    finish(): unumber8[];
    dispose(): void;
  }

  export function hash(name: HashName, text: string): unumber8[];
  export function hashOfBytes(name: HashName, bytes: Bytes): unumber8[];
  export function hmac(name: HashName, key: Bytes, text: string): unumber8[];
  export function scrypt(password: string, salt: Bytes, length?: number32, cost?: number): unumber8[];
  export function encrypt(key: Bytes, text: string): unumber8[];
  export function decrypt(key: Bytes, bytes: Bytes): string;
  export function equalBytes(left: Bytes, right: Bytes): boolean;
  export function toHex(bytes: Bytes): string;
  export function fromHex(text: string): unumber8[];
  export function toBase64(bytes: Bytes): string;
  export function toBase64Url(bytes: Bytes): string;
  export function fromBase64(text: string): unumber8[];
  export function toBytes(text: string): unumber8[];
  export function toText(bytes: Bytes): string;
  export function randomUuid(): string;
}

declare module "mero:test" {
  export class Expectation<T> {
    private constructor();
    readonly not: Expectation<T>;
    toBe(expected: T): void;
    toEqual(expected: T): void;
  }

  export class CallExpectation {
    private constructor();
    readonly not: CallExpectation;
    toThrow(text?: string): void;
  }

  export function test(name: string, body: () => Promise<void>): Promise<void>;
  export function test(name: string, body: () => void): void;
  export function expect(body: () => void): CallExpectation;
  export function expect<T>(value: T): Expectation<T>;
}
