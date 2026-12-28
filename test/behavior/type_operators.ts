interface User {
  id: number;
  name: string;
  email?: string;
  readonly tag: string;
}
type Keys = keyof User;
function read<T, K extends keyof T>(object: T, key: K): T[K] {
  return object[key];
}
using user: User = { id: 7, name: "Ada", tag: "t" };
const key: Keys = "name";
console.log(key, read(user, "id") + 1, read(user, "name"), user["name"]);
user["id"] = 8;
console.log(user.id);

function update(target: User, change: Partial<User>): void {
  if (change.name !== undefined) {
    target.name = change.name;
  }
  if (change.id !== undefined) {
    target.id = change.id;
  }
}
using change: Partial<User> = { name: "Grace" };
update(user, change);
console.log(user.name, user.id);

using preview: Pick<User, "id" | "name"> = { id: 1, name: "small" };
console.log(preview.id, preview.name);
using rest: Omit<User, "email" | "tag"> = { id: 2, name: "less" };
console.log(rest.id, rest.name);
using full: Required<User> = { id: 3, name: "all", email: "e", tag: "x" };
console.log(full.email.length);
using frozen: Readonly<Pick<User, "id">> = { id: 4 };
console.log(frozen.id);

type Level = "low" | "high";
using limits: Record<Level, number> = { low: 1, high: 9 };
console.log(limits.low, limits["high"]);

type Flags = { [K in Level as `is_${K}`]: boolean };
using flags: Flags = { is_low: true, is_high: false };
console.log(flags.is_low, flags.is_high);

type Event = `on-${"open" | "close"}-${1 | 2}`;
const event: Event = "on-close-2";
console.log(event);

type ElementOf<T> = T extends (infer E)[] ? E : T;
const element: ElementOf<string[]> = "element";
const same: ElementOf<number> = 5;
console.log(element, same);
type Unwrap<T> = T extends { value: infer V } ? V : never;
const inner: Unwrap<{ value: boolean }> = true;
console.log(inner);
const word: Exclude<string | number | null, number | null> = "word";
const digit: Extract<string | number, number> = 3;
const present: NonNullable<string | undefined> = "here";
console.log(word, digit, present);

function build(value: number, label: string): { value: number; label: string } {
  return { value, label };
}
type Built = ReturnType<typeof build>;
type Given = Parameters<typeof build>;
const given: Given = [4, "four"];
using built: Built = build(given[0], given[1]);
console.log(built.value, built.label);

type Email = User["email"];
const email: Email = undefined;
console.log(email === undefined);
type Pair = [string, number];
const either: Pair[number] = 5;
console.log(either);
type Tree<T> = { value: T; children: Tree<T>[] };
type TreeKeys = keyof Tree<number>;
const treeKey: TreeKeys = "children";
console.log(treeKey);
const limitCopy: typeof limits = limits;
console.log(limitCopy.high);
type IsText<T> = T extends string ? "yes" : "no";
const yes: IsText<"a"> = "yes";
const no: IsText<number> = "no";
console.log(yes, no);
class Store {
  items: number[] = [];
  title: string = "store";

  dispose(): void {
    free(this.items);
  }
}
type StoreView = Pick<Store, "title">;
using store = new Store();
using view: StoreView = { title: store.title };
console.log(view.title);
