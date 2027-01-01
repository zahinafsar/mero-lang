interface User {
  id: number;
  name: string;
}

const key: keyof User = "id";
const name: User["name"] = "Ada";
console.log(key, name);

using change: Partial<User> = { name: "Ada" };
using prices: Record<"tea" | "coffee", number> = { tea: 2, coffee: 3 };
console.log(change.name, prices.tea);

type Flags<T> = { [K in keyof T]: boolean };
using changed: Flags<User> = { id: false, name: true };
console.log(changed.name);

type Element<T> = T extends (infer E)[] ? E : T;
const first: Element<string[]> = "text";
console.log(first);

type Side = "left" | "right";
const margin: `margin-${Side}` = "margin-left";
console.log(margin);
