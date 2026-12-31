import { checkSignal, openServer, openStream } from "trust:net";
import { delay } from "trust:promise";
import { SystemError, checkFailure } from "trust:system";
import { Thread, spawnAsync } from "trust:thread";
import { openSecureStream, secureServer } from "trust:tls";

export { SystemError } from "trust:system";

declare function acceptStream(listener: unumber64): unumber64;
declare function acceptTls(stream: unumber64, context: unumber64): void;
declare function addHeader(stream: unumber64, name: string, value: string): void;
declare function addLength(stream: unumber64, length: number): void;
declare function addOutput(stream: unumber64, text: string): void;
declare function addStatus(stream: unumber64, status: number32, isKept: boolean): void;
declare function awaitStream(stream: unumber64, writes: boolean, milliseconds: number): void;
declare function awaitWorker(worker: unumber64): boolean;
declare function chooseWorker(workers: Slice<unumber64>): number32;
declare function closeStream(stream: unumber64): void;
declare function closeWorker(worker: unumber64): void;
declare function copyText(text: string): string;
declare function createWorker(): unumber64;
declare function enterIdle(worker: unumber64, stream: unumber64): void;
declare function fillStream(stream: unumber64): number;
declare function findHeader(stream: unumber64, name: string, from: number32): number32;
declare function findParameter(query: string, name: string): string;
declare function finishMessage(stream: unumber64): void;
declare function finishStream(worker: unumber64): void;
declare function flushStream(stream: unumber64): boolean;
declare function freeTls(context: unumber64): void;
declare function freeWorker(worker: unumber64): void;
declare function giveStream(worker: unumber64, stream: unumber64): void;
declare function hasFailed(): boolean;
declare function hasInput(stream: unumber64): boolean;
declare function headerCount(stream: unumber64): number32;
declare function headerName(stream: unumber64, index: number32): string;
declare function headerValue(stream: unumber64, index: number32): string;
declare function isBusy(workers: Slice<unumber64>): boolean;
declare function isClosing(worker: unumber64): boolean;
declare function isHeader(name: string, value: string): boolean;
declare function isKept(stream: unumber64): boolean;
declare function isTarget(text: string): boolean;
declare function keepStream(stream: unumber64, key: string): void;
declare function leaveIdle(worker: unumber64, stream: unumber64): void;
declare function localPort(stream: unumber64): number;
declare function messageBody(stream: unumber64): string;
declare function messageMethod(stream: unumber64): string;
declare function messagePath(stream: unumber64): string;
declare function messageQuery(stream: unumber64): string;
declare function messageStatus(stream: unumber64): number32;
declare function messageTarget(stream: unumber64): string;
declare function parseBody(stream: unumber64, limit: number, hasNone: boolean): number32;
declare function parseHead(stream: unumber64, isResponse: boolean): number32;
declare function remoteAddress(stream: unumber64): string;
declare function reuseStream(key: string): unumber64;
declare function sameName(left: string, right: string): boolean;
declare function sameOrigin(left: string, right: string): boolean;
declare function takeFailure(): number32;
declare function takeStream(worker: unumber64): unumber64;
declare function taskSignal(): number32;
declare function panicWith(message: string): never;
declare function parseUrl(text: string): boolean;
declare function joinUrl(base: string, target: string): string;
declare function urlHost(): string;
declare function urlKey(): string;
declare function urlName(): string;
declare function urlPort(): number;
declare function urlTarget(): string;
declare function urlIsSecure(): boolean;
declare function wakeIdle(worker: unumber64): void;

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

export interface SecureServeOptions {
  port: number;
  certificate: string;
  key: string;
  host?: string;
  backlog?: number;
  threads?: number;
  timeout?: number;
  bodyLimit?: number;
}

export interface FetchOptions {
  method?: string;
  headers?: HeaderList;
  body?: string;
  timeout?: number;
  redirects?: number32;
  bodyLimit?: number;
  authorities?: string;
}

const noHeaders: HeaderList = [];
const noResponseOptions: ResponseOptions = {};
const noFetchOptions: FetchOptions = {};
const defaultTimeout = 60000;
const defaultLimit = 16777216;

export class Request {
  private stream: unumber64;

  constructor(stream: unumber64) {
    this.stream = stream;
  }

  get method(): string {
    return messageMethod(this.stream);
  }

  get url(): string {
    return messageTarget(this.stream);
  }

  get path(): string {
    return messagePath(this.stream);
  }

  get query(): string {
    return messageQuery(this.stream);
  }

  get body(): string {
    return messageBody(this.stream);
  }

  get headerCount(): number32 {
    return headerCount(this.stream);
  }

