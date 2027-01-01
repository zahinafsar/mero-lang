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

program="trust"
if [[ "$name" == windows-* ]]; then
  program="trust.exe"
fi

mkdir -p package/trust/bin/platforms package/trust/lib package/trust/licenses dist
cp "build/$program" package/trust/bin/
if [[ "$name" == macos-* ]]; then
  strip -x "package/trust/bin/$program"
  codesign --force --sign - "package/trust/bin/$program"
else
  strip "package/trust/bin/$program"
fi
for target in macos-arm64 macos-x64 linux-x64 linux-arm64 linux-x64-gnu linux-arm64-gnu windows-x64 wasm; do
  cp -R "build/platforms/$target" package/trust/bin/platforms/
done
cp lib/trust.d.ts lib/trust_lldb.py package/trust/lib/
cp build/platforms/licenses/*.txt package/trust/licenses/
for license in "$@"; do
  cp "${license#*=}" "package/trust/licenses/${license%%=*}.txt"
done

archive="trust-$name.tar.gz"
if [[ "$name" == windows-* ]]; then
  archive="trust-$name.zip"
  (cd package && python3 -m zipfile -c "../dist/$archive" trust)
else
  tar -czf "dist/$archive" -C package trust
fi
cd dist
if command -v sha256sum >/dev/null; then
  sha256sum "$archive" >"$archive.sha256"
else
  shasum -a 256 "$archive" >"$archive.sha256"
fi
