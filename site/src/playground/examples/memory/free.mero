interface User {
  id: number32;
  name: string;
}

function build(count: number32): User[] {
  const users: User[] = [];
  for (let id: number32 = 1; id <= count; id++) {
    users.push({ id, name: "user" });
  }
  return users;
}

const users = build(3);
console.log("made", users.length, "users");
for (const user of users) {
  console.log("freeing", user.id);
  free(user);
}
free(users);
