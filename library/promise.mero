declare function awaitAny(tasks: Slice<unumber64>): void;
declare function cancelTimer(id: number): void;
declare function claimTask(task: unumber64): boolean;
declare function createTimer(repeats: boolean): number;
declare function detachTask(task: unumber64): boolean;
declare function findDone(tasks: Slice<unumber64>): number;
declare function isRepeating(id: number): boolean;
declare function forgetFailure(task: unumber64): void;
declare function settleTask(task: unumber64, error: unumber64): void;
declare function startTimer(id: number, milliseconds: number): void;
declare function taskSignal(): number32;
declare function yieldTurn(): void;

export class Promise<T> {
  private task: FixedArray<unumber64, 12> = new FixedArray<unumber64, 12>();
  private failure: Error | null = null;
  private result: T | undefined = undefined;
  private accept: ((value: T) => void) | undefined = undefined;
  private refuse: ((error: Error) => void) | undefined = undefined;

  constructor(run: (resolve: (value: T) => void, reject: (error: Error) => void) => void) {
    const accept = (value: T): void => {
      if (claimTask(taskOf(this))) {
        this.result = value;
        settleTask(taskOf(this), 0);
      }
    };
    const refuse = (error: Error): void => {
      if (claimTask(taskOf(this))) {
        this.failure = error;
        settleTask(taskOf(this), addressOf(error));
      }
    };
    this.accept = accept;
    this.refuse = refuse;
    run(accept, refuse);
  }

  dispose(): void {
    if (this.accept !== undefined) {
      free(this.accept);
    }
    if (this.refuse !== undefined) {
      free(this.refuse);
    }
  }
}

async function watchPromise<T>(promise: Promise<T>): Promise<void> {
  await promise;
}

async function dropPromise<T>(promise: Promise<T>): Promise<void> {
  try {
    await promise;
  } catch (error) {
    return;
  }
}

export function detach<T>(promise: Promise<T>): void {
  releasePromise(watchPromise<T>(promise));
}

function releasePromise(promise: Promise<void>): void {
  if (detachTask(taskOf(promise))) {
    free(promise);
  }
}

export async function promiseResolve<T>(value: T): Promise<T> {
  return value;
}

export async function promiseReject(error: Error): Promise<never> {
  throw error;
}

async function finishPromise<T>(promise: Promise<T>, earlier: Error | null): Promise<Error | null> {
  const tasks: unumber64[] = [taskOf(promise)];
  awaitAny(tasks);
  parkTask();
  findDone(tasks);
  free(tasks);
  const failure = promise.failure;
  if (failure === null) {
    return earlier;
  }
  forgetFailure(taskOf(promise));
  if (earlier === null) {
    return failure;
  }
  free(failure);
  return earlier;
}

export async function promiseAll1<A>(
  a: Promise<A>,
): Promise<[A]> {
  let failure = await finishPromise<A>(a, null);
  defer {
    free(a);
  }
  if (failure !== null) {
    throw failure;
  }
  return [a.result as A];
}

export async function promiseAll2<A, B>(
  a: Promise<A>,
  b: Promise<B>,
): Promise<[A, B]> {
  let failure = await finishPromise<A>(a, null);
  failure = await finishPromise<B>(b, failure);
  defer {
    free(a);
    free(b);
  }
  if (failure !== null) {
    throw failure;
  }
  return [a.result as A, b.result as B];
}

export async function promiseAll3<A, B, C>(
  a: Promise<A>,
  b: Promise<B>,
  c: Promise<C>,
): Promise<[A, B, C]> {
  let failure = await finishPromise<A>(a, null);
  failure = await finishPromise<B>(b, failure);
  failure = await finishPromise<C>(c, failure);
  defer {
    free(a);
    free(b);
    free(c);
  }
  if (failure !== null) {
    throw failure;
  }
  return [a.result as A, b.result as B, c.result as C];
}

export async function promiseAll4<A, B, C, D>(
  a: Promise<A>,
  b: Promise<B>,
  c: Promise<C>,
  d: Promise<D>,
): Promise<[A, B, C, D]> {
  let failure = await finishPromise<A>(a, null);
  failure = await finishPromise<B>(b, failure);
  failure = await finishPromise<C>(c, failure);
  failure = await finishPromise<D>(d, failure);
  defer {
    free(a);
    free(b);
    free(c);
    free(d);
  }
  if (failure !== null) {
    throw failure;
  }
  return [a.result as A, b.result as B, c.result as C, d.result as D];
}

export async function promiseAll5<A, B, C, D, E>(
  a: Promise<A>,
  b: Promise<B>,
  c: Promise<C>,
  d: Promise<D>,
  e: Promise<E>,
): Promise<[A, B, C, D, E]> {
  let failure = await finishPromise<A>(a, null);
  failure = await finishPromise<B>(b, failure);
  failure = await finishPromise<C>(c, failure);
  failure = await finishPromise<D>(d, failure);
  failure = await finishPromise<E>(e, failure);
  defer {
    free(a);
    free(b);
    free(c);
    free(d);
    free(e);
  }
  if (failure !== null) {
    throw failure;
  }
  return [a.result as A, b.result as B, c.result as C, d.result as D, e.result as E];
}

