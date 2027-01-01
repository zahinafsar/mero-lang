import "trust:promise";
import { SystemError, checkFailure } from "trust:system";

export { SystemError } from "trust:system";

declare function acceptStream(listener: unumber64): unumber64;
declare function awaitDatagram(handle: unumber64, writes: boolean, milliseconds: number): void;
declare function awaitStream(stream: unumber64, writes: boolean, milliseconds: number): void;
declare function bufferedBytes(stream: unumber64): number;
declare function checkConnection(stream: unumber64): void;
declare function closeDatagrams(handle: unumber64): void;
declare function closeStream(stream: unumber64): void;
declare function copyText(text: string): string;
declare function datagramPort(handle: unumber64): number;
declare function datagramText(handle: unumber64): string;
declare function endStream(stream: unumber64): void;
declare function fillStream(stream: unumber64): number;
declare function findLine(stream: unumber64, from: number): number;
declare function flushStream(stream: unumber64): boolean;
declare function freeLookup(lookup: unumber64): void;
declare function hasFailed(): boolean;
declare function inputEndsWithReturn(stream: unumber64, length: number): boolean;
declare function isLooking(lookup: unumber64): boolean;
declare function localPort(stream: unumber64): number;
declare function lookupAddress(lookup: unumber64, index: number32): string;
declare function lookupCount(lookup: unumber64): number32;
declare function lookupProblem(lookup: unumber64): string;
declare function openConnection(lookup: unumber64, index: number32): unumber64;
declare function openDatagrams(host: string, port: number): unumber64;
declare function openListener(host: string, port: number, backlog: number): unumber64;
declare function readStream(stream: unumber64, buffer: Slice<unumber8>): number;
declare function receiveDatagram(handle: unumber64): boolean;
declare function remoteAddress(stream: unumber64): string;
declare function remotePort(stream: unumber64): number;
declare function sendDatagram(handle: unumber64, lookup: unumber64, text: string): boolean;
declare function senderAddress(handle: unumber64): string;
declare function senderPort(handle: unumber64): number;
declare function startLookup(host: string, port: number): unumber64;
declare function takeFailure(): number32;
declare function takeInput(stream: unumber64, count: number, skipped: number): string;
declare function taskSignal(): number32;
declare function textBytes(text: string): unumber8[];
declare function writeStream(stream: unumber64, text: string): boolean;
declare function writeStreamBytes(stream: unumber64, bytes: Slice<unumber8>): boolean;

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

const noConnectOptions: ConnectOptions = {};
const noUdpOptions: UdpOptions = {};

export function checkPort(port: number): void {
  if (!(port >= 0 && port <= 65535) || port % 1 !== 0) {
    throw new Error("a port must be a whole number between 0 and 65535");
  }
}

export function checkSignal(signal: number32): void {
  if (signal === 1) {
    throw new SystemError("the connection took too long", "ETIMEDOUT");
  }
  if (signal !== 0) {
    throw new SystemError("the connection was closed", "ECANCELED");
  }
}

export async function findHost(host: string, port: number): Promise<unumber64> {
  const name = copyText(host);
  defer free(name);
  const lookup = startLookup(name, port);
  if (isLooking(lookup)) {
    parkTask();
  }
  const problem = lookupProblem(lookup);
  if (problem !== "") {
    freeLookup(lookup);
    throw new SystemError(`cannot find the host '${name}': ${problem}`, "ENOTFOUND");
  }
  return lookup;
}

export async function openStream(host: string, port: number, timeout: number): Promise<unumber64> {
  checkPort(port);
  const name = copyText(host);
  defer free(name);
  const lookup = await findHost(name, port);
  defer freeLookup(lookup);
  const count = lookupCount(lookup);
  for (let index: number32 = 0; index < count; index++) {
    const stream = openConnection(lookup, index);
    if (stream !== 0) {
      awaitStream(stream, true, timeout);
      parkTask();
      if (taskSignal() !== 0) {
        closeStream(stream);
        throw new SystemError(`cannot connect to '${name}': it took too long`, "ETIMEDOUT");
      }
      checkConnection(stream);
      if (!hasFailed()) {
        return stream;
      }
      closeStream(stream);
    }
    if (index === count - 1) {
      checkFailure("connect to", name);
    }
    takeFailure();
  }
  throw new SystemError(`cannot connect to '${name}'`, "ECONNREFUSED");
}

export class Socket {
  private stream: unumber64;
  timeout: number = 0;

  constructor(stream: unumber64) {
    this.stream = stream;
  }

  get isOpen(): boolean {
    return this.stream !== 0;
  }

  remoteAddress(): string {
    return remoteAddress(this.requireOpen());
  }

  remotePort(): number {
    return remotePort(this.requireOpen());
  }

  private requireOpen(): unumber64 {
    if (this.stream === 0) {
      throw new SystemError("this connection is closed", "EBADF");
    }
    return this.stream;
  }

  private async fill(): Promise<boolean> {
    while (true) {
      const stream = this.requireOpen();
      const count = fillStream(stream);
      checkFailure("read from the connection");
      if (count >= 0) {
        return count > 0;
      }
      awaitStream(stream, false, this.timeout);
      parkTask();
      checkSignal(taskSignal());
    }
  }

  async read(buffer: Slice<unumber8>): Promise<number> {
    while (true) {
      const stream = this.requireOpen();
      const count = readStream(stream, buffer);
      checkFailure("read from the connection");
      if (count >= 0) {
        return count;
      }
      awaitStream(stream, false, this.timeout);
      parkTask();
      checkSignal(taskSignal());
    }
  }

  async readText(): Promise<string> {
    if (bufferedBytes(this.requireOpen()) === 0) {
      await this.fill();
    }
    return takeInput(this.stream, bufferedBytes(this.stream), 0);
  }

