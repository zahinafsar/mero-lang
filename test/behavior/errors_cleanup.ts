class Handle {
  name: string;

  constructor(name: string) {
    this.name = name;
    console.log("open", name);
  }

  dispose(): void {
    console.log("close", this.name);
  }
}

function fail(value: number): number {
  if (value > 1) {
    throw new Error("too big");
  }
  return value;
}

function create(value: number): Handle {
  const handle = new Handle("created");
  errdefer free(handle);
  defer console.log("always");
  errdefer console.log("only on errors");
  fail(value);
  return handle;
}

for (const value of [1, 2]) {
  try {
    using handle = create(value);
    console.log("got", handle.name);
  } catch (error) {
    console.log("failed", error.message);
  }
}

function layers(value: number): number {
  using first = new Handle("first");
  {
    using second = new Handle("second");
    for (let i = 0; i < 3; i++) {
      using inner = new Handle("inner");
      fail(value + i);
    }
  }
  return 1;
}
try {
  layers(0);
} catch {
  console.log("caught layers");
}

function text(value: number): number {
  console.log(`${value}${"a" + value}${fail(value)}`, "x" + fail(value));
  const same = "left" + value === "left" + fail(value);
  if (same) {
    return [1, 2, 3].map((item) => item + fail(value)).length;
  }
  return 0;
}
for (const value of [1, 2]) {
  try {
    console.log(text(value) > 0);
  } catch {
    console.log("caught text");
  }
}

function inArena(value: number): number {
  const arena = createArena();
  defer free(arena);
  const previous = setAllocator(arena);
  defer setAllocator(previous);
  using list = [1, 2, 3];
  if (value > 0) {
    throw new Error(`from the arena ${value}`);
  }
  return list.length;
}
try {
  inArena(1);
} catch (error) {
  console.log(error.message);
}

class Loud extends Error {
  tags: string[] = ["a", "b"];

  constructor(message: string) {
    super(message);
    this.name = "Loud";
  }

  dispose(): void {
    console.log("free tags", this.tags.length);
    free(this.tags);
  }
}
function rethrow(isSame: boolean): void {
  try {
    throw new Loud("first");
  } catch (error) {
    if (isSame) {
      const alias = error;
      throw alias;
    }
    throw new Loud("second");
  }
}
for (const isSame of [true, false]) {
  try {
    rethrow(isSame);
  } catch (error) {
    console.log(error.name, error.message);
  }
}

class Pair {
  left: Handle;
  right: number;

  constructor(value: number) {
    this.left = new Handle("left");
    errdefer free(this.left);
    this.right = fail(value);
  }

  dispose(): void {
    free(this.left);
  }
}
try {
  using good = new Pair(1);
  using bad = new Pair(2);
  console.log(good.right, bad.right);
} catch {
  console.log("no pair");
}

defer {
  try {
    fail(5);
  } catch {
    console.log("handled in defer");
  }
}

function run(action: () => void): void {
  action();
}
let count = 0;
try {
  run(() => {
    count++;
    fail(count);
  });
  run(() => {
    count++;
    fail(count);
  });
} catch {
  console.log("count", count);
}

function stop(message: string): never {
  throw new Error(message);
}
function pick(value: number): number {
  if (value === 1) {
    return 10;
  }
  stop("bad pick");
}
try {
  console.log(pick(1));
  console.log(pick(2));
} catch (error) {
  console.log(error.message);
}
