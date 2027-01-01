#!/bin/bash
set -euo pipefail

for tool in emcc em++ embuilder; do
  if ! command -v "$tool" >/dev/null; then
    echo "error: $tool is not on PATH" >&2
    exit 1
  fi
done

root="$(cd "$(dirname "$0")/.." && pwd)"
output="$root/build/wasm"
site="$root/site/public/playground"
emscripten="$(dirname "$(command -v emcc)")"
tools="$emscripten/../bin"

mkdir -p "$output/runtime" "$output/root/lib/trust" "$site"

wait_for_jobs() {
  local job
  for job in $(jobs -p); do
    wait "$job"
  done
}

runtime_objects=()
for file in "$root"/runtime/*.cpp "$root/wasm/runtime.cpp"; do
  object="$output/runtime/$(basename "$(dirname "$file")")-$(basename "$file" .cpp).o"
  em++ -std=c++20 -O3 -Wall -Wextra -Wno-unused-parameter -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections \
    -c "$file" -o "$object" &
  runtime_objects+=("$object")
done
wait_for_jobs

embuilder build libclang_rt.builtins libstandalonewasm-nocatch-memgrow libc libc++-noexcept libc++abi-noexcept libdlmalloc
"$tools/llvm-nm" --defined-only --extern-only --format=just-symbols "${runtime_objects[@]}" |
  sed -n 's/^\(trust_[a-z0-9_]*\)$/--export=\1/p' | sort -u >"$output/exports.txt"
"$tools/wasm-ld" "${runtime_objects[@]}" "@$output/exports.txt" \
  -L"$emscripten/cache/sysroot/lib/wasm32-emscripten" \
  -lstandalonewasm-nocatch-memgrow -lc -ldlmalloc -lc++-noexcept -lc++abi-noexcept -lclang_rt.builtins \
  --no-entry --gc-sections --strip-all --stack-first -z stack-size=1048576 --max-memory=1073741824 \
  --export=fmod --export=fmodf --export=memcmp --export=__stack_pointer --export=__heap_base \
  -o "$output/runtime.wasm"
"$tools/wasm-opt" -O3 --enable-bulk-memory --enable-sign-ext --enable-nontrapping-float-to-int \
  --enable-mutable-globals --enable-multivalue "$output/runtime.wasm" -o "$output/root/lib/trust/runtime.wasm"

"$root/library/embed.sh" >"$output/library.inc"
compiler_objects=()
for file in "$root"/src/*.cpp "$root"/wasm/{builder,backend,compiler}.cpp "$root/runtime/pattern.cpp"; do
  case "$file" in
    "$root"/src/main.cpp | "$root"/src/linker.cpp | "$root"/src/process.cpp) continue ;;
    "$root"/src/debug.cpp | "$root"/src/format.cpp | "$root"/src/server.cpp) continue ;;
  esac
  object="$output/$(basename "$(dirname "$file")")-$(basename "$file" .cpp).o"
  em++ -std=c++20 -Oz -Wall -Wextra -fwasm-exceptions -fno-rtti -Wno-trigraphs -I"$output" -c "$file" -o "$object" &
  compiler_objects+=("$object")
done
wait_for_jobs

em++ -Oz -fwasm-exceptions "${compiler_objects[@]}" \
  -sMODULARIZE -sEXPORT_ES6 -sEXPORT_NAME=createCompiler -sENVIRONMENT=worker,node \
  -sALLOW_MEMORY_GROWTH -sMAXIMUM_MEMORY=2147483648 -sSTACK_SIZE=8388608 \
  -sEXPORTED_RUNTIME_METHODS=ccall,FS -sFORCE_FILESYSTEM \
  --embed-file "$output/root/lib/trust/runtime.wasm@/lib/trust/runtime.wasm" \
  -o "$output/compiler.mjs"

cp "$output/compiler.mjs" "$output/compiler.wasm" "$site/"
for file in "$site"/*; do
  echo "$(gzip -9 -c "$file" | wc -c) bytes compressed: $(basename "$file")"
done
