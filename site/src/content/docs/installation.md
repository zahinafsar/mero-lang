---
title: Installation
description: Install trust on macOS with one command, or build it from source.
---

trust runs on Macs with Apple silicon. It needs Apple's command line tools, which provide the linker:

```sh
xcode-select --install
```

## Install script

The script needs macOS 15 or later. It downloads the latest release, checks its SHA-256 checksum and installs it to `~/.trust`.

```sh
curl -fsSL https://zahinafsar.github.io/trust-lang/install.sh | sh
```

Then add trust to your `PATH`:

```sh
echo 'export PATH="$HOME/.trust/bin:$PATH"' >> ~/.zshrc
```

To install a specific version, pass its tag:

```sh
curl -fsSL https://zahinafsar.github.io/trust-lang/install.sh | sh -s v0.1.0
```

## Manual download

Every version is on the [releases page](https://github.com/zahinafsar/trust-lang/releases). Unpack the archive and keep `trust` and `runtime.o` in the same folder, because the compiler links `runtime.o` into every program.

If you downloaded the archive with a browser, macOS blocks the program because it is not notarized. Remove the block with:

```sh
xattr -dr com.apple.quarantine trust
```

## Build from source

Building needs Homebrew's LLVM 22:

```sh
brew install llvm@22 openssl@3
git clone https://github.com/zahinafsar/trust-lang.git
cd trust-lang
make
```

The compiler is `build/trust`.

## Uninstall

```sh
rm -rf ~/.trust
```
