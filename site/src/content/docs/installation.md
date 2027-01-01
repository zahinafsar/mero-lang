---
title: Installation
description: Install Mero on macOS, Linux or Windows, or build it from source.
---

| System | Needs |
|---|---|
| macOS | Version 15 or later, Apple silicon or Intel |
| Linux | glibc 2.35 or later, such as Ubuntu 22.04 or Debian 12, on x86-64 or ARM64 |
| Windows | Windows 10 or later, x86-64 |

These are the needs of the compiler. The programs it builds run on [more systems](../platforms/).

## macOS and Linux

The script downloads the latest release, checks its SHA-256 checksum and installs it to `~/.mero`:

```sh
curl -fsSL https://zahinafsar.github.io/mero-lang/install.sh | sh
```

It also adds Mero to your `PATH`. Open a new terminal afterwards, or run the command it prints.

To install a specific version, pass its tag:

```sh
curl -fsSL https://zahinafsar.github.io/mero-lang/install.sh | sh -s v0.1.0
```

On macOS, programs that use C libraries also need Apple's command line tools. Install them with `xcode-select --install`.

## Windows

Run this in PowerShell:

```powershell
irm https://zahinafsar.github.io/mero-lang/install.ps1 | iex
```

It also checks the download, installs it to `.mero` in your user folder and adds it to your `Path`.

To install a specific version:

```powershell
& ([scriptblock]::Create((irm https://zahinafsar.github.io/mero-lang/install.ps1))) v0.1.0
```

## Manual download

The [releases page](https://github.com/zahinafsar/mero-lang/releases) has a file for each system:

| System | File |
|---|---|
| macOS, Apple silicon | `mero-macos-arm64.tar.gz` |
| macOS, Intel | `mero-macos-x64.tar.gz` |
| Linux, x86-64 | `mero-linux-x64.tar.gz` |
| Linux, ARM64 | `mero-linux-arm64.tar.gz` |
| Windows, x86-64 | `mero-windows-x64.zip` |

Unpack the file and add its `bin` folder to your `PATH`. Keep `mero` and the `platforms` folder next to each other, because the compiler links those files into your programs.

If you downloaded the archive with a browser, macOS blocks the program because it is not notarized. Remove the block with:

```sh
xattr -dr com.apple.quarantine mero
```

## Build from source

On macOS, with Homebrew's LLVM 22:

```sh
brew install llvm@22 lld@22 openssl@3
git clone https://github.com/zahinafsar/mero-lang.git
cd mero-lang
make
```

The compiler is `build/mero`. It builds programs for your own Mac. Other platforms, and the compiler on Linux and Windows, need the [platform files](../contributing/#build-the-platform-files).

On Linux, `make` needs LLVM 22 from [apt.llvm.org](https://apt.llvm.org): `clang-22`, `llvm-22-dev`, `liblld-22-dev`, `zlib1g-dev` and `libzstd-dev`. On Windows, it runs in the CLANG64 shell of [MSYS2](https://www.msys2.org).

## Uninstall

```sh
rm -rf ~/.mero
```

On Windows, delete the `.mero` folder in your user folder.
