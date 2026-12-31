import { openRead, openWrite, removeFile, temporaryDirectory } from "trust:fs";

const path = `${temporaryDirectory()}/trust-benchmark-read.txt`;
const writer = openWrite(path);
for (let i: number32 = 0; i < 1000000; i++) {
  writer.writeLine(`line ${i}`);
}
writer.close();
free(writer);

let lines: number64 = 0;
let total: number64 = 0;
for (let round: number32 = 0; round < 30; round++) {
  using reader = openRead(path);
  for (const line of reader.lines()) {
    lines++;
    total += line.length;
  }
}
console.log(lines, total);
removeFile(path);
free(path);
