interface Address {
  city: string;
  zip?: string;
}

interface Person {
  name: string;
  address?: Address;
  age: number | null;
}

class Animal {
  name: string;
  constructor(name: string) {
    this.name = name;
  }
  speak(): string {
    return "...";
  }
}

class Dog extends Animal {
  tricks = 3;
  speak(): string {
    return "woof";
  }
}

class Cat extends Animal {
  lives = 9;
  nickname?: string;
  speak(): string {
    return "meow";
  }
}

function inspect(animal: Animal | null): string {
  if (animal instanceof Dog) {
    return "dog " + animal.tricks;
  }
  if (animal instanceof Cat) {
    return "cat " + animal.lives;
  }
  if (animal === null) {
    return "none";
  }
  return "animal " + animal.name;
}

function greet(name: string, greeting?: string): string {
  if (greeting === undefined) {
    return "Hi " + name;
  }
  return greeting + " " + name;
}

function city(person: Person | null): string {
  return person?.address?.city ?? "unknown";
}

interface Fish {
  swim: number;
}

interface Bird {
  fly: number;
}

function move(pet: Fish | Bird): number {
  if ("swim" in pet) {
    return pet.swim;
  }
  return pet.fly;
}

using arena = createArena();
const previous = setAllocator(arena);

const ada: Person = { name: "Ada", address: { city: "London", zip: "W1" }, age: null };
const bob: Person = { name: "Bob", age: 0 };
console.log(city(ada), city(bob), city(null));
console.log(ada.address?.zip, ada.address?.zip?.length, bob.address?.zip?.length);
console.log(ada.age ?? 36, bob.age ?? 36, bob.age || 50);
ada.age ??= 41;
bob.age ??= 41;
console.log(ada.age, bob.age);
bob.age ||= 7;
console.log(bob.age, ada.address!.city);
if (ada.address?.city === "London") {
  console.log("found", ada.address.zip);
}

const animals: (Animal | null)[] = [new Dog("Rex"), new Cat("Tom"), new Animal("It"), null];
for (const animal of animals) {
  console.log(inspect(animal), animal?.speak(), animal?.name ?? "nobody");
}
const tom = new Cat("Tom");
console.log(tom.nickname, tom.nickname ?? "no nickname");
tom.nickname = "Tommy";
console.log(tom.nickname.length);

console.log(greet("Ada"));
console.log(greet("Ada", "Dear"));
console.log(move({ swim: 4 }), move({ fly: 9 }));

let count: number | null = null;
for (let index = 0; index < 3; index++) {
  if (count === null) {
    count = 10;
  } else {
    count += index;
    count++;
  }
}
console.log(count);

let text: string | undefined;
text ??= "first";
text ??= "second";
text &&= text + "!";
console.log(text);

function apply(callback: ((value: number) => number) | undefined): number {
  return callback?.(20) ?? -1;
}
console.log(apply((value) => value + 1), apply(undefined));
setAllocator(previous);
