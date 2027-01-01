import { createDropdown } from "./dropdown";
import { createEditor } from "./editor";
import { examples, firstFile } from "./examples";
import "./layout";
import { hasCompiler, takeCompiler } from "./loader";
import type { CompilerRequest, CompilerResponse, ProgramResponse } from "./messages";
import ProgramWorker from "./program.worker?worker";
import { decode, encode, isFileName, selectShared } from "./share";
import { createTerminal } from "./terminal";
import { createWorkspace } from "./workspace";

interface Job {
  input: string;
  mode: number;
}

const find = <Match extends HTMLElement>(name: string) => {
  const element = document.querySelector<Match>(`[data-${name}]`);
  if (element === null) {
    throw new Error(`the page has no [data-${name}] element`);
  }
  return element;
};

const runButton = find<HTMLButtonElement>("run");
const stopButton = find<HTMLButtonElement>("stop");
const modeSelect = createDropdown(find("mode"));
const newFileForm = find<HTMLFormElement>("new-file");
const newFileInput = newFileForm.querySelector("input") as HTMLInputElement;
const addButton = find<HTMLButtonElement>("add-file");
const status = find("status");
const position = find("position");

const modeOptions = ["", "--release", "--release-fast"];
const usage = "Commands:\n  mero run <file.mero> [--release | --release-fast]\n  ls\n  cat <file>\n  clear\n";
let compiler: Worker | undefined;
let program: Worker | undefined;
let job: Job | undefined;
let isReady = false;

const send = (request: CompilerRequest) => compiler?.postMessage(request);

const forgetLink = () => {
  if (location.hash !== "") {
    history.replaceState(null, "", location.pathname);
  }
};

const editor = createEditor(
  find("editor"),
  () => run(),
  forgetLink,
  (line, column) => {
    position.textContent = `Ln ${line}, Col ${column}`;
  },
);
const workspace = createWorkspace(editor, find("tree"), find("tabs-open"), forgetLink);
const terminal = createTerminal(
  find("terminal"),
  (command) => execute(command),
  () => stop(),
);

const setBusy = (isBusy: boolean) => {
  runButton.hidden = isBusy;
  stopButton.hidden = !isBusy;
  terminal.setBusy(isBusy);
};

const finish = (message: string) => {
  program?.terminate();
  program = undefined;
  job = undefined;
  status.textContent = message;
  setBusy(false);
};

const formatTime = (milliseconds: number) => {
  if (milliseconds < 1000) {
    return `${Math.max(1, Math.round(milliseconds))} ms`;
  }
  return `${(milliseconds / 1000).toFixed(2)} s`;
};

const startProgram = (bytes: Uint8Array<ArrayBuffer>, compileTime: number) => {
  status.textContent = "Running";
  program = new ProgramWorker();
  program.addEventListener("message", ({ data }: MessageEvent<ProgramResponse>) => {
    if (data.kind === "output") {
      for (const chunk of data.chunks) {
        terminal.print(chunk.text, chunk.stream);
      }
    } else if (data.kind === "done") {
      finish(`Exit code ${data.code}, compiled in ${formatTime(compileTime)}, ran in ${formatTime(data.milliseconds)}`);
    } else {
      terminal.print("\nstopped after 512 KB of output\n", "stderr");
      finish("Stopped");
    }
  });
  program.addEventListener("error", (event) => {
    terminal.print(`${event.message}\n`, "stderr");
    finish("The program could not run");
  });
  program.postMessage(bytes, [bytes.buffer]);
};

const showFailure = (message: string) => {
  terminal.print(`${message}\n`, "stderr");
  finish("Compile error");
  const match = /^([^:\n]+):(\d+):(\d+): error: (.*)/.exec(message);
  if (match === null || !workspace.has(match[1])) {
    return;
  }
  workspace.open(match[1]);
  editor.showProblem({ line: Number(match[2]), column: Number(match[3]), message: match[4] });
};

const compile = ({ input, mode }: Job) => {
  status.textContent = "Compiling";
  send({ kind: "compile", files: workspace.read(), input, mode });
};

const startCompiler = () => {
  isReady = false;
  compiler?.terminate();
  if (!hasCompiler) {
    runButton.disabled = true;
    finish("The compiler is missing from this build of the site");
    return;
  }
  const loaded = takeCompiler();
  const { worker } = loaded;
  compiler = worker;
  worker.addEventListener("message", ({ data }: MessageEvent<CompilerResponse>) => {
    if (data.kind === "compiled") {
      startProgram(data.program, data.milliseconds);
    } else if (data.kind === "failed") {
      showFailure(data.message);
    }
  });
  status.textContent = "Loading the compiler";
  loaded.isReady.then(() => {
    if (compiler !== worker) {
      return;
    }
    isReady = true;
    if (job !== undefined) {
      compile(job);
    } else {
      status.textContent = "Ready";
    }
  });
  loaded.crash.then((message) => {
    if (compiler !== worker) {
      return;
    }
    const wasReady = isReady;
    isReady = false;
    worker.terminate();
    compiler = undefined;
    terminal.print(`${message}\n`, "stderr");
    finish("The compiler stopped working");
    if (wasReady) {
      startCompiler();
    }
  });
};

