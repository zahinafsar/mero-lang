const path = require("node:path");
const os = require("node:os");
const fs = require("node:fs/promises");
const { execFile } = require("node:child_process");
const vscode = require("vscode");
const { LanguageClient } = require("vscode-languageclient/node");

let client;

const programPath = () => vscode.workspace.getConfiguration("trust").get("path");

const start = async () => {
  const run = { command: programPath(), args: ["lsp"] };
  client = new LanguageClient("trust", "trust", run, {
    documentSelector: [{ scheme: "file", language: "trust" }],
    synchronize: { fileEvents: vscode.workspace.createFileSystemWatcher("**/*.{tr,ts}") },
  });
  try {
    await client.start();
  } catch {
    client = undefined;
    const answer = await vscode.window.showErrorMessage(
      `Could not start "${run.command} lsp". Install trust or set its path.`,
      "Open Settings",
    );
    if (answer === "Open Settings") {
      await vscode.commands.executeCommand("workbench.action.openSettings", "trust.path");
    }
  }
};

const stop = async () => {
  const running = client;
  client = undefined;
  if (running) {
    await running.stop();
  }
};

const restart = async () => {
  await stop();
  await start();
};

const savedFile = async () => {
  const editor = vscode.window.activeTextEditor;
  if (!editor || editor.document.languageId !== "trust") {
    return undefined;
  }
  if (!(await editor.document.save()) && editor.document.isDirty) {
    return undefined;
  }
  return editor.document.uri;
};

const folderOf = (uri) => {
  const folder = vscode.workspace.getWorkspaceFolder(uri);
  if (folder) {
    return folder.uri.fsPath;
  }
  return path.dirname(uri.fsPath);
};

const runFile = async () => {
  const uri = await savedFile();
  if (!uri) {
    return;
  }
  const run = new vscode.ProcessExecution(programPath(), ["run", uri.fsPath], { cwd: folderOf(uri) });
  const task = new vscode.Task({ type: "trust" }, vscode.TaskScope.Workspace, path.basename(uri.fsPath), "trust", run);
  task.presentationOptions = { clear: true, panel: vscode.TaskPanelKind.Shared };
  await vscode.tasks.executeTask(task);
};

const build = (file, output, cwd) => {
  return new Promise((resolve, reject) => {
    execFile(programPath(), ["build", file, "-o", output], { cwd }, (error, _, problems) => {
      if (error) {
        reject(new Error(problems || error.message));
      } else {
        resolve();
      }
    });
  });
};

const debugFile = async (context) => {
  const uri = await savedFile();
  if (!uri) {
    return;
  }
  if (!vscode.extensions.getExtension("vadimcn.vscode-lldb")) {
    const answer = await vscode.window.showErrorMessage("Debugging needs the CodeLLDB extension.", "Show Extension");
    if (answer === "Show Extension") {
      await vscode.commands.executeCommand("workbench.extensions.search", "vadimcn.vscode-lldb");
    }
    return;
  }
  const cwd = folderOf(uri);
  const folder = await fs.mkdtemp(path.join(os.tmpdir(), "trust-"));
  const name = path.basename(uri.fsPath, path.extname(uri.fsPath));
  let program = path.join(folder, name);
  if (process.platform === "win32") {
    program += ".exe";
  }
  try {
    await build(uri.fsPath, program, cwd);
  } catch (error) {
    await vscode.window.showErrorMessage(error.message);
    return;
  }
  const formatter = path.join(context.extensionPath, "trust_lldb.py");
  await vscode.debug.startDebugging(vscode.workspace.getWorkspaceFolder(uri), {
    type: "lldb",
    request: "launch",
    name: `Debug ${name}`,
    program,
    cwd,
    initCommands: [`command script import "${formatter.replaceAll("\\", "/")}"`],
  });
};

const activate = async (context) => {
  context.subscriptions.push(
    vscode.commands.registerCommand("trust.run", runFile),
    vscode.commands.registerCommand("trust.debug", () => debugFile(context)),
    vscode.commands.registerCommand("trust.restart", restart),
    vscode.workspace.onDidChangeConfiguration(async (event) => {
      if (event.affectsConfiguration("trust.path")) {
        await restart();
      }
    }),
  );
  await start();
};

module.exports = { activate, deactivate: stop };
