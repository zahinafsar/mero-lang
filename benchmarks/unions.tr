type Value = number | string | boolean | null;

function create(index: number32): Value {
  switch (index * 7 % 5) {
    case 0:
      return index % 100;
    case 1:
      return "text";
    case 2:
      return index % 2 === 0;
    case 3:
      return null;
    default:
      return Number(index % 10) + 0.5;
  }
}

function weigh(value: Value): number {
  if (typeof value === "number") {
    return value;
  }
  if (typeof value === "string") {
    return value.length;
  }
  if (value === null) {
    return 1;
  }
  return value ? 2 : 3;
}

using values: Value[] = [];
for (let index: number32 = 0; index < 100000; index++) {
  values.push(create(index));
}
let total = 0;
for (let round = 0; round < 3000; round++) {
  for (const value of values) {
    total += weigh(value);
  }
}
console.log(total);
