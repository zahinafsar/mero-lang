import { run, spawn } from "trust:process";

const listed = run("/bin/echo", ["a b", "$HOME"]);
console.log(listed.code, listed.isSuccess, listed.stdout.trim());
free(listed);
const echoed = run("/bin/cat", [], { input: "typed" });
console.log(echoed.stdout);
free(echoed);
const failed = run("/bin/sh", ["-c", "echo bad >&2; exit 7"]);
console.log(failed.code, failed.isSuccess, failed.stderr.trim());
free(failed);
const place = run("/bin/pwd", [], { directory: "/" });
console.log(place.stdout.trim());
free(place);
const variables = new Map<string, string>([["GREETING", "hi"]]);
const shown = run("/bin/sh", ["-c", "echo $GREETING"], { env: variables });
console.log(shown.stdout.trim());
free(shown);
free(variables);
const killed = run("/bin/sh", ["-c", "kill -TERM $$"]);
console.log(killed.signal, killed.isSuccess);
free(killed);
try {
  free(run("/no/such/program"));
} catch (error) {
  console.log(error.message);
}
const child = spawn("/bin/cat", [], { stdin: "pipe", stdout: "pipe" });
child.stdin!.writeLine("streamed");
child.stdin!.close();
const answer = child.stdout!.readLine();
console.log(answer);
if (answer !== null) {
  free(answer);
}
console.log(child.wait());
free(child);
const sleeper = spawn("/bin/sleep", ["30"]);
sleeper.kill();
sleeper.wait();
console.log(sleeper.signal);
free(sleeper);
const big = run("/bin/sh", ["-c", "yes 123456789 | head -c 1000000"]);
console.log(big.stdout.length);
free(big);