export async function promiseAll6<A, B, C, D, E, F>(
  a: Promise<A>,
  b: Promise<B>,
  c: Promise<C>,
  d: Promise<D>,
  e: Promise<E>,
  f: Promise<F>,
): Promise<[A, B, C, D, E, F]> {
  let failure = await finishPromise<A>(a, null);
  failure = await finishPromise<B>(b, failure);
  failure = await finishPromise<C>(c, failure);
  failure = await finishPromise<D>(d, failure);
  failure = await finishPromise<E>(e, failure);
  failure = await finishPromise<F>(f, failure);
  defer {
    free(a);
    free(b);
    free(c);
    free(d);
    free(e);
    free(f);
  }
  if (failure !== null) {
    throw failure;
  }
  return [a.result as A, b.result as B, c.result as C, d.result as D, e.result as E, f.result as F];
}

export async function promiseAll7<A, B, C, D, E, F, G>(
  a: Promise<A>,
  b: Promise<B>,
  c: Promise<C>,
  d: Promise<D>,
  e: Promise<E>,
  f: Promise<F>,
  g: Promise<G>,
): Promise<[A, B, C, D, E, F, G]> {
  let failure = await finishPromise<A>(a, null);
  failure = await finishPromise<B>(b, failure);
  failure = await finishPromise<C>(c, failure);
  failure = await finishPromise<D>(d, failure);
  failure = await finishPromise<E>(e, failure);
  failure = await finishPromise<F>(f, failure);
  failure = await finishPromise<G>(g, failure);
  defer {
    free(a);
    free(b);
    free(c);
    free(d);
    free(e);
    free(f);
    free(g);
  }
  if (failure !== null) {
    throw failure;
  }
  return [a.result as A, b.result as B, c.result as C, d.result as D, e.result as E, f.result as F, g.result as G];
}

export async function promiseAll8<A, B, C, D, E, F, G, H>(
  a: Promise<A>,
  b: Promise<B>,
  c: Promise<C>,
  d: Promise<D>,
  e: Promise<E>,
  f: Promise<F>,
  g: Promise<G>,
  h: Promise<H>,
): Promise<[A, B, C, D, E, F, G, H]> {
  let failure = await finishPromise<A>(a, null);
  failure = await finishPromise<B>(b, failure);
  failure = await finishPromise<C>(c, failure);
  failure = await finishPromise<D>(d, failure);
  failure = await finishPromise<E>(e, failure);
  failure = await finishPromise<F>(f, failure);
  failure = await finishPromise<G>(g, failure);
  failure = await finishPromise<H>(h, failure);
  defer {
    free(a);
    free(b);
    free(c);
    free(d);
    free(e);
    free(f);
    free(g);
    free(h);
  }
  if (failure !== null) {
    throw failure;
  }
  return [a.result as A, b.result as B, c.result as C, d.result as D, e.result as E, f.result as F, g.result as G, h.result as H];
}

export async function promiseAll<T>(promises: Promise<T>[]): Promise<T[]> {
  const pending: Promise<T>[] = [...promises];
  const results: T[] = [];
  let failure: Error | null = null;
  for (const promise of pending) {
    failure = await finishPromise<T>(promise, failure);
    if (failure === null) {
      results.push(promise.result as T);
    }
    free(promise);
  }
  free(pending);
  if (failure !== null) {
    free(results);
    throw failure;
  }
  return results;
}

export async function promiseRace<T>(promises: Promise<T>[]): Promise<T> {
  const pending: Promise<T>[] = [...promises];
  defer free(pending);
  const tasks: unumber64[] = [];
  for (const promise of pending) {
    tasks.push(taskOf(promise));
  }
  awaitAny(tasks);
  parkTask();
  const winner = findDone(tasks);
  free(tasks);
  for (let index: number32 = 0; index < pending.length; index++) {
    if (index !== winner) {
      releasePromise(dropPromise<T>(pending[index]));
    }
  }
  return await pending[winner];
}

export async function delay(milliseconds: number): Promise<void> {
  startTimer(createTimer(false), milliseconds);
  parkTask();
}

async function runLater(work: () => void, ownsCallback: boolean, milliseconds: number, id: number): Promise<void> {
  defer {
    if (ownsCallback) {
      free(work);
    }
  }
  startTimer(id, milliseconds);
  parkTask();
  if (taskSignal() === 0) {
    work();
  }
}

async function runRepeatedly(
  work: () => void,
  ownsCallback: boolean,
  milliseconds: number,
  id: number,
): Promise<void> {
  defer {
    if (ownsCallback) {
      free(work);
    }
  }
  while (isRepeating(id)) {
    startTimer(id, milliseconds);
    parkTask();
    if (taskSignal() !== 0) {
      return;
    }
    work();
  }
}

export function setTimeout(work: () => void, ownsCallback: boolean, milliseconds: number = 0): number {
  const id = createTimer(false);
  detach(runLater(work, ownsCallback, milliseconds, id));
  return id;
}

export function setInterval(work: () => void, ownsCallback: boolean, milliseconds: number): number {
  const id = createTimer(true);
  detach(runRepeatedly(work, ownsCallback, milliseconds, id));
  return id;
}

export function clearTimeout(id: number): void {
  cancelTimer(id);
}

export function clearInterval(id: number): void {
  cancelTimer(id);
}
