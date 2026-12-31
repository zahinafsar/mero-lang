#!/bin/sh
set -eu

fail() {
  echo "error: $1" >&2
  exit 1
}

cleanup() {
  if [ -n "$download" ]; then
    kill "$download" 2>/dev/null || true
    wait "$download" 2>/dev/null || true
    printf '\033[?25h\n'
  fi
  rm -rf "$temporary"
}

draw_progress() {
  received="$(($(wc -c <"$1")))"
  elapsed="$(($(date +%s) - started))"
  LC_ALL=C awk -v received="$received" -v size="$size" -v elapsed="$elapsed" \
    -v width="$width" -v mark="$mark" -v color="$color" '
    BEGIN {
      if (color == "yes") {
        blue = "\033[38;5;75m"
        gray = "\033[38;5;240m"
        reset = "\033[0m"
        empty = mark
      } else {
        empty = " "
      }
      line = "\r  "
      if (size > 0) {
        share = received / size
        if (share > 1) {
          share = 1
        }
        filled = int(share * width)
        line = line blue
        for (i = 0; i < filled; i++) {
          line = line mark
        }
        line = line reset gray
        for (i = filled; i < width; i++) {
          line = line empty
        }
        line = line reset sprintf("  %3d%%  %.1f / %.1f MB", int(share * 100), received / 1000000, size / 1000000)
      } else {
        line = line sprintf("%.1f MB", received / 1000000)
      }
      if (elapsed > 0) {
        line = line gray sprintf("  %.1f MB/s", received / elapsed / 1000000) reset
      }
      printf "%s\033[K", line
    }'
}

fetch_archive() {
  if ! [ -t 1 ] || [ "${TERM-}" = "dumb" ]; then
    curl -fsSL "$1" -o "$2"
    return
  fi

  size="$(curl -fsSLI "$1" 2>/dev/null | tr -d '\r' | awk 'tolower($1) == "content-length:" { size = $2 } END { print size + 0 }')"
  columns="$(stty size 2>/dev/null </dev/tty | cut -d' ' -f2)" || columns=""
  width=30
  if [ -n "$columns" ] && [ "$columns" -gt 0 ] && [ "$columns" -lt 76 ]; then
    width="$((columns - 46))"
    if [ "$width" -lt 5 ]; then
      width=5
    fi
  fi
  mark="="
  if [ "$(locale charmap 2>/dev/null)" = "UTF-8" ]; then
    mark="$(printf '\342\224\201')"
  fi
  color="yes"
  if [ -n "${NO_COLOR-}" ]; then
    color="no"
  fi

  : >"$2"
  started="$(date +%s)"
  printf '\033[?25l'
  curl -fsSL "$1" -o "$2" &
  download="$!"
  while kill -0 "$download" 2>/dev/null; do
    draw_progress "$2"
    sleep 0.1
  done
  result=0
  wait "$download" || result="$?"
  download=""
  if [ "$result" -eq 0 ]; then
    draw_progress "$2"
    printf '\033[?25h\n'
  else
    printf '\r\033[K\033[?25h'
  fi
  return "$result"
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
  download=""
  trap cleanup EXIT
  trap 'exit 130' INT
  trap 'exit 143' TERM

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

  echo "Downloading trust $version for $name"
  fetch_archive "$source/$archive" "$temporary/$archive" || fail "trust $version has no download for $name"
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