  header(name: string): string | undefined {
    const index = findHeader(this.stream, name, 0);
    if (index < 0) {
      return undefined;
    }
    return headerValue(this.stream, index);
  }

  headerName(index: number32): string {
    checkIndex(index, this.stream);
    return headerName(this.stream, index);
  }

  headerValue(index: number32): string {
    checkIndex(index, this.stream);
    return headerValue(this.stream, index);
  }

  parameter(name: string): string | undefined {
    const value = findParameter(messageQuery(this.stream), name);
    if (takeFailure() !== 0) {
      return undefined;
    }
    return value;
  }

  remoteAddress(): string {
    return remoteAddress(this.stream);
  }
}

function checkIndex(index: number32, stream: unumber64): void {
  if (index < 0 || index >= headerCount(stream)) {
    throw new Error("there is no header at this index");
  }
}

export class Response {
  status: number32;
  readonly body: string;
  contentType: string = "text/plain; charset=utf-8";
  private lines: string = "";
  private hasType: boolean = false;

  constructor(body: string = "", options: ResponseOptions = noResponseOptions) {
    this.status = options.status ?? 200;
    this.body = copyText(body);
    if (options.headers !== undefined) {
      for (const [name, value] of options.headers) {
        this.setHeader(name, value);
      }
    }
  }

  setHeader(name: string, value: string): void {
    if (!isHeader(name, value)) {
      throw new Error("this header has a name or a value that is not allowed");
    }
    if (isManaged(name)) {
      throw new Error(`the server sets the header '${name}' itself`);
    }
    this.hasType = this.hasType || sameName(name, "content-type");
    const previous = this.lines;
    this.lines = `${previous}${name}: ${value}\r\n`;
    if (previous !== "") {
      free(previous);
    }
  }

  dispose(): void {
    free(this.body);
    if (this.lines !== "") {
      free(this.lines);
    }
  }
}

function isManaged(name: string): boolean {
  return sameName(name, "content-length") || sameName(name, "transfer-encoding") || sameName(name, "connection");
}

export function json(body: string, status: number32 = 200): Response {
  const response = new Response(body);
  response.status = status;
  response.contentType = "application/json";
  return response;
}

export function html(body: string, status: number32 = 200): Response {
  const response = new Response(body);
  response.status = status;
  response.contentType = "text/html; charset=utf-8";
  return response;
}

type Handler = (request: Request) => Promise<Response>;

function checkHeaders(headers: HeaderList): void {
  for (const [name, value] of headers) {
    if (!isHeader(name, value)) {
      throw new Error(`'${name}' is not a valid header`);
    }
  }
}

function hasHeader(headers: HeaderList, wanted: string): boolean {
  for (const [name] of headers) {
    if (sameName(name, wanted)) {
      return true;
    }
  }
  return false;
}

function writeResponse(stream: unumber64, response: Response, keeps: boolean, hidesBody: boolean): void {
  const status = response.status;
  if (status < 200 || status > 999) {
    throw new Error("a response needs a status from 200 to 999");
  }
  if (!isHeader("content-type", response.contentType)) {
    throw new Error("the content type of this response is not valid");
  }
  addStatus(stream, status, keeps);
  addOutput(stream, response.lines);
  if (status === 204 || status === 304) {
    addOutput(stream, "\r\n");
    return;
  }
  if (!response.hasType) {
    addHeader(stream, "content-type", response.contentType);
  }
  addLength(stream, response.body.length);
  addOutput(stream, "\r\n");
  if (!hidesBody) {
    addOutput(stream, response.body);
  }
}

function writeProblem(stream: unumber64, status: number32): void {
  addStatus(stream, status, false);
  addLength(stream, 0);
  addOutput(stream, "\r\n");
}

async function drain(stream: unumber64, timeout: number): Promise<boolean> {
  while (!flushStream(stream)) {
    awaitStream(stream, true, timeout);
    parkTask();
    if (taskSignal() !== 0) {
      return false;
    }
  }
  return takeFailure() === 0;
}

