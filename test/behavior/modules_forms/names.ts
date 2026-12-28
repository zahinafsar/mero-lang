const value = 10;

function twice(input: number): number {
  return input * 2;
}

type Pair<A, B = A> = { first: A; second: B };
enum Level {
  Low = "low",
  High = "high",
}

export { twice as default, value as amount, Level, type Pair };
