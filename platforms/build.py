import argparse
import concurrent.futures
import hashlib
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
OPENSSL = "3.5.10"
OPENSSL_HASH = "809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03"
OPENSSL_URL = f"https://github.com/openssl/openssl/releases/download/openssl-{OPENSSL}/openssl-{OPENSSL}.tar.gz"
PLATFORMS = {
    "macos-arm64": {"arch": "arm64", "cpu": "apple-m1", "openssl": "darwin64-arm64-cc"},
    "macos-x64": {"arch": "x86_64", "cpu": "x86-64-v2", "openssl": "darwin64-x86_64-cc"},
    "linux-x64": {"zig": "x86_64-linux-musl", "cpu": "x86_64_v2", "openssl": "linux-x86_64"},
    "linux-arm64": {"zig": "aarch64-linux-musl", "cpu": "generic", "openssl": "linux-aarch64"},
    "linux-x64-gnu": {"zig": "x86_64-linux-gnu.2.31", "cpu": "x86_64_v2", "openssl": "linux-x86_64"},
    "linux-arm64-gnu": {"zig": "aarch64-linux-gnu.2.31", "cpu": "generic", "openssl": "linux-aarch64"},
    "wasm": {"zig": "wasm32-wasi", "cpu": "generic"},
    "windows-x64": {"zig": "x86_64-windows-gnu", "cpu": "x86_64_v2", "openssl": "mingw64"},
}
WINDOWS_LIBRARIES = [
    "kernel32", "user32", "gdi32", "advapi32", "shell32", "ole32", "oleaut32", "ws2_32", "crypt32", "bcrypt",
    "winmm", "comdlg32", "comctl32", "opengl32", "iphlpapi", "userenv", "version",
]
WEB_FLAGS = ["-D_WASI_EMULATED_SIGNAL"]
FLAGS = ["-std=c++20", "-O3", "-Wall", "-Wextra", "-fno-exceptions", "-fno-rtti"]
WEB_PROBE = "#include <signal.h>\n#include <string>\nint main() { raise(0); return std::string(\"a\").size() == 2; }\n"
PROBE = "#include <string>\n#include <thread>\nint main() { std::thread([] {}).join(); return std::string(\"a\").size() == 2; }\n"


