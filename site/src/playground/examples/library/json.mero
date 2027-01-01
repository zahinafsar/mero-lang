interface User {
  name: string;
  age: number32;
  tags: string[];
  email?: string;
}

function show(source: string): void {
  using arena = createArena();
  const previous = setAllocator(arena);
  defer setAllocator(previous);
  const user = JSON.parse<User>(source);
  console.log(user.name, user.age, user.tags[0], user.email ?? "no email");
}

show('{"name": "Ann", "age": 41, "tags": ["admin"]}');

try {
  show('{"name": "Bob", "age": "old", "tags": []}');
} catch (error) {
  console.log(error.message);
}

using value = JSON.parse('{"id": 7, "names": ["a", "b"]}');
console.log(value.kind, value.get("id")?.asNumber());

using scores = [1, 2.5];
using report = { name: "Ann", scores, note: null };
using text = JSON.stringify(report);
console.log(text);
