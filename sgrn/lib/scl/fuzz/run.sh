#!/bin/sh
# Usage (repo root): CXXINC="-I<dependency include dirs>" sh sgrn/lib/scl/fuzz/run.sh [seconds]
set -eu
out=${OUT:-/tmp/sgrn-fuzz}
mkdir -p "$out/corpus"
cp sgrn/lib/scl/fuzz/seeds/* "$out/corpus/"
inc=""
for d in sgrn/lib/*/include sgrn/lib/codecs/*/include; do inc="$inc -I$d"; done
${CXX:-clang++} -std=c++23 -g -O1 -fsanitize=fuzzer,address,undefined $inc ${CXXINC:-} \
    sgrn/lib/scl/fuzz/schema-fuzz.cpp sgrn/lib/scl/src/*.cpp sgrn/lib/scl/src/schema/*.cpp sgrn/lib/scl/src/types/*.cpp \
    ${EXTRA_SRC:-} ${LDLIBS:--lfmt -lopen62541} -o "$out/schema-fuzz"
"$out/schema-fuzz" "$out/corpus" -max_total_time="${1:-60}" -max_len=65536 -timeout=10
