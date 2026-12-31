class TimeoutError extends Error {
  readonly after: number;

  constructor(after: number) {
    super(`timed out after ${after}`);
    this.name = "TimeoutError";
    this.after = after;
  }
}

async function pause(milliseconds: number): Promise<void> {
  await new Promise<void>((resolve) => {
    setTimeout(resolve, milliseconds);
  });
}

async function work(id: number): Promise<number> {
  await pause(id);
  if (id % 2 === 0) {
    throw new TimeoutError(id);
  }
  return id * 10;
}

async function careful(id: number): Promise<string> {
  try {
    return `value ${await work(id)}`;
  } catch (error) {
    if (error instanceof TimeoutError) {
      return `caught ${error.after}`;
    }
    throw error;
  } finally {
    console.log("finally", id);
  }
}

for (let id = 1; id <= 3; id++) {
  const text = await careful(id);
  console.log(text);
  free(text);
}

try {
  await Promise.all([work(1), work(2), work(4)]);
} catch (error) {
  console.log(error.name, error.message);
}

try {
  await Promise.reject(new Error("rejected"));
} catch (error) {
  console.log(error.message);
}

try {
  await new Promise<number>((resolve, reject) => {
    setTimeout(() => reject(new Error("later")), 1);
  });
} catch (error) {
  console.log(error.message);
}

async function retry(run: () => Promise<number>, times: number): Promise<number> {
  for (let attempt = 1; attempt < times; attempt++) {
    try {
      return await run();
    } catch (error) {
      console.log("attempt", attempt, error.message);
    }
  }
  return await run();
}

let calls = 0;
const value = await retry(async () => {
  calls++;
  await pause(1);
  if (calls < 3) {
    throw new Error(`failed ${calls}`);
  }
  return calls;
}, 5);
console.log(value);

async function nested(): Promise<void> {
  const seen: string[] = [];
  const add = async (text: string): Promise<void> => {
    await pause(1);
    seen.push(text);
  };
  await add("x");
  await Promise.all([add("y"), add("z")]);
  console.log(seen.join("-"));
  free(add);
  free(seen);
}
await nested();
