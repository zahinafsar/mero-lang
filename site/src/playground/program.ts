export type Stream = "stdout" | "stderr";

type Write = (stream: Stream, bytes: Uint8Array) => void;

interface Program {
  memory: WebAssembly.Memory;
  __stack_pointer: WebAssembly.Global<"i32">;
  _start: () => void;
  trust_flush: () => void;
}

class Exit extends Error {
  code: number;

  constructor(code: number) {
    super("exit");
    this.code = code;
  }
}

const badDescriptor = 8;
const invalidSeek = 70;
const notSupported = 52;
const characterDevice = 2;
const realTimeClock = 0;

const describeTrap = (error: unknown, stackPointer: number) => {
  if (error instanceof RangeError || stackPointer < 1024) {
    return "stack overflow";
  }
  if (error instanceof WebAssembly.RuntimeError && error.message.includes("out of bounds")) {
    return "invalid memory access";
  }
  return String(error);
};

export const runProgram = async (bytes: BufferSource, write: Write) => {
  let program: Program;
  const view = () => new DataView(program.memory.buffer);
  const system: Record<string, (...values: number[]) => number> = {
    proc_exit: (code) => {
      throw new Exit(code);
    },
    clock_time_get: (clock, _precision, address) => {
      let time = Date.now();
      if (clock !== realTimeClock) {
        time = performance.now();
      }
      view().setBigUint64(address, BigInt(Math.round(time * 1000)) * 1000n, true);
      return 0;
    },
    random_get: (address, length) => {
      crypto.getRandomValues(new Uint8Array(program.memory.buffer, address, length));
      return 0;
    },
    fd_close: () => 0,
    fd_seek: () => invalidSeek,
    fd_read: () => badDescriptor,
    fd_fdstat_get: (descriptor, address) => {
      if (descriptor > 2) {
        return badDescriptor;
      }
      new Uint8Array(program.memory.buffer, address, 24).fill(0);
      view().setUint8(address, characterDevice);
      return 0;
    },
    fd_write: (descriptor, vectors, count, result) => {
      if (descriptor !== 1 && descriptor !== 2) {
        return badDescriptor;
      }
      let stream: Stream = "stdout";
      if (descriptor === 2) {
        stream = "stderr";
      }
      let total = 0;
      for (let index = 0; index < count; index++) {
        const address = view().getUint32(vectors + index * 8, true);
        const length = view().getUint32(vectors + index * 8 + 4, true);
        if (length > 0) {
          write(stream, new Uint8Array(program.memory.buffer, address, length).slice());
        }
        total += length;
      }
      view().setUint32(result, total, true);
      return 0;
    },
  };
  const imports: WebAssembly.Imports = {};
  const module = await WebAssembly.compile(bytes);
  for (const { module: group, name } of WebAssembly.Module.imports(module)) {
    imports[group] ??= {};
    imports[group][name] = system[name] ?? (() => notSupported);
  }
  const instance = await WebAssembly.instantiate(module, imports);
  program = instance.exports as unknown as Program;
  const stackTop = program.__stack_pointer.value;
  try {
    program._start();
  } catch (error) {
    if (error instanceof Exit) {
      return error.code;
    }
    const reason = describeTrap(error, program.__stack_pointer.value);
    program.__stack_pointer.value = stackTop;
    program.trust_flush();
    write("stderr", new TextEncoder().encode(`panic: ${reason}\n`));
    return 1;
  }
  return 0;
};