async function answerAll(
  stream: unumber64,
  worker: unumber64,
  handler: Handler,
  timeout: number,
  bodyLimit: number,
): Promise<void> {
  const arena = createArena();
  defer free(arena);
  let keeps = true;
  while (keeps) {
    let state = parseHead(stream, false);
    let isWaiting = false;
    let isBody = false;
    let isInformed = false;
    while (true) {
      if (state === 1 && !isBody) {
        isBody = true;
        state = parseBody(stream, bodyLimit, false);
      }
      if (state === 1) {
        break;
      }
      if (state < 0) {
        if (state === -1) {
          writeProblem(stream, 400);
        } else if (isBody) {
          writeProblem(stream, 413);
        } else {
          writeProblem(stream, 431);
        }
        flushStream(stream);
        return;
      }
      if (isBody && !isInformed && findHeader(stream, "expect", 0) >= 0) {
        isInformed = true;
        addOutput(stream, "HTTP/1.1 100 Continue\r\n\r\n");
        flushStream(stream);
      }
      const count = fillStream(stream);
      if (count > 0) {
        if (isBody) {
          state = parseBody(stream, bodyLimit, false);
        } else {
          state = parseHead(stream, false);
        }
        continue;
      }
      if (count === 0 || count < -1) {
        return;
      }
      if (!(await drain(stream, timeout))) {
        return;
      }
      isWaiting = !isBody && !hasInput(stream);
      if (isWaiting) {
        if (isClosing(worker)) {
          return;
        }
        enterIdle(worker, stream);
      }
      awaitStream(stream, false, timeout);
      parkTask();
      const signal = taskSignal();
      if (isWaiting) {
        leaveIdle(worker, stream);
      }
      if (signal !== 0) {
        if (signal === 1 && !isWaiting) {
          writeProblem(stream, 408);
          flushStream(stream);
        }
        return;
      }
    }

    keeps = isKept(stream) && !isClosing(worker);
    const hidesBody = messageMethod(stream) === "HEAD";
    const previous = setAllocator(arena);
    try {
      const response = await handler(new Request(stream));
      writeResponse(stream, response, keeps, hidesBody);
    } catch (error) {
      console.error(`the request handler failed: ${error.message}`);
      keeps = false;
      writeProblem(stream, 500);
    }
    setAllocator(previous);
    resetArena(arena);
    finishMessage(stream);

    if (keeps && hasInput(stream)) {
      continue;
    }
    const isFlushed = flushStream(stream);
    if (hasFailed()) {
      return;
    }
    if (!isFlushed && !(await drain(stream, timeout))) {
      return;
    }
  }
}

async function answerStream(
  stream: unumber64,
  worker: unumber64,
  handler: Handler,
  timeout: number,
  bodyLimit: number,
): Promise<void> {
  await answerAll(stream, worker, handler, timeout, bodyLimit);
  closeStream(stream);
  finishStream(worker);
}

async function runWorker(
  worker: unumber64,
  context: unumber64,
  handler: Handler,
  timeout: number,
  bodyLimit: number,
): Promise<void> {
  while (true) {
    const stream = takeStream(worker);
    if (stream !== 0) {
      if (context !== 0) {
        acceptTls(stream, context);
      }
      detach(answerStream(stream, worker, handler, timeout, bodyLimit));
      continue;
    }
    if (isClosing(worker)) {
      wakeIdle(worker);
      return;
    }
    if (awaitWorker(worker)) {
      parkTask();
    }
  }
}

export class Server {
  readonly port: number;
  private listener: unumber64;
  private context: unumber64;
  private workers: unumber64[] = [];
  private threads: Thread<undefined>[] = [];
  private handler: Handler;
  private ownsHandler: boolean;
  private running: Promise<void> | null = null;

  constructor(
    listener: unumber64,
    context: unumber64,
    handler: Handler,
    ownsHandler: boolean,
    threads: number,
    timeout: number,
    bodyLimit: number,
  ) {
    this.listener = listener;
    this.port = localPort(listener);
    this.context = context;
    this.handler = handler;
    this.ownsHandler = ownsHandler;
    for (let index = 0; index < threads; index++) {
      const worker = createWorker();
      this.workers.push(worker);
      if (index > 0) {
        const work = (): Promise<void> => runWorker(worker, context, handler, timeout, bodyLimit);
        this.threads.push(spawnAsync<undefined>(work, true));
      }
    }
    this.running = this.run(timeout, bodyLimit);
  }

  private async run(timeout: number, bodyLimit: number): Promise<void> {
    const first = this.workers[0];
    const context = this.context;
    const handler = this.handler;
    const own = runWorker(first, context, handler, timeout, bodyLimit);
    while (this.listener !== 0) {
      const stream = acceptStream(this.listener);
      if (stream !== 0) {
        giveStream(this.workers[chooseWorker(this.workers)], stream);
        continue;
      }
      if (takeFailure() !== 0) {
        await delay(50);
        continue;
      }
      awaitStream(this.listener, false, 0);
      parkTask();
    }
    for (const worker of this.workers) {
      closeWorker(worker);
    }
    await own;
    for (const thread of this.threads) {
      await thread.finished();
    }
  }

