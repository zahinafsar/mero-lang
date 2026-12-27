class Greeter {
  greet(name: string, mark = "!"): void { console.log("hello", name, mark); }
}
class Loud extends Greeter {
  greet(name: string, mark = "!!!"): void {
    super.greet(name, mark);
    console.log("LOUD");
  }
}
class Plain extends Greeter {
  greet(name: string, mark: string): void { console.log("plain", name); }
}
using a = new Greeter();
using b = new Loud();
using c = new Plain();
const all: Greeter[] = [a, b, c];
for (const greeter of all) {
  greeter.greet("x");
  greeter.greet("y", "?");
}
free(all);
interface Greets { greet(name: string, mark: string): void }
function use(value: Greets): void {
  value.greet("z", ".");
}
use(a);
use(b);
use(c);
