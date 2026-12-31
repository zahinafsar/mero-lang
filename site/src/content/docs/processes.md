---
title: Programs and signals
description: Arguments, environment variables, exit codes, other programs and signals.
---

## Arguments and exit codes

```ts
import { args, exit } from "trust:process";

if (args.length === 0) {
  console.error("Usage: greet <name>");
  exit(1);
}
console.log("hello", args[0]);
```

`args` holds only the arguments, not the program name. With `trust run`, write them after `--`:

```sh
trust run greet.ts -- Ann
```

`exit` stops the program at once. `defer`, `using` and `finally` do not run.

## Environment

`getEnv(name)` returns the value, or `undefined` if the variable is not set. There are also `setEnv`, `removeEnv` and `envNames`.

`currentDirectory()`, `changeDirectory(path)`, `executablePath()` and `processId()` describe the running program.

## Running another program

`run` waits until the program ends:

```ts
import { run } from "trust:process";

using result = run("/bin/echo", ["hi there"]);
console.log(result.code, result.stdout.trim());
```

```text
0 hi there
```

The arguments go to the program as they are. No shell is involved, so spaces and quotes need no care. A program that ends with an error code does not throw: check `code` or `isSuccess`. One that cannot be started throws a `SystemError`.

The third argument takes `directory`, `env`, `input` (text for its standard input), and `stdout` and `stderr`, which are `"pipe"`, `"inherit"` or `"ignore"`. `env` adds to the current variables.

`spawn` returns a `ChildProcess` right away:

```ts
import { spawn } from "trust:process";

using child = spawn("/bin/cat", [], { stdin: "pipe", stdout: "pipe" });
child.stdin!.writeLine("one");
child.stdin!.close();
for (const line of child.stdout!.lines()) {
  console.log(line);
}
console.log(child.wait());
```

```text
one
0
```

`child.kill()` sends it a signal. Here the streams are inherited unless you ask for a pipe.

## Signals

A program asks for signals instead of being interrupted by them:

```ts
import { receivedSignal, watchSignal } from "trust:process";
import { sleep } from "trust:time";

watchSignal("SIGINT");
let ticks = 0;
while (receivedSignal() === null && ticks < 3) {
  sleep(10);
  ticks++;
}
console.log("cleaning up");
```

`receivedSignal()` returns the next signal that arrived, or `null`. `waitForSignal()` waits for one. A watched signal also ends a `sleep` or a read that is waiting. `ignoreSignal` and `resetSignal` change the reaction to a signal, and `kill(process, signal)` sends one.
