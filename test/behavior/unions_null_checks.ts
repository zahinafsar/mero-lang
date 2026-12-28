function always(value: number): string {
  if (value === null) {
    return "null";
  }
  if (value != undefined) {
    return "number";
  }
  return "undefined";
}

function measure(value: string | string[] | null): number {
  if (value === null) {
    return -1;
  }
  if (typeof value === "string") {
    return value.length;
  }
  return value.length * 100;
}

function sizes(value: string | number[] | string[] | null): string {
  if (!Array.isArray(value)) {
    if (value === null) {
      return "null";
    }
    return "text";
  }
  return "array";
}

function total(value: number[] | number): number {
  if (Array.isArray(value)) {
    return value.length + value[0];
  }
  return value * 2;
}

console.log(always(1));
using numbers = [1, 2, 3];
console.log(Array.isArray(numbers), Array.isArray("text"));
for (const value of [1, 2, 3, 4]) {
  let given: string | number[] | string[] | null = null;
  using words = ["a"];
  if (value === 1) {
    given = "word";
  } else if (value === 2) {
    given = numbers;
  } else if (value === 3) {
    given = words;
  }
  console.log(sizes(given));
}
using list = ["a", "b"];
console.log(total(numbers), total(8));
console.log(measure(null), measure("four"), measure(list));
