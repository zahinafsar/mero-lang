interface User {
  id: number32;
  age: number32;
}

function countAdults(): number32 {
  using arena = createArena();
  const previous = setAllocator(arena);
  defer setAllocator(previous);

  const users: User[] = [];
  for (let id: number32 = 0; id < 1000; id++) {
    users.push({ id, age: id % 90 });
  }
  const adults = users.filter((user) => user.age >= 18);
  return adults.length;
}

console.log("adults", countAdults());
