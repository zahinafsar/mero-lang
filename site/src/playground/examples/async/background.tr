import { delay } from "trust:time";

async function report(): Promise<void> {
  await delay(100);
  console.log("in the background");
}

detach(report());
console.log("started");
