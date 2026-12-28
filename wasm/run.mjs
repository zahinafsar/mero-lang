import { readFileSync, writeSync } from "node:fs";
import { runProgram } from "../site/src/playground/program.ts";

const descriptors = { stdout: 1, stderr: 2 };

process.exitCode = await runProgram(readFileSync(process.argv[2]), (stream, bytes) => {
  let offset = 0;
  while (offset < bytes.length) {
    try {
      offset += writeSync(descriptors[stream], bytes, offset);
    } catch (error) {
      if (error.code !== "EAGAIN") {
        throw error;
      }
    }
  }
});
