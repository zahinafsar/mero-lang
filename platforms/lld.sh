#!/bin/bash
set -euo pipefail

if [[ $# -ne 3 ]]; then
  echo "Usage: platforms/lld.sh <LLVM folder> <work folder> <output folder>" >&2
  exit 1
fi

llvm="$1"
work="$2"
output="$3"
version="22.1.8"
checksum="922f1817a0df7b1489272d18134ee0087a8b068828f87ac63b9861b1a9965888"
name="llvm-project-$version.src"

if [[ "$("$llvm/bin/llvm-config" --version)" != "$version" ]]; then
  echo "error: $llvm is not LLVM $version, update platforms/lld.sh" >&2
  exit 1
fi

mkdir -p "$work"
cd "$work"
if [[ ! -f "$name.tar.xz" ]]; then
  curl -fL --retry 5 -o "$name.tar.xz" \
    "https://github.com/llvm/llvm-project/releases/download/llvmorg-$version/$name.tar.xz"
fi
echo "$checksum  $name.tar.xz" | shasum -a 256 -c -
tar -xJf "$name.tar.xz" "$name/lld" "$name/cmake" "$name/third-party" "$name/libunwind/include"
cmake -S "$name/lld" -B lld -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DLLVM_DIR="$llvm/lib/cmake/llvm" \
  -DLLVM_LINK_LLVM_DYLIB=OFF -DBUILD_SHARED_LIBS=OFF -DLLVM_INCLUDE_TESTS=OFF -DLLD_BUILD_TOOLS=OFF \
  -DCMAKE_INSTALL_PREFIX="$output"
cmake --build lld --parallel "$(getconf _NPROCESSORS_ONLN)"
cmake --install lld
