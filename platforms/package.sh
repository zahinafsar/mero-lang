#!/bin/bash
set -euo pipefail

if [[ $# -lt 2 ]]; then
  echo "Usage: platforms/package.sh <name> <license name=file>..." >&2
  exit 1
fi

name="$1"
shift
cd "$(dirname "$0")/.."
if [[ -e package || -e dist ]]; then
  echo "error: remove the package and dist folders first" >&2
  exit 1
fi

program="mero"
if [[ "$name" == windows-* ]]; then
  program="mero.exe"
fi

mkdir -p package/mero/bin/platforms package/mero/lib package/mero/licenses dist
cp "build/$program" package/mero/bin/
if [[ "$name" == macos-* ]]; then
  strip -x "package/mero/bin/$program"
  codesign --force --sign - "package/mero/bin/$program"
else
  strip "package/mero/bin/$program"
fi
for target in macos-arm64 macos-x64 linux-x64 linux-arm64 linux-x64-gnu linux-arm64-gnu windows-x64 wasm; do
  cp -R "build/platforms/$target" package/mero/bin/platforms/
done
cp lib/mero.d.ts lib/mero_lldb.py package/mero/lib/
cp build/platforms/licenses/*.txt package/mero/licenses/
for license in "$@"; do
  cp "${license#*=}" "package/mero/licenses/${license%%=*}.txt"
done

archive="mero-$name.tar.gz"
if [[ "$name" == windows-* ]]; then
  archive="mero-$name.zip"
  (cd package && python3 -m zipfile -c "../dist/$archive" mero)
else
  tar -czf "dist/$archive" -C package mero
fi
cd dist
if command -v sha256sum >/dev/null; then
  sha256sum "$archive" >"$archive.sha256"
else
  shasum -a 256 "$archive" >"$archive.sha256"
fi
