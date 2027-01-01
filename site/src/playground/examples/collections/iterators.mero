class Team {
  constructor(private names: string[]) {}

  *[Symbol.iterator](): Generator<string> {
    for (const name of this.names) {
      yield name;
    }
  }
}

using names = ["Ada", "Bob"];
using team = new Team(names);
for (const name of team) {
  console.log(name);
}

function* total(): Generator<number, void, number> {
  let sum = 0;
  while (true) {
    sum += yield sum;
  }
}

using running = total();
running.next();
running.next(5);
console.log(running.next(10).value);
