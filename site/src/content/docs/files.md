---
title: Files and paths
description: Reading and writing files, folders, paths and the standard streams.
---

The library comes in modules whose names start with `trust:`. Import what you need:

```ts
import { readFile, writeFile } from "trust:fs";

writeFile("note.txt", "hello\n");
using text = readFile("note.txt");
console.log(text.trim());
```

Every call waits until it is done. A module you do not import adds nothing to your program.

## Whole files

| Function | Does |
|---|---|
| `readFile(path)`, `writeFile(path, text)`, `appendFile(path, text)` | Text |
| `readBytes(path)`, `writeBytes(path, bytes)` | `unumber8` values |
| `exists(path)`, `isFile(path)`, `isDirectory(path)` | `true` or `false`, never an error |
| `stat(path)`, `statLink(path)` | A `FileInfo` with `kind`, `size`, `modified` and `mode` |
| `copyFile(from, to)`, `rename(from, to)`, `removeFile(path)` | |
| `makeLink(target, path)`, `readLink(path)`, `realPath(path)`, `setMode(path, mode)` | |

## Line by line

For large files, open a reader. It keeps only a small part of the file in memory:

```ts
import { openRead, openWrite } from "trust:fs";

using writer = openWrite("numbers.txt");
for (let i: number32 = 1; i <= 3; i++) {
  writer.writeLine(`${i}`);
}
writer.close();

let sum = 0;
using reader = openRead("numbers.txt");
for (const line of reader.lines()) {
  sum += Number(line);
}
console.log(sum);
```

```text
6
```

A `line` from `lines()` is only valid until the next one is read. To keep it, copy it with `String(line)`. Debug builds stop with a panic if you use an old line.

- A reader has `lines()`, `readLine()`, `readAll()`, `read(buffer)`, `seek(position)` and `close()`. `readLine()` returns `null` at the end.
- A writer has `write(text)`, `writeLine(text)`, `writeBytes(bytes)`, `flush()` and `close()`. `openAppend` adds to the end of a file.

A writer collects text and writes it in larger blocks. Call `close()` yourself to find out if the last write failed.

## Folders

```ts
import { makeDirectories, readDirectory, removeAll, writeFile } from "trust:fs";

makeDirectories("out/logs");
writeFile("out/a.txt", "a");
using listing = readDirectory("out");
for (const entry of listing.entries) {
  console.log(entry.name, entry.kind);
}
removeAll("out");
```

```text
a.txt file
logs directory
```

There are also `makeDirectory`, `removeDirectory` for an empty folder, `temporaryDirectory` and `makeTemporaryDirectory`.

## Paths

```ts
import { basename, extname, join } from "trust:path";

using path = join("src", "../lib", "main.ts");
console.log(path, basename(path), extname(path));
```

```text
lib/main.ts main.ts .ts
```

`trust:path` has `join`, `resolve`, `normalize`, `relative`, `dirname`, `basename`, `extname` and `isAbsolute`. `dirname`, `basename` and `extname` point into the path you pass, so they need no memory.

## Standard input and output

```ts
import { stdin, stdout } from "trust:io";

for (const line of stdin.lines()) {
  stdout.writeLine(line);
}
```

`stdin` is a reader. `stdout` and `stderr` are writers. All three have `isTerminal`, and the writers have `columns`, the width of the terminal.

`console.error` and `console.warn` print to standard error. `console.info` and `console.debug` work like `console.log`.

## Errors

A failed call throws a `SystemError`. Its `code` is a short name such as `ENOENT`:

```ts
import { readFile, SystemError } from "trust:fs";

try {
  using text = readFile("missing.txt");
  console.log(text);
} catch (error) {
  console.log(error.message);
  if (error instanceof SystemError && error.code === "ENOENT") {
    console.log("create it first");
  }
}
```

```text
cannot read 'missing.txt': No such file or directory
create it first
```
