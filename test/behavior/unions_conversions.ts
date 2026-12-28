class Animal {
  constructor(public name: string) {}

  speak(): string {
    return this.name + "?";
  }
}

class Dog extends Animal {
  speak(): string {
    return this.name + "!";
  }
}

class Cat extends Animal {
  lives = 9;
}

function greet(value: Animal | null): string {
  return value?.speak() ?? "nobody";
}

function speak(value: Animal): string {
  return value.speak();
}

function pet(seed: number): Dog | Cat | null {
  if (seed === 0) {
    return new Dog("Rex");
  }
  if (seed === 1) {
    return new Cat("Tom");
  }
  return null;
}

function mixed(value: string | number | Animal | undefined): string {
  if (value === undefined) {
    return "undefined";
  }
  if (typeof value === "string") {
    return value;
  }
  if (typeof value === "number") {
    return "number " + value;
  }
  return value.speak();
}

type Side = "left" | "right";

function turn(side: Side): Side {
  if (side === "left") {
    return "right";
  }
  return "left";
}

function read(value: Side | number | null): string {
  if (typeof value === "string") {
    const side: Side = value;
    return turn(side);
  }
  if (value === null) {
    const other = value ?? 5;
    return "none " + other;
  }
  return "at " + value;
}

class Puppy extends Dog {
  age = 1;
}

function sort(value: Animal): string {
  if (value instanceof Dog || value instanceof Cat) {
    const either: Dog | Cat = value;
    if (either instanceof Cat) {
      return "cat " + either.lives;
    }
    return "dog " + either.speak();
  }
  return "other " + value.speak();
}

function widen(value: Animal | Dog | boolean): string {
  if (value instanceof Puppy) {
    return "puppy " + value.age;
  }
  if (value instanceof Dog) {
    const again: Animal | Dog | boolean = value;
    return "dog " + value.name + (again instanceof Dog);
  }
  const rest: Animal | Dog | Cat | boolean = value;
  if (rest instanceof Cat) {
    return "cat " + rest.lives;
  }
  if (typeof rest === "boolean") {
    return "boolean " + rest;
  }
  return "animal " + rest.name;
}

function describe(value: boolean | Animal | "none"): string {
  if (value === "none") {
    const same: boolean | string = value;
    return "text " + (typeof same === "string");
  }
  if (!value) {
    const same: boolean | Animal = value;
    return "false " + (typeof same === "boolean");
  }
  if (value === true) {
    const same: number | boolean = value;
    return "true " + (typeof same === "boolean") + same;
  }
  return value.name;
}

using arena = createArena();
const previous = setAllocator(arena);
for (let seed = 0; seed < 3; seed++) {
  const animal = pet(seed);
  console.log(greet(animal));
  if (animal !== null) {
    console.log(speak(animal), mixed(animal), animal.speak(), animal.name);
  }
}
console.log(read("left"), read("right"), read(4), read(null));
const animals: Animal[] = [new Dog("Rex"), new Cat("Tom"), new Puppy("Bit"), new Animal("Owl")];
for (const animal of animals) {
  console.log(sort(animal), widen(animal));
}
console.log(widen(new Dog("Max")), widen(new Puppy("Pip")), widen(true));
console.log(describe("none"), describe(false), describe(true), describe(animals[0]));
console.log(mixed("text"), mixed(3), mixed(undefined));
setAllocator(previous);
