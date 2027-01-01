interface Named {
  name: string;
}

interface Speaker extends Named {
  speak(): string;
}

class Dog implements Speaker {
  constructor(public name: string) {}

  speak(): string {
    return "woof";
  }
}

function introduce(speaker: Speaker): void {
  console.log(speaker.name, "says", speaker.speak());
}

function greet(value: Named): void {
  console.log("hello", value.name);
}

using rex = new Dog("Rex");
introduce(rex);

using city = { name: "Dhaka", people: 10300000 };
greet(city);
