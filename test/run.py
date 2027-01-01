import argparse
import concurrent.futures
import difflib
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

TEST_ROOT = pathlib.Path(__file__).resolve().parent
COMPILER = TEST_ROOT.parent / "build" / "mero"
RUNTIME = TEST_ROOT.parent / "build" / "runtime.o"
SUITES = ["behavior", "errors", "safety", "cli"]
MODES = {"debug": [], "release": ["--release"], "release-fast": ["--release-fast"]}
TIMEOUT_SECONDS = 60
NOT_IN_WASM = {
    "behavior/c_functions": "WASI has a different tm structure",
    "behavior/child_processes": "starts programs",
    "behavior/crypto": "needs OpenSSL",
    "behavior/files": "changes file modes",
    "behavior/fetch_client": "opens sockets",
    "behavior/http": "opens sockets",
    "behavior/net": "opens sockets",
    "behavior/signals_and_time": "receives signals",
    "behavior/threads": "starts threads",
    "behavior/tls": "opens sockets",
    "safety/mutex_freed_while_held": "locks are empty without threads",
    "safety/mutex_locked_twice": "locks are empty without threads",
    "safety/mutex_not_held": "locks are empty without threads",
    "safety/port_in_use": "opens sockets",
    "safety/promise_from_other_thread": "starts threads",
    "safety/race_array": "starts threads",
    "safety/race_captured": "starts threads",
    "safety/race_field": "starts threads",
    "safety/race_free_atomic": "starts threads",
    "safety/race_free_elements": "starts threads",
    "safety/race_variable": "starts threads",
    "safety/server_freed_while_open": "opens sockets",
    "safety/server_handler_throws": "opens sockets",
    "safety/server_keeps_request_data": "opens sockets",
    "safety/server_shares_without_lock": "opens sockets",
    "safety/socket_closed_while_reading": "opens sockets",
    "safety/socket_from_other_thread": "starts threads",
    "safety/socket_used_after_close": "opens sockets",
    "safety/stack_overflow": "the host reports it",
    "safety/stack_overflow_large_frames": "the host reports it",
    "safety/thread_failure": "starts threads",
    "safety/thread_joined_twice": "starts threads",
    "safety/thread_never_joined": "starts threads",
    "safety/thread_panics": "starts threads",
    "safety/thread_result_leaks": "starts threads",
    "safety/thread_stack_overflow": "starts threads",
}
WINDOWS_ONLY = {"behavior/paths_windows": "uses drives and backslashes"}
UNIX_ONLY = {
    "behavior/c_functions": "calls C functions that Windows does not have",
    "behavior/child_processes": "runs /bin/sh",
    "behavior/signals_and_time": "sends SIGUSR1",
    "behavior/tls": "makes its certificate with /usr/bin/openssl",
}
TARGET = []
PROGRAM = "program"
LAUNCHER = []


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


def without_warnings(stderr):
    lines = stderr.splitlines(keepends=True)
    kept = []
    index = 0
    while index < len(lines):
        if ": warning: " in lines[index]:
            index += 3
        else:
            kept.append(lines[index])
            index += 1
    return "".join(kept)


def build(source, mode, directory):
    code, stdout, stderr = execute([COMPILER, "build", source, "-o", PROGRAM, *MODES[mode], *TARGET], directory)
    expect_exit(f"{mode} build", 0, code, stderr)
    expect_text(f"{mode} build stdout", "", stdout)
    expect_text(f"{mode} build stderr", "", without_warnings(stderr))
    return stderr


def launch(directory):
    launcher = [part.replace("{directory}", str(directory)) for part in LAUNCHER]
    return execute([*launcher, directory / PROGRAM], directory)


def run_behavior(path, directory):
    output = path.with_suffix(".out")
    system = None
    if TARGET:
        system = TARGET[1].split("-")[0]
    elif sys.platform == "win32":
        system = "windows"
    if system is not None:
        special = path.with_suffix(f".{system}.out")
        if special.exists():
            output = special
    expected = read_text(output)
    (directory / "test.ts").write_bytes(path.read_bytes())
    if path.with_suffix("").is_dir():
        shutil.copytree(path.with_suffix(""), directory / path.stem)
    for mode in MODES:
        warnings = build("test.ts", mode, directory)
        if "is never freed" in warnings:
            raise Failure(f"a wrong warning about memory\n{warnings}")
        code, stdout, stderr = launch(directory)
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
        code, stdout, stderr = launch(directory)
        stderr = re.sub(r"\.\.\. \d+ more calls", "... N more calls", stderr)
        panic = streams["panic"]
        if COMPILER.suffix == ".mjs":
            panic = without_calls(panic)
        expect_text(f"{mode} stderr", panic + streams["leak"], stderr)
        expect_text(f"{mode} stdout", streams["stdout"], stdout)
        expected_code = 0
        if streams["panic"]:
            expected_code = 1
        expect_exit(f"{mode} program", expected_code, code, stderr)


