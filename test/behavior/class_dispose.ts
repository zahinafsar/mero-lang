class File {
  constructor(protected name: string) { console.log("open", name); }
  dispose(): void { console.log("close", this.name); }
}
class Log extends File {
  lines: string[] = [];
  dispose(): void {
    free(this.lines);
    super.dispose();
    console.log("log closed");
  }
}
interface Sized { size: number }
class Bag { size = 1; dispose(): void { console.log("bag closed"); } }
class Plain { size = 2; }
function work(): number {
  using first = new File("a");
  using second = new Log("b");
  second.lines.push("text");
  return second.lines.length;
}
console.log(work());
const kept: File = new Log("c");
free(kept);
const sized: Sized = new Bag();
console.log(sized.size);
free(sized);
const plain: Sized = new Plain();
free(plain);
for (let i = 0; i < 2; i++) {
  using each = new File("loop");
  if (i === 0) {
    continue;
  }
  console.log("second time");
}
