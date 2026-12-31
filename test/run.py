import argparse
import concurrent.futures
import difflib
import pathlib
import shlex
import shutil
import subprocess
import sys
import tempfile

TEST_ROOT = pathlib.Path(__file__).resolve().parent
COMPILER = TEST_ROOT.parent / "build" / "trust"
RUNTIME = TEST_ROOT.parent / "build" / "runtime.o"
SUITES = ["behavior", "errors", "safety", "cli"]
MODES = {"debug": [], "release": ["--release"], "release-fast": ["--release-fast"]}
TIMEOUT_SECONDS = 60


class Failure(Exception):
    pass


class Directive:
    def __init__(self, line, name, words, content):
        self.line = line
        self.name = name
        self.words = words
        self.content = content


def execute(command, directory, given=""):
    try:
        result = subprocess.run(
            [str(part) for part in command],
            cwd=directory,
            input=given.encode("utf-8"),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=TIMEOUT_SECONDS,
        )
    except subprocess.TimeoutExpired:
        raise Failure(f"timed out after {TIMEOUT_SECONDS} seconds: {shlex.join(map(str, command))}")
    except OSError as error:
        raise Failure(f"cannot run {command[0]}: {error}")
    return (
        result.returncode,
        result.stdout.decode("utf-8", "backslashreplace"),
        result.stderr.decode("utf-8", "backslashreplace"),
    )


def expect_text(label, expected, actual):
    if expected == actual:
        return
    difference = difflib.unified_diff(
        expected.splitlines(), actual.splitlines(), "expected", "actual", lineterm=""
    )
    details = "\n".join(difference)
    if not details:
        details = f"expected {expected!r}\nactual   {actual!r}"
    raise Failure(f"wrong {label}\n{details}")


def expect_exit(label, expected, actual, stderr):
    if expected != actual:
        raise Failure(f"{label} exited with {actual} instead of {expected}\n{stderr}".rstrip())


def read_text(path):
    return path.read_bytes().decode("utf-8")


def parse_case(path):
    directives = []
    lines = read_text(path).split("\n")
    index = 0
    while index < len(lines):
        line = lines[index]
        start = index + 1
        index += 1
        if not line.strip():
            continue
        if not line.startswith("#"):
            raise Failure(f"line {start}: expected a directive")
        words = shlex.split(line[1:])
        if not words:
            raise Failure(f"line {start}: expected a directive name")
        content = None
        if words[-1] == "{":
            words.pop()
            collected = []
            while index < len(lines) and lines[index] != "#}":
                collected.append(lines[index] + "\n")
                index += 1
            if index == len(lines):
                raise Failure(f"line {start}: this block is never closed")
            index += 1
            content = "".join(collected)
        directives.append(Directive(start, words[0], words[1:], content))
    return directives


def write_file(directive, directory):
    if len(directive.words) != 1 or directive.content is None:
        raise Failure(f"line {directive.line}: write needs a file name and a block")
    target = directory / directive.words[0]
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(directive.content.encode("utf-8"))


def build(source, mode, directory):
    code, stdout, stderr = execute([COMPILER, "build", source, "-o", "program", *MODES[mode]], directory)
    expect_exit(f"{mode} build", 0, code, stderr)
    expect_text(f"{mode} build stdout", "", stdout)
    expect_text(f"{mode} build stderr", "", stderr)


def run_behavior(path, directory):
    expected = read_text(path.with_suffix(".out"))
    (directory / "test.ts").write_bytes(path.read_bytes())
    if path.with_suffix("").is_dir():
        shutil.copytree(path.with_suffix(""), directory / path.stem)
    for mode in MODES:
        build("test.ts", mode, directory)
        code, stdout, stderr = execute([directory / "program"], directory)
        expect_text(f"{mode} stdout", expected, stdout)
        expect_text(f"{mode} stderr", "", stderr)
        expect_exit(f"{mode} program", 0, code, stderr)


def run_errors(path, directory):
    checks = 0
    for directive in parse_case(path):
        if directive.name == "write":
            write_file(directive, directory)
        elif directive.name == "check" and directive.words == ["errors"] and directive.content is not None:
            checks += 1
            code, stdout, stderr = execute([COMPILER, "build", "test.ts", "-o", "program"], directory)
            reported = "".join(stderr.splitlines(keepends=True)[:1])
            expect_text("compile error", directive.content, reported)
            expect_exit("build", 1, code, stderr)
            expect_text("build stdout", "", stdout)
            if (directory / "program").exists():
                raise Failure("a program was written even though the build failed")
        else:
            raise Failure(f"line {directive.line}: unknown directive")
    if checks == 0:
        raise Failure("this case checks nothing")


