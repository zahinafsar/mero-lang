interface Pair<A, B> {
  first: A;
  second: B;
}

interface Named {
  name: string;
}

function last<T>(list: T[], fallback: T): T {
  if (list.length === 0) {
    return fallback;
  }
  return list[list.length - 1];
}

function longest<T extends Named>(left: T, right: T): T {
  if (left.name.length > right.name.length) {
    return left;
  }
  return right;
}

using numbers = [1, 2, 3];
using words = ["a", "b"];
console.log(last(numbers, 0), last(words, "none"));

using pair: Pair<string, number> = { first: "age", second: 36 };
console.log(pair.first, pair.second);

using cat = { name: "Tom", lives: 9 };
using lion = { name: "Leo the lion", lives: 1 };
console.log(longest(cat, lion).lives);
