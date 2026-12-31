import { Atomic, Channel, Mutex, cpuCount, spawn } from "trust:thread";

function sum(from: number, to: number): number {
  let total = 0;
  for (let i = from; i < to; i++) {
    total += i;
  }
  return total;
}

const low = spawn(() => sum(0, 1000000));
const high = spawn(() => sum(1000000, 2000000));
console.log(low.join() + high.join() === sum(0, 2000000), cpuCount() > 0);

const lock = new Mutex();
const shared = new Map<string, number>();
const count = new Atomic(0);
const work = () => {
  for (let i = 0; i < 2000; i++) {
    lock.lock();
    defer lock.unlock();
    const key = `key ${i % 5}`;
    if (shared.has(key)) {
      shared.set(key, shared.get(key)! + 1);
      free(key);
    } else {
      shared.set(key, 1);
    }
    count.add(1);
  }
};
const workers = [spawn(work), spawn(work), spawn(work), spawn(work)];
for (const worker of workers) {
  worker.join();
}
free(workers);
free(work);
let total = 0;
for (const [key, value] of shared) {
  total += value;
  free(key);
}
console.log(shared.size, total, count.load());
free(shared);

console.log(lock.tryLock());
const other = spawn(() => lock.tryLock());
console.log(other.join());
lock.unlock();
free(lock);

console.log(count.exchange(5), count.compareExchange(5, 6), count.compareExchange(5, 7), count.load());
console.log(count.subtract(2), count.load());
free(count);

const jobs = new Channel<number>(2);
const results = new Channel<number>(100);
const square = () => {
  for (const job of jobs) {
    results.send(job * job);
  }
};
const first = spawn(square);
const second = spawn(square);
for (let i = 1; i <= 100; i++) {
  jobs.send(i);
}
jobs.close();
first.join();
second.join();
free(square);
results.close();
let squares = 0;
for (const result of results) {
  squares += result;
}
console.log(squares, results.receive(), results.tryReceive());
free(jobs);
free(results);

const words = new Channel<string>(4);
const producer = spawn(() => {
  for (let i = 0; i < 5; i++) {
    words.send(`word ${i}`);
  }
  words.close();
});
for (const word of words) {
  console.log(word);
  free(word);
}
producer.join();
free(words);

const failing = spawn(() => {
  if (total > 0) {
    throw new Error("thread broke");
  }
  return 1;
});
try {
  failing.join();
} catch (error) {
  console.log(error.message);
}

const later = spawn(async () => {
  await new Promise<void>((resolve) => {
    setTimeout(resolve, 5);
  });
  return "async thread";
});
console.log(await later.finished());

const matcher = () => {
  let found = 0;
  for (let i = 0; i < 500; i++) {
    const value = JSON.parse<{ id: number }>("{\"id\": 3}");
    if (/^i+d$/.test("iid")) {
      found += value.id;
    }
    free(value);
  }
  return found;
};
const one = spawn(matcher);
const two = spawn(matcher);
console.log(one.join() + two.join());
free(matcher);