def run(command, directory=ROOT, environment=None):
    result = subprocess.run(
        [str(part) for part in command],
        cwd=directory,
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    if result.returncode != 0:
        raise SystemExit(f"{shlex.join(map(str, command))}\n{result.stdout[-6000:]}")
    return result.stdout


def fetch_openssl(work):
    archive = work / f"openssl-{OPENSSL}.tar.gz"
    if not archive.exists():
        urllib.request.urlretrieve(OPENSSL_URL, archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != OPENSSL_HASH:
        raise SystemExit(f"{archive} has the wrong checksum")
    return archive


def build_openssl(archive, name, platform, tools, work, output):
    source = work / f"openssl-{name}"
    if not (source / "libssl.a").exists():
        shutil.rmtree(source, ignore_errors=True)
        source.mkdir()
        run(["tar", "-xzf", archive, "-C", source, "--strip-components", "1"])
        environment = dict(os.environ)
        if "zig" in platform:
            environment["CC"] = f"{tools['zig']} cc -target {platform['zig']} -mcpu={platform['cpu']}"
            environment["AR"] = f"{tools['zig']} ar"
            environment["RANLIB"] = f"{tools['zig']} ranlib"
            environment["RC"] = f"{tools['zig']} rc"
        else:
            environment["CC"] = "/usr/bin/clang -mmacosx-version-min=13.3"
        options = []
        if name.endswith("-gnu"):
            options.append("-fPIC")
        options += ["no-shared", "no-tests", "no-apps", "no-docs", "no-module", "no-engine", "no-legacy", "no-async"]
        run(["perl", "Configure", platform["openssl"], *options], source, environment)
        run(["make", f"-j{tools['jobs']}", "build_generated"], source, environment)
        run(["make", f"-j{tools['jobs']}", "libssl.a", "libcrypto.a"], source, environment)
    for library in ["libssl.a", "libcrypto.a"]:
        shutil.copyfile(source / library, output / library)
    return source / "include"


def collect_support(name, platform, tools, work, output):
    probe = work / f"probe-{name}.cpp"
    probe.write_text(PROBE)
    flags = []
    if name.startswith("windows"):
        flags = [f"-l{library}" for library in WINDOWS_LIBRARIES]
    if "musl" in platform["zig"]:
        flags = ["-static"]
    if name == "wasm":
        probe.write_text(WEB_PROBE)
        flags = [*WEB_FLAGS, "-lwasi-emulated-signal"]
    program = work / f"probe-{name}"
    log = run([tools["zig"], "c++", "-target", platform["zig"], "-O2", *flags, probe, "-o", program, "-v"])
    link = [line for line in log.splitlines() if line.startswith(("ld.lld ", "lld-link ", "wasm-ld "))][-1]
    names = []
    for part in shlex.split(link):
        path = pathlib.Path(part)
        is_shared = ".so" in path.name
        if (path.suffix not in (".o", ".a", ".obj", ".lib") and not is_shared) or not path.is_absolute():
            continue
        if path.stem == probe.stem or not path.exists():
            continue
        shutil.copyfile(path, output / path.name)
        names.append(path.name)
    if name.startswith("windows"):
        library = work / f"probe-{name}.dll"
        source = work / f"library-{name}.cpp"
        source.write_text('extern "C" __declspec(dllexport) int probe() { return 1; }\n')
        log = run([tools["zig"], "c++", "-target", platform["zig"], "-O2", "-shared", source, "-o", library, "-v"])
        for part in shlex.split([line for line in log.splitlines() if line.startswith("lld-link ")][-1]):
            if part.endswith("dllcrt2.obj"):
                shutil.copyfile(part, output / "dllcrt2.obj")
    if name == "wasm":
        library = work / f"probe-{name}.reactor"
        log = run([tools["zig"], "c++", "-target", platform["zig"], "-O2", *flags, "-mexec-model=reactor", probe, "-o", library, "-v"])
        for part in shlex.split([line for line in log.splitlines() if line.startswith("wasm-ld ")][-1]):
            if part.endswith("crt1-reactor.o"):
                shutil.copyfile(part, output / "crt1-reactor.o")
    (output / "order.txt").write_text("\n".join(names) + "\n")


def find_zig_library(tools):
    listing = run([tools["zig"], "env"])
    found = re.search(r'lib_dir"?\s*[=:]\s*"([^"]+)"', listing)
    if found is None:
        raise SystemExit(f"zig env does not name its library folder\n{listing}")
    return pathlib.Path(found.group(1))


def keep_known_targets(match):
    names = [name.strip() for name in match.group(2).split(",")]
    known = [name for name in names if "." not in name] or ["arm64e-macos"]
    return f"targets:{match.group(1)}[ {', '.join(known)} ]"


def write_mac_stubs(platform, tools, output):
    library = find_zig_library(tools)
    system = (library / "libc/darwin/libSystem.tbd").read_text()
    (output / "libSystem.tbd").write_text(re.sub(r"targets:(\s*)\[([^\]]*)\]", keep_known_targets, system))
    known = set(re.findall(r"[\w$]+", system))
    symbols = set()
    for archive in ["libtrust.a", "libsecure.a"]:
        names = run(["/usr/bin/nm", "-u", "-j", output / archive]).split()
        symbols.update(name for name in names if name.startswith(("__Z", "___cxa", "___gxx")) and name not in known)
    listed = ", ".join(f"'{name}'" for name in sorted(symbols))
    target = f"{platform['arch']}-macos"
    (output / "libc++.tbd").write_text(
        f"--- !tapi-tbd\ntbd-version: 4\ntargets: [ {target} ]\ninstall-name: '/usr/lib/libc++.1.dylib'\n"
        f"exports:\n  - targets: [ {target} ]\n    symbols: [ {listed} ]\n...\n"
    )


def build_objects(sources, combined, platform, tools, work, include):
    objects = []
    commands = []
    for source in sources:
        target = work / "objects" / combined.parent.name / (source.stem + ".o")
        target.parent.mkdir(parents=True, exist_ok=True)
        compiler = [tools["zig"], "c++", "-target", platform.get("zig"), f"-mcpu={platform['cpu']}", "-fno-sanitize=all"]
        if "zig" not in platform:
            compiler = ["/usr/bin/clang++", "-arch", platform["arch"], "-mmacosx-version-min=13.3"]
        flags = [*FLAGS]
        if combined.parent.name == "wasm":
            flags += [*WEB_FLAGS, "-Wno-unused-parameter"]
        if combined.parent.name.endswith("-gnu"):
            flags.append("-fPIC")
        if include is not None:
            flags += ["-isystem", include]
        commands.append([*compiler, *flags, "-c", source, "-o", target])
        objects.append(target)
    with concurrent.futures.ThreadPoolExecutor(tools["jobs"]) as executor:
        for log in executor.map(run, commands):
            if log.strip():
                print(log)
    combined.unlink(missing_ok=True)
    archiver = [tools["zig"], "ar", "rcs"]
    if "zig" not in platform:
        archiver = ["/usr/bin/libtool", "-static", "-no_warning_for_no_symbols", "-o"]
    run([*archiver, combined, *objects])


def build_platform(name, archive, tools, work, output):
    platform = PLATFORMS[name]
    folder = output / name
    folder.mkdir(parents=True, exist_ok=True)
    if "zig" in platform:
        collect_support(name, platform, tools, work, folder)
    build_objects(sorted((ROOT / "runtime").glob("*.cpp")), folder / "libtrust.a", platform, tools, work, None)
    if "openssl" not in platform:
        return
    include = build_openssl(archive, name, platform, tools, work, folder)
    build_objects(sorted((ROOT / "runtime/secure").glob("*.cpp")), folder / "libsecure.a", platform, tools, work, include)
    if "zig" not in platform:
        write_mac_stubs(platform, tools, folder)
        return
    for file in folder.iterdir():
        if file.suffix in (".o", ".a", ".obj", ".lib"):
            if file.suffix != ".lib" or file.name in ("c++.lib", "c++abi.lib", "unwind.lib", "libmingw32.lib"):
                run([tools["strip"], "--strip-debug", file])


def copy_licenses(archive, tools, output):
    library = find_zig_library(tools)
    folder = output / "licenses"
    folder.mkdir(parents=True, exist_ok=True)
    sources = {
        "Zig": library.parent / "LICENSE",
        "LLVM": library / "libcxx/LICENSE.TXT",
        "musl": library / "libc/musl/COPYRIGHT",
        "glibc": library / "libc/glibc/LICENSES",
        "mingw-w64": library / "libc/mingw/COPYING",
        "wasi-libc": library / "libc/wasi/LICENSE",
        "wasi-libc-MIT": library / "libc/wasi/LICENSE-MIT",
    }
    if not sources["Zig"].exists():
        sources["Zig"] = library.parent.parent / "LICENSE"
    for name, source in sources.items():
        shutil.copyfile(source, folder / f"{name}.txt")
    text = run(["tar", "-xzOf", archive, f"openssl-{OPENSSL}/LICENSE.txt"])
    (folder / "OpenSSL.txt").write_text(text)


def find_tool(name, value):
    found = shutil.which(value)
    if found is None:
        raise SystemExit(f"cannot find {name} at {value}")
    return found


def main():
    parser = argparse.ArgumentParser(description="Build the files that trust links into programs for other platforms.")
    parser.add_argument("names", nargs="*", help="only build these platforms")
    parser.add_argument("--zig", required=True)
    parser.add_argument("--strip", required=True, help="path of llvm-strip")
    parser.add_argument("--work", required=True, type=pathlib.Path, help="folder for downloads and temporary files")
    parser.add_argument("--output", required=True, type=pathlib.Path)
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    arguments = parser.parse_args()
    unknown = set(arguments.names) - set(PLATFORMS)
    if unknown:
        raise SystemExit(f"unknown platform {', '.join(sorted(unknown))}")
    names = arguments.names or list(PLATFORMS)
    tools = {"zig": find_tool("zig", arguments.zig), "strip": find_tool("llvm-strip", arguments.strip), "jobs": arguments.jobs}
    work = arguments.work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    archive = fetch_openssl(work)
    copy_licenses(archive, tools, arguments.output.resolve())
    for name in names:
        build_platform(name, archive, tools, work, arguments.output.resolve())
        print(f"built {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
