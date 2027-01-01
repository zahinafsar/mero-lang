<p align="center">
  <img src="site/public/favicon.svg" alt="trust logo" width="120">
</p>

<h1 align="center">trust</h1>

<p align="center">
  A small programming language that compiles to fast native binaries.
</p>

<p align="center">
  <a href="https://zahinafsar.github.io/trust-lang/">Website</a> |
  <a href="https://zahinafsar.github.io/trust-lang/docs/introduction/">Documentation</a> |
  <a href="ROADMAP.md">Roadmap</a> |
  <a href="https://zahinafsar.github.io/trust-lang/docs/contributing/">Contributing</a>
</p>

<p align="center">
  <a href="https://github.com/zahinafsar/trust-lang/actions/workflows/ci.yml"><img src="https://github.com/zahinafsar/trust-lang/actions/workflows/ci.yml/badge.svg?branch=main" alt="CI status"></a>
</p>

```ts
function greet(name: string) {
  using message = "Hello, " + name;
  console.log(message);
}

greet("world");
```

- **Native.** Programs compile to machine code through LLVM, with no virtual machine.
- **Manual memory.** No garbage collector. Clean up with `using`, `defer` or an arena.
- **Statically typed.** Type inference, generics, unions and narrowing.
- **Built-in library.** Files, processes, typed JSON, regular expressions and dates.
- **Ready for servers.** Async, threads, HTTP, TLS and cryptography.
- **Every platform.** Builds for macOS, Linux, Windows and WebAssembly from any of them.
- **C libraries.** Call them directly, or build one from trust.
- **Checked.** Debug builds catch integer overflow, use after free, double frees and leaks.
- **Tools included.** Formatter, test runner, language server and a VS Code extension.

> [!WARNING]
> trust is in early development and not ready for production.

## Install

On macOS and Linux:

```sh
curl -fsSL https://zahinafsar.github.io/trust-lang/install.sh | sh
```

On Windows, in PowerShell:

```powershell
irm https://zahinafsar.github.io/trust-lang/install.ps1 | iex
```

The [installation page](https://zahinafsar.github.io/trust-lang/docs/installation/) lists the requirements and all downloads.

## Build from source

On a Mac, building the compiler requires Apple's command line tools, LLVM 22 and OpenSSL 3:

```sh
xcode-select --install
brew install llvm@22 lld@22 openssl@3
git clone https://github.com/zahinafsar/trust-lang.git
cd trust-lang
make
```

Run a program:

```sh
./build/trust run examples/hello.tr
```

Or build an optimized binary:

```sh
./build/trust build examples/hello.tr -o hello --release
./hello
```

The [documentation](https://zahinafsar.github.io/trust-lang/docs/introduction/) covers the language, and the [benchmarks](https://zahinafsar.github.io/trust-lang/docs/benchmarks/) compare it with Rust, Go and Node.

## Contributing

Bug reports and pull requests are welcome. Run the test suite with `make test` before opening a pull request, and see the [contributing guide](https://zahinafsar.github.io/trust-lang/docs/contributing/) for details.
