interface Address {
  city: string;
}

interface Person {
  name: string;
  address?: Address;
}

function find(list: string[], wanted: string): number | null {
  for (let index = 0; index < list.length; index++) {
    if (list[index] === wanted) {
      return index;
    }
  }
  return null;
}

using names = ["Ada", "Bob"];
const found = find(names, "Bob");
if (found !== null) {
  console.log("found at", found);
}
console.log("missing", find(names, "Eve") ?? -1);

using address: Address = { city: "London" };
using ada: Person = { name: "Ada", address };
using bob: Person = { name: "Bob" };
console.log(ada.address?.city ?? "unknown", bob.address?.city ?? "unknown");
