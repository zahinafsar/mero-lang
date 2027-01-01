---
title: Threads
description: Running work on several cores, with locks, atomics and channels.
---

`spawn` runs a function on a new thread. `join` waits for it, returns its result and frees the thread:

```ts
import { spawn } from "trust:thread";

function sum(from: number, to: number): number {
  let total = 0;
  for (let i = from; i < to; i++) {
    total += i;
  }
  return total;
}

const low = spawn(() => sum(0, 500000));
const high = spawn(() => sum(500000, 1000000));
console.log(low.join() + high.join());
```

```text
499999500000
```

An error thrown in the thread comes out of `join`. `cpuCount()` returns the number of cores.

## Sharing memory

Threads share everything: globals, captured variables, objects and arrays. If two threads use the same value and at least one changes it, a lock has to protect it:

```ts
import { Mutex, spawn } from "trust:thread";

using lock = new Mutex();
let count = 0;

function work(): void {
  for (let i = 0; i < 1000; i++) {
    lock.lock();
    defer lock.unlock();
    count++;
  }
}

const one = spawn(work);
const two = spawn(work);
one.join();
two.join();
console.log(count);
```

```text
2000
```

`tryLock()` returns `false` instead of waiting.

### Data races are caught

Debug builds watch every shared value. Without the lock, the program above stops:

```text
panic: data race: two threads use this value at the same time without a lock
  at main.tr:8:10 in work
  changed by another thread at main.tr:8:10
```

The check does not need the two accesses to collide. It reports any two that nothing puts in order. It only sees code that ran, so test with realistic input. Release builds do not check.

These put accesses in order: starting and joining a thread, a `Mutex`, an `Atomic` and a `Channel`.

## Atomics

An `Atomic` is one 64-bit integer that several threads can change without a lock:

```ts
import { Atomic, spawn } from "trust:thread";

using hits = new Atomic(0);
const thread = spawn(() => {
  hits.add(5);
});
hits.add(1);
thread.join();
console.log(hits.load());
```

```text
6
```

There are `load`, `store`, `add`, `subtract`, `exchange` and `compareExchange(expected, value)`. All but the last return the value from before the change.

## Channels

A `Channel` passes values from thread to thread. The loop ends when the channel is closed and empty:

```ts
import { Channel, spawn } from "trust:thread";

using lines = new Channel<string>(16);
const writer = spawn(() => {
  for (let i = 1; i <= 3; i++) {
    lines.send(`line ${i}`);
  }
  lines.close();
});
for (const line of lines) {
  console.log(line);
  free(line);
}
writer.join();
```

```text
line 1
line 2
line 3
```

The number is how many values may wait, 64 if you leave it out. `send` waits while the channel is full. `receive()` returns `undefined` once the channel is closed, and `tryReceive()` also when it is empty. Whoever receives a value owns it.

## Memory

- Each thread starts with the general allocator. Memory from it may be freed on any thread.
- An [arena](../memory/#arenas) belongs to one thread at a time.
- A thread you never join is reported as a leak. The program waits for running threads before it ends.

## Waiting without blocking

`join` stops the current thread. In [async](../async/) code, await `finished()` instead:

```ts
import { spawn } from "trust:thread";

const thread = spawn(() => 6 * 7);
console.log(await thread.finished());
```

```text
42
```

A thread can also run an `async` function: `spawn(async () => { ... })`. Every thread has its own event loop, so a promise or a connection has to stay on the thread that uses it.
