const LEVELS = ["low", "medium", "high"] as const;
type Level = (typeof LEVELS)[number];
for (const level of LEVELS) {
  console.log(level);
}
for (let index = 0; index < LEVELS.length; index++) {
  console.log(index, LEVELS[index]);
}
function isLevel(text: string): boolean {
  return LEVELS.some((level) => level === text);
}
console.log(isLevel("high"), isLevel("none"));
const chosen: Level = "medium";
console.log(chosen);
using copied = [...LEVELS];
console.log(copied.length);

const config = {
  host: "localhost",
  port: 8080,
  nested: { depth: 2 },
};
type Config = typeof config;
function describe(value: Config): string {
  return value.host + ":" + value.port + ":" + value.nested.depth;
}
const described = describe(config);
console.log(described);
free(described);
type ConfigKey = keyof typeof config;
const configKey: ConfigKey = "port";
console.log(configKey);
free(config.nested);
free(config);

type Result<T, E extends Error = Error> = { ok: true; value: T } | { ok: false; error: E };
function attempt<T>(action: () => T): Result<T> {
  try {
    return { ok: true, value: action() };
  } catch (error) {
    return { ok: false, error: new Error(error.message) };
  }
}
using good = attempt(() => 5);
if (good.ok) {
  console.log(good.value + 1);
}
using bad = attempt((): number => {
  throw new Error("no value");
});
if (!bad.ok) {
  console.log(bad.error.message);
  free(bad.error);
}

type Listener<T> = (event: T) => void;
type Events = { open: number; close: string };
class Emitter {
  private opened: Listener<Events["open"]>[] = [];
  private names = new Map<keyof Events, number>();

  onOpen(listener: Listener<Events["open"]>): void {
    this.opened.push(listener);
    this.names.set("open", (this.names.get("open") ?? 0) + 1);
  }

  emit(value: number): void {
    for (const listener of this.opened) {
      listener(value);
    }
    console.log(this.names.get("open"), this.names.get("close") === undefined);
  }

  dispose(): void {
    for (const listener of this.opened) {
      free(listener);
    }
    free(this.opened);
    free(this.names);
  }
}
using emitter = new Emitter();
emitter.onOpen((value) => console.log("first", value));
emitter.onOpen((value) => console.log("second", value * 2));
emitter.emit(4);

type Mutable<T> = { -readonly [K in keyof T]: T[K] };
interface Frozen {
  readonly a: number;
  readonly b?: string;
}
using thawed: Mutable<Frozen> = { a: 1 };
thawed.a = 2;
thawed.b = "set";
console.log(thawed.a, thawed.b);
type Getters<T> = { [K in keyof T as `get_${K}`]: () => T[K] };
using getters: Getters<{ size: number }> = { get_size: () => 12 };
console.log(getters.get_size());
free(getters.get_size);
type Nested = { list: { id: number }[] };
type Item = Nested["list"][number];
using item: Item = { id: 3 };
console.log(item.id);
type Without = Exclude<Level, "low">;
const without: Without = "high";
console.log(without);
class Repository<T extends { id: number }> {
  private items = new Map<number, T>();

  add(item: T): void {
    this.items.set(item.id, item);
  }

  *filter(test: (item: T) => boolean): Generator<T> {
    for (const item of this.items.values()) {
      if (test(item)) {
        yield item;
      }
    }
  }

  find(id: number): T {
    const found = this.items.get(id);
    if (found === undefined) {
      throw new Error("missing");
    }
    return found;
  }

  dispose(): void {
    for (const item of this.items.values()) {
      free(item);
    }
    free(this.items);
  }
}
using repository = new Repository<{ id: number; name: string }>();
repository.add({ id: 1, name: "one" });
repository.add({ id: 2, name: "two" });
repository.add({ id: 3, name: "three" });
const isOdd = (entry: { id: number; name: string }): boolean => entry.id % 2 === 1;
for (const entry of repository.filter(isOdd)) {
  console.log(entry.name);
}
console.log(repository.find(2).name);
try {
  repository.find(9);
} catch (error) {
  console.log(error.message);
}
