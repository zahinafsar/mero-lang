import { openRead } from "trust:fs";
import { stdin } from "trust:io";
import { args, exit } from "trust:process";

interface Counts {
  lines: number32;
  words: number32;
  bytes: number32;
}

function count(lines: Iterable<string>): Counts {
  const counts: Counts = { lines: 0, words: 0, bytes: 0 };
  for (const line of lines) {
    counts.lines++;
    counts.bytes += line.length + 1;
    const words = line.match(/\S+/g);
    if (words) {
      counts.words += words.length;
      free(words);
    }
  }
  return counts;
}

function report(counts: Counts, name: string): void {
  console.log(`${counts.lines} lines, ${counts.words} words, ${counts.bytes} bytes  ${name}`);
}

if (args.length === 0) {
  using lines = stdin.lines();
  using counts = count(lines);
  report(counts, "standard input");
}

let hasFailed = false;
for (const path of args) {
  try {
    using reader = openRead(path);
    using lines = reader.lines();
    using counts = count(lines);
    report(counts, path);
  } catch (error) {
    console.error(error.message);
    hasFailed = true;
  }
}
if (hasFailed) {
  exit(1);
}
