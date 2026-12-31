enum Level { Low, High = 5 }
enum Color { Red = "red", Blue = "blue" }

interface Settings {
  level: Level;
  color: Color;
  count: number32;
  large: number64;
  flags: Map<string, boolean | null>;
  size: "s" | "m" | 3;
  pair: FixedArray<number, 2>;
  "odd-name": string;
  rest: JsonValue;
}

class Account {
  name: string;
  balance: number = 1;

  constructor(name: string) {
    this.name = name;
  }

  describe(): string {
    return this.name;
  }
}

function attempt(text: string): void {
  try {
    free(JSON.parse<{ users: { name: string; age: number32 }[] }>(text));
  } catch (error) {
    console.log(error.name, error.message);
  }
}

const arena = createArena();
const outer = setAllocator(arena);
const settings = JSON.parse<Settings>(`{"level":5,"color":"blue","count":-7,"large":9007199254740993,"flags":{"a":true,"b":null,"a":false},
  "size":"m","pair":[1,2],"odd-name":"x","rest":{"list":[1,"two",{"three":3}],"list2":null}}`);
console.log(settings.level === Level.High, settings.color === Color.Blue, settings.count, settings.large);
console.log(settings.flags.get("a"), settings.flags.size, settings.size, settings.pair[1], settings["odd-name"]);
const list = settings.rest.get("list");
if (list !== undefined) {
  console.log(list.kind, list.length, list.at(1)?.asString(), list.at(2)?.get("three")?.asNumber(), list.at(9) === undefined);
  try {
    console.log(list.asNumber());
  } catch (error) {
    console.log(error.message);
  }
}
console.log(settings.rest.has("list2"), settings.rest.names.join(","));
console.log(JSON.stringify(settings));
console.log(JSON.stringify(new Account("Ann")));
const loose = JSON.parse("[1, {\"a\": true}]");
console.log(loose.toString(), JSON.stringify(loose, null, 1));
attempt(`{"users":[{"name":"a","age":"5"}]}`);
attempt(`{"users":[{"name":"a","age":1.5}]}`);
attempt(`{"users":[{"name":"a","age":3000000000}]}`);
attempt(`{"users":[{"name":"a"}]}`);
attempt(`{"users":[{"name":null,"age":1}]}`);
attempt(`{"users":\n [,]}`);
attempt(`[]`);
setAllocator(outer);
free(arena);
