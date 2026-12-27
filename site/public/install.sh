#!/bin/sh
set -eu

fail() {
  echo "error: $1" >&2
  exit 1
}

main() {
  if [ "$(uname -s)" != "Darwin" ] || [ "$(uname -m)" != "arm64" ]; then
    fail "trust only supports macOS on Apple silicon for now"
  fi
  if [ "$(sw_vers -productVersion | cut -d. -f1)" -lt 15 ]; then
    fail "trust needs macOS 15 or later"
  fi
  if ! xcode-select -p >/dev/null 2>&1; then
    fail "trust needs Apple's command line tools, run: xcode-select --install"
  fi

  root="${HOME:?HOME must be set}/.trust"
  archive="trust-macos-arm64.tar.gz"
  releases="https://github.com/zahinafsar/trust-lang/releases"
  if [ "$#" -gt 0 ]; then
    source="$releases/download/$1"
  else
    source="$releases/latest/download"
  fi

  temporary="$(mktemp -d)"
  trap 'rm -rf "$temporary"' EXIT

  echo "Downloading $source/$archive"
  curl -fsSL "$source/$archive" -o "$temporary/$archive" || fail "the download failed"
  curl -fsSL "$source/$archive.sha256" -o "$temporary/$archive.sha256" || fail "the checksum download failed"
  (cd "$temporary" && shasum -a 256 -c "$archive.sha256" >/dev/null) || fail "the checksum does not match"
  tar -xzf "$temporary/$archive" -C "$temporary"

  mkdir -p "$root/bin" "$root/lib" "$root/licenses"
  for file in bin/trust bin/runtime.o lib/trust.d.ts licenses/LLVM.txt licenses/zstd.txt; do
    rm -f "$root/$file"
    mv "$temporary/trust/$file" "$root/$file"
  done

  echo "Installed trust to $root/bin/trust"
  case ":$PATH:" in
    *":$root/bin:"*) ;;
    *)
      echo "Add it to your PATH:"
      echo "  echo 'export PATH=\"\$HOME/.trust/bin:\$PATH\"' >> ~/.zshrc"
      ;;
  esac
}

main "$@"
