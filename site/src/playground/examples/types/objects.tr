interface User {
  readonly id: number32;
  name: string;
  email?: string;
}

using ada: User = { id: 1, name: "Ada" };
console.log(ada.name, ada.email ?? "no email");

using renamed = { ...ada, name: "Ada Lovelace" };
console.log(renamed.id, renamed.name);

const { id, name: fullName } = renamed;
console.log(id, fullName);

using scores = [90, 72, 85];
const [best, , last] = scores;
console.log(best, last);

let left = 1;
let right = 2;
[left, right] = [right, left];
console.log(left, right);
