import { kill, processId, receivedSignal, resetSignal, waitForSignal, watchSignal } from "trust:process";
import { now, sleep } from "trust:time";

watchSignal("SIGUSR1");
console.log(receivedSignal());
kill(processId(), "SIGUSR1");
console.log(receivedSignal(), receivedSignal());
kill(processId(), "SIGUSR1");
console.log(waitForSignal());
resetSignal("SIGUSR1");
const start = now();
console.log(sleep(20));
const passed = now() - start;
console.log(passed >= 19, passed < 5000);
