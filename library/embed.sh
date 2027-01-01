#!/bin/bash
set -euo pipefail

folder="$(cd "$(dirname "$0")" && pwd)"

echo "constexpr struct {"
echo "  const char *name;"
echo "  const char *text;"
echo "} libraryFiles[] = {"
for file in "$folder"/*.mero; do
  printf '    {"%s", R"mero(' "$(basename "$file" .mero)"
  cat "$file"
  printf ')mero"},\n'
done
echo "};"