const start = (next: Job) => {
  editor.clearProblems();
  job = next;
  setBusy(true);
  if (compiler === undefined) {
    startCompiler();
  } else if (isReady) {
    compile(next);
  }
};

const runMero = (words: string[]) => {
  const options = words.filter((word) => word.startsWith("-"));
  const inputs = words.filter((word) => !word.startsWith("-"));
  const unknown = options.find((option) => !modeOptions.includes(option));
  if (inputs[0] !== "run" || inputs.length !== 2) {
    terminal.print(usage, "stderr");
  } else if (unknown !== undefined) {
    terminal.print(`unknown option ${unknown}\n`, "stderr");
  } else if (!workspace.has(inputs[1])) {
    terminal.print(`cannot read ${inputs[1]}\n`, "stderr");
  } else if (runButton.disabled) {
    terminal.print("the compiler is missing from this build of the site\n", "stderr");
  } else {
    start({ input: inputs[1], mode: Math.max(0, modeOptions.indexOf(options.at(-1) ?? "")) });
  }
};

function execute(command: string) {
  terminal.echo(command);
  const [name, ...words] = command.split(/\s+/);
  if (name === "mero") {
    runMero(words);
  } else if (name === "ls") {
    terminal.print(`${Object.keys(workspace.read()).sort().join("\n")}\n`);
  } else if (name === "cat") {
    const content = workspace.read()[words[0]];
    if (content === undefined) {
      terminal.print(`cat: ${words[0] ?? ""}: no such file\n`, "stderr");
    } else {
      terminal.print(content);
    }
  } else if (name === "clear") {
    terminal.clear();
  } else if (name === "help") {
    terminal.print(usage);
  } else if (name !== "") {
    terminal.print(`command not found: ${name}\n`, "stderr");
  }
}

function run() {
  if (job === undefined && !runButton.disabled) {
    execute(`mero run ${workspace.current()} ${modeOptions[Number(modeSelect.value)]}`.trim());
  }
}

function stop() {
  const isCompiling = isReady && program === undefined;
  terminal.print("^C\n");
  finish("Stopped");
  if (isCompiling) {
    startCompiler();
  }
}

const closeNewFile = () => {
  newFileForm.hidden = true;
  newFileInput.value = "";
  newFileInput.setCustomValidity("");
};

runButton.addEventListener("click", run);
stopButton.addEventListener("click", stop);
find("clear").addEventListener("click", terminal.clear);

addButton.addEventListener("click", () => {
  newFileForm.hidden = false;
  newFileInput.focus();
});

newFileInput.addEventListener("input", () => newFileInput.setCustomValidity(""));

newFileInput.addEventListener("keydown", (event) => {
  if (event.key === "Escape") {
    closeNewFile();
    addButton.focus();
  }
});

newFileInput.addEventListener("blur", () => {
  if (newFileInput.value === "") {
    closeNewFile();
  }
});

newFileForm.addEventListener("submit", (event) => {
  event.preventDefault();
  let name = newFileInput.value.trim();
  if (!/\.(mero|ts)$/.test(name)) {
    name += ".mero";
  }
  let problem = "";
  if (!isFileName(name)) {
    problem = "Use letters, digits, - and _, with / for folders";
  } else if (workspace.has(name)) {
    problem = "This file already exists";
  }
  newFileInput.setCustomValidity(problem);
  if (newFileInput.reportValidity()) {
    closeNewFile();
    workspace.add(name);
  }
});

find("share").addEventListener("click", async () => {
  const current = workspace.current();
  const code = await encode({ files: selectShared(workspace.read(), current), current, mode: modeSelect.value });
  history.replaceState(null, "", `#${code}`);
  try {
    await navigator.clipboard.writeText(location.href);
    status.textContent = "Link copied";
  } catch {
    status.textContent = "The link is in the address bar";
  }
});

const openShared = async () => {
  if (location.hash === "") {
    return;
  }
  const shared = await decode(location.hash.slice(1));
  if (shared === undefined) {
    terminal.print("this link does not contain a valid program\n", "stderr");
    return;
  }
  if (job !== undefined) {
    stop();
  }
  workspace.load(shared.files, shared.current);
  modeSelect.value = shared.mode;
};

addEventListener("hashchange", openShared);
workspace.load(examples, firstFile);
await openShared();
startCompiler();
if (find("playground").dataset.queued !== undefined) {
  run();
}