  async close(): Promise<void> {
    const listener = this.listener;
    if (listener !== 0) {
      this.listener = 0;
      closeStream(listener);
    }
    const running = this.running;
    if (running !== null) {
      this.running = null;
      await running;
      while (isBusy(this.workers)) {
        await delay(1);
      }
    }
  }

  dispose(): void {
    if (this.running !== null) {
      panicWith("close this server with 'await server.close()' before you free it");
    }
    for (const worker of this.workers) {
      freeWorker(worker);
    }
    free(this.workers);
    free(this.threads);
    if (this.context !== 0) {
      freeTls(this.context);
    }
    if (this.ownsHandler) {
      free(this.handler);
    }
  }
}

function countThreads(threads: number | undefined): number {
  const count = threads ?? 1;
  if (!(count >= 1 && count <= 1024) || count % 1 !== 0) {
    throw new Error("a server needs between 1 and 1024 threads");
  }
  return count;
}

export function serve(options: ServeOptions, handler: Handler, ownsCallback: boolean): Server {
  const threads = countThreads(options.threads);
  const listener = openServer({ port: options.port, host: options.host, backlog: options.backlog });
  const timeout = options.timeout ?? defaultTimeout;
  return new Server(listener, 0, handler, ownsCallback, threads, timeout, options.bodyLimit ?? defaultLimit);
}

export function serveSecure(options: SecureServeOptions, handler: Handler, ownsCallback: boolean): Server {
  const threads = countThreads(options.threads);
  const context = secureServer(options.certificate, options.key);
  errdefer freeTls(context);
  const listener = openServer({ port: options.port, host: options.host, backlog: options.backlog });
  const timeout = options.timeout ?? defaultTimeout;
  return new Server(listener, context, handler, ownsCallback, threads, timeout, options.bodyLimit ?? defaultLimit);
}

export class FetchResponse {
  readonly status: number32;
  readonly body: string;
  private names: string[] = [];
  private values: string[] = [];

  constructor(stream: unumber64) {
    this.status = messageStatus(stream);
    this.body = copyText(messageBody(stream));
    const count = headerCount(stream);
    for (let index: number32 = 0; index < count; index++) {
      this.names.push(copyText(headerName(stream, index)));
      this.values.push(copyText(headerValue(stream, index)));
    }
  }

  get ok(): boolean {
    return this.status >= 200 && this.status < 300;
  }

  get headerCount(): number32 {
    return number32(this.names.length);
  }

  header(name: string): string | undefined {
    for (let index = 0; index < this.names.length; index++) {
      if (sameName(this.names[index], name)) {
        return this.values[index];
      }
    }
    return undefined;
  }

  headerName(index: number32): string {
    return this.names[index];
  }

  headerValue(index: number32): string {
    return this.values[index];
  }

  dispose(): void {
    for (const name of this.names) {
      free(name);
    }
    for (const value of this.values) {
      free(value);
    }
    free(this.names);
    free(this.values);
    free(this.body);
  }
}

function composeHeaders(headers: HeaderList, isTrusted: boolean): string {
  const lines: string[] = [];
  defer free(lines);
  for (const [name, value] of headers) {
    const isSecret =
      sameName(name, "authorization") || sameName(name, "cookie") || sameName(name, "proxy-authorization");
    if ((!isSecret || isTrusted) && !isManaged(name) && !sameName(name, "host")) {
      lines.push(name);
      lines.push(": ");
      lines.push(value);
      lines.push("\r\n");
    }
  }
  if (!hasHeader(headers, "user-agent")) {
    lines.push("user-agent: trust\r\n");
  }
  if (!hasHeader(headers, "accept")) {
    lines.push("accept: */*\r\n");
  }
  return lines.join("");
}

async function readResponse(
  stream: unumber64,
  isHead: boolean,
  timeout: number,
  bodyLimit: number,
): Promise<number32> {
  let isBody = false;
  let hasRead = false;
  let state: number32 = 0;
  while (true) {
    if (isBody) {
      state = parseBody(stream, bodyLimit, isHead);
    } else {
      state = parseHead(stream, true);
      if (state === 1) {
        isBody = true;
        continue;
      }
    }
    if (state === 1) {
      const status = messageStatus(stream);
      if (status >= 200) {
        return 1;
      }
      if (status === 101) {
        return -1;
      }
      finishMessage(stream);
      isBody = false;
      continue;
    }
    if (state < 0) {
      return state;
    }
    const count = fillStream(stream);
    if (count > 0) {
      hasRead = true;
      continue;
    }
    if (count === 0) {
      if (isBody && parseBody(stream, bodyLimit, isHead) === 1) {
        return 1;
      }
      if (hasRead) {
        return -3;
      }
      return 0;
    }
    if (count < -1) {
      if (hasRead) {
        return -4;
      }
      return 0;
    }
    awaitStream(stream, false, timeout);
    parkTask();
    checkSignal(taskSignal());
  }
}

