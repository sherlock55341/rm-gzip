#!/bin/sh
set -eu

cd "$(dirname "$0")"
mkdir -p build
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror src/*.cc -o build/rm-gzip
printf 'Built %s/build/rm-gzip\n' "$PWD"
