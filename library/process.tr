import { Reader, SystemError, Writer, checkFailure, readerFor, writerFor } from "trust:system";

export { LineIterator, Reader, SystemError, Writer } from "trust:system";

declare function takeFailure(): number32;
declare function programArguments(): string[];
declare function findExecutablePath(): string;
declare function hasVariable(name: string): boolean;
declare function readVariable(name: string): string;
declare function changeVariable(name: string, value: string, removes: boolean): void;
declare function listVariables(): string[];
declare function exitProcess(code: number32): never;
declare function findProcessId(): number;
declare function findCurrentDirectory(): string;
declare function enterDirectory(path: string): void;
declare function signalNumber(name: string): number32;
declare function signalText(number: number32): string;
declare function handleSignal(number: number32, mode: number32): void;
declare function takeSignal(): number32;
declare function awaitSignal(): number32;
declare function sendSignal(process: number, number: number32): void;
declare function spawnProcess(
  program: string,
  values: string[],
  directory: string,
  variables: string[],
  modes: number32,
): number;
declare function takePipe(index: number32): number32;
declare function awaitProcess(process: number): number;
declare function exchangeOutput(input: string): void;
declare function takeOutput(index: number32): string;

export type Signal =
  | "SIGHUP"
  | "SIGINT"
  | "SIGQUIT"
  | "SIGKILL"
  | "SIGUSR1"
  | "SIGUSR2"
  | "SIGPIPE"
  | "SIGALRM"
  | "SIGTERM"
  | "SIGSTOP"
  | "SIGTSTP"
  | "SIGCONT"
  | "SIGCHLD"
  | "SIGWINCH";

export type StreamMode = "inherit" | "pipe" | "ignore";

const noValues: string[] = [];
const noRunOptions: RunOptions = {};
const noSpawnOptions: SpawnOptions = {};

export const args: readonly string[] = programArguments();

export function executablePath(): string {
  return findExecutablePath();
}

export function getEnv(name: string): string | undefined {
  if (!hasVariable(name)) {
    return undefined;
  }
  return readVariable(name);
}

export function setEnv(name: string, value: string): void {
  changeVariable(name, value, false);
  checkFailure("set the environment variable", name);
}

export function removeEnv(name: string): void {
  changeVariable(name, "", true);
  checkFailure("remove the environment variable", name);
}

export function envNames(): string[] {
  return listVariables();
}

export function exit(code: number32 = 0): never {
  exitProcess(code);
}

export function processId(): number {
  return findProcessId();
}

export function currentDirectory(): string {
  const path = findCurrentDirectory();
  checkFailure("find the current directory");
  return path;
}

export function changeDirectory(path: string): void {
  enterDirectory(path);
  checkFailure("change the directory to", path);
}

export function watchSignal(signal: Signal): void {
  handleSignal(signalNumber(signal), 0);
  checkFailure("watch", signal);
}

export function ignoreSignal(signal: Signal): void {
  handleSignal(signalNumber(signal), 1);
  checkFailure("ignore", signal);
}

export function resetSignal(signal: Signal): void {
  handleSignal(signalNumber(signal), 2);
  checkFailure("reset", signal);
}

export function receivedSignal(): Signal | null {
  const number = takeSignal();
  if (number === 0) {
    return null;
  }
  return signalText(number) as Signal;
}

export function waitForSignal(): Signal {
  return signalText(awaitSignal()) as Signal;
}

export function kill(process: number, signal: Signal = "SIGTERM"): void {
  sendSignal(process, signalNumber(signal));
  checkFailure("send", signal);
}

export interface RunOptions {
  directory?: string;
  input?: string;
  env?: Map<string, string>;
  stdout?: StreamMode;
  stderr?: StreamMode;
}

export interface SpawnOptions {
  directory?: string;
  env?: Map<string, string>;
  stdin?: StreamMode;
  stdout?: StreamMode;
  stderr?: StreamMode;
}

function modeOf(mode: StreamMode | undefined, fallback: number32): number32 {
  if (mode === undefined) {
    return fallback;
  }
  if (mode === "pipe") {
    return 1;
  }
  if (mode === "ignore") {
    return 2;
  }
  return 0;
}

