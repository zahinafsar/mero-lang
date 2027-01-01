import argparse
import datetime
import json
import os
import pathlib
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent
NODE_PROGRAMS = ["fib", "primes", "collatz", "mandelbrot"]


def run(command, directory):
    start = time.perf_counter()
    result = subprocess.run([str(part) for part in command], cwd=directory, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    elapsed = (time.perf_counter() - start) * 1000
    if result.returncode != 0:
        raise SystemExit(f"{command[0]} failed\n{result.stderr.decode('utf-8', 'replace')}")
    return elapsed, result.stdout


def median_of(command, directory, runs):
    times = []
    output = b""
    for _ in range(runs):
        elapsed, output = run(command, directory)
        times.append(elapsed)
    return round(statistics.median(times), 1), output.replace(b"\r\n", b"\n")


def size_of(program, directory, strip):
    copy = directory / f"stripped-{program.name}"
    shutil.copyfile(program, copy)
    run([strip, copy], directory)
    return copy.stat().st_size


def measure_native(command, program, directory, runs, starts, strip):
    run(command, directory)
    result = {"size": size_of(program, directory, strip)}
    output = None
    if starts:
        result["build"], _ = median_of(command, directory, runs)
        run([program], directory)
        result["run"], output = median_of([program], directory, runs)
    return result, output


def main():
    parser = argparse.ArgumentParser(description="Measure speed, build time and program size of the benchmarks.")
    parser.add_argument("names", nargs="*", help="only measure these programs")
    parser.add_argument("--trust", required=True, type=pathlib.Path, help="the trust compiler")
    parser.add_argument("--rustc", help="also measure Rust with this compiler")
    parser.add_argument("--node", help="also measure Node with this program")
    parser.add_argument("--target", help="build for another platform and measure only the size")
    parser.add_argument("--strip", required=True, help="the strip program, sizes are measured without symbols")
    parser.add_argument("--machine", required=True, help="a short description of this computer")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    arguments = parser.parse_args()
    if arguments.target and (arguments.rustc or arguments.node):
        parser.error("--target only measures trust")

    suffix = ""
    if sys.platform == "win32" or (arguments.target or "").startswith("windows"):
        suffix = ".exe"
    names = arguments.names or sorted(path.stem for path in ROOT.glob("*.tr"))
    programs = {}
    with tempfile.TemporaryDirectory(prefix="trust-benchmark-") as temporary:
        directory = pathlib.Path(temporary)
        for name in names:
            results = {}
            outputs = {}
            program = directory / f"{name}-trust{suffix}"
            command = [arguments.trust.resolve(), "build", ROOT / f"{name}.tr", "-o", program, "--release"]
            if arguments.target:
                command += ["--target", arguments.target]
            results["trust"], outputs["trust"] = measure_native(
                command, program, directory, arguments.runs, arguments.target is None, arguments.strip
            )
            source = ROOT / f"{name}.rs"
            if arguments.rustc and source.exists():
                program = directory / f"{name}-rust{suffix}"
                command = [arguments.rustc, "-C", "opt-level=3", source, "-o", program]
                results["rust"], outputs["rust"] = measure_native(
                    command, program, directory, arguments.runs, True, arguments.strip
                )
            if arguments.node and name in NODE_PROGRAMS:
                copy = directory / f"{name}.ts"
                shutil.copyfile(ROOT / f"{name}.tr", copy)
                elapsed, outputs["node"] = median_of([arguments.node, copy], directory, 3)
                results["node"] = {"run": elapsed}
            if len(set(outputs.values())) != 1:
                raise SystemExit(f"{name} does not print the same in every language")
            programs[name] = results
            print(name, json.dumps(results), flush=True)

    report = {
        "machine": arguments.machine,
        "date": datetime.date.today().isoformat(),
        "runs": arguments.runs,
        "programs": programs,
    }
    arguments.output.parent.mkdir(parents=True, exist_ok=True)
    arguments.output.write_text(json.dumps(report, indent=2) + os.linesep.replace("\r\n", "\n"), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
