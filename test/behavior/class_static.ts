class Registry {
  static total = 0;
  static readonly limit = 3;
  static names: string[] = [];
  static add(name: string): boolean {
    if (Registry.total >= Registry.limit) {
      return false;
    }
    Registry.total++;
    Registry.names.push(name);
    return true;
  }
  static create(): Registry {
    Registry.add("created");
    return new Registry();
  }
  size(): number { return Registry.total; }
}
class Special extends Registry {}
console.log(Registry.add("a"), Special.add("b"));
using made = Registry.create();
console.log(made.size(), Registry.add("late"), Registry.names.join());
Registry.total = 0;
console.log(Special.total, made.size());
free(Registry.names);
