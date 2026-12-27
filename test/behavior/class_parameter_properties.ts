class User {
  id: number;
  constructor(public name: string, private age: number, readonly code = 7) {
    this.id = age * 2;
    this.age++;
  }
  older(): number { return this.age; }
}
using user = new User("ann", 30);
using other = new User("bob", 40, 9);
console.log(user.name, user.older(), user.code, user.id);
console.log(other.name, other.older(), other.code, other.id);
user.name = "eve";
console.log(user.name);
