import { Listener, Socket, listen, openStream } from "trust:net";
import { SystemError, checkFailure } from "trust:system";

export { Socket } from "trust:net";
export { SystemError } from "trust:system";

declare function acceptTls(stream: unumber64, context: unumber64): void;
declare function awaitStream(stream: unumber64, writes: boolean, milliseconds: number): void;
declare function closeStream(stream: unumber64): void;
declare function connectTls(stream: unumber64, context: unumber64, host: string): void;
declare function continueHandshake(stream: unumber64): boolean;
declare function copyText(text: string): string;
declare function createTlsClient(authorities: string): unumber64;
declare function createTlsServer(certificate: string, key: string): unumber64;
declare function freeTls(context: unumber64): void;
declare function hasFailed(): boolean;
declare function sharedTlsClient(): unumber64;
declare function taskSignal(): number32;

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

const noOptions: SecureConnectOptions = {};

export function secureServer(certificate: string, key: string): unumber64 {
  const context = createTlsServer(certificate, key);
  checkFailure("start a secure server");
  return context;
}

export function secureClient(authorities: string): unumber64 {
  if (authorities === "") {
    const shared = sharedTlsClient();
    checkFailure("start a secure connection");
    return shared;
  }
  const context = createTlsClient(authorities);
  checkFailure("start a secure connection");
  return context;
}

export async function openSecureStream(
  host: string,
  port: number,
  timeout: number,
  name: string,
  authorities: string,
): Promise<unumber64> {
  const shown = copyText(name);
  defer free(shown);
  const context = secureClient(authorities);
  const isOwned = authorities !== "";
  defer {
    if (isOwned) {
      freeTls(context);
    }
  }
  const stream = await openStream(host, port, timeout);
  connectTls(stream, context, shown);
  while (true) {
    const isDone = continueHandshake(stream);
    if (hasFailed()) {
      closeStream(stream);
      checkFailure("connect securely to", shown);
    }
    if (isDone) {
      return stream;
    }
    awaitStream(stream, false, timeout);
    parkTask();
    if (taskSignal() !== 0) {
      closeStream(stream);
      throw new SystemError(`cannot connect securely to '${shown}': it took too long`, "ETIMEDOUT");
    }
  }
}

export async function connectSecure(
  host: string,
  port: number,
  options: SecureConnectOptions = noOptions,
): Promise<Socket> {
  return new Socket(
    await openSecureStream(host, port, options.timeout ?? 0, options.name ?? host, options.authorities ?? ""),
  );
}

export class SecureListener {
  private listener: Listener;
  private context: unumber64;

  constructor(listener: Listener, context: unumber64) {
    this.listener = listener;
    this.context = context;
  }

  get port(): number {
    return this.listener.port;
  }

  async accept(): Promise<Socket> {
    const socket = await this.listener.accept();
    acceptTls(socket.stream, this.context);
    return socket;
  }

  close(): void {
    this.listener.close();
  }

  dispose(): void {
    free(this.listener);
    freeTls(this.context);
  }
}

export function listenSecure(options: SecureListenOptions): SecureListener {
  const context = secureServer(options.certificate, options.key);
  errdefer freeTls(context);
  const listener = listen({ port: options.port, host: options.host, backlog: options.backlog });
  return new SecureListener(listener, context);
}