function start(
  program: string,
  values: string[],
  directory: string | undefined,
  env: Map<string, string> | undefined,
  modes: number32,
): number {
  const variables: string[] = [];
  defer {
    for (const variable of variables) {
      free(variable);
    }
    free(variables);
  }
  if (env !== undefined) {
    for (const [name, value] of env) {
      variables.push(`${name}=${value}`);
    }
  }
  const process = spawnProcess(program, values, directory ?? "", variables, modes);
  checkFailure("run", program);
  return process;
}

function codeOf(status: number): number {
  if (status < 0) {
    return 128 - status;
  }
  return status;
}

function signalOf(status: number): Signal | null {
  if (status < 0) {
    return signalText(number32(-status)) as Signal;
  }
  return null;
}

export class RunResult {
  readonly code: number;
  readonly signal: Signal | null;
  readonly stdout: string;
  readonly stderr: string;

  constructor(status: number, stdout: string, stderr: string) {
    this.code = codeOf(status);
    this.signal = signalOf(status);
    this.stdout = stdout;
    this.stderr = stderr;
  }

  get isSuccess(): boolean {
    return this.code === 0;
  }

  dispose(): void {
    free(this.stdout);
    free(this.stderr);
  }
}

export function run(program: string, values: string[] = noValues, options: RunOptions = noRunOptions): RunResult {
  let modes = modeOf(options.stdout, 1) * 4 + modeOf(options.stderr, 1) * 16;
  if (options.input !== undefined) {
    modes++;
  }
  const process = start(program, values, options.directory, options.env, modes);
  exchangeOutput(options.input ?? "");
  const problem = takeFailure();
  if (problem !== 0) {
    sendSignal(process, 15);
    awaitProcess(process);
    takeFailure();
    throw new SystemError(`cannot finish '${program}': a signal arrived`, "EINTR");
  }
  const status = awaitProcess(process);
  checkFailure("wait for", program);
  return new RunResult(status, takeOutput(0), takeOutput(1));
}

export class ChildProcess {
  readonly id: number;
  readonly stdin: Writer | null;
  readonly stdout: Reader | null;
  readonly stderr: Reader | null;
  private status: number = 0;
  private isFinished: boolean = false;

  constructor(id: number, stdin: Writer | null, stdout: Reader | null, stderr: Reader | null) {
    this.id = id;
    this.stdin = stdin;
    this.stdout = stdout;
    this.stderr = stderr;
  }

  wait(): number {
    if (!this.isFinished) {
      if (this.stdin !== null) {
        this.stdin.close();
      }
      this.status = awaitProcess(this.id);
      checkFailure("wait for the process");
      this.isFinished = true;
    }
    return codeOf(this.status);
  }

  get signal(): Signal | null {
    return signalOf(this.status);
  }

  kill(signal: Signal = "SIGTERM"): void {
    if (!this.isFinished) {
      kill(this.id, signal);
    }
  }

  dispose(): void {
    if (this.stdin !== null) {
      free(this.stdin);
    }
    if (this.stdout !== null) {
      free(this.stdout);
    }
    if (this.stderr !== null) {
      free(this.stderr);
    }
    if (!this.isFinished) {
      awaitProcess(this.id);
      takeFailure();
    }
  }
}

function readerOf(descriptor: number32): Reader | null {
  if (descriptor < 0) {
    return null;
  }
  return readerFor(descriptor);
}

export function spawn(program: string, values: string[] = noValues, options: SpawnOptions = noSpawnOptions): ChildProcess {
  const modes = modeOf(options.stdin, 0) + modeOf(options.stdout, 0) * 4 + modeOf(options.stderr, 0) * 16;
  const process = start(program, values, options.directory, options.env, modes);
  let input: Writer | null = null;
  const inputPipe = takePipe(0);
  if (inputPipe >= 0) {
    input = writerFor(inputPipe);
  }
  return new ChildProcess(process, input, readerOf(takePipe(1)), readerOf(takePipe(2)));
}