  async readLine(): Promise<string | null> {
    let scanned = 0;
    while (true) {
      const stream = this.requireOpen();
      const end = findLine(stream, scanned);
      if (end >= 0) {
        if (inputEndsWithReturn(stream, end)) {
          return takeInput(stream, end - 1, 2);
        }
        return takeInput(stream, end, 1);
      }
      scanned = bufferedBytes(stream);
      if (!(await this.fill())) {
        if (scanned === 0) {
          return null;
        }
        return takeInput(this.stream, scanned, 0);
      }
    }
  }

  async readAll(): Promise<string> {
    while (await this.fill()) {}
    return takeInput(this.stream, bufferedBytes(this.stream), 0);
  }

  private async drain(): Promise<void> {
    while (true) {
      const stream = this.requireOpen();
      const isDone = flushStream(stream);
      checkFailure("write to the connection");
      if (isDone) {
        return;
      }
      awaitStream(stream, true, this.timeout);
      parkTask();
      checkSignal(taskSignal());
    }
  }

  async write(text: string): Promise<void> {
    const isDone = writeStream(this.requireOpen(), text);
    checkFailure("write to the connection");
    if (!isDone) {
      await this.drain();
    }
  }

  async writeBytes(bytes: Slice<unumber8>): Promise<void> {
    const isDone = writeStreamBytes(this.requireOpen(), bytes);
    checkFailure("write to the connection");
    if (!isDone) {
      await this.drain();
    }
  }

  end(): void {
    endStream(this.requireOpen());
  }

  close(): void {
    if (this.stream !== 0) {
      const stream = this.stream;
      this.stream = 0;
      closeStream(stream);
    }
  }

  dispose(): void {
    this.close();
  }
}

export class Listener {
  private stream: unumber64;
  readonly port: number;

  constructor(stream: unumber64) {
    this.stream = stream;
    this.port = localPort(stream);
  }

  get isOpen(): boolean {
    return this.stream !== 0;
  }

  async accept(): Promise<Socket> {
    while (true) {
      if (this.stream === 0) {
        throw new SystemError("this listener is closed", "EBADF");
      }
      const stream = acceptStream(this.stream);
      checkFailure("accept a connection");
      if (stream !== 0) {
        return new Socket(stream);
      }
      awaitStream(this.stream, false, 0);
      parkTask();
      if (taskSignal() !== 0) {
        throw new SystemError("the listener was closed", "ECANCELED");
      }
    }
  }

  close(): void {
    if (this.stream !== 0) {
      const stream = this.stream;
      this.stream = 0;
      closeStream(stream);
    }
  }

  dispose(): void {
    this.close();
  }
}

export async function connect(
  host: string,
  port: number,
  options: ConnectOptions = noConnectOptions,
): Promise<Socket> {
  return new Socket(await openStream(host, port, options.timeout ?? 0));
}

export function openServer(options: ListenOptions): unumber64 {
  checkPort(options.port);
  const host = options.host ?? "127.0.0.1";
  const stream = openListener(host, options.port, options.backlog ?? 1024);
  checkFailure("listen on", host);
  return stream;
}

export function listen(options: ListenOptions): Listener {
  return new Listener(openServer(options));
}

export async function lookup(host: string): Promise<string[]> {
  const found = await findHost(host, 0);
  defer freeLookup(found);
  const addresses: string[] = [];
  const count = lookupCount(found);
  for (let index: number32 = 0; index < count; index++) {
    addresses.push(lookupAddress(found, index));
  }
  return addresses;
}

export class Datagram {
  readonly text: string;
  readonly address: string;
  readonly port: number;

  constructor(text: string, address: string, port: number) {
    this.text = text;
    this.address = address;
    this.port = port;
  }

  bytes(): unumber8[] {
    return textBytes(this.text);
  }

  dispose(): void {
    free(this.text);
    free(this.address);
  }
}

export class UdpSocket {
  private handle: unumber64;
  readonly port: number;
  timeout: number = 0;

  constructor(handle: unumber64) {
    this.handle = handle;
    this.port = datagramPort(handle);
  }

  private requireOpen(): unumber64 {
    if (this.handle === 0) {
      throw new SystemError("this socket is closed", "EBADF");
    }
    return this.handle;
  }

  async send(text: string, host: string, port: number): Promise<void> {
    checkPort(port);
    this.requireOpen();
    const data = copyText(text);
    defer free(data);
    const target = await findHost(host, port);
    defer freeLookup(target);
    while (true) {
      const handle = this.requireOpen();
      const isDone = sendDatagram(handle, target, data);
      checkFailure("send to", host);
      if (isDone) {
        return;
      }
      awaitDatagram(handle, true, this.timeout);
      parkTask();
      checkSignal(taskSignal());
    }
  }

  async receive(): Promise<Datagram> {
    while (true) {
      const handle = this.requireOpen();
      const isDone = receiveDatagram(handle);
      checkFailure("receive");
      if (isDone) {
        return new Datagram(datagramText(handle), senderAddress(handle), senderPort(handle));
      }
      awaitDatagram(handle, false, this.timeout);
      parkTask();
      checkSignal(taskSignal());
    }
  }

  close(): void {
    if (this.handle !== 0) {
      const handle = this.handle;
      this.handle = 0;
      closeDatagrams(handle);
    }
  }

  dispose(): void {
    this.close();
  }
}

export function openUdp(options: UdpOptions = noUdpOptions): UdpSocket {
  const port = options.port ?? 0;
  checkPort(port);
  const host = options.host ?? "127.0.0.1";
  const handle = openDatagrams(host, port);
  checkFailure("listen on", host);
  return new UdpSocket(handle);
}