def run_safety(path, directory):
    expected = {}
    modes = set(MODES)
    for directive in parse_case(path):
        if directive.name == "write":
            write_file(directive, directory)
            continue
        if directive.name == "modes" and directive.words and set(directive.words) <= set(MODES):
            modes = set(directive.words)
            continue
        is_check = directive.name == "check" and len(directive.words) == 2 and directive.content is not None
        if not is_check or directive.words[0] not in MODES or directive.words[1] not in ("stdout", "panic", "leak"):
            raise Failure(f"line {directive.line}: unknown directive")
        mode, stream = directive.words
        expected.setdefault(mode, {"stdout": "", "panic": "", "leak": ""})[stream] = directive.content
    if set(expected) != modes:
        raise Failure("a safety case must check every build mode it lists")
    for mode, streams in expected.items():
        build("test.ts", mode, directory)
        code, stdout, stderr = execute([directory / "program"], directory)
        expect_text(f"{mode} stderr", streams["panic"] + streams["leak"], stderr)
        expect_text(f"{mode} stdout", streams["stdout"], stdout)
        expected_code = 0
        if streams["panic"]:
            expected_code = 1
        expect_exit(f"{mode} program", expected_code, code, stderr)


def check_cli(directive, result, directory):
    words = directive.words
    if len(words) == 2 and words[0] in ("exists", "missing"):
        exists = (directory / words[1]).exists()
        if exists != (words[0] == "exists"):
            raise Failure(f"line {directive.line}: expected {words[1]} to be {words[0]}")
        return
    if result is None:
        raise Failure(f"line {directive.line}: nothing has run yet")
    code, stdout, stderr = result
    if len(words) == 2 and words[0] == "exit":
        expect_exit(f"line {directive.line}: command", int(words[1]), code, stderr)
    elif words == ["stdout"] and directive.content is not None:
        expect_text(f"stdout (line {directive.line})", directive.content, stdout)
    elif words == ["stderr"] and directive.content is not None:
        expect_text(f"stderr (line {directive.line})", directive.content, stderr)
    elif len(words) == 2 and words[0] == "stderr-contains":
        if words[1] not in stderr:
            raise Failure(f"line {directive.line}: stderr does not contain {words[1]!r}\n{stderr}".rstrip())
    else:
        raise Failure(f"line {directive.line}: unknown check")


def run_cli(path, directory):
    result = None
    given = ""
    checks = 0
    for directive in parse_case(path):
        if directive.name == "write":
            write_file(directive, directory)
        elif directive.name == "stdin" and directive.content is not None:
            given = directive.content
        elif directive.name == "trust":
            result = execute([COMPILER, *directive.words], directory, given)
        elif directive.name == "run" and directive.words:
            result = execute([directory / directive.words[0], *directive.words[1:]], directory, given)
        elif directive.name == "check":
            checks += 1
            check_cli(directive, result, directory)
        else:
            raise Failure(f"line {directive.line}: unknown directive")
    if checks == 0:
        raise Failure("this case checks nothing")


RUNNERS = {"behavior": run_behavior, "errors": run_errors, "safety": run_safety, "cli": run_cli}


def find_cases(filters):
    cases = []
    for suite in SUITES:
        for path in sorted((TEST_ROOT / suite).iterdir()):
            if path.name.startswith(".") or path.suffix == ".out" or path.is_dir():
                continue
            name = f"{suite}/{path.stem}"
            if not filters or any(text in name for text in filters):
                cases.append((name, suite, path))
    return cases


def run_case(case):
    name, suite, path = case
    with tempfile.TemporaryDirectory(prefix="trust-test-") as temporary:
        try:
            RUNNERS[suite](path, pathlib.Path(temporary))
        except (Failure, OSError, ValueError) as error:
            return name, str(error)
    return name, None


def main():
    global COMPILER
    parser = argparse.ArgumentParser(description="Run the trust test suite.")
    parser.add_argument("filters", nargs="*", help="run only the cases whose name contains one of these")
    parser.add_argument("--list", action="store_true", help="print the case names without running them")
    parser.add_argument("--compiler", type=pathlib.Path, help="test this compiler instead of build/trust")
    arguments = parser.parse_args()

    cases = find_cases(arguments.filters)
    if not cases:
        print("no test cases match", file=sys.stderr)
        return 1
    if arguments.list:
        for name, _, _ in cases:
            print(name)
        return 0
    required_files = [COMPILER, RUNTIME]
    if arguments.compiler is not None:
        COMPILER = arguments.compiler.resolve()
        required_files = [COMPILER]
    for required in required_files:
        if not required.exists():
            print(f"{required} is missing, run make first", file=sys.stderr)
            return 1

    failed = 0
    with concurrent.futures.ThreadPoolExecutor() as executor:
        for name, problem in executor.map(run_case, cases):
            if problem is not None:
                failed += 1
                print(f"FAIL {name}")
                for line in problem.splitlines():
                    print(f"  {line}")
    print(f"{len(cases) - failed} passed, {failed} failed")
    if failed > 0:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
