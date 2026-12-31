---
title: Installation
description: Install trust on macOS, Linux or Windows, or build it from source.
---

| System | Needs |
|---|---|
| macOS | Version 15 or later, Apple silicon or Intel |
| Linux | glibc 2.35 or later, such as Ubuntu 22.04 or Debian 12, on x86-64 or ARM64 |
| Windows | Windows 10 or later, x86-64 |

These are the needs of the compiler. The programs it builds run on [more systems](../platforms/).

## macOS and Linux

The script downloads the latest release, checks its SHA-256 checksum and installs it to `~/.trust`:

```sh
curl -fsSL https://zahinafsar.github.io/trust-lang/install.sh | sh
```

It ends with the command that adds trust to your `PATH`.

To install a specific version, pass its tag:

```sh
curl -fsSL https://zahinafsar.github.io/trust-lang/install.sh | sh -s v0.1.0
```

On macOS, programs that use C libraries also need Apple's command line tools. Install them with `xcode-select --install`.

## Windows

Run this in PowerShell:

```powershell
irm https://zahinafsar.github.io/trust-lang/install.ps1 | iex
```

It also checks the download, installs it to `.trust` in your user folder, and ends with the command that adds trust to your `Path`.

To install a specific version:

```powershell
& ([scriptblock]::Create((irm https://zahinafsar.github.io/trust-lang/install.ps1))) v0.1.0
```

## Manual download

The [releases page](https://github.com/zahinafsar/trust-lang/releases) has a file for each system:

| System | File |
|---|---|
| macOS, Apple silicon | `trust-macos-arm64.tar.gz` |
| macOS, Intel | `trust-macos-x64.tar.gz` |
| Linux, x86-64 | `trust-linux-x64.tar.gz` |
| Linux, ARM64 | `trust-linux-arm64.tar.gz` |
| Windows, x86-64 | `trust-windows-x64.zip` |

Linux, Windows and Intel Mac files come with the first release after `v0.1.0-alpha.1`.

Unpack the file and add its `bin` folder to your `PATH`. Keep `trust` and the `platforms` folder next to each other, because the compiler links those files into your programs.

If you downloaded the archive with a browser, macOS blocks the program because it is not notarized. Remove the block with:

```sh
xattr -dr com.apple.quarantine trust
```

## Build from source

On macOS, with Homebrew's LLVM 22:

```sh
brew install llvm@22 lld@22 openssl@3
git clone https://github.com/zahinafsar/trust-lang.git
cd trust-lang
make
```

The compiler is `build/trust`. It builds programs for your own Mac. Other platforms, and the compiler on Linux and Windows, need the [platform files](../contributing/#build-the-platform-files).

On Linux, `make` needs LLVM 22 from [apt.llvm.org](https://apt.llvm.org): `clang-22`, `llvm-22-dev`, `liblld-22-dev`, `zlib1g-dev` and `libzstd-dev`. On Windows, it runs in the CLANG64 shell of [MSYS2](https://www.msys2.org).

## Uninstall

```sh
rm -rf ~/.trust
```

On Windows, delete the `.trust` folder in your user folder.
