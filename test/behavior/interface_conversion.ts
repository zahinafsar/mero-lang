interface Named { name: string }
interface Sized { size: number }
interface Item extends Named, Sized { kind: string }
interface Speaker { speak(times: number): string }
class Dog implements Named, Speaker {
  name: string;
  age: number = 3;
  constructor(name: string) { this.name = name; }
  speak(times: number): string {
    this.age += times;
    return "woof";
  }
}
class Robot implements Speaker {
  speak(times: number): string {
    if (times > 1) {
      return "beep beep";
    }
    return "beep";
  }
}
function rename(value: Named, name: string): void {
  value.name = name;
}
function describe(value: Named): string {
  return value.name;
}
using dog = new Dog("Rex");
using robot = new Robot();
using item: Item = { kind: "box", size: 4, name: "crate" };
using extra = { id: 1, zeta: 2, name: "extra", more: "m" };
console.log(describe(dog), describe(item), describe(extra));
rename(dog, "Max");
rename(item, "bag");
rename(extra, "changed");
console.log(dog.name, item.name, extra.name, extra.id, extra.zeta, extra.more);
const speakers: Speaker[] = [dog, robot, dog];
for (const speaker of speakers) {
  console.log(speaker.speak(2));
}
console.log(dog.age, speakers[0] === speakers[2], speakers[0] === speakers[1]);
free(speakers);
const sized: Sized = item;
const again: Item = item;
console.log(sized.size, again === item);
function narrow(value: Item): Named {
  return value;
}
console.log(narrow(item).name);
