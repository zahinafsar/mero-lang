declare function takeFailure(): number32;
declare function failureCode(code: number32): string;
declare function failureText(code: number32): string;
declare function copyText(text: string): string;
declare function createInput(descriptor: number32): unumber64;
declare function openInput(path: string): unumber64;
declare function nextInputLine(handle: unumber64): boolean;
declare function inputLine(handle: unumber64): string;
declare function readInput(handle: unumber64, buffer: Slice<unumber8>): number;
declare function readInputRest(handle: unumber64): string;
declare function seekInput(handle: unumber64, position: number): void;
declare function inputTerminal(handle: unumber64): boolean;
declare function closeInput(handle: unumber64): void;
declare function createOutput(descriptor: number32): unumber64;
declare function openOutput(path: string, appends: boolean): unumber64;
declare function writeOutputLine(handle: unumber64, text: string): void;
declare function writeOutput(handle: unumber64, text: string): void;
declare function writeOutputBytes(handle: unumber64, bytes: Slice<unumber8>): void;
declare function flushOutput(handle: unumber64): void;
declare function outputTerminal(handle: unumber64): boolean;
declare function outputColumns(handle: unumber64): number;
declare function closeOutput(handle: unumber64): void;

export class SystemError extends Error {
  readonly code: string;

  constructor(message: string, code: string) {
    super(message);
    this.name = "SystemError";
    this.code = code;
  }
}

export function checkFailure(action: string, subject: string = ""): void {
  const code = takeFailure();
  if (code === 0) {
    return;
  }
  const reason = failureText(code);
  defer free(reason);
  if (subject === "") {
    throw new SystemError(`cannot ${action}: ${reason}`, failureCode(code));
  }
  throw new SystemError(`cannot ${action} '${subject}': ${reason}`, failureCode(code));
}

export class LineIterator {
  private reader: Reader;

  constructor(reader: Reader) {
    this.reader = reader;
  }

  next(): IteratorResult<string> {
    if (!this.reader.advance()) {
      return { done: true, value: undefined };
    }
    return { done: false, value: inputLine(this.reader.handle) };
  }

  [Symbol.iterator](): LineIterator {
    return this;
  }
}

export class Reader {
  private handle: unumber64;

  constructor(handle: unumber64) {
    this.handle = handle;
  }

  get isOpen(): boolean {
    return this.handle !== 0;
  }

  get isTerminal(): boolean {
    return this.handle !== 0 && inputTerminal(this.handle);
  }

  private requireOpen(): void {
    if (this.handle === 0) {
      throw new SystemError("this reader is closed", "EBADF");
    }
  }

  advance(): boolean {
    this.requireOpen();
    const found = nextInputLine(this.handle);
    checkFailure("read a line");
    return found;
  }

  readLine(): string | null {
    if (!this.advance()) {
      return null;
    }
    return copyText(inputLine(this.handle));
  }

  lines(): LineIterator {
    return new LineIterator(this);
  }

  readAll(): string {
    this.requireOpen();
    const text = readInputRest(this.handle);
    checkFailure("read");
    return text;
  }

  read(buffer: Slice<unumber8>): number {
    this.requireOpen();
    const count = readInput(this.handle, buffer);
    checkFailure("read");
    return count;
  }

  seek(position: number): void {
    this.requireOpen();
    seekInput(this.handle, position);
    checkFailure("change the position");
  }

  close(): void {
    if (this.handle !== 0) {
      closeInput(this.handle);
      this.handle = 0;
    }
  }

  dispose(): void {
    this.close();
  }
}

export class Writer {
  private handle: unumber64;

  constructor(handle: unumber64) {
    this.handle = handle;
  }

  get isOpen(): boolean {
    return this.handle !== 0;
  }

  get isTerminal(): boolean {
    return this.handle !== 0 && outputTerminal(this.handle);
  }

  get columns(): number {
    if (this.handle === 0) {
      return 0;
    }
    return outputColumns(this.handle);
  }

  private requireOpen(): void {
    if (this.handle === 0) {
      throw new SystemError("this writer is closed", "EBADF");
    }
  }

  write(text: string): void {
    this.requireOpen();
    writeOutput(this.handle, text);
    checkFailure("write");
  }

  writeLine(text: string = ""): void {
    this.requireOpen();
    writeOutputLine(this.handle, text);
    checkFailure("write");
  }

  writeBytes(bytes: Slice<unumber8>): void {
    this.requireOpen();
    writeOutputBytes(this.handle, bytes);
    checkFailure("write");
  }

  flush(): void {
    this.requireOpen();
    flushOutput(this.handle);
    checkFailure("write");
  }

  close(): void {
    if (this.handle !== 0) {
      const handle = this.handle;
      this.handle = 0;
      closeOutput(handle);
      checkFailure("write");
    }
  }

  dispose(): void {
    if (this.handle !== 0) {
      closeOutput(this.handle);
      this.handle = 0;
      takeFailure();
    }
  }
}

export function readerFor(descriptor: number32): Reader {
  return new Reader(createInput(descriptor));
}

export function writerFor(descriptor: number32): Writer {
  const handle = createOutput(descriptor);
  checkFailure("write");
  return new Writer(handle);
}

export function openReader(path: string): Reader {
  const handle = openInput(path);
  checkFailure("open", path);
  return new Reader(handle);
}

export function openWriter(path: string, appends: boolean): Writer {
  const handle = openOutput(path, appends);
  checkFailure("open", path);
  return new Writer(handle);
}
