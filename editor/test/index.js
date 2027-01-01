const assert = require("node:assert");
const path = require("node:path");
const vscode = require("vscode");

const until = async (check) => {
  for (let count = 0; count < 100; count++) {
    const value = await check();
    if (value) {
      return value;
    }
    await new Promise((resolve) => setTimeout(resolve, 100));
  }
  throw new Error(`timed out: ${check}`);
};

const run = async () => {
  const folder = vscode.workspace.workspaceFolders[0].uri;
  const uri = vscode.Uri.joinPath(folder, "main.mero");
  const document = await vscode.workspace.openTextDocument(uri);
  const editor = await vscode.window.showTextDocument(document);
  assert.equal(document.languageId, "mero");

  const problems = await until(() => {
    const found = vscode.languages.getDiagnostics(uri);
    return found.length > 0 && found;
  });
  assert.deepEqual(
    problems.map((problem) => problem.message),
    ["the variable 'unused' is never used"],
  );

  const at = document.positionAt(document.getText().indexOf("double(") + 2);
  const hovers = await vscode.commands.executeCommand("vscode.executeHoverProvider", uri, at);
  assert.match(hovers[0].contents[0].value, /function double/);
  const places = await vscode.commands.executeCommand("vscode.executeDefinitionProvider", uri, at);
  assert.equal(path.basename(places[0].uri.fsPath), "math.mero");
  const list = await vscode.commands.executeCommand("vscode.executeCompletionItemProvider", uri, new vscode.Position(6, 8), ".");
  assert.ok(list.items.some((item) => item.label === "log"));
  const change = await vscode.commands.executeCommand("vscode.executeDocumentRenameProvider", uri, at, "twice");
  assert.equal(change.entries().length, 2);

  await vscode.commands.executeCommand("editor.action.formatDocument");
  assert.match(document.getText(), /^const unused = 1;$/m);

  const tokens = await vscode.commands.executeCommand("_workbench.captureSyntaxTokens", uri);
  const scopeOf = (text) => tokens.find((token) => token.c === text).t;
  assert.match(scopeOf("defer"), /keyword\.control\.mero/);
  assert.match(scopeOf("number32"), /support\.type/);
  assert.match(scopeOf("const"), /storage\.type/);

  if (vscode.extensions.getExtension("vadimcn.vscode-lldb")) {
    editor.selection = new vscode.Selection(7, 0, 7, 0);
    vscode.debug.addBreakpoints([new vscode.SourceBreakpoint(new vscode.Location(uri, new vscode.Position(7, 0)))]);
    await vscode.commands.executeCommand("mero.debug");
    const session = await until(() => vscode.debug.activeDebugSession);
    const frame = await until(async () => {
      try {
        const { threads } = await session.customRequest("threads");
        const { stackFrames } = await session.customRequest("stackTrace", { threadId: threads[0].id });
        return stackFrames[0];
      } catch {
        return undefined;
      }
    });
    assert.equal(frame.line, 8);
    const { scopes } = await session.customRequest("scopes", { frameId: frame.id });
    const names = [];
    for (const scope of scopes) {
      if (scope.name !== "Registers") {
        const { variables } = await session.customRequest("variables", { variablesReference: scope.variablesReference });
        names.push(...variables.map((variable) => `${variable.name}=${variable.value}`));
      }
    }
    console.log(`debugger: ${names.join(" ")}`);
    await vscode.debug.stopDebugging();
  }
  console.log("editor extension: passed");
};

module.exports = { run };
