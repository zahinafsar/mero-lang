import "trust:promise";

declare function atomicAdd(address: unumber64, value: number64): number64;
declare function atomicExchange(address: unumber64, value: number64): number64;
declare function atomicLoad(address: unumber64): number64;
declare function atomicReplace(address: unumber64, expected: number64, value: number64): boolean;
declare function atomicStore(address: unumber64, value: number64): void;
declare function awaitCondition(condition: unumber64, mutex: unumber64): void;
declare function countCores(): number;
declare function createCondition(): unumber64;
declare function createMutex(): unumber64;
declare function finishThread(task: unumber64): void;
declare function freeCondition(condition: unumber64): void;
declare function freeMutex(mutex: unumber64): void;
declare function joinThread(thread: unumber64): void;
declare function lockMutex(mutex: unumber64): void;
declare function panicWith(message: string): never;
declare function signalAll(condition: unumber64): void;
declare function signalCondition(condition: unumber64): void;
declare function startThread(work: () => void): unumber64;
declare function tryMutex(mutex: unumber64): boolean;
declare function unlockMutex(mutex: unumber64): void;
declare function watchThread(thread: unumber64): boolean;

export class Thread<T> {
  private start: () => Promise<T>;
  private promise: Promise<T> | null = null;
  private entry: (() => void) | null = null;
  private handle: unumber64 = 0;

  constructor(start: () => Promise<T>) {
    this.start = start;
    const entry = (): void => {
      const promise = this.start();
      this.promise = promise;
      finishThread(taskOf(promise));
    };
    this.entry = entry;
    this.handle = startThread(entry);
  }

  join(): T {
    joinThread(this.handle);
    const promise = this.promise as Promise<T>;
    const failure = promise.failure;
    const result: T | undefined = promise.result;
    free(promise);
    free(this);
    if (failure !== null) {
      throw failure;
    }
    return result as T;
  }

  async finished(): Promise<T> {
    if (!watchThread(this.handle)) {
      parkTask();
    }
    return this.join();
  }

  dispose(): void {
    if (this.entry !== null) {
      free(this.entry);
    }
    free(this.start);
  }
}

async function runPlain(work: () => void, ownsCallback: boolean): Promise<void> {
  defer {
    if (ownsCallback) {
      free(work);
    }
  }
  work();
}

async function runWork<T>(work: () => T, ownsCallback: boolean): Promise<T> {
  defer {
    if (ownsCallback) {
      free(work);
    }
  }
  return work();
}

async function runAsync<T>(work: () => Promise<T>, ownsCallback: boolean): Promise<T> {
  defer {
    if (ownsCallback) {
      free(work);
    }
  }
  return await work();
}

export function spawnPlain(work: () => void, ownsCallback: boolean): Thread<undefined> {
  const start = (): Promise<void> => runPlain(work, ownsCallback);
  return new Thread<undefined>(start);
}

export function spawn<T>(work: () => T, ownsCallback: boolean): Thread<T> {
  const start = (): Promise<T> => runWork<T>(work, ownsCallback);
  return new Thread<T>(start);
}

export function spawnAsync<T>(work: () => Promise<T>, ownsCallback: boolean): Thread<T> {
  const start = (): Promise<T> => runAsync<T>(work, ownsCallback);
  return new Thread<T>(start);
}

export function cpuCount(): number {
  return countCores();
}

export class Mutex {
  private handle: unumber64 = createMutex();

  lock(): void {
    lockMutex(this.handle);
  }

  tryLock(): boolean {
    return tryMutex(this.handle);
  }

  unlock(): void {
    unlockMutex(this.handle);
  }

  dispose(): void {
    freeMutex(this.handle);
  }
}

export class Atomic {
  private value: number64;

  constructor(value: number64 = 0) {
    this.value = value;
  }

  load(): number64 {
    return atomicLoad(addressOf(this));
  }

  store(value: number64): void {
    atomicStore(addressOf(this), value);
  }

  add(amount: number64): number64 {
    return atomicAdd(addressOf(this), amount);
  }

  subtract(amount: number64): number64 {
    return atomicAdd(addressOf(this), -amount);
  }

  exchange(value: number64): number64 {
    return atomicExchange(addressOf(this), value);
  }

  compareExchange(expected: number64, value: number64): boolean {
    return atomicReplace(addressOf(this), expected, value);
  }
}

export class Channel<T> {
  private mutex: unumber64 = createMutex();
  private filled: unumber64 = createCondition();
  private emptied: unumber64 = createCondition();
  private values: (T | undefined)[] = [];
  private first: number32 = 0;
  private count: number32 = 0;
  private capacity: number32;
  private isClosed: boolean = false;

  constructor(capacity: number32 = 64) {
    if (capacity < 1) {
      panicWith("a channel needs room for at least one value");
    }
    this.capacity = capacity;
  }

  send(value: T): void {
    lockMutex(this.mutex);
    defer unlockMutex(this.mutex);
    while (this.count === this.capacity && !this.isClosed) {
      awaitCondition(this.emptied, this.mutex);
    }
    if (this.isClosed) {
      throw new Error("this channel is closed");
    }
    const position = (this.first + this.count) % this.capacity;
    if (position === this.values.length) {
      this.values.push(value);
    } else {
      this.values[position] = value;
    }
    this.count++;
    signalCondition(this.filled);
  }

  receive(): T | undefined {
    lockMutex(this.mutex);
    defer unlockMutex(this.mutex);
    while (this.count === 0 && !this.isClosed) {
      awaitCondition(this.filled, this.mutex);
    }
    return this.take();
  }

  tryReceive(): T | undefined {
    lockMutex(this.mutex);
    defer unlockMutex(this.mutex);
    return this.take();
  }

  private take(): T | undefined {
    if (this.count === 0) {
      return undefined;
    }
    const value = this.values[this.first];
    this.values[this.first] = undefined;
    this.first = (this.first + 1) % this.capacity;
    this.count--;
    signalCondition(this.emptied);
    return value;
  }

  close(): void {
    lockMutex(this.mutex);
    this.isClosed = true;
    signalAll(this.filled);
    signalAll(this.emptied);
    unlockMutex(this.mutex);
  }

  get length(): number32 {
    lockMutex(this.mutex);
    defer unlockMutex(this.mutex);
    return this.count;
  }

  next(): IteratorResult<T> {
    const value = this.receive();
    if (value === undefined) {
      return { done: true, value: undefined };
    }
    return { done: false, value: value as T };
  }

  [Symbol.iterator](): Channel<T> {
    return this;
  }

  dispose(): void {
    freeCondition(this.filled);
    freeCondition(this.emptied);
    freeMutex(this.mutex);
    free(this.values);
  }
}
