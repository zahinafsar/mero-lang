enum Color { Red, Green, Blue }
enum Level { Low = 1, Middle = 5, High, Top = High * 2, Negative = -3 }
enum Mode { On = "on", Off = "off" }
const enum Flag { None = 0, A = 1 << 0, B = 1 << 1, Both = A | B }
let color = Color.Green;
console.log(color, Color.Blue, color === Color.Green, color !== Color.Red);
color = Color.Blue;
console.log(color, color + 1, color > Color.Red);
console.log(Level.Low, Level.Middle, Level.High, Level.Top, Level.Negative);
let mode: Mode = Mode.On;
console.log(mode, mode === Mode.On);
mode = Mode.Off;
console.log(mode, `mode is ${mode} and ${color}`);
console.log(Flag.Both, Flag.Both & Flag.A, Flag.None);
using colors = [Color.Red, Color.Blue];
console.log(colors.length, colors[1], colors[1] === color);
using names = ["r", "g", "b"];
console.log(names[color]);
interface Car { color: Color; mode: Mode }
using car: Car = { color: Color.Red, mode: Mode.Off };
car.color = Color.Green;
console.log(car.color, car.mode);
class Light { state = Mode.Off; toggle(): Mode {
  if (this.state === Mode.On) { this.state = Mode.Off; } else { this.state = Mode.On; }
  return this.state;
} }
using light = new Light();
console.log(light.toggle(), light.toggle());
if (Color.Red) { console.log("no"); } else { console.log("zero is falsy"); }
