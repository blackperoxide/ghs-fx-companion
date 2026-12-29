#!/usr/bin/env bash
# Builds and runs tools/test_chain_variants.cpp against JUCE's core module on
# Linux or macOS - no plugin formats, no UI. It checks the native chain builder
# against the web app's output in tools/chain_golden.json.
# Usage: JUCE_DIR=/path/to/JUCE tools/build_chain_variants_test.sh
set -euo pipefail
cd "$(dirname "$0")/.."
JUCE_DIR="${JUCE_DIR:-../juce}"
OUT="${OUT:-/tmp/chainvariants}"
mkdir -p "$OUT"

# A stand-in for the BinaryData target CMake generates, holding just the two JSON files.
python3 - "$OUT" Resources/axis_config.json Resources/chain_variants.json <<'EOF'
import os, sys
out, files = sys.argv[1], sys.argv[2:]
h = ["#pragma once", "namespace BinaryData {"]
c = ['#include "BinaryData.h"', "namespace BinaryData {"]
for f in files:
    name = os.path.basename(f).replace(".", "_")
    data = open(f, "rb").read()
    h += [f"extern const char* {name};", f"const int {name}Size = {len(data)};"]
    c += [f"static const unsigned char {name}_bytes[] = {{{','.join(str(b) for b in data)},0}};",
          f"const char* {name} = (const char*) {name}_bytes;"]
open(os.path.join(out, "BinaryData.h"), "w").write("\n".join(h + ["}"]) + "\n")
open(os.path.join(out, "BinaryData.cpp"), "w").write("\n".join(c + ["}"]) + "\n")
EOF

DEFS="-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_MODULE_AVAILABLE_juce_core=1 -DJUCE_STANDALONE_APPLICATION=1 -DJUCE_USE_CURL=0 -DDEBUG=1 -DJUCE_DEBUG=1"
FLAGS="-std=c++17 -O1 -g $DEFS -I$JUCE_DIR/modules -I$OUT"
[ -f "$OUT/juce_core.o" ] || c++ $FLAGS -x c++ -c "$JUCE_DIR/modules/juce_core/juce_core.cpp" -o "$OUT/juce_core.o"
[ -f "$OUT/juce_core_CompilationTime.o" ] || c++ $FLAGS -c "$JUCE_DIR/modules/juce_core/juce_core_CompilationTime.cpp" -o "$OUT/juce_core_CompilationTime.o"
c++ $FLAGS -c "$OUT/BinaryData.cpp" -o "$OUT/BinaryData.o"
c++ $FLAGS -Wall -Wextra -c Source/ChainAxes.cpp -o "$OUT/ChainAxes.o"
c++ $FLAGS -Wall -Wextra -c Source/ChainVariants.cpp -o "$OUT/ChainVariants.o"
c++ $FLAGS -c tools/test_chain_variants.cpp -o "$OUT/test.o"
LIBS="-ldl -lpthread"
[ "$(uname)" = "Darwin" ] && LIBS="-framework Foundation -framework IOKit -framework Security -framework CoreFoundation"
[ "$(uname)" = "Linux" ] && LIBS="$LIBS -lrt"
c++ "$OUT/test.o" "$OUT/ChainVariants.o" "$OUT/ChainAxes.o" "$OUT/BinaryData.o" "$OUT/juce_core.o" "$OUT/juce_core_CompilationTime.o" -o "$OUT/test" $LIBS
"$OUT/test" tools/chain_golden.json
