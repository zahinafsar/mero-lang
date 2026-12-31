#!/bin/sh
set -eu

fail() {
  echo "error: $1" >&2
  exit 1
}

main() {
  case "$(uname -s) $(uname -m)" in
    "Darwin arm64") name="macos-arm64" ;;
    "Darwin x86_64") name="macos-x64" ;;
    "Linux x86_64") name="linux-x64" ;;
    "Linux aarch64" | "Linux arm64") name="linux-arm64" ;;
    *) fail "there is no trust download for $(uname -s) on $(uname -m)" ;;
  esac
  if [ "$(uname -s)" = "Darwin" ] && [ "$(sw_vers -productVersion | cut -d. -f1)" -lt 15 ]; then
    fail "trust needs macOS 15 or later"
  fi

  root="${HOME:?HOME must be set}/.trust"
  archive="trust-$name.tar.gz"
  releases="https://github.com/zahinafsar/trust-lang/releases"

  temporary="$(mktemp -d)"
  trap 'rm -rf "$temporary"' EXIT

  if [ "$#" -gt 0 ]; then
    version="$1"
  else
    list="https://api.github.com/repos/zahinafsar/trust-lang/releases"
    if ! curl -fsSL "$list/latest" -o "$temporary/release.json" 2>/dev/null; then
      curl -fsSL "$list?per_page=1" -o "$temporary/release.json" || fail "cannot find the newest version"
    fi
    version="$(sed -n 's/.*"tag_name": *"\([^"]*\)".*/\1/p' "$temporary/release.json" | head -n 1)"
    if [ -z "$version" ]; then
      fail "there is no release yet"
    fi
  fi
  source="$releases/download/$version"

  echo "Downloading $source/$archive"
  curl -fsSL "$source/$archive" -o "$temporary/$archive" || fail "trust $version has no download for $name"
  curl -fsSL "$source/$archive.sha256" -o "$temporary/$archive.sha256" || fail "the checksum download failed"
  if command -v sha256sum >/dev/null 2>&1; then
    (cd "$temporary" && sha256sum -c "$archive.sha256" >/dev/null) || fail "the checksum does not match"
  else
    (cd "$temporary" && shasum -a 256 -c "$archive.sha256" >/dev/null) || fail "the checksum does not match"
  fi
  tar -xzf "$temporary/$archive" -C "$temporary"
  "$temporary/trust/bin/trust" --version >/dev/null || fail "this computer cannot run the downloaded compiler"

  mkdir -p "$root/bin" "$root/lib" "$root/licenses"
  rm -rf "$root/bin/platforms"
  rm -f "$root/bin/runtime.o" "$root/bin/secure.o" "$root/bin/libssl.a" "$root/bin/libcrypto.a"
  mv -f "$temporary/trust/bin/"* "$root/bin/"
  mv -f "$temporary/trust/lib/trust.d.ts" "$root/lib/trust.d.ts"
  mv -f "$temporary/trust/licenses/"* "$root/licenses/"

  echo "Installed trust to $root/bin/trust"
  case ":$PATH:" in
    *":$root/bin:"*) ;;
    *)
      profile=".profile"
      case "${SHELL-}" in
        */zsh) profile=".zshrc" ;;
        */bash) profile=".bashrc" ;;
      esac
      echo "Add it to your PATH:"
      echo "  echo 'export PATH=\"\$HOME/.trust/bin:\$PATH\"' >> ~/$profile"
      ;;
  esac
}

main "$@"
