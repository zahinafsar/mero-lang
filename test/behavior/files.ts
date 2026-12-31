import {
  appendFile, copyFile, exists, isDirectory, isFile, makeDirectories, makeDirectory, makeLink, openAppend, openRead,
  openWrite, readBytes, readDirectory, readFile, readLink, removeAll, removeDirectory, removeFile, rename, setMode,
  stat, statLink, SystemError, writeBytes, writeFile,
} from "trust:fs";

writeFile("a.txt", "one\ntwo\r\nthree");
appendFile("a.txt", "!");
console.log(readFile("a.txt"));
const info = stat("a.txt");
console.log(info.size, info.isFile, info.isDirectory, info.kind, info.modified > 1700000000000);
free(info);
setMode("a.txt", 0o600);
const changed = stat("a.txt");
console.log(changed.mode & 0o777);
free(changed);

const reader = openRead("a.txt");
for (const line of reader.lines()) {
  console.log(`[${line}]`);
}
reader.seek(4);
const line = reader.readLine();
console.log(line);
if (line !== null) {
  free(line);
}
reader.close();
free(reader);

const writer = openWrite("b.txt");
for (let index = 0; index < 5000; index++) {
  writer.write(`${index},`);
}
writer.close();
free(writer);
const more = openAppend("b.txt");
more.writeLine("end");
more.close();
free(more);
const text = readFile("b.txt");
console.log(text.length, text.endsWith("4999,end\n"));
free(text);

const bytes: unumber8[] = [0, 255, 10, 13];
writeBytes("c.bin", bytes.view());
free(bytes);
const again = readBytes("c.bin");
console.log(again.join(" "));
free(again);

makeDirectory("d");
makeDirectories("d/e/f");
makeDirectories("d/e/f");
copyFile("a.txt", "d/copy.txt");
rename("c.bin", "d/moved.bin");
makeLink("copy.txt", "d/link");
console.log(exists("c.bin"), isFile("d/moved.bin"), isDirectory("d/e"), isFile("d/link"), exists("missing"));
console.log(readLink("d/link"));
const link = statLink("d/link");
console.log(link.isLink);
free(link);
const listing = readDirectory("d");
for (const entry of listing.entries) {
  console.log(entry.name, entry.kind);
}
free(listing);
removeFile("d/link");
try {
  removeDirectory("d");
} catch (error) {
  console.log(error.message);
}
removeAll("d");
console.log(exists("d"));

try {
  free(readFile("missing.txt"));
} catch (error) {
  console.log(error.name, error.message);
  if (error instanceof SystemError) {
    console.log(error.code);
  }
}
writeFile("empty", "");
console.log(readFile("empty").length);
