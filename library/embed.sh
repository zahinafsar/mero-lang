#!/bin/bash
set -euo pipefail

folder="$(cd "$(dirname "$0")" && pwd)"

echo "constexpr struct {"
echo "  const char *name;"
echo "  const char *text;"
echo "} libraryFiles[] = {"
for file in "$folder"/*.tr; do
  printf '    {"%s", R"trust(' "$(basename "$file" .tr)"
  cat "$file"
  printf ')trust"},\n'
done
echo "};"