def without_calls(panic):
    if panic.startswith("panic: stack overflow\n"):
        return "panic: stack overflow\n"
    lines = []
    for line in panic.splitlines(keepends=True):
        is_call = line.startswith(("  at ", "  ... "))
        if is_call and lines and lines[-1].startswith("  at "):
            continue
        if is_call:
            line = re.sub(r" in .*", "", line)
        lines.append(line)
    return "".join(lines)


def check_cli(directive, result, directory):
    words = directive.words
    if len(words) == 2 and words[0] in ("exists", "missing"):
        exists = (directory / words[1]).exists()
        if exists != (words[0] == "exists"):
            raise Failure(f"line {directive.line}: expected {words[1]} to be {words[0]}")
        return
    if len(words) == 2 and words[0] == "file" and directive.content is not None:
        expect_text(f"{words[1]} (line {directive.line})", directive.content, (directory / words[1]).read_text())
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
        elif directive.name == "mero":
            result = execute([COMPILER, *directive.words], directory, given)
        elif directive.name == "run" and directive.words:
            result = execute([directory / directive.words[0], *directive.words[1:]], directory, given)
        elif directive.name == "cc" and directive.words:
            code, _, stderr = execute(["cc", *directive.words], directory)
            expect_exit(f"line {directive.line}: cc", 0, code, stderr)
        elif directive.name == "cc-shared" and len(directive.words) == 2:
            source, library = directive.words
            options = ["-shared", "-fPIC", "-o", f"lib{library}.so"]
            if sys.platform == "darwin":
                options = ["-dynamiclib", "-install_name", f"@rpath/lib{library}.dylib", "-o", f"lib{library}.dylib"]
            code, _, stderr = execute(["cc", source, *options], directory)
            expect_exit(f"line {directive.line}: cc", 0, code, stderr)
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
    with tempfile.TemporaryDirectory(prefix="mero-test-") as temporary:
        try:
            RUNNERS[suite](path, pathlib.Path(temporary))
        except (Failure, OSError, ValueError) as error:
            return name, str(error)
    return name, None


def main():
    global COMPILER, TARGET, PROGRAM, LAUNCHER
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description="Run the Mero test suite.")
    parser.add_argument("filters", nargs="*", help="run only the cases whose name contains one of these")
    parser.add_argument("--list", action="store_true", help="print the case names without running them")
    parser.add_argument("--compiler", type=pathlib.Path, help="test this compiler instead of build/mero")
    parser.add_argument("--target", help="build the programs for this platform, without the cli cases")
    parser.add_argument("--launcher", help="command that runs a program, {directory} is its folder")
    arguments = parser.parse_args()
    if arguments.target:
        TARGET = ["--target", arguments.target]
        if arguments.target == "wasm":
            PROGRAM = "program.wasm"
        if arguments.target.startswith("windows"):
            PROGRAM = "program.exe"
        SUITES.remove("cli")
        SUITES.remove("errors")
    elif sys.platform == "win32":
        PROGRAM = "program.exe"
        COMPILER = COMPILER.with_suffix(".exe")
    if arguments.launcher:
        LAUNCHER = shlex.split(arguments.launcher)

    cases = find_cases(arguments.filters)
    if PROGRAM == "program.exe":
        cases = [case for case in cases if case[0] not in UNIX_ONLY]
    else:
        cases = [case for case in cases if case[0] not in WINDOWS_ONLY]
    if arguments.target == "wasm":
        cases = [case for case in cases if case[0] not in NOT_IN_WASM]
    if not cases:
        print("no test cases match", file=sys.stderr)
        return 1
    if arguments.list:
        for name, _, _ in cases:
            print(name)
        return 0
    required_files = [COMPILER]
    if sys.platform == "darwin":
        required_files.append(RUNTIME)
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