async function exchange(
  url: string,
  method: string,
  headers: string,
  body: string,
  timeout: number,
  bodyLimit: number,
  authorities: string,
): Promise<FetchResponse> {
  if (!parseUrl(url)) {
    throw new Error(`'${url}' is not a valid http address`);
  }
  const host = urlHost();
  const name = urlName();
  const target = urlTarget();
  const origin = urlKey();
  const key = `${origin} ${authorities}`;
  const port = urlPort();
  const isSecure = urlIsSecure();
  defer {
    free(host);
    free(name);
    free(target);
    free(origin);
    free(key);
  }
  let canReuse = method === "GET" || method === "HEAD" || method === "PUT" || method === "DELETE" || method === "OPTIONS";
  const isHead = method === "HEAD";
  while (true) {
    let stream: unumber64 = 0;
    if (canReuse) {
      stream = reuseStream(key);
    }
    const isReused = stream !== 0;
    if (stream === 0 && isSecure) {
      stream = await openSecureStream(name, port, timeout, name, authorities);
    } else if (stream === 0) {
      stream = await openStream(name, port, timeout);
    }
    let isOpen = true;
    defer {
      if (isOpen) {
        closeStream(stream);
      }
    }
    addOutput(stream, method);
    addOutput(stream, " ");
    addOutput(stream, target);
    addOutput(stream, " HTTP/1.1\r\nhost: ");
    addOutput(stream, host);
    addOutput(stream, "\r\n");
    addOutput(stream, headers);
    if (body !== "" || method === "POST" || method === "PUT" || method === "PATCH") {
      addLength(stream, body.length);
    }
    addOutput(stream, "\r\n");
    addOutput(stream, body);
    while (!flushStream(stream)) {
      awaitStream(stream, true, timeout);
      parkTask();
      checkSignal(taskSignal());
    }
    if (!isReused) {
      checkFailure("write to", name);
    }
    const state = await readResponse(stream, isHead, timeout, bodyLimit);
    if (state === 1) {
      const response = new FetchResponse(stream);
      const keeps = isKept(stream);
      finishMessage(stream);
      if (keeps) {
        isOpen = false;
        keepStream(stream, key);
      }
      return response;
    }
    if (state === 0 && isReused) {
      canReuse = false;
      continue;
    }
    if (state === -4 || state === 0) {
      checkFailure("read from", name);
    }
    if (state === -1) {
      throw new SystemError(`'${name}' sent a response that is not valid HTTP`, "EPROTO");
    }
    if (state === -2) {
      throw new SystemError(`the response from '${name}' is too large`, "EMSGSIZE");
    }
    throw new SystemError(`'${name}' closed the connection too early`, "ECONNRESET");
  }
}

export async function fetch(url: string, options: FetchOptions = noFetchOptions): Promise<FetchResponse> {
  const headers = options.headers ?? noHeaders;
  checkHeaders(headers);
  let method = copyText(options.method ?? "GET");
  let body = copyText(options.body ?? "");
  let address = copyText(url);
  let lines = composeHeaders(headers, true);
  const safeLines = composeHeaders(headers, false);
  const authorities = copyText(options.authorities ?? "");
  defer {
    free(method);
    free(body);
    free(address);
    free(lines);
    free(safeLines);
    free(authorities);
  }
  const timeout = options.timeout ?? defaultTimeout;
  const bodyLimit = options.bodyLimit ?? defaultLimit * 16;
  let redirects = options.redirects ?? 10;
  if (!isHeader(method, "")) {
    throw new Error("this is not a valid request method");
  }
  while (true) {
    const response = await exchange(address, method, lines, body, timeout, bodyLimit, authorities);
    const status = response.status;
    const isRedirect = status === 301 || status === 302 || status === 303 || status === 307 || status === 308;
    const location = response.header("location");
    if (!isRedirect || location === undefined || redirects <= 0) {
      return response;
    }
    defer free(response);
    redirects--;
    const next = joinUrl(address, location);
    if (!sameOrigin(address, next)) {
      free(lines);
      lines = copyText(safeLines);
    }
    free(address);
    address = next;
    const dropsBody = (status === 303 && method !== "HEAD") || (status < 303 && method === "POST");
    if (dropsBody) {
      free(method);
      free(body);
      method = copyText("GET");
      body = copyText("");
    }
  }
}

