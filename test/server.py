import json
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent

SHAPES = """export interface Shape {
  width: number;
  height: number;
}

export function area(shape: Shape): number {
  return shape.width * shape.height;
}
"""

MAIN = """import { area, Shape } from "./shapes";

const width = 3;
const shape: Shape = { width, height: 4 };
defer free(shape);
console.log("é𝒳", area(shape), width);
"""


class Client:
    def __init__(self, compiler, folder):
        self.folder = folder
        self.process = subprocess.Popen([compiler, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.count = 0
        self.problems = {}

    def send(self, message):
        body = json.dumps({"jsonrpc": "2.0", **message}).encode()
        self.process.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.process.stdin.flush()

    def receive(self):
        length = 0
        while True:
            line = self.process.stdout.readline()
            if not line:
                raise AssertionError("the server stopped")
            if line == b"\r\n":
                return json.loads(self.process.stdout.read(length))
            length = int(line.split(b":")[1])

    def notify(self, method, parameters):
        self.send({"method": method, "params": parameters})

    def ask(self, method, parameters):
        self.count += 1
        self.send({"id": self.count, "method": method, "params": parameters})
        while True:
            message = self.receive()
            if message.get("id") == self.count:
                return message
            self.keep(message)

    def keep(self, message):
        parameters = message["params"]
        self.problems[parameters["uri"]] = [
            (entry["range"]["start"]["line"], entry["severity"], entry["message"]) for entry in parameters["diagnostics"]
        ]

    def uri(self, name):
        return (self.folder / name).as_uri()

    def open(self, name, text):
        self.notify(
            "textDocument/didOpen",
            {"textDocument": {"uri": self.uri(name), "languageId": "mero", "version": 1, "text": text}},
        )

    def change(self, name, text):
        self.notify(
            "textDocument/didChange",
            {"textDocument": {"uri": self.uri(name), "version": 2}, "contentChanges": [{"text": text}]},
        )

    def wait_for_problems(self, name):
        self.problems.pop(self.uri(name), None)
        while self.uri(name) not in self.problems:
            self.keep(self.receive())
        return self.problems[self.uri(name)]

    def at(self, name, text, needle, shift=0, **more):
        before = text[: text.index(needle) + shift]
        line = before.count("\n")
        column = len(before.rsplit("\n", 1)[-1].encode("utf-16-le")) // 2
        return {
            "textDocument": {"uri": self.uri(name)},
            "position": {"line": line, "character": column},
            **more,
        }


def apply(text, edits):
    lines = text.split("\n")
    for edit in sorted(edits, key=lambda entry: entry["range"]["start"]["line"] * 10000 + entry["range"]["start"]["character"], reverse=True):
        start = edit["range"]["start"]
        end = edit["range"]["end"]
        line = lines[start["line"]].encode("utf-16-le")
        line = line[: start["character"] * 2] + edit["newText"].encode("utf-16-le") + line[end["character"] * 2 :]
        lines[start["line"]] = line.decode("utf-16-le")
    return "\n".join(lines)


def equal(actual, expected):
    if actual != expected:
        raise AssertionError(f"expected {expected!r}\n     got {actual!r}")


def names(answer):
    return {entry["label"] for entry in answer["result"]}


def run(compiler, folder):
    (folder / "shapes.mero").write_text(SHAPES)
    (folder / "main.mero").write_text(MAIN)
    client = Client(compiler, folder)
    answer = client.ask("initialize", {"workspaceFolders": [{"uri": folder.as_uri(), "name": "test"}]})
    equal(answer["result"]["capabilities"]["hoverProvider"], True)
    client.notify("initialized", {})

    client.open("main.mero", MAIN)
    equal(client.wait_for_problems("main.mero"), [])
    client.change("main.mero", MAIN + 'const wrong: number = "x";\nlet unused = 1;\n')
    problems = client.wait_for_problems("main.mero")
    equal([entry[:2] for entry in problems], [(6, 1)])
    client.change("main.mero", MAIN + "const unused = 1;\n")
    equal(client.wait_for_problems("main.mero"), [(6, 2, "the variable 'unused' is never used")])
    client.change("main.mero", MAIN)
    equal(client.wait_for_problems("main.mero"), [])

    hover = client.ask("textDocument/hover", client.at("main.mero", MAIN, "area(shape)", 2))
    equal("area" in hover["result"]["contents"]["value"] and "number" in hover["result"]["contents"]["value"], True)
    hover = client.ask("textDocument/hover", client.at("main.mero", MAIN, "width);"))
    equal(hover["result"]["range"]["start"]["character"], 32)

    places = client.ask("textDocument/definition", client.at("main.mero", MAIN, "area(shape)"))["result"]
    equal([(place["uri"], place["range"]["start"]["line"]) for place in places], [(client.uri("shapes.mero"), 5)])

    places = client.ask(
        "textDocument/references", client.at("main.mero", MAIN, "area(shape)", context={"includeDeclaration": True})
    )["result"]
    equal(sorted((place["uri"][-9:], place["range"]["start"]["line"]) for place in places), [("apes.mero", 5), ("main.mero", 0), ("main.mero", 5)])

    def rename(name, text, needle, wanted, shift=0):
        answer = client.ask("textDocument/rename", client.at(name, text, needle, shift, newName=wanted))
        if "error" in answer:
            return answer["error"]["message"]
        changes = answer["result"]["changes"]
        return [apply(text, changes.get(client.uri(name), [])) for name, text in (("main.mero", MAIN), ("shapes.mero", SHAPES))]

    equal(
        rename("main.mero", MAIN, "width = 3", "size"),
        [MAIN.replace("width = 3", "size = 3").replace("{ width,", "{ width: size,").replace("width);", "size);"), SHAPES],
    )
    client.open("shapes.mero", SHAPES)
    client.wait_for_problems("shapes.mero")
    equal(
        rename("shapes.mero", SHAPES, "width: number", "across"),
        [MAIN.replace("{ width,", "{ across: width,"), SHAPES.replace("width", "across")],
    )
    equal(rename("main.mero", MAIN, "area(shape)", "surface"), [MAIN.replace("area", "surface"), SHAPES.replace("area", "surface")])
    equal(rename("main.mero", MAIN, "width = 3", "shape"), "'shape' would break the program, the name may be taken")
    equal(rename("main.mero", MAIN, "width = 3", "if"), "'if' cannot be used as a name")
    equal(rename("main.mero", MAIN, "log(", "print"), "there is no name to change here")

    for added in ("shape.", "shape.wi", "console.log(shape.", "if (shape.", "const taken = shape."):
        text = MAIN + added
        client.change("main.mero", text)
        found = names(client.ask("textDocument/completion", client.at("main.mero", text, MAIN, len(text))))
        equal(found, {"width", "height"})
    text = MAIN + "ar"
    client.change("main.mero", text)
    found = names(client.ask("textDocument/completion", client.at("main.mero", text, MAIN, len(text))))
    equal({"area", "shape", "console", "const"} - found, set())

    client.change("main.mero", "const  a=1\nconsole.log( a )\n")
    edits = client.ask("textDocument/formatting", {"textDocument": {"uri": client.uri("main.mero")}})["result"]
    equal(edits[0]["newText"], "const a = 1\nconsole.log(a)\n")
    client.change("main.mero", "const = 1\n")
    equal("error" in client.ask("textDocument/formatting", {"textDocument": {"uri": client.uri("main.mero")}}), True)

    equal(client.ask("shutdown", None)["result"], None)
    client.send({"method": "exit"})
    equal(client.process.wait(10), 0)


def main():
    compiler = ROOT / "build/mero"
    if len(sys.argv) > 1:
        compiler = pathlib.Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as folder:
        run(compiler, pathlib.Path(folder).resolve())
    print("language server: passed")


main()
