async function step(name: string, count: number): Promise<number> {
  for (let i = 0; i < count; i++) {
    console.log(name, i);
    await tick();
  }
  return count;
}

async function tick(): Promise<void> {}

async function outer(): Promise<string> {
  console.log("outer start");
  const a = step("a", 3);
  const b = step("b", 2);
  console.log("outer middle");
  const total = (await a) + (await b);
  console.log("outer end", total);
  return "done";
}

setTimeout(() => console.log("timer 0"), 0);
setTimeout(() => console.log("timer 900"), 900);
setTimeout(() => console.log("timer 700"), 700);
const cancelled = setTimeout(() => console.log("never"), 1);
clearTimeout(cancelled);
console.log(await outer());

let ticks = 0;
let interval = 0;
await new Promise<void>((resolve) => {
  interval = setInterval(() => {
    ticks++;
    console.log("interval", ticks);
    if (ticks === 3) {
      clearInterval(interval);
      resolve();
    }
  }, 2);
});

function wait(milliseconds: number): Promise<void> {
  return new Promise<void>((resolve) => {
    setTimeout(resolve, milliseconds);
  });
}

async function late<T>(value: T, milliseconds: number): Promise<T> {
  await wait(milliseconds);
  return value;
}

console.log(await Promise.race([late("slow", 400), late("fast", 10)]));
const [name, age] = await Promise.all([late("Ada", 30), late(36, 1)]);
console.log(name, age);

class Account {
  balance: number = 0;

  async deposit(amount: number): Promise<number> {
    const before = this.balance;
    await wait(1);
    this.balance = before + amount;
    return this.balance;
  }

  async both(): Promise<number> {
    return (await this.deposit(5)) + (await this.deposit(7));
  }
}

const account = new Account();
console.log(await account.both(), account.balance);
free(account);

const executor = new Promise<number>((resolve) => {
  console.log("runs now");
  resolve(1);
  resolve(2);

});
console.log(await executor);

async function chain(depth: number): Promise<number> {
  if (depth === 0) {
    return 0;
  }
  return 1 + (await chain(depth - 1));
}
console.log(await chain(1000));

await Promise.resolve();
console.log(await Promise.resolve("text"));
