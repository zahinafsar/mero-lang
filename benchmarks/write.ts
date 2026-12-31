import { openWrite, removeFile, temporaryDirectory } from "trust:fs";

const path = `${temporaryDirectory()}/trust-benchmark-write.txt`;
const writer = openWrite(path);
for (let i: number32 = 0; i < 20000000; i++) {
  writer.writeLine(`line ${i}`);
}
writer.close();
free(writer);
removeFile(path);
free(path);
