#!/usr/bin/env bash
# Run from the project root with matching Clang and LLVM tools.
set -euo pipefail
build=build-coverage
mkdir -p "$build"
profiles=$(mktemp -d "$PWD/$build/profiles.XXXXXX")
export LLVM_PROFILE_FILE="$profiles/%m-%p.profraw"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
    -DCMAKE_CXX_COMPILER="${CXX:-clang++}" \
    -DCMAKE_CXX_FLAGS="-fprofile-instr-generate -fcoverage-mapping"
cmake --build "$build" --parallel 4
ctest --test-dir "$build" --output-on-failure --no-tests=error --output-junit tests.xml
"${LLVM_PROFDATA:-llvm-profdata}" merge -sparse "$profiles" -o "$build/merged.profdata"

# vcslite links both libraries. Use one coverage map with all CTest profiles.
options=("$build/src/vcslite" -instr-profile="$build/merged.profdata" "$PWD/src" "$PWD/include")
"${LLVM_COV:-llvm-cov}" report "${options[@]}" | tee "$build/coverage.txt"
"${LLVM_COV:-llvm-cov}" show "${options[@]}" -format=html -output-dir="$build/html"
# The line coverage column precedes the three branch columns in llvm-cov report.
awk '/^TOTAL / {found=1; coverage=$(NF-3)+0; print "Line coverage:", coverage "%"}
     END {exit (!found || coverage < 80)}' "$build/coverage.txt"
